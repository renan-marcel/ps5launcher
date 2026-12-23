// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct strbuf { char *data; size_t len, cap; bool failed; };
void sb_printf(struct strbuf *sb, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void sb_json(struct strbuf *sb, const char *s);   // escreve s como string JSON, com aspas
void sb_free(struct strbuf *sb);

bool valid_payload_name(const char *name);
bool valid_title_id(const char *id);
bool find_title_id(const void *data, size_t len, char out[10]);   // primeiro ID válido dentro de data
bool is_x64_elf(const void *data, size_t len);
bool url_decode(const char *in, size_t len, char *out, size_t cap);
bool query_get(const char *query, const char *key, char *out, size_t cap);

bool param_json_title(const char *json, size_t len, char *out, size_t cap);
bool param_sfo_title(const uint8_t *sfo, size_t len, char *out, size_t cap);

char   *read_file(const char *path, size_t max, size_t *len);  // termina em '\0'; liberar com free()
int64_t mono_ms(void);
void    sleep_ms(int ms);
