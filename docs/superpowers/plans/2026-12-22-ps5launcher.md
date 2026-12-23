# ps5launcher Implementation Plan

**Goal:** payload de PS5 que inicia, encerra e mostra o status de payloads e títulos via HTTP.

**Architecture:** servidor HTTP em C com uma thread por conexão. A lógica é portátil e usa `platform.h`,
implementado por `platform_ps5.c` (console) e `platform_host.c` (simulação para testes).

**Spec:** `docs/superpowers/specs/2026-12-22-ps5launcher-design.md`. Execução: na própria sessão.

## Review Focus

- PID reciclado: nunca encerrar um processo com outra hora de início.
- Nome de arquivo com `../`, vazio ou longo: 400.
- Upload interrompido ou que não é ELF x86-64: não substitui o arquivo existente.
- Loader da porta 9021 fechado: 502 com mensagem clara.
- Dois processos novos ao mesmo tempo: não escolher um PID no chute.

## Tasks

- [x] 1. `util.c`: buffer/JSON, validação de nome e título, leitura de param.json/param.sfo (`tests/test_unit.c`)
- [x] 2. `payloads.c`, `titles.c`, `http.c`, `api.c` com `platform_host.c` (`tests/test_api.py`)
- [x] 3. `platform_ps5.c`, `main.c`, página, ELF do console
- [x] 4. `build.ps1`, README; todos os testes e a compilação
- [ ] 5. Validação no console (precisa do PS5 do usuário)
