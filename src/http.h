// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#include <stddef.h>

struct request {
    int       fd;
    char      method[8], path[128], query[512], pin[16];
    long long length;            // Content-Length; -1 se ausente
    bool      expect_continue;
    char      early[8192];       // parte do corpo que chegou junto com o cabeçalho
    size_t    early_len;
};

int  http_listen(int port);      // descritor, ou -1 (ver errno)
void http_serve(int listen_fd);  // só retorna se o socket deixar de funcionar
int  http_read_body(struct request *rq, char *buf, size_t cap);   // bytes lidos; 0 = fim; -1 = erro
void http_reply(struct request *rq, int status, const char *type, const char *body, size_t len);

void api_handle(struct request *rq);
