// SPDX-License-Identifier: GPL-3.0-only
#include "payloads.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail;
#define CHECK(c) do { if (!(c)) { printf("FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

static void names(void)
{
    CHECK(valid_payload_name("ftpsrv.elf"));
    CHECK(valid_payload_name("ps5debug-NG v1.3 (2).elf"));
    CHECK(!valid_payload_name(""));
    CHECK(!valid_payload_name(".elf"));
    CHECK(!valid_payload_name(".hidden.elf"));
    CHECK(!valid_payload_name("../x.elf"));
    CHECK(!valid_payload_name("a/b.elf"));
    CHECK(!valid_payload_name("a\\b.elf"));
    CHECK(!valid_payload_name("a.bin"));
    char longname[80];
    memset(longname, 'a', 60);
    strcpy(longname + 60, ".elf");
    CHECK(!valid_payload_name(longname));

    CHECK(valid_title_id("PPSA99028"));
    CHECK(!valid_title_id("NPXS40112"));
    CHECK(!valid_title_id("ppsa99028"));
    CHECK(!valid_title_id("PPSA9902"));
    CHECK(!valid_title_id("PPSA990288"));

    char id[10];
    CHECK(find_title_id("\x19\x20\0\0abcPPSA99034\0x", 18, id) && !strcmp(id, "PPSA99034"));
    CHECK(!find_title_id("\0\0NPXS40112\0", 12, id) && !id[0]);
    CHECK(!find_title_id("PPSA9903", 8, id) && !id[0]);
}

static void queries(void)
{
    char out[32];
    CHECK(query_get("a=1&name=x%20y%2Belf&b=", "name", out, sizeof(out)) && !strcmp(out, "x y+elf"));
    CHECK(!query_get("filename=x", "name", out, sizeof(out)));
    CHECK(!query_get("name=%zz", "name", out, sizeof(out)));
    CHECK(!query_get("name=a%00b", "name", out, sizeof(out)));
    CHECK(!query_get("name=%4", "name", out, sizeof(out)));
    CHECK(!query_get("name=0123456789", "name", out, 5));
}

static void metadata(void)
{
    char out[64];
    const char *j = "{\"localizedParameters\":{\"defaultLanguage\":\"pt-BR\","
                    "\"en-US\":{\"titleName\":\"Game\"},\"pt-BR\":{\"titleName\":\"Jo\\u00e3o \\\"X\\\"\"}}}";
    CHECK(param_json_title(j, strlen(j), out, sizeof(out)) && !strcmp(out, "João \"X\""));
    CHECK(!param_json_title("{\"titleName\"", 12, out, sizeof(out)));
    CHECK(!param_json_title("", 0, out, sizeof(out)));
    for (size_t n = 0; n < strlen(j); n++) {        // truncado em qualquer ponto: não lê fora
        char *cut = malloc(n + 1);
        memcpy(cut, j, n);
        param_json_title(cut, n, out, sizeof(out));
        free(cut);
    }

    uint8_t sfo[64] = { 0, 'P', 'S', 'F', 1, 1, 0, 0, 36, 0, 0, 0, 44, 0, 0, 0, 1, 0, 0, 0,
                        0, 0, 4, 2, 5, 0, 0, 0, 16, 0, 0, 0, 0, 0, 0, 0, 'T', 'I', 'T', 'L', 'E', 0, 0, 0,
                        'Z', 'e', 'l', 'd', 0 };
    CHECK(param_sfo_title(sfo, sizeof(sfo), out, sizeof(out)) && !strcmp(out, "Zeld"));
    sfo[24] = 0xff; sfo[25] = 0xff;
    CHECK(!param_sfo_title(sfo, sizeof(sfo), out, sizeof(out)));
    sfo[8] = 0xff; sfo[11] = 0xff;
    CHECK(!param_sfo_title(sfo, sizeof(sfo), out, sizeof(out)));
}

static void json_escape(void)
{
    struct strbuf sb = {0};
    sb_json(&sb, "a\"b\\c\n<é>");
    CHECK(!strcmp(sb.data, "\"a\\\"b\\\\c\\u000a<é>\""));
    sb_free(&sb);
}

static struct proc_info P(int pid, int ppid, int start, const char *title, const char *name)
{
    struct proc_info p = { .pid = pid, .ppid = ppid, .start_s = start };
    strcpy(p.title_id, title);
    strcpy(p.name, name);
    return p;
}

static void pick(void)
{
    struct proc_info before[] = { P(10, 1, 1, "", "SceShellCore"), P(20, 1, 1, "", "elfldr.elf") };
    struct proc_info base[] = { before[0], before[1], P(30, 20, 5, "", "payload.elf"),
                                P(31, 30, 5, "", "payload.elf"), P(40, 1, 5, "", "SceNovo"),
                                P(41, 1, 5, "PPSA00001", "eboot.bin"), P(42, 20, 5, "", "elfldr.elf") };
    CHECK(payload_pick_pid(before, 2, before, 2) == 0);
    CHECK(payload_pick_pid(before, 2, base, 7) == 30);      // o filho 31 não atrapalha
    struct proc_info two[] = { P(30, 1, 5, "", "a.elf"), P(50, 1, 5, "", "b.elf") };
    CHECK(payload_pick_pid(before, 2, two, 2) == -1);
    struct proc_info reused[] = { P(10, 1, 9, "", "x.elf") };
    CHECK(payload_pick_pid(before, 2, reused, 1) == 10);    // PID reciclado é processo novo
}

int main(void)
{
    names(); queries(); metadata(); json_escape(); pick();
    printf(g_fail ? "%d falha(s)\n" : "unitários: OK\n", g_fail);
    return g_fail != 0;
}
