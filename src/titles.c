// SPDX-License-Identifier: GPL-3.0-only
#include "titles.h"
#include "monitor.h"
#include <dirent.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TITLES 512
#define RESCAN_MS  10000
#define POLL_MS    250
#define WAIT_TRIES 40      // 10 s

struct title { char id[16]; char name[128]; };

static const char *const APP_DIRS[]  = { "/user/app", "/mnt/ext0/user/app", "/mnt/ext1/user/app" };
static const char *const META_DIRS[] = { "/user/appmeta", "/system_data/priv/appmeta" };

static struct title g_titles[MAX_TITLES];
static size_t g_count;
static int64_t g_scanned = -RESCAN_MS;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static void load_name(struct title *t)
{
    for (size_t i = 0; i < sizeof(META_DIRS) / sizeof(*META_DIRS); i++) {
        for (int json = 1; json >= 0; json--) {
            char path[512];
            size_t len = 0;
            snprintf(path, sizeof(path), "%s%s/%s/param.%s", plat_root(), META_DIRS[i], t->id,
                     json ? "json" : "sfo");
            char *data = read_file(path, 256 * 1024, &len);
            bool ok = data && (json ? param_json_title(data, len, t->name, sizeof(t->name))
                                    : param_sfo_title((uint8_t *)data, len, t->name, sizeof(t->name)));
            free(data);
            if (ok) return;
        }
    }
    snprintf(t->name, sizeof(t->name), "%s", t->id);
}

static struct title *find_title(const char *id)
{
    for (size_t i = 0; i < g_count; i++)
        if (strcmp(g_titles[i].id, id) == 0) return &g_titles[i];
    return NULL;
}

static int by_id(const void *a, const void *b)
{
    return strcmp(((const struct title *)a)->id, ((const struct title *)b)->id);
}

// Chamar com g_lock. Só lê os metadados de títulos que ainda não conhece.
static void rescan(bool force)
{
    static struct title fresh[MAX_TITLES];
    if (!force && mono_ms() - g_scanned < RESCAN_MS) return;
    size_t n = 0;
    for (size_t i = 0; i < sizeof(APP_DIRS) / sizeof(*APP_DIRS); i++) {
        char dir[448];
        snprintf(dir, sizeof(dir), "%s%s", plat_root(), APP_DIRS[i]);
        DIR *d = opendir(dir);
        if (!d) continue;
        for (struct dirent *e; n < MAX_TITLES && (e = readdir(d)) != NULL; ) {
            bool dup = !valid_title_id(e->d_name);
            for (size_t k = 0; k < n && !dup; k++) dup = strcmp(fresh[k].id, e->d_name) == 0;
            if (dup) continue;
            const struct title *old = find_title(e->d_name);
            memset(&fresh[n], 0, sizeof(fresh[n]));
            snprintf(fresh[n].id, sizeof(fresh[n].id), "%.15s", e->d_name);
            if (old && strcmp(old->name, old->id) != 0) fresh[n] = *old;
            else load_name(&fresh[n]);
            n++;
        }
        closedir(d);
    }
    qsort(fresh, n, sizeof(*fresh), by_id);
    memcpy(g_titles, fresh, n * sizeof(*fresh));
    g_count = n;
    g_scanned = mono_ms();
}

static bool installed(const char *id)
{
    pthread_mutex_lock(&g_lock);
    rescan(true);
    bool ok = find_title(id) != NULL;
    pthread_mutex_unlock(&g_lock);
    return ok;
}

// Processo principal de um título; id NULL = qualquer título.
static const struct proc_info *running_title(const struct proc_info *p, size_t n, const char *id)
{
    for (size_t i = 0; i < n; i++)
        if (strncmp(p[i].name, "eboot.bin", 9) == 0 && valid_title_id(p[i].title_id)
            && (!id || strcmp(p[i].title_id, id) == 0)) return &p[i];
    return NULL;
}

void titles_json(struct strbuf *sb, const struct proc_info *procs, size_t n)
{
    pthread_mutex_lock(&g_lock);
    rescan(false);
    sb_printf(sb, "[");
    for (size_t i = 0; i < g_count; i++) {
        const struct proc_info *p = running_title(procs, n, g_titles[i].id);
        sb_printf(sb, "%s{\"id\":\"%s\",\"name\":", i ? "," : "", g_titles[i].id);
        sb_json(sb, g_titles[i].name);
        sb_printf(sb, ",\"state\":\"%s\",\"pid\":%d}", p ? "running" : "stopped", p ? p->pid : 0);
    }
    sb_printf(sb, "]");
    pthread_mutex_unlock(&g_lock);
}

