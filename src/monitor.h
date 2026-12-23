// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "platform.h"
#include <pthread.h>

// Avisa quando títulos e payloads aparecem ou somem sem que o ps5launcher tenha pedido.
// Só compara os processos com o lock das ações livre; assim, toda ação já registrou o que esperava.
void monitor_start(pthread_mutex_t *actions);
void monitor_expect(const struct proc_info *p);   // processo que uma ação acabou de abrir ou vai encerrar
