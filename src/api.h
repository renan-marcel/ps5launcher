// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#define PS5LAUNCHER_VERSION "0.3.1"

bool api_init(void);          // carrega ou cria o PIN
const char *api_pin(void);
void api_start_monitor(void);
