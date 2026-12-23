// SPDX-License-Identifier: GPL-3.0-only
#include "payloads.h"
#include "monitor.h"
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_TRACKED 64
#define POLL_MS     250
#define SETTLE      3      // leituras iguais seguidas até aceitar o PID
#define START_TRIES 24     // 6 s
#define STOP_TRIES  12     // 3 s

struct tracked {
    char     name[64];     // vazio = posição livre
    int      pid;          // 0 = PID desconhecido
    int64_t  start_s, start_us;
    bool     conn_open;    // o loader mantém a conexão enquanto o payload usa a saída padrão
    unsigned gen;
};

static struct tracked g_tracked[MAX_TRACKED];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned g_gen;

void payloads_dir(char *out, size_t cap)
{
    snprintf(out, cap, "%s/data/ps5launcher/payloads", plat_root());
}

static void state_path(char *out, size_t cap)
{
    snprintf(out, cap, "%s/data/ps5launcher/state.txt", plat_root());
}

static const struct proc_info *find_proc(const struct proc_info *p, size_t n, const struct tracked *t)
{
    for (size_t i = 0; t->pid > 0 && i < n; i++)
        if (p[i].pid == t->pid && p[i].start_s == t->start_s && p[i].start_us == t->start_us)
            return &p[i];
    return NULL;
}

static struct tracked *find_tracked(const char *name)
{
    for (int i = 0; i < MAX_TRACKED; i++)
        if (g_tracked[i].name[0] && strcmp(g_tracked[i].name, name) == 0) return &g_tracked[i];
    return NULL;
}

// Remove o que já terminou. Chamar com g_lock.
static void prune(const struct proc_info *p, size_t n)
{
    for (int i = 0; i < MAX_TRACKED; i++) {
        struct tracked *t = &g_tracked[i];
        if (t->name[0] && (t->pid ? !find_proc(p, n, t) : !t->conn_open)) t->name[0] = '\0';
    }
}

static void save_state(void)
{
    char path[512], tmp[520];
    state_path(path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < MAX_TRACKED; i++)
        if (g_tracked[i].name[0] && g_tracked[i].pid)
            fprintf(f, "%d %lld %lld %s\n", g_tracked[i].pid, (long long)g_tracked[i].start_s,
                    (long long)g_tracked[i].start_us, g_tracked[i].name);
    if (fclose(f) == 0) rename(tmp, path);
}

void payloads_init(void)
{
    char path[512], line[256];
    snprintf(path, sizeof(path), "%s/data/ps5launcher", plat_root());
    mkdir(path, 0755);
    payloads_dir(path, sizeof(path));
    mkdir(path, 0755);

    state_path(path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) return;
    for (int i = 0; i < MAX_TRACKED && fgets(line, sizeof(line), f); ) {
        struct tracked t = {0};
        long long s, us;
        if (sscanf(line, "%d %lld %lld %63[^\n]", &t.pid, &s, &us, t.name) != 4) continue;
        t.start_s = s;
        t.start_us = us;
        if (t.pid > 1 && valid_payload_name(t.name)) g_tracked[i++] = t;
    }
    fclose(f);
}

// Processos do próprio firmware que também terminam em .elf (vistos em um console real).
static bool is_system_elf(const char *name)
{
    static const char *const names[] = { "mini-syscore.elf", "AgcCompositor.elf", "orbis_audiod.elf",
                                         "fs_cleaner.elf", "qafutkn_util_mk2.elf" };
    if (strncmp(name, "Sce", 3) == 0) return true;
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++)
        if (strncmp(name, names[i], 19) == 0) return true;
    return false;
}

static bool is_external(const struct proc_info *p, const char *file)
{
    // O kernel guarda no máximo 19 caracteres do nome.
    return !p->title_id[0] && !is_system_elf(p->name) && strncmp(p->name, file, 19) == 0;
}

static const struct proc_info *find_external(const struct proc_info *p, size_t n, const char *file)
{
    for (size_t i = 0; i < n; i++)
        if (is_external(&p[i], file)) return &p[i];
    return NULL;
}

