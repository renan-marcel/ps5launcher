# ps5launcher-mcp

Servidor MCP que permite a um assistente de IA controlar o [ps5launcher](https://github.com/renan-marcel/ps5launcher):
iniciar, encerrar e ver o status de payloads, jogos e homebrews em um PS5 desbloqueado.

Precisa do ps5launcher aberto no PS5 e de Python 3.11+. Instale o `.whl` da release com `uv tool install` ou `pipx install`.

| Campo | Valor |
|---|---|
| Comando | `ps5launcher-mcp`, sem argumentos (stdio) |
| `PS5_HOST` | IP do PS5 |
| `PS5LAUNCHER_PIN` | PIN mostrado na notificação do PS5 |
| `PS5LAUNCHER_PORT` | Opcional; padrão 8744 |

O passo a passo para Claude, ChatGPT e Codex, Antigravity, Gemini CLI, GitHub Copilot, VS Code, Cursor e Devin, a lista
de ferramentas e a solução de problemas estão no
[README principal](https://github.com/renan-marcel/ps5launcher#usar-com-assistentes-de-ia).
