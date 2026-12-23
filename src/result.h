// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "events.h"
#include <stdarg.h>
#include <stdio.h>

// Resultado de uma ação: código HTTP, nível e mensagem para a pessoa.
struct result { int status; enum level level; char msg[256]; char running[16]; };

__attribute__((format(printf, 3, 4)))
static inline void set_result(struct result *r, int status, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    r->status = status;
    r->level = status == 200 ? LEVEL_INFO : status < 500 ? LEVEL_WARNING : LEVEL_ERROR;
    vsnprintf(r->msg, sizeof(r->msg), fmt, ap);
    va_end(ap);
}
