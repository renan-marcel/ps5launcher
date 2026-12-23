// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdarg.h>
#include <stdio.h>

// Resultado de uma ação: código HTTP e mensagem para a pessoa.
struct result { int status; char msg[256]; char running[16]; };

__attribute__((format(printf, 3, 4)))
static inline void set_result(struct result *r, int status, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    r->status = status;
    vsnprintf(r->msg, sizeof(r->msg), fmt, ap);
    va_end(ap);
}
