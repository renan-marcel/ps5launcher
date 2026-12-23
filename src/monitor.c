// SPDX-License-Identifier: GPL-3.0-only
#include "monitor.h"
#include "events.h"
#include "payloads.h"
#include "titles.h"
#include <stdlib.h>
#include <string.h>

#define INTERVAL_MS 2000
#define MAX_WATCHED 128
#define MAX_EXPECTED 32

struct watched { struct proc_info p; char label[160]; bool ours; };

static struct proc_info g_expected[MAX_EXPECTED];
static size_t g_next;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static bool same(const struct proc_info *a, const struct proc_info *b)
{
    return a->pid == b->pid && a->start_s == b->start_s && a->start_us == b->start_us;
}

void monitor_expect(const struct proc_info *p)
{
    pthread_mutex_lock(&g_lock);
    g_expected[g_next++ % MAX_EXPECTED] = *p;
    pthread_mutex_unlock(&g_lock);
}

// Consome a marca: ela vale para uma única mudança (abrir ou encerrar).
static bool take_expected(const struct proc_info *p)
{
    bool found = false;
    pthread_mutex_lock(&g_lock);
    for (size_t i = 0; i < MAX_EXPECTED; i++)
        if (g_expected[i].pid && same(&g_expected[i], p)) { g_expected[i].pid = 0; found = true; }
    pthread_mutex_unlock(&g_lock);
    return found;
}

static bool in_list(const struct watched *w, size_t n, const struct proc_info *p)
{
    for (size_t i = 0; i < n; i++)
        if (same(&w[i].p, p)) return true;
    return false;
}

static void *monitor_thread(void *arg)
{
    static struct watched list[MAX_WATCHED];
    pthread_mutex_t *actions = arg;
    size_t n = 0;
    for (bool first = true; ; sleep_ms(INTERVAL_MS)) {
        if (pthread_mutex_trylock(actions) != 0) continue;
        struct proc_info *now;
        size_t nn;
        if (plat_list_procs(&now, &nn) != 0) { pthread_mutex_unlock(actions); continue; }

        for (size_t i = 0; i < n; ) {
            bool alive = false;
            for (size_t k = 0; k < nn && !alive; k++) alive = same(&list[i].p, &now[k]);
            if (alive) { i++; continue; }
            if (!take_expected(&list[i].p)) {
                if (list[i].ours)
                    event_add(LEVEL_WARNING, true, "%s parou sem que o ps5launcher pedisse (PID %d).",
                              list[i].label, list[i].p.pid);
                else
                    event_add(LEVEL_INFO, false, "%s foi encerrado por fora (PID %d).", list[i].label, list[i].p.pid);
            }
            list[i] = list[--n];
        }
        for (size_t k = 0; k < nn && n < MAX_WATCHED; k++) {
            struct watched *w = &list[n];
            if (in_list(list, n, &now[k])) continue;
            bool title = title_is_proc(&now[k]);
            if (!title && !payload_label(&now[k], w->label, sizeof(w->label), &w->ours)) continue;
            if (title) {
                title_label(now[k].title_id, w->label, sizeof(w->label));
                w->ours = false;
            }
            w->p = now[k];
            if (take_expected(&now[k])) w->ours = true;
            else if (!first) event_add(LEVEL_INFO, false, "%s foi aberto por fora (PID %d).", w->label, now[k].pid);
            n++;
        }
        first = false;
        free(now);
        pthread_mutex_unlock(actions);
    }
    return NULL;
}

void monitor_start(pthread_mutex_t *actions)
{
    pthread_t th;
    if (pthread_create(&th, NULL, monitor_thread, actions) == 0) pthread_detach(th);
    else event_add(LEVEL_WARNING, false, "O monitor de processos não pôde ser iniciado.");
}
