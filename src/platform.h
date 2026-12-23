// SPDX-License-Identifier: GPL-3.0-only
// Tudo o que depende do console fica atrás desta interface.
// platform_ps5.c é a implementação real; platform_host.c simula para os testes.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct strbuf;

struct proc_info {
    int      pid, ppid;
    int64_t  start_s, start_us;   // com o PID, identifica o processo mesmo se o PID for reciclado
    uint32_t app_id;
    char     title_id[16];        // vazio quando o processo não pertence a um título
    char     name[24];
};

enum plat_port { PORT_HTTP, PORT_LOADER, PORT_PS5DEBUG };

int         plat_init(void);                 // nome do processo, instância anterior, serviços
const char *plat_root(void);                 // prefixo dos caminhos ("" no console)
int         plat_port(enum plat_port which);
void        plat_firmware(char *out, size_t cap);
void        plat_notify(const char *msg);    // na tela do PS5
void        plat_log(const char *msg);       // no log do kernel (klog)
int         plat_list_procs(struct proc_info **out, size_t *count);  // liberar com free()
void        plat_diag(struct strbuf *sb);    // dados brutos dos processos de títulos (JSON)
int         plat_kill_proc(int pid);
int         plat_launch_title(const char *title_id);  // < 0 em caso de erro (código do sistema)
int         plat_kill_title(uint32_t app_id);         // 0 em caso de sucesso
