// SPDX-License-Identifier: GPL-3.0-only
#include "events.h"
#include "platform.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

#define MAX_EVENTS 200

struct event { long long id; long long time; enum level level; char msg[320]; };

static struct event g_events[MAX_EVENTS];   // circular: o evento id fica em id % MAX_EVENTS
static long long g_last;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

const char *level_name(enum level l)
{
    return l == LEVEL_ERROR ? "error" : l == LEVEL_WARNING ? "warning" : "info";
}

void event_add(enum level l, bool notify, const char *fmt, ...)
{
    char msg[320], line[360];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    pthread_mutex_lock(&g_lock);
    struct event *e = &g_events[++g_last % MAX_EVENTS];
    e->id = g_last;
    e->time = (long long)time(NULL);
    e->level = l;
    snprintf(e->msg, sizeof(e->msg), "%s", msg);
    snprintf(line, sizeof(line), "ps5launcher [%s] %s", level_name(l), msg);
    plat_log(line);
    if (notify) {
        snprintf(line, sizeof(line), "%s%s", l == LEVEL_ERROR ? "Erro: " : l == LEVEL_WARNING ? "Aviso: " : "", msg);
        plat_notify(line);
    }
    pthread_mutex_unlock(&g_lock);
}

void events_json(struct strbuf *sb, long long after)
{
    pthread_mutex_lock(&g_lock);
    long long first = g_last - MAX_EVENTS + 1;
    if (first < 1) first = 1;
    if (after > g_last) after = 0;          // o ps5launcher foi reaberto e a contagem recomeçou
    if (after + 1 > first) first = after + 1;
    sb_printf(sb, "{\"last\":%lld,\"events\":[", g_last);
    for (long long id = first; id <= g_last; id++) {
        const struct event *e = &g_events[id % MAX_EVENTS];
        sb_printf(sb, "%s{\"id\":%lld,\"time\":%lld,\"level\":\"%s\",\"message\":", id > first ? "," : "",
                  e->id, e->time, level_name(e->level));
        sb_json(sb, e->msg);
        sb_printf(sb, "}");
    }
    sb_printf(sb, "]}");
    pthread_mutex_unlock(&g_lock);
}
