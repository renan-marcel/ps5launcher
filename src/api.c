// SPDX-License-Identifier: GPL-3.0-only
#include "api.h"
#include "events.h"
#include "http.h"
#include "monitor.h"
#include "payloads.h"
#include "titles.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define PIN_TRIES   5
#define PIN_LOCK_MS 30000

// Arquivos embutidos no ELF.
#define EMBED(sym, file) \
    extern const char sym[], sym##_end[]; \
    __asm__(".section .rodata\n.global " #sym "\n" #sym ":\n.incbin \"" file "\"\n" \
            ".global " #sym "_end\n" #sym "_end:\n.byte 0\n.previous\n")
EMBED(index_html, "src/index.html");
EMBED(icon_png, "assets/icon.png");

static char g_pin[8];
static int g_bad_pins;
static int64_t g_locked_until;
static pthread_mutex_t g_pin_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_action_lock = PTHREAD_MUTEX_INITIALIZER;   // uma ação por vez

const char *api_pin(void) { return g_pin; }
void api_start_monitor(void) { monitor_start(&g_action_lock); }

static bool pin_ok(const char *s)
{
    return strlen(s) == 6 && strspn(s, "0123456789") == 6;
}

bool api_init(void)
{
    char path[512];
    size_t len;
    snprintf(path, sizeof(path), "%s/data/ps5launcher/pin.txt", plat_root());
    char *saved = read_file(path, 64, &len);
    if (saved) {
        saved[strcspn(saved, "\r\n ")] = '\0';
        if (pin_ok(saved)) strcpy(g_pin, saved);
        free(saved);
        if (g_pin[0]) return true;
    }
    uint32_t v;
    int r = open("/dev/urandom", O_RDONLY);
    if (r < 0) return false;
    bool ok = read(r, &v, sizeof(v)) == (ssize_t)sizeof(v);
    close(r);
    if (!ok) return false;
    snprintf(g_pin, sizeof(g_pin), "%06u", (unsigned)(v % 1000000));
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) {          // sem o arquivo, o PIN vale só até reiniciar
        if (write(fd, g_pin, strlen(g_pin)) != (ssize_t)strlen(g_pin)) unlink(path);
        close(fd);
    }
    return true;
}

static void reply_result(struct request *rq, const struct result *r)
{
    struct strbuf sb = {0};
    sb_printf(&sb, "{\"ok\":%s,\"level\":\"%s\",\"message\":", r->status == 200 ? "true" : "false",
              level_name(r->level));
    sb_json(&sb, r->msg);
    if (r->running[0]) {
        sb_printf(&sb, ",\"running\":");
        sb_json(&sb, r->running);
    }
    sb_printf(&sb, "}");
    if (!sb.failed) http_reply(rq, r->status, "application/json; charset=utf-8", sb.data, sb.len);
    sb_free(&sb);
}

static void reply_json(struct request *rq, struct strbuf *sb)
{
    struct result r = {0};
    if (sb->failed) { set_result(&r, 500, "Memória insuficiente."); reply_result(rq, &r); }
    else http_reply(rq, 200, "application/json; charset=utf-8", sb->data, sb->len);
    sb_free(sb);
}

static bool check_pin(const char *pin, struct result *r)
{
    pthread_mutex_lock(&g_pin_lock);
    if (mono_ms() < g_locked_until) {
        set_result(r, 429, "Muitas tentativas com PIN errado. Aguarde 30 segundos.");
    } else if (strcmp(pin, g_pin) == 0) {
        g_bad_pins = 0;
        r->status = 200;
    } else {
        // Sem PIN não é tentativa: é a página pedindo o PIN pela primeira vez.
        if (pin[0] && ++g_bad_pins >= PIN_TRIES) {
            g_bad_pins = 0;
            g_locked_until = mono_ms() + PIN_LOCK_MS;
            event_add(LEVEL_WARNING, true, "Cinco PINs errados seguidos: ações bloqueadas por 30 segundos.");
        }
        set_result(r, 401, "PIN incorreto. Ele aparece na notificação do PS5 ao abrir o ps5launcher.");
    }
    pthread_mutex_unlock(&g_pin_lock);
    return r->status == 200;
}

