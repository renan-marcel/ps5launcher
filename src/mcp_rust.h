// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Implemented in rust/mcp_bridge (powered by renan-marcel/ps5-mcp-core).
void ps5l_mcp_init(const char *pin);
void ps5l_mcp_handle(
    int method_code,       // 0=GET, 1=POST, 2=DELETE, 3=OPTIONS
    const char *pin_hdr,
    int64_t now_ms,
    const char *body,
    size_t body_len,
    void *ctx,
    bool (*write_fn)(void *ctx, const uint8_t *data, size_t len)
);