static bool is_tracked_proc(const struct proc_info *p)
{
    for (int i = 0; i < MAX_TRACKED; i++)
        if (g_tracked[i].name[0] && find_proc(p, 1, &g_tracked[i])) return true;
    return false;
}

bool payload_is_proc(const struct proc_info *p)
{
    size_t len = strlen(p->name);
    return !p->title_id[0] && len >= 5 && strcmp(p->name + len - 4, ".elf") == 0 && !is_system_elf(p->name);
}

bool payload_label(const struct proc_info *p, char *out, size_t cap, bool *ours)
{
    *ours = false;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MAX_TRACKED && !*ours; i++)
        if (g_tracked[i].name[0] && find_proc(p, 1, &g_tracked[i])) {
            snprintf(out, cap, "%s", g_tracked[i].name);
            *ours = true;
        }
    pthread_mutex_unlock(&g_lock);
    if (*ours) return true;
    if (!payload_is_proc(p) || p->pid == getpid()) return false;
    snprintf(out, cap, "%s", p->name);
    return true;
}

static int by_name(const void *a, const void *b)
{
    return strcmp(a, b);
}

static size_t list_files(char (**out)[64])
{
    char dir[512];
    payloads_dir(dir, sizeof(dir));
    size_t n = 0, cap = 0;
    *out = NULL;
    DIR *d = opendir(dir);
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d)) != NULL; ) {
        if (!valid_payload_name(e->d_name)) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 16;
            void *p = realloc(*out, cap * sizeof(**out));
            if (!p) break;
            *out = p;
        }
        snprintf((*out)[n++], 64, "%.63s", e->d_name);   // já validado: até 63
    }
    closedir(d);
    if (n) qsort(*out, n, sizeof(**out), by_name);
    return n;
}

static void item_json(struct strbuf *sb, bool *first, const char *name, const char *state, int pid,
                      bool can_start, bool can_stop)
{
    sb_printf(sb, *first ? "{\"name\":" : ",{\"name\":");
    *first = false;
    sb_json(sb, name);
    sb_printf(sb, ",\"state\":\"%s\",\"pid\":%d,\"canStart\":%s,\"canStop\":%s}", state, pid,
              can_start ? "true" : "false", can_stop ? "true" : "false");
}

void payloads_json(struct strbuf *sb, const struct proc_info *procs, size_t n)
{
    char (*files)[64];
    size_t nf = list_files(&files);
    bool first = true;

    pthread_mutex_lock(&g_lock);
    prune(procs, n);
    sb_printf(sb, "[");
    for (size_t i = 0; i < nf; i++) {
        const struct tracked *t = find_tracked(files[i]);
        const struct proc_info *ext = t ? NULL : find_external(procs, n, files[i]);
        if (t)        item_json(sb, &first, files[i], "running", t->pid, false, t->pid != 0);
        else if (ext) item_json(sb, &first, files[i], "external", ext->pid, false, false);
        else          item_json(sb, &first, files[i], "stopped", 0, true, false);
    }
    // Rodando, mas o arquivo foi apagado da pasta.
    for (int i = 0; i < MAX_TRACKED; i++) {
        const struct tracked *t = &g_tracked[i];
        bool listed = !t->name[0];
        for (size_t k = 0; k < nf && !listed; k++) listed = strcmp(files[k], t->name) == 0;
        if (!listed) item_json(sb, &first, t->name, "running", t->pid, false, t->pid != 0);
    }
    // Payloads abertos por fora que não estão na pasta.
    for (size_t i = 0; i < n; i++) {
        bool skip = !payload_is_proc(&procs[i]) || procs[i].pid == getpid() || is_tracked_proc(&procs[i]);
        for (size_t k = 0; k < nf && !skip; k++) skip = is_external(&procs[i], files[k]);
        if (!skip) item_json(sb, &first, procs[i].name, "external", procs[i].pid, false, false);
    }
    sb_printf(sb, "]");
    pthread_mutex_unlock(&g_lock);
    free(files);
}