// O ps5debug-NG roda dentro do SceShellCore, então não tem processo próprio: só a porta o denuncia.
static bool ps5debug_running(void)
{
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static int64_t checked = -10000;
    static bool up;
    pthread_mutex_lock(&lock);
    if (mono_ms() - checked >= 10000) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons((uint16_t)plat_port(PORT_PS5DEBUG));
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        up = fd >= 0 && connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0;
        if (fd >= 0) close(fd);
        checked = mono_ms();
    }
    bool result = up;
    pthread_mutex_unlock(&lock);
    return result;
}

static void status(struct request *rq)
{
    struct proc_info *procs = NULL;
    size_t n = 0;
    struct result r = {0};
    if (plat_list_procs(&procs, &n) != 0) {
        set_result(&r, 500, "Não foi possível listar os processos.");
        reply_result(rq, &r);
        return;
    }
    char fw[32];
    plat_firmware(fw, sizeof(fw));
    struct strbuf sb = {0};
    sb_printf(&sb, "{\"version\":\"" PS5LAUNCHER_VERSION "\",\"firmware\":");
    sb_json(&sb, fw);
    sb_printf(&sb, ",\"ps5debug\":%s,\"payloads\":", ps5debug_running() ? "true" : "false");
    payloads_json(&sb, procs, n);
    sb_printf(&sb, ",\"titles\":");
    titles_json(&sb, procs, n);
    sb_printf(&sb, "}");
    free(procs);
    reply_json(rq, &sb);
}

static int by_pid(const void *a, const void *b)
{
    int x = ((const struct proc_info *)a)->pid, y = ((const struct proc_info *)b)->pid;
    return (x > y) - (x < y);
}

static void processes(struct request *rq)
{
    struct proc_info *procs = NULL;
    size_t n = 0;
    if (plat_list_procs(&procs, &n) != 0) {
        struct result r = {0};
        set_result(&r, 500, "Não foi possível listar os processos.");
        reply_result(rq, &r);
        return;
    }
    qsort(procs, n, sizeof(*procs), by_pid);
    struct strbuf sb = {0};
    sb_printf(&sb, "{\"processes\":[");
    for (size_t i = 0; i < n; i++) {
        const struct proc_info *p = &procs[i];
        sb_printf(&sb, "%s{\"pid\":%d,\"ppid\":%d,\"name\":", i ? "," : "", p->pid, p->ppid);
        sb_json(&sb, p->name);
        sb_printf(&sb, ",\"kind\":\"%s\",\"titleId\":\"%s\",\"started\":%lld}",
                  p->title_id[0] ? "title" : payload_is_proc(p) ? "payload" : "system", p->title_id,
                  (long long)p->start_s);
    }
    sb_printf(&sb, "]}");
    free(procs);
    reply_json(rq, &sb);
}

static void upload(struct request *rq, const char *name, struct result *r)
{
    char dir[400], path[480], tmp[480], buf[16384];
    if (rq->length < 0)                 { set_result(r, 411, "Tamanho do arquivo não informado."); return; }
    if (rq->length > PAYLOAD_MAX_SIZE)  { set_result(r, 413, "O arquivo passa de 64 MB."); return; }
    payloads_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    snprintf(tmp, sizeof(tmp), "%s/.upload.tmp", dir);
    FILE *f = fopen(tmp, "wb");
    if (!f) { set_result(r, 500, "Não foi possível gravar em %s.", dir); return; }

    size_t head = 0;
    char elf[64];
    int n;
    bool ok = true;
    while (ok && (n = http_read_body(rq, buf, sizeof(buf))) != 0) {
        if (n < 0) { set_result(r, 400, "O envio foi interrompido."); ok = false; break; }
        for (int i = 0; i < n && head < sizeof(elf); i++) elf[head++] = buf[i];
        if (fwrite(buf, 1, (size_t)n, f) != (size_t)n) {
            set_result(r, 507, "Falha ao gravar. O console está sem espaço?");
            ok = false;
        }
    }
    if (fclose(f) != 0 && ok) { set_result(r, 507, "Falha ao gravar. O console está sem espaço?"); ok = false; }
    if (ok && !is_x64_elf(elf, head)) { set_result(r, 400, "O arquivo não é um ELF x86-64."); ok = false; }
    if (ok && rename(tmp, path) != 0) { set_result(r, 500, "Não foi possível salvar %s.", name); ok = false; }
    if (ok) set_result(r, 200, "%s enviado.", name);
    else    unlink(tmp);
}

