// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "util.h"

enum level { LEVEL_INFO, LEVEL_WARNING, LEVEL_ERROR };
const char *level_name(enum level l);

// Registra na atividade e no klog; com notify, também mostra na tela do PS5.
void event_add(enum level l, bool notify, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void events_json(struct strbuf *sb, long long after);   // só os eventos com id maior que after
