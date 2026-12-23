// SPDX-License-Identifier: GPL-3.0-only
#include "api.h"
#include "events.h"
#include "http.h"
#include "payloads.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

// IP usado para sair para a rede. connect() em UDP não envia nada.
static bool local_ip(char *out, size_t cap)
{
    struct sockaddr_in sa;
    socklen_t len = sizeof(sa);
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(9);
    inet_pton(AF_INET, "192.0.2.1", &sa.sin_addr);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    bool ok = fd >= 0 && connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0
              && getsockname(fd, (struct sockaddr *)&sa, &len) == 0
              && inet_ntop(AF_INET, &sa.sin_addr, out, (socklen_t)cap) != NULL;
    if (fd >= 0) close(fd);
    return ok;
}

static int listen_retry(int tries)
{
    int fd = -1;
    for (int i = 0; i < tries && (fd = http_listen(plat_port(PORT_HTTP))) < 0; i++) sleep_ms(500);
    return fd;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    if (plat_init() != 0) {
        plat_notify("ps5launcher: falha ao iniciar os serviços do sistema.");
        return 1;
    }
    payloads_init();
    if (!api_init()) {
        plat_notify("ps5launcher: não foi possível gerar o PIN.");
        return 1;
    }
    int fd = listen_retry(10);
    if (fd < 0) {
        plat_notify("ps5launcher: a porta 8744 está ocupada.");
        return 1;
    }
    char ip[32], msg[160];
    snprintf(msg, sizeof(msg), "ps5launcher " PS5LAUNCHER_VERSION "\nhttp://%s:%d\nPIN: %s",
             local_ip(ip, sizeof(ip)) ? ip : "IP-DO-PS5", plat_port(PORT_HTTP), api_pin());
    plat_notify(msg);
    event_add(LEVEL_INFO, false, "ps5launcher " PS5LAUNCHER_VERSION " aberto.");
    api_start_monitor();

    // Depois do modo de repouso o socket pode deixar de funcionar: abre outro.
    for (;;) {
        http_serve(fd);
        close(fd);
        while ((fd = listen_retry(10)) < 0) sleep_ms(2000);
    }
}