bool title_is_proc(const struct proc_info *p)
{
    return running_title(p, 1, NULL) != NULL;
}

void title_label(const char *id, char *out, size_t cap)
{
    pthread_mutex_lock(&g_lock);
    rescan(false);
    const struct title *t = find_title(id);
    if (t && strcmp(t->name, id) != 0) snprintf(out, cap, "%s (%s)", t->name, id);
    else snprintf(out, cap, "%s", id);
    pthread_mutex_unlock(&g_lock);
}

// Encerra o título e espera o processo sair. Preenche r apenas em caso de falha.
static bool stop_and_wait(const char *id, struct result *r)
{
    struct proc_info *procs, target = {0};
    char label[160];
    size_t n;
    title_label(id, label, sizeof(label));
    if (plat_list_procs(&procs, &n) != 0) {
        set_result(r, 500, "Não foi possível listar os processos.");
        return false;
    }
    const struct proc_info *p = running_title(procs, n, id);
    if (p) target = *p;
    free(procs);
    if (!target.pid) return true;
    if (target.app_id == 0) {
        set_result(r, 500, "O sistema não informou o identificador de %s.", label);
        return false;
    }
    int rc = plat_kill_title(target.app_id);
    if (rc != 0) {
        set_result(r, 500, "O sistema recusou encerrar %s (0x%08x).", label, (unsigned)rc);
        return false;
    }
    monitor_expect(&target);
    for (int i = 0; i < WAIT_TRIES; i++) {
        sleep_ms(POLL_MS);
        if (plat_list_procs(&procs, &n) != 0) continue;
        bool alive = running_title(procs, n, id) != NULL;
        free(procs);
        if (!alive) return true;
    }
    set_result(r, 500, "%s não encerrou em 10 segundos.", label);
    return false;
}

void title_start(const char *id, bool replace, struct result *r)
{
    struct proc_info *procs;
    char label[160], other_label[160] = "", other[16] = "";
    size_t n;
    if (!installed(id)) { set_result(r, 404, "%s não está instalado.", id); return; }
    title_label(id, label, sizeof(label));
    if (plat_list_procs(&procs, &n) != 0) {
        set_result(r, 500, "Não foi possível listar os processos.");
        return;
    }
    const struct proc_info *any = running_title(procs, n, NULL);
    bool same = running_title(procs, n, id) != NULL;
    if (any) snprintf(other, sizeof(other), "%s", any->title_id);
    free(procs);

    if (same) { set_result(r, 409, "%s já está rodando.", label); return; }
    if (other[0]) title_label(other, other_label, sizeof(other_label));
    if (other[0] && !replace) {
        set_result(r, 409, "%s está aberto. É preciso encerrá-lo antes.", other_label);
        snprintf(r->running, sizeof(r->running), "%s", other);
        return;
    }
    if (other[0]) {
        event_add(LEVEL_WARNING, false, "Encerrando %s para abrir %s.", other_label, label);
        if (!stop_and_wait(other, r)) return;
    }

    int rc = plat_launch_title(id);
    if (rc < 0) { set_result(r, 500, "O sistema recusou abrir %s (0x%08x).", label, (unsigned)rc); return; }
    for (int i = 0; i < WAIT_TRIES; i++) {
        if (plat_list_procs(&procs, &n) == 0) {
            const struct proc_info *p = running_title(procs, n, id);
            int pid = p ? p->pid : 0;
            if (p) monitor_expect(p);
            free(procs);
            if (pid) { set_result(r, 200, "%s aberto (PID %d).", label, pid); return; }
        }
        sleep_ms(POLL_MS);
    }
    set_result(r, 200, "O sistema aceitou abrir %s, mas ele não apareceu em 10 segundos.", label);
    r->level = LEVEL_WARNING;
}

void title_stop(const char *id, struct result *r)
{
    struct proc_info *procs;
    char label[160];
    size_t n;
    if (!installed(id)) { set_result(r, 404, "%s não está instalado.", id); return; }
    title_label(id, label, sizeof(label));
    if (plat_list_procs(&procs, &n) != 0) {
        set_result(r, 500, "Não foi possível listar os processos.");
        return;
    }
    bool running = running_title(procs, n, id) != NULL;
    free(procs);
    if (!running) { set_result(r, 409, "%s não está rodando.", label); return; }
    if (stop_and_wait(id, r)) set_result(r, 200, "%s encerrado.", label);
}
