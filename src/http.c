// SPDX-License-Identifier: GPL-3.0-only
#include "http.h"
#include "util.h"
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_CLIENTS 16

static int g_clients;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static bool send_all(int fd, const char *p, size_t len)
{
    while (len > 0) {
        ssize_t w = send(fd, p, len, 0);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return false;
        p += w;
        len -= (size_t)w;
    }
    return true;
}

void http_reply(struct request *rq, int status, const char *type, const char *body, size_t len)
{
    const char *text = status == 200 ? "OK" : status < 500 ? "Request Error" : "Server Error";
    char head[512];
    int n = snprintf(head, sizeof(head),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n"
        "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n\r\n",
        status, text, type, len);
    if (send_all(rq->fd, head, (size_t)n)) send_all(rq->fd, body, len);
}

int http_read_body(struct request *rq, char *buf, size_t cap)
{
    if (rq->length <= 0) return 0;
    if (rq->expect_continue) {
        rq->expect_continue = false;
        if (!send_all(rq->fd, "HTTP/1.1 100 Continue\r\n\r\n", 25)) return -1;
    }
    if ((long long)cap > rq->length) cap = (size_t)rq->length;
    ssize_t n;
    if (rq->early_len > 0) {
        n = (ssize_t)(cap < rq->early_len ? cap : rq->early_len);
        memcpy(buf, rq->early, (size_t)n);
        rq->early_len -= (size_t)n;
        memmove(rq->early, rq->early + n, rq->early_len);
    } else {
        do n = recv(rq->fd, buf, cap, 0); while (n < 0 && errno == EINTR);
        if (n <= 0) return -1;
    }
    rq->length -= n;
    return (int)n;
}

static bool header_is(const char *line, const char *name, const char **value)
{
    size_t n = strlen(name);
    if (strncasecmp(line, name, n) != 0 || line[n] != ':') return false;
    *value = line + n + 1 + strspn(line + n + 1, " \t");
    return true;
}

static bool read_request(struct request *rq)
{
    char buf[8192 + 1];
    size_t len = 0;
    char *end = NULL;
    int64_t deadline = mono_ms() + 15000;
    while (!end) {
        if (len == sizeof(buf) - 1 || mono_ms() > deadline) return false;
        ssize_t n = recv(rq->fd, buf + len, sizeof(buf) - 1 - len, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        len += (size_t)n;
        buf[len] = '\0';
        end = strstr(buf, "\r\n\r\n");
    }
    rq->early_len = len - (size_t)(end + 4 - buf);
    memcpy(rq->early, end + 4, rq->early_len);
    end[2] = '\0';

    char target[640];
    if (sscanf(buf, "%7s %639s HTTP/1.", rq->method, target) != 2) return false;
    char *q = strchr(target, '?');
    if (q) *q++ = '\0';
    if (strlen(target) >= sizeof(rq->path) || (q && strlen(q) >= sizeof(rq->query))) return false;
    strcpy(rq->path, target);
    if (q) strcpy(rq->query, q);

    rq->length = -1;
    for (char *line = strstr(buf, "\r\n") + 2; *line; ) {
        char *eol = strstr(line, "\r\n");
        const char *v;
        *eol = '\0';
        if (header_is(line, "Content-Length", &v)) {
            char *stop;
            errno = 0;
            rq->length = strtoll(v, &stop, 10);
            if (stop == v || errno || rq->length < 0) return false;
        } else if (header_is(line, "X-PIN", &v)) {
            snprintf(rq->pin, sizeof(rq->pin), "%s", v);
        } else if (header_is(line, "Authorization", &v)) {
            if (strncasecmp(v, "Bearer ", 7) == 0 && !rq->pin[0]) {
                const char *tok = v + 7 + strspn(v + 7, " \t");
                snprintf(rq->pin, sizeof(rq->pin), "%s", tok);
            }
        } else if (header_is(line, "Expect", &v)) {
            rq->expect_continue = strcasecmp(v, "100-continue") == 0;
        } else if (header_is(line, "Transfer-Encoding", &v)) {
            return false;       // só aceitamos corpo com tamanho declarado
        }
        line = eol + 2;
    }
    return true;
}

static void *client_thread(void *arg)
{
    int fd = (int)(intptr_t)arg;
    struct request *rq = calloc(1, sizeof(*rq));
    if (rq) {
        rq->fd = fd;
        if (read_request(rq)) {
            api_handle(rq);
            // Consome o resto do corpo, senão o navegador pode perder a resposta.
            char junk[4096];
            shutdown(fd, SHUT_WR);
            struct timeval tv = { 1, 0 };
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            int64_t deadline = mono_ms() + 3000;
            while (mono_ms() < deadline && recv(fd, junk, sizeof(junk), 0) > 0) {}
        }
        free(rq);
    }
    close(fd);
    pthread_mutex_lock(&g_lock);
    g_clients--;
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

int http_listen(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(fd, 16) != 0) {
        int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    return fd;
}

void http_serve(int listen_fd)
{
    for (;;) {
        int fd = accept(listen_fd, NULL, NULL);
        if (fd < 0) {
            if (errno == EINTR || errno == ECONNABORTED) continue;
            if (errno == EMFILE || errno == ENFILE) { sleep_ms(200); continue; }
            return;
        }
        struct timeval tv = { 15, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        pthread_mutex_lock(&g_lock);
        bool ok = g_clients < MAX_CLIENTS;
        if (ok) g_clients++;
        pthread_mutex_unlock(&g_lock);
        pthread_t th;
        if (!ok) {
            close(fd);
        } else if (pthread_create(&th, NULL, client_thread, (void *)(intptr_t)fd) != 0) {
            close(fd);
            pthread_mutex_lock(&g_lock);
            g_clients--;
            pthread_mutex_unlock(&g_lock);
        } else {
            pthread_detach(th);
        }
    }
}