static void action(struct request *rq, struct result *r)
{
    char name[80] = "", id[16] = "", flag[4] = "";
    bool payload = strncmp(rq->path, "/api/payloads/", 14) == 0;
    bool title = strncmp(rq->path, "/api/titles/", 12) == 0;
    const char *verb = rq->path + (payload ? 14 : title ? 12 : 0);
    bool start = strcmp(verb, "start") == 0, stop = strcmp(verb, "stop") == 0;
    bool up = payload && strcmp(verb, "upload") == 0;

    if (!(payload || title) || !(start || stop || up)) { set_result(r, 404, "Endereço desconhecido."); return; }
    if (payload && (!query_get(rq->query, "name", name, sizeof(name)) || !valid_payload_name(name))) {
        set_result(r, 400, "Nome inválido: use letras, números, espaço e . _ - + ( ), com final .elf.");
        return;
    }
    if (title && (!query_get(rq->query, "id", id, sizeof(id)) || !valid_title_id(id))) {
        set_result(r, 400, "ID de título inválido (exemplo: PPSA01234).");
        return;
    }
    bool replace = query_get(rq->query, "replace", flag, sizeof(flag)) && strcmp(flag, "1") == 0;

    pthread_mutex_lock(&g_action_lock);
    event_add(LEVEL_INFO, false, "Pedido: %s %s.", up ? "receber" : start ? (title ? "abrir" : "iniciar") : "encerrar",
              title ? id : name);
    if (up)           upload(rq, name, r);
    else if (payload) start ? payload_start(name, r) : payload_stop(name, r);
    else              start ? title_start(id, replace, r) : title_stop(id, r);
    // Na tela do PS5 só o que mudou algo ou falhou; recusas (4xx) ficam na atividade.
    event_add(r->level, r->status == 200 || r->status >= 500, "%s", r->msg);
    pthread_mutex_unlock(&g_action_lock);
}

void api_handle(struct request *rq)
{
    struct result r = {0};
    bool get = strcmp(rq->method, "GET") == 0;
    if (get && strcmp(rq->path, "/") == 0) {
        http_reply(rq, 200, "text/html; charset=utf-8", index_html, (size_t)(index_html_end - index_html));
        return;
    }
    if (get && strcmp(rq->path, "/icon.png") == 0) {
        http_reply(rq, 200, "image/png", icon_png, (size_t)(icon_png_end - icon_png));
        return;
    }
    if (get && strcmp(rq->path, "/api/status") == 0) { status(rq); return; }
    if (get && strcmp(rq->path, "/api/diag") == 0) {
        struct strbuf sb = {0};
        plat_diag(&sb);
        reply_json(rq, &sb);
        return;
    }
    if (get && strcmp(rq->path, "/api/processes") == 0) { processes(rq); return; }
    if (get && strcmp(rq->path, "/api/events") == 0) {
        char after[24] = "0";
        struct strbuf sb = {0};
        query_get(rq->query, "after", after, sizeof(after));
        events_json(&sb, strtoll(after, NULL, 10) > 0 ? strtoll(after, NULL, 10) : 0);
        reply_json(rq, &sb);
        return;
    }
    if (strcmp(rq->method, "POST") == 0) {
        if (check_pin(rq->pin, &r)) action(rq, &r);
    } else {
        set_result(&r, get ? 404 : 405, get ? "Endereço desconhecido." : "Método não aceito.");
    }
    reply_result(rq, &r);
}
