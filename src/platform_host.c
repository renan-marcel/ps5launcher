// SPDX-License-Identifier: GPL-3.0-only
// Console simulado para os testes: os processos são linhas de $PS5L_ROOT/procs
//   pid ppid inicio_s inicio_us app_id titulo|- nome
#include "platform.h"
#include "util.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

static int env_int(const char *k) { const char *v = getenv(k); return v ? atoi(v) : 0; }
static void path_of(char *out, size_t cap, const char *f) { snprintf(out, cap, "%s/%s", plat_root(), f); }

int plat_init(void) { return 0; }
const char *plat_root(void) { const char *r = getenv("PS5L_ROOT"); return r ? r : "/nonexistent"; }
void plat_firmware(char *out, size_t cap) { snprintf(out, cap, "0.00 (simulado)"); }
void plat_notify(const char *msg) { printf("%s\n", msg); fflush(stdout); }

void plat_log(const char *msg) { (void)msg; }

int plat_port(enum plat_port w)
{
    return env_int(w == PORT_HTTP ? "PS5L_PORT" : w == PORT_LOADER ? "PS5L_LOADER" : "PS5L_DEBUG");
}

int plat_list_procs(struct proc_info **out, size_t *count)
{
    char path[512], line[256];
    path_of(path, sizeof(path), "procs");
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    flock(fileno(f), LOCK_SH);
    struct proc_info *l = calloc(256, sizeof(*l));
    size_t n = 0;
    while (n < 256 && fgets(line, sizeof(line), f)) {
        struct proc_info *p = &l[n];
        long long s, us;
        if (sscanf(line, "%d %d %lld %lld %u %15s %19[^\n]", &p->pid, &p->ppid, &s, &us,
                   &p->app_id, p->title_id, p->name) != 7) continue;
        p->start_s = s;
        p->start_us = us;
        if (p->title_id[0] == '-') p->title_id[0] = '\0';
        n++;
    }
    fclose(f);
    *out = l;
    *count = n;
    return 0;
}

// Reescreve a tabela sem os processos escolhidos.
static int remove_procs(int pid, uint32_t app)
{
    char path[512], line[256], keep[16384] = "";
    path_of(path, sizeof(path), "procs");
    FILE *f = fopen(path, "r+");
    int removed = 0;
    if (!f) return -1;
    flock(fileno(f), LOCK_EX);
    while (fgets(line, sizeof(line), f)) {
        int p = 0;
        unsigned a = 0;
        sscanf(line, "%d %*d %*d %*d %u", &p, &a);
        if ((pid && p == pid) || (app && a == app)) removed++;
        else strncat(keep, line, sizeof(keep) - strlen(keep) - 1);
    }
    rewind(f);
    fputs(keep, f);
    fflush(f);
    if (ftruncate(fileno(f), (off_t)strlen(keep)) != 0) removed = 0;
    fclose(f);
    return removed ? 0 : -1;
}

void plat_diag(struct strbuf *sb) { sb_printf(sb, "[]"); }
int plat_kill_proc(int pid) { return remove_procs(pid, 0); }
int plat_kill_title(uint32_t app_id) { return remove_procs(0, app_id); }

int plat_launch_title(const char *title_id)
{
    char path[512];
    path_of(path, sizeof(path), "launch_fail");
    if (access(path, F_OK) == 0) return (int)0x80940008u;
    path_of(path, sizeof(path), "procs");
    FILE *f = fopen(path, "a");
    if (!f) return -1;
    flock(fileno(f), LOCK_EX);
    fprintf(f, "900 1 9000 0 77 %s eboot.bin\n", title_id);
    fclose(f);
    return 0;
}