int payload_pick_pid(const struct proc_info *before, size_t nb,
                     const struct proc_info *now, size_t nn)
{
    int found = 0;
    // Um processo novo só conta se não for do sistema, do loader ou de um título.
    #define IS_NEW(p) ({ bool new_ = true; \
        for (size_t b_ = 0; b_ < nb && new_; b_++) \
            new_ = !(before[b_].pid == (p)->pid && before[b_].start_s == (p)->start_s \
                     && before[b_].start_us == (p)->start_us); \
        new_ && !(p)->title_id[0] && (p)->name[0] && strncmp((p)->name, "Sce", 3) != 0 \
             && strncmp((p)->name, "elfldr", 6) != 0; })
    for (size_t i = 0; i < nn; i++) {
        if (!IS_NEW(&now[i])) continue;
        bool child = false;     // filhos do próprio payload não geram ambiguidade
        for (size_t k = 0; k < nn && !child; k++)
            child = k != i && now[k].pid == now[i].ppid && IS_NEW(&now[k]);
        if (child) continue;
        if (found) return -1;
        found = now[i].pid;
    }
    #undef IS_NEW
    return found;
}

struct drain_arg { int fd, slot; unsigned gen; };

// Mantém aberta a saída do payload: fechá-la poderia derrubá-lo com SIGPIPE.
static void *drain_thread(void *p)
{
    struct drain_arg a = *(struct drain_arg *)p;
    free(p);
    char buf[4096];
    for (;;) {
        ssize_t r = recv(a.fd, buf, sizeof(buf), 0);
        if (r > 0 || (r < 0 && errno == EINTR)) continue;
        break;
    }
    close(a.fd);
    pthread_mutex_lock(&g_lock);
    if (g_tracked[a.slot].gen == a.gen) g_tracked[a.slot].conn_open = false;
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

static int send_to_loader(const char *data, size_t len)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)plat_port(PORT_LOADER));
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    struct timeval tv = { 15, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) { close(fd); return -1; }
    while (len > 0) {
        ssize_t w = send(fd, data, len, 0);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) { close(fd); return -1; }
        data += w;
        len -= (size_t)w;
    }
    shutdown(fd, SHUT_WR);
    return fd;
}

