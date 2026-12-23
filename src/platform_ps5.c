// SPDX-License-Identifier: GPL-3.0-only
#include "platform.h"
#include "util.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/param.h>
#include <sys/proc.h>
#include <sys/syscall.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <unistd.h>
#include <ps5/kernel.h>

#define SELF_NAME "ps5launcher.elf"

// Mesma posição que o ps5debug-NG usa para o nome do processo (installer/source/find_pid.c).
_Static_assert(offsetof(struct kinfo_proc, ki_comm) == 0x1BF, "kinfo_proc mudou");
_Static_assert(offsetof(struct kinfo_proc, ki_pid) == 72, "kinfo_proc mudou");

struct app_info {            // samples/ps do SDK, com folga no final
    uint32_t app_id;
    uint64_t unknown1;
    uint32_t app_type;
    char     title_id[10];
    char     unknown2[0x80];
};

// Parâmetros opcionais de sceSystemServiceLaunchApp (0x20 bytes).
struct launch_ctx {
    uint32_t size, user_id, app_opt;
    uint64_t crash_report;
    uint32_t check_flag;
};
_Static_assert(sizeof(struct launch_ctx) == 0x20, "launch_ctx tem 0x20 bytes");

struct notify_request { char unused[45]; char message[3075]; };

int sceKernelGetAppInfo(pid_t pid, struct app_info *info);
int sceKernelSendNotificationRequest(int, struct notify_request *, size_t, int);
int sceUserServiceInitialize(void *);
int sceUserServiceGetForegroundUser(uint32_t *user_id);
int sceSystemServiceLaunchApp(const char *title_id, char **argv, struct launch_ctx *ctx);
int sceSystemServiceKillApp(int app_id, int how, int reason, int core_dump);

const char *plat_root(void) { return ""; }

int plat_port(enum plat_port which)
{
    return which == PORT_HTTP ? 8744 : which == PORT_LOADER ? 9021 : 744;
}

void plat_firmware(char *out, size_t cap)
{
    uint32_t v = kernel_get_fw_version();
    snprintf(out, cap, "%x.%02x", (unsigned)(v >> 24), (unsigned)(v >> 16 & 0xff));
}

void plat_notify(const char *msg)
{
    static struct notify_request req;
    memset(&req, 0, sizeof(req));
    snprintf(req.message, sizeof(req.message), "%s", msg);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}

int plat_list_procs(struct proc_info **out, size_t *count)
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    char *buf = NULL;
    size_t size = 0;
    // A lista pode crescer entre as duas chamadas: pede com folga e repete se faltar espaço.
    for (int i = 0; ; i++) {
        if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0) return -1;
        size += 16 * sizeof(struct kinfo_proc);
        if (!(buf = malloc(size))) return -1;
        if (sysctl(mib, 4, buf, &size, NULL, 0) == 0) break;
        free(buf);
        if (i == 4) return -1;
    }
    struct proc_info *list = calloc(size / sizeof(struct kinfo_proc) + 1, sizeof(*list));
    size_t n = 0, cap = size / sizeof(struct kinfo_proc) + 1;
    if (!list) { free(buf); return -1; }
    for (char *p = buf; p + sizeof(struct kinfo_proc) <= buf + size && n < cap; ) {
        const struct kinfo_proc *ki = (const struct kinfo_proc *)p;
        if (ki->ki_structsize <= 0) break;
        p += ki->ki_structsize;
        if (ki->ki_stat == SZOMB) continue;
        struct proc_info *o = &list[n++];
        o->pid = ki->ki_pid;
        o->ppid = ki->ki_ppid;
        o->start_s = ki->ki_start.tv_sec;
        o->start_us = ki->ki_start.tv_usec;
        snprintf(o->name, sizeof(o->name), "%.19s", ki->ki_comm);
        struct app_info ai;
        memset(&ai, 0, sizeof(ai));
        if (sceKernelGetAppInfo(ki->ki_pid, &ai) == 0) {
            char id[11];
            memcpy(id, ai.title_id, 10);
            id[10] = '\0';
            if (valid_title_id(id)) {
                strcpy(o->title_id, id);
                o->app_id = ai.app_id;
            }
        }
    }
    free(buf);
    *out = list;
    *count = n;
    return 0;
}

int plat_kill_proc(int pid)
{
    return pid > 1 && pid != getpid() ? kill(pid, SIGKILL) : -1;
}

int plat_launch_title(const char *title_id)
{
    struct launch_ctx ctx;
    char *argv[] = { NULL };
    memset(&ctx, 0, sizeof(ctx));
    ctx.size = sizeof(ctx);
    int rc = sceUserServiceGetForegroundUser(&ctx.user_id);
    if (rc != 0) return rc < 0 ? rc : -1;
    return sceSystemServiceLaunchApp(title_id, argv, &ctx);
}

int plat_kill_title(uint32_t app_id)
{
    return sceSystemServiceKillApp((int)app_id, -1, 0, 0);
}

int plat_init(void)
{
    syscall(SYS_thr_set_name, -1, SELF_NAME);
    struct proc_info *p;
    size_t n;
    if (plat_list_procs(&p, &n) == 0) {      // uma nova cópia substitui a anterior
        for (size_t i = 0; i < n; i++)
            if (strcmp(p[i].name, SELF_NAME) == 0 && !p[i].title_id[0]) plat_kill_proc(p[i].pid);
        free(p);
    }
    int rc = sceUserServiceInitialize(NULL);
    // 0x80960003: já inicializado neste processo.
    return rc == 0 || (uint32_t)rc == 0x80960003u ? 0 : -1;
}
