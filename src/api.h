// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#define PS5LAUNCHER_VERSION "0.1.1"

bool api_init(void);          // carrega ou cria o PIN
const char *api_pin(void);