void payload_start(const char *name, struct result *r)
{
    struct proc_info *before = NULL, *now = NULL;
    size_t nb = 0, nn = 0, len = 0;
    char dir[448], path[520];

    if (plat_list_procs(&before, &nb) != 0) {
        set_result(r, 500, "Não foi possível listar os processos.");
        return;
    }
    pthread_mutex_lock(&g_lock);
    prune(before, nb);
    bool running = find_tracked(name) != NULL;
    int slot = 0;
    while (slot < MAX_TRACKED && g_tracked[slot].name[0]) slot++;
    pthread_mutex_unlock(&g_lock);
    if (running || find_external(before, nb, name)) {
        set_result(r, 409, "%s já está rodando.", name);
        goto out;
    }
    if (slot == MAX_TRACKED) { set_result(r, 503, "Payloads demais em execução."); goto out; }

    payloads_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    char *elf = read_file(path, PAYLOAD_MAX_SIZE, &len);
    if (!elf) { set_result(r, 404, "%s não foi encontrado.", name); goto out; }
    if (!is_x64_elf(elf, len)) {
        free(elf);
        set_result(r, 400, "%s não é um ELF x86-64.", name);
        goto out;
    }
    int fd = send_to_loader(elf, len);
    free(elf);
    if (fd < 0) {
        set_result(r, 502, "O ELF loader (porta %d) não respondeu. Abra o loader e tente de novo.",
                   plat_port(PORT_LOADER));
        goto out;
    }

    event_add(LEVEL_INFO, false, "%s enviado ao ELF loader; identificando o processo.", name);

    struct drain_arg *arg = malloc(sizeof(*arg));
    pthread_t th;
    pthread_mutex_lock(&g_lock);
    struct tracked *t = &g_tracked[slot];
    memset(t, 0, sizeof(*t));
    snprintf(t->name, sizeof(t->name), "%s", name);
    t->conn_open = true;
    t->gen = ++g_gen;
    if (arg) *arg = (struct drain_arg){ fd, slot, t->gen };
    if (!arg || pthread_create(&th, NULL, drain_thread, arg) != 0) {
        free(arg);
        t->conn_open = false;   // sem a thread, só o PID indica o estado; o fd fica aberto de propósito
    } else {
        pthread_detach(th);
    }
    // Uma consulta de status não pode descartar a entrada enquanto o PID é procurado.
    bool conn = t->conn_open;
    pthread_mutex_unlock(&g_lock);

    int last = 0, same = 0, pid = 0;
    for (int i = 0; i < START_TRIES && same < SETTLE; i++) {
        sleep_ms(POLL_MS);
        free(now);
        now = NULL;
        if (plat_list_procs(&now, &nn) != 0) { now = NULL; nn = 0; continue; }
        pid = payload_pick_pid(before, nb, now, nn);
        pthread_mutex_lock(&g_lock);
        conn = g_tracked[slot].gen == g_gen && g_tracked[slot].conn_open;
        pthread_mutex_unlock(&g_lock);
        bool settled = pid > 0 || (pid == 0 && !conn);   // achou, ou terminou sem deixar processo
        same = settled && pid == last ? same + 1 : settled ? 1 : 0;
        last = pid;
    }

    pthread_mutex_lock(&g_lock);
    t = &g_tracked[slot];
    if (same >= SETTLE && pid > 0) {
        for (size_t i = 0; i < nn; i++)
            if (now[i].pid == pid) {
                snprintf(t->name, sizeof(t->name), "%s", name);
                t->pid = pid;
                t->start_s = now[i].start_s;
                t->start_us = now[i].start_us;
                monitor_expect(&now[i]);
            }
        set_result(r, 200, "%s iniciado (PID %d).", name, pid);
    } else if (conn) {
        set_result(r, 200, "%s iniciado, mas o PID não foi identificado; não dá para encerrá-lo por aqui.", name);
        r->level = LEVEL_WARNING;
    } else {
        t->name[0] = '\0';
        if (pid < 0) set_result(r, 200, "%s foi enviado, mas o processo dele não foi identificado.", name);
        else         set_result(r, 200, "%s foi executado e já terminou.", name);
        r->level = LEVEL_WARNING;
    }
    save_state();
    pthread_mutex_unlock(&g_lock);
out:
    free(before);
    free(now);
}

void payload_stop(const char *name, struct result *r)
{
    struct proc_info *procs = NULL;
    size_t n = 0;
    if (plat_list_procs(&procs, &n) != 0) {
        set_result(r, 500, "Não foi possível listar os processos.");
        return;
    }
    pthread_mutex_lock(&g_lock);
    prune(procs, n);
    struct tracked *found = find_tracked(name), t = {0};
    if (found) t = *found;
    pthread_mutex_unlock(&g_lock);

    if (!found) {
        bool ext = find_external(procs, n, name) != NULL;
        set_result(r, ext ? 403 : 409, ext ? "%s foi aberto por fora; o ps5launcher não o encerra."
                                           : "%s não está rodando.", name);
    } else if (t.pid <= 1 || t.pid == getpid()) {
        set_result(r, 409, "O PID de %s não é conhecido; não dá para encerrá-lo com segurança.", name);
    } else if (plat_kill_proc(t.pid) != 0) {
        set_result(r, 500, "O sistema recusou encerrar %s (PID %d).", name, t.pid);
    } else {
        struct proc_info gone = { .pid = t.pid, .start_s = t.start_s, .start_us = t.start_us };
        monitor_expect(&gone);
        bool alive = true;
        for (int i = 0; i < STOP_TRIES && alive; i++) {
            sleep_ms(POLL_MS);
            free(procs);
            procs = NULL;
            if (plat_list_procs(&procs, &n) != 0) { procs = NULL; continue; }
            alive = find_proc(procs, n, &t) != NULL;
        }
        if (alive) {
            set_result(r, 500, "%s (PID %d) não encerrou.", name, t.pid);
        } else {
            pthread_mutex_lock(&g_lock);
            prune(procs, n);
            save_state();
            pthread_mutex_unlock(&g_lock);
            set_result(r, 200, "%s encerrado.", name);
        }
    }
    free(procs);
}
