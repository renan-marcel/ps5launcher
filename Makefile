# SPDX-License-Identifier: GPL-3.0-only
# Uso normal: build.ps1 (roda isto no Docker).  Alvos: ps5, test-unit, test-api, clean
CORE    := src/util.c src/payloads.c src/titles.c src/http.c src/api.c src/events.c src/monitor.c src/main.c
HEADERS := $(wildcard src/*.h) src/index.html assets/icon.png
WARN    := -std=gnu11 -Wall -Wextra -Werror -O2
HOSTCC  ?= gcc
SAN     := -g -fsanitize=address,undefined -fno-omit-frame-pointer

MCP_RUST_PS5_LIB  ?= rust/mcp_bridge/target/x86_64-unknown-freebsd/release/libps5launcher_mcp_bridge.a
MCP_RUST_HOST_LIB ?= rust/mcp_bridge/target/release/libps5launcher_mcp_bridge.a

ps5: ps5launcher.elf
ps5launcher.elf: $(CORE) src/platform_ps5.c $(HEADERS) $(MCP_RUST_PS5_LIB)
	$(PS5_PAYLOAD_SDK)/bin/prospero-clang $(WARN) -o $@ $(CORE) src/platform_ps5.c $(MCP_RUST_PS5_LIB) \
	  -lkernel_sys -lSceSystemService -lSceUserService

build/host: $(CORE) src/platform_host.c $(HEADERS) $(MCP_RUST_HOST_LIB)
	@mkdir -p build
	$(HOSTCC) $(WARN) $(SAN) -o $@ $(CORE) src/platform_host.c $(MCP_RUST_HOST_LIB) -lpthread

UNIT := tests/test_unit.c src/util.c src/payloads.c src/titles.c src/events.c src/monitor.c src/platform_host.c
build/unit: $(UNIT) $(HEADERS)
	@mkdir -p build
	$(HOSTCC) $(WARN) $(SAN) -Isrc -o $@ $(UNIT) -lpthread

test-unit: build/unit
	./build/unit
test-api: build/host
	python3 tests/test_api.py
clean:
	rm -rf build ps5launcher.elf
.PHONY: ps5 test-unit test-api clean
