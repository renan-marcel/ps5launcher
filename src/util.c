// SPDX-License-Identifier: GPL-3.0-only
#include "util.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool sb_reserve(struct strbuf *sb, size_t extra)
{
    if (sb->failed) return false;
    if (sb->len + extra + 1 <= sb->cap) return true;
    size_t cap = sb->cap ? sb->cap : 1024;
    while (cap < sb->len + extra + 1) cap *= 2;
    char *p = realloc(sb->data, cap);
    if (!p) { sb->failed = true; return false; }
    sb->data = p;
    sb->cap = cap;
    return true;
}

void sb_printf(struct strbuf *sb, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0 || !sb_reserve(sb, (size_t)n)) return;
    va_start(ap, fmt);
    vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sb->len += (size_t)n;
}

void sb_json(struct strbuf *sb, const char *s)
{
    sb_printf(sb, "\"");
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') sb_printf(sb, "\\%c", c);
        else if (c < 0x20)         sb_printf(sb, "\\u%04x", c);
        else                       sb_printf(sb, "%c", c);
    }
    sb_printf(sb, "\"");
}

void sb_free(struct strbuf *sb)
{
    free(sb->data);
    memset(sb, 0, sizeof(*sb));
}

bool valid_payload_name(const char *name)
{
    size_t n = strlen(name);
    if (n < 5 || n > 63 || name[0] == '.' || strcmp(name + n - 4, ".elf") != 0) return false;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)name[i]) && !strchr("._-+() ", name[i])) return false;
    return true;
}

bool valid_title_id(const char *id)
{
    if (strlen(id) != 9 || strncmp(id, "NPXS", 4) == 0) return false;   // NPXS = apps do sistema
    for (int i = 0; i < 9; i++)
        if (i < 4 ? !(id[i] >= 'A' && id[i] <= 'Z') : !(id[i] >= '0' && id[i] <= '9')) return false;
    return true;
}

bool find_title_id(const void *data, size_t len, char out[10])
{
    for (size_t i = 0; i + 9 <= len; i++) {
        memcpy(out, (const char *)data + i, 9);
        out[9] = '\0';
        if (valid_title_id(out)) return true;
    }
    out[0] = '\0';
    return false;
}

bool is_x64_elf(const void *data, size_t len)
{
    const uint8_t *p = data;
    return len >= 64 && memcmp(p, "\x7f" "ELF\x02\x01", 6) == 0 && p[18] == 62 && p[19] == 0;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)tolower((unsigned char)c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

bool url_decode(const char *in, size_t len, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        char c = in[i];
        if (c == '+') c = ' ';
        else if (c == '%') {
            if (i + 2 >= len) return false;
            int hi = hexval(in[i + 1]), lo = hexval(in[i + 2]);
            if (hi < 0 || lo < 0 || (hi | lo) == 0) return false;
            c = (char)(hi << 4 | lo);
            i += 2;
        }
        if (o + 1 >= cap) return false;
        out[o++] = c;
    }
    if (cap == 0) return false;
    out[o] = '\0';
    return true;
}

bool query_get(const char *query, const char *key, char *out, size_t cap)
{
    size_t klen = strlen(key);
    while (*query) {
        size_t plen = strcspn(query, "&");
        if (plen > klen && query[klen] == '=' && strncmp(query, key, klen) == 0)
            return url_decode(query + klen + 1, plen - klen - 1, out, cap);
        query += plen;
        if (*query == '&') query++;
    }
    return false;
}

// ---- param.json / param.sfo ----

static size_t put_utf8(unsigned cp, char *o)
{
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | cp >> 6); o[1] = (char)(0x80 | (cp & 63)); return 2; }
    o[0] = (char)(0xE0 | cp >> 12);
    o[1] = (char)(0x80 | ((cp >> 6) & 63));
    o[2] = (char)(0x80 | (cp & 63));
    return 3;
}

static const char *skip_ws(const char *p, const char *end)
{
    while (p < end && isspace((unsigned char)*p)) p++;
    return p;
}

// Devolve o ponto logo após `"key" :`, ou NULL.
static const char *json_value(const char *p, const char *end, const char *key)
{
    size_t klen = strlen(key);
    for (; p + klen + 2 <= end; p++) {
        if (*p != '"' || memcmp(p + 1, key, klen) != 0 || p[klen + 1] != '"') continue;
        const char *v = skip_ws(p + klen + 2, end);
        if (v < end && *v == ':') return skip_ws(v + 1, end);
    }
    return NULL;
}

static bool json_string(const char *p, const char *end, char *out, size_t cap)
{
    if (!p || p >= end || *p != '"') return false;
    size_t o = 0;
    for (p++; p < end && *p != '"'; p++) {
        char tmp[4];
        size_t n = 1;
        tmp[0] = *p;
        if (*p == '\\') {
            if (++p >= end) return false;
            tmp[0] = *p == 'n' || *p == 't' || *p == 'r' ? ' ' : *p;
            if (*p == 'u') {
                unsigned cp = 0;
                if (end - p < 5) return false;
                for (int i = 1; i <= 4; i++) {
                    int h = hexval(p[i]);
                    if (h < 0) return false;
                    cp = cp << 4 | (unsigned)h;
                }
                p += 4;
                n = put_utf8(cp == 0 || (cp >= 0xD800 && cp < 0xE000) ? '?' : cp, tmp);
            }
        }
        if (o + n >= cap) break;
        memcpy(out + o, tmp, n);
        o += n;
    }
    out[o] = '\0';
    return o > 0;
}

bool param_json_title(const char *json, size_t len, char *out, size_t cap)
{
    const char *end = json + len;
    char lang[16];
    if (json_string(json_value(json, end, "defaultLanguage"), end, lang, sizeof(lang))) {
        const char *obj = json_value(json, end, lang);
        if (obj && json_string(json_value(obj, end, "titleName"), end, out, cap)) return true;
    }
    return json_string(json_value(json, end, "titleName"), end, out, cap);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

bool param_sfo_title(const uint8_t *sfo, size_t len, char *out, size_t cap)
{
    if (len < 20 || cap == 0 || memcmp(sfo, "\0PSF", 4) != 0) return false;
    uint64_t keys = rd32(sfo + 8), data = rd32(sfo + 12);
    uint32_t count = rd32(sfo + 16);
    for (uint32_t i = 0; i < count; i++) {
        uint64_t e = 20 + (uint64_t)i * 16;
        if (e + 16 > len) return false;
        uint64_t k = keys + (sfo[e] | (uint64_t)sfo[e + 1] << 8);
        uint64_t n = rd32(sfo + e + 4), v = data + rd32(sfo + e + 12);
        if (k + 6 > len || memcmp(sfo + k, "TITLE", 6) != 0) continue;
        if (v + n > len) return false;
        if (n >= cap) n = cap - 1;
        memcpy(out, sfo + v, n);
        out[n] = '\0';
        return out[0] != '\0';
    }
    return false;
}

// ---- sistema ----

char *read_file(const char *path, size_t max, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *buf = NULL;
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) size = ftell(f);
    if (size >= 0 && (size_t)size <= max && fseek(f, 0, SEEK_SET) == 0
        && (buf = malloc((size_t)size + 1)) != NULL) {
        if (fread(buf, 1, (size_t)size, f) != (size_t)size) { free(buf); buf = NULL; }
        else { buf[size] = '\0'; *len = (size_t)size; }
    }
    fclose(f);
    return buf;
}

int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}
