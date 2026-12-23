// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "platform.h"
#include "result.h"
#include "util.h"

#define PAYLOAD_MAX_SIZE (64u * 1024 * 1024)

void payloads_init(void);   // cria as pastas e recupera o estado salvo
void payloads_dir(char *out, size_t cap);
void payloads_json(struct strbuf *sb, const struct proc_info *procs, size_t n);

bool payload_is_proc(const struct proc_info *p);   // .elf que não é do firmware nem de um título
// Nome para mostrar; false se o processo não é um payload. ours = iniciado pelo ps5launcher.
bool payload_label(const struct proc_info *p, char *out, size_t cap, bool *ours);

// As ações não são reentrantes: a API as executa uma por vez.
void payload_start(const char *name, struct result *r);
void payload_stop(const char *name, struct result *r);

// Processo novo que corresponde ao payload: 0 = nenhum, -1 = ambíguo.
int payload_pick_pid(const struct proc_info *before, size_t nb,
                     const struct proc_info *now, size_t nn);
