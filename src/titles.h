// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "platform.h"
#include "result.h"
#include "util.h"

void titles_json(struct strbuf *sb, const struct proc_info *procs, size_t n);

// As ações não são reentrantes: a API as executa uma por vez.
void title_start(const char *id, bool replace, struct result *r);
void title_stop(const char *id, struct result *r);
