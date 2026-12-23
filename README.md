<img src="assets/icon.png" alt="" width="128">

# ps5launcher

Payload para PS5 desbloqueado que inicia, encerra e mostra o status de payloads (`.elf`) e de
títulos instalados (jogos e homebrews), pelo navegador do PC ou do celular.

> **Estado:** em um PS5 real (firmware 13.60) já funcionam o status, abrir e encerrar títulos e iniciar um
> payload. Falta validar encerrar payloads, trocar de título e o modo de repouso (roteiro abaixo).

## Usar

1. Com um ELF loader aberto no PS5 (porta 9021): `.\build.ps1 -Ps5Host <ip-do-ps5>`
2. A notificação do PS5 mostra o endereço (`http://<ip>:8744`) e o PIN, pedido na primeira ação.

Os payloads enviados pela página ficam em `/data/ps5launcher/payloads`. Para trocar o PIN, edite ou apague
`/data/ps5launcher/pin.txt` e abra o ps5launcher de novo.

## Compilar

Precisa do Docker Desktop. `.\build.ps1` roda os testes e gera `ps5launcher.elf`. O SDK vem do
`..\ps5debug-NG` (outro caminho: `-SdkRepo`),
no commit indicado em `docker/sdk.ref`.

No GitHub, a Action **Build** faz o mesmo a cada push na `main` e em pull requests; o ELF e o pacote MCP ficam nos
artefatos da execução. Para publicar os dois em uma release, ajuste a versão em `src/api.h` e em
`mcp/pyproject.toml` e envie a tag igual (`v0.1.1`).

## Servidor MCP

A pasta [`mcp/`](mcp/README.md) tem um servidor MCP em Python, para usar o ps5launcher a partir do Claude e de
outros assistentes. O `build.ps1` gera o pacote em `dist/`.

## HTTP

`GET` é aberto; toda ação é `POST` com o cabeçalho `X-PIN`.

| Endereço | Ação |
|---|---|
| `GET /api/status` | Firmware, payloads e títulos, com estado e PID |
| `GET /api/diag` | Dados brutos dos processos de títulos, para investigar problemas |
| `POST /api/payloads/upload?name=x.elf` | Envia o arquivo (corpo da requisição, até 64 MB) |
| `POST /api/payloads/start?name=x.elf` · `stop` | Inicia · encerra |
| `POST /api/titles/start?id=PPSA99028` · `stop` | Abre · encerra; `&replace=1` fecha antes o título aberto |

```powershell
curl.exe -X POST -H "X-PIN: 123456" "http://<ip>:8744/api/titles/start?id=PPSA99028&replace=1"
```

Resposta: `{"ok":true,"message":"..."}`. Erros: 401 PIN, 404 não existe, 409 conflito de estado,
429 PIN bloqueado por 30 s, 502 loader fechado.

## Limites

- Só encerra payloads que ele mesmo iniciou e títulos instalados, nunca processos do sistema.
- Payloads injetados em outro processo (como o ps5debug-NG) aparecem, mas não podem ser encerrados.
- `eboot.bin` avulso, sem título instalado, não é aberto.
- O tráfego é HTTP sem criptografia: use só na rede de casa.

## Validar no console

Salve o progresso de qualquer jogo aberto antes. Nesta ordem:

1. Abrir o ps5launcher: a notificação aparece e a página mostra o firmware e os títulos certos.
2. Abrir um homebrew pela página, com nenhum outro aberto. Se falhar, anote o código `0x...`.
3. Encerrar o homebrew; depois trocar de um título para outro.
4. Enviar, iniciar e encerrar um payload que fique rodando, conferindo se o PID foi identificado.
5. Entrar e sair do modo de repouso e abrir a página de novo.

## Código

`src/platform.h` separa o que depende do console: `platform_ps5.c` é a implementação real e
`platform_host.c` a simulação dos testes. Licença GPL-3.0-only (`LICENSE.txt`).
