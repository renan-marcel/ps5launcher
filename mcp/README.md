# ps5launcher-mcp

Servidor MCP que permite a um assistente (Claude Code, Claude Desktop etc.) controlar o
[ps5launcher](https://github.com/renan-marcel/ps5launcher). Precisa do ps5launcher aberto no PS5 e de Python 3.11+.

| Ferramenta | O que faz |
|---|---|
| `ps5_status` | Firmware, payloads e títulos, com estado e PID |
| `ps5_upload_payload` | Envia um `.elf` do computador |
| `ps5_start_payload` · `ps5_stop_payload` | Inicia · encerra um payload |
| `ps5_start_title` · `ps5_stop_title` | Abre · encerra um título; só fecha outro com `close_running` |

## Instalar

Baixe o `.whl` da release e instale com [uv](https://docs.astral.sh/uv/) (ou `pipx install`):

```powershell
uv tool install .\ps5launcher_mcp-0.1.1-py3-none-any.whl
```

No Claude Code:

```powershell
claude mcp add ps5launcher -e PS5_HOST=<ip-do-ps5> -e PS5LAUNCHER_PIN=<pin> -- ps5launcher-mcp
```

Em outros clientes:

```json
{
  "mcpServers": {
    "ps5launcher": {
      "command": "ps5launcher-mcp",
      "env": { "PS5_HOST": "<ip-do-ps5>", "PS5LAUNCHER_PIN": "<pin>" }
    }
  }
}
```

`PS5LAUNCHER_PORT` é opcional (padrão: 8744). O PIN aparece na notificação do PS5; não o coloque em um
arquivo que vá para o Git.
