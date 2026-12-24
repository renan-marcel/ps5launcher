<img src="assets/icon.png" alt="" width="128">

# ps5launcher

Inicia, encerra e mostra o status de payloads (`.elf`), jogos e homebrews em um PS5 desbloqueado. Você pode usar
pelo navegador do PC ou do celular, ou pedir a um assistente de IA: *"abra o PPSA99034 e feche daqui a 30 segundos"*.

- [Começar](#começar) · [Descobrir o PIN](#descobrir-o-pin)
- [Usar com assistentes de IA](#usar-com-assistentes-de-ia): [Claude](#claude) · [ChatGPT e Codex](#chatgpt-e-codex) ·
  [Google Antigravity e Gemini CLI](#google-antigravity-e-gemini-cli) · [GitHub Copilot e VS Code](#github-copilot-e-vs-code) ·
  [Cursor e Grok Build](#cursor-e-grok-build) · [Devin (antigo Windsurf)](#devin-antigo-windsurf) · [Outros](#outros-clientes)
- [O que pedir](#o-que-pedir) · [Problemas comuns](#problemas-comuns)
- [Avisos](#avisos) · [API HTTP](#http) · [Limites](#limites) · [Compilar](#compilar)

## Começar

Você precisa de um PS5 desbloqueado com um ELF loader aberto (porta 9021), na mesma rede do PC.

1. Baixe `ps5launcher.elf` da [última release](https://github.com/renan-marcel/ps5launcher/releases/latest).
2. Envie-o ao PS5 pelo seu gerenciador de payloads.
3. O PS5 mostra uma notificação com o endereço (`http://<ip>:8744`) e o **PIN** de 6 dígitos.
4. Abra o endereço no navegador. O PIN é pedido na primeira ação. Perdeu a notificação? Veja
   [como descobrir o PIN](#descobrir-o-pin).

Os payloads enviados pela página ficam em `/data/ps5launcher/payloads`.

**Para atualizar**, envie o ELF novo do mesmo jeito: ele fecha a versão anterior e mantém o PIN.

## Descobrir o PIN

O PIN tem 6 números e protege as ações, como abrir, encerrar e enviar. Ele é criado na primeira vez que o ps5launcher
abre e continua o mesmo depois de reiniciar o PS5 ou atualizar o ps5launcher. Há duas formas de vê-lo.

### Pela notificação na TV

Toda vez que o ps5launcher abre, o PS5 mostra o endereço e o PIN. Se você perdeu a notificação, envie o
`ps5launcher.elf` de novo: ele substitui o que está aberto e mostra o mesmo PIN.

### Por FTP

O PIN fica no arquivo `/data/ps5launcher/pin.txt` do console. Com um servidor FTP aberto no PS5, como o `ftpsrv.elf`:

| Sistema | Comando |
|---|---|
| Windows (PowerShell) | `curl.exe -s ftp://IP_DO_PS5:2121/data/ps5launcher/pin.txt` |
| macOS e Linux | `curl -s ftp://IP_DO_PS5:2121/data/ps5launcher/pin.txt` |

A porta do `ftpsrv.elf` costuma ser a 2121; outros servidores podem usar outra. Se preferir um programa como o FileZilla,
conecte no IP do PS5 com essa porta, entre na pasta `/data/ps5launcher` e abra o `pin.txt`.

### Trocar o PIN

1. Por FTP, edite o `pin.txt` e deixe só 6 números, ou apague o arquivo para gerar um PIN novo.
2. Abra o ps5launcher de novo. A notificação mostra o PIN que está valendo.
3. Atualize o PIN nos assistentes de IA já configurados.

> [!WARNING]
> Se o FTP do PS5 não pedir senha, qualquer aparelho da sua rede consegue ler o PIN. Não abra as portas do PS5 para a
> internet e esconda o PIN antes de publicar prints ou fotos da TV.

## Usar com assistentes de IA

### Opção 1 — Direto no PS5 via MCP Streamable HTTP (Recomendado · zero instalação no PC)

A partir da **`v0.3.0`**, o próprio `ps5launcher.elf` embarca um motor **MCP Streamable HTTP (`2025-03-26`) em Rust `#![no_std]`** ([`renan-marcel/ps5-mcp-core`](https://github.com/renan-marcel/ps5-mcp-core)) direto na porta **`8744`** (`/mcp`), aceitando **`Authorization: Bearer SEU_PIN`** ou **`X-PIN: SEU_PIN`** (com contador de lockout separado da página web):

    Assistente de IA  ──HTTP /mcp (Streamable HTTP)──>  ps5launcher.elf (PS5 · Rust ps5-mcp-core)

- **Claude Code:**
  ```shell
  claude mcp add --scope user --transport http ps5launcher http://IP_DO_PS5:8744/mcp --header "Authorization: Bearer SEU_PIN"
  ```
- **Codex CLI:**
  ```shell
  codex mcp add ps5launcher --url http://IP_DO_PS5:8744/mcp --bearer-token-env-var PS5LAUNCHER_PIN
  ```
- **Antigravity / Cursor / VS Code (`mcp_config.json`):**
  ```json
  {
    "mcpServers": {
      "ps5launcher": {
        "serverUrl": "http://IP_DO_PS5:8744/mcp",
        "headers": { "Authorization": "Bearer SEU_PIN" }
      }
    }
  }
  ```

Expõe nativamente no PS5: `ps5_status`, `ps5_list_processes`, `ps5_recent_events`, `ps5_start_payload`, `ps5_stop_payload`, `ps5_start_title` e `ps5_stop_title`. *(Para enviar arquivos `.elf` do PC, use a página web `http://IP_DO_PS5:8744` ou o pacote Python opcional abaixo.)*

### Opção 2 — Servidor MCP Python opcional no PC (`stdio` + `ps5_upload_payload`)

Se preferir um servidor `stdio` local ou quiser a ferramenta `ps5_upload_payload` (que lê arquivos `.elf` direto do disco do PC):

    Assistente de IA  ──>  ps5launcher-mcp (PC)  ──rede de casa──>  ps5launcher (PS5)

Por isso, funcionam os aplicativos e CLIs instalados no PC. As versões web (claude.ai, chatgpt.com, gemini.google.com)
rodam na nuvem e não alcançam o PS5.

### 1. Instalar o servidor MCP Python opcional (uma vez)

Instale o [uv](https://docs.astral.sh/uv/getting-started/installation/), que também cuida do Python, e rode:

```shell
uv tool install https://github.com/renan-marcel/ps5launcher/releases/download/v0.3.0/ps5launcher_mcp-0.3.0-py3-none-any.whl
uv tool update-shell
```

Feche e abra o terminal e o assistente, para que encontrem o comando `ps5launcher-mcp`.

### 2. Conectar o seu assistente

Troque `IP_DO_PS5` e `SEU_PIN` pelos valores da notificação ([como descobrir o PIN](#descobrir-o-pin)). O PS5 não precisa estar ligado para configurar.

| Cliente | Como configurar | Conferido |
|---|---|---|
| [Claude Code](#claude) | `claude mcp add` | Comando executado |
| [Claude Desktop](#claude) | `claude_desktop_config.json` | Documentação |
| [Codex CLI](#chatgpt-e-codex) | `codex mcp add` | Comando executado |
| [ChatGPT para computador e extensão do Codex](#chatgpt-e-codex) | A mesma do Codex CLI | Documentação |
| [Antigravity CLI](#google-antigravity-e-gemini-cli) | `agy mcp add` | Comando executado |
| [Antigravity (aplicativo)](#google-antigravity-e-gemini-cli) | A mesma do Antigravity CLI | Documentação |
| [Gemini CLI](#google-antigravity-e-gemini-cli) | `gemini mcp add` | Comando executado |
| [GitHub Copilot CLI](#github-copilot-e-vs-code) | `copilot mcp add` | Comando executado |
| [VS Code](#github-copilot-e-vs-code) | A mesma do Copilot CLI | Documentação |
| [Cursor e Grok Build](#cursor-e-grok-build) | `~/.cursor/mcp.json` ou `grok mcp add` | Documentação |
| [Devin CLI e Desktop](#devin-antigo-windsurf) | `mcp_config.json` | Documentação |

"Comando executado" quer dizer que o cliente aceitou e salvou a configuração no Windows, em dezembro de 2026.
"Documentação" quer dizer que o formato vem da página oficial, sem teste nosso.

> [!IMPORTANT]
> O PIN fica gravado sem criptografia na configuração do assistente, no seu usuário. Não o coloque em arquivos de
> projeto que vão para o Git, como `.mcp.json` ou `.cursor/mcp.json` dentro do repositório.

#### Claude

**Claude Code** ([documentação](https://code.claude.com/docs/en/mcp)):

```shell
claude mcp add --scope user ps5launcher -e PS5_HOST=IP_DO_PS5 -e PS5LAUNCHER_PIN=SEU_PIN -- ps5launcher-mcp
```

Confira com `claude mcp list` ou, dentro do Claude Code, com `/mcp`.

**Claude Desktop** ([documentação](https://modelcontextprotocol.io/docs/develop/connect-local-servers)): em
**Settings > Developer > Edit Config**, junte isto ao arquivo. Depois, feche o aplicativo por completo e abra de novo.

```json
{
  "mcpServers": {
    "ps5launcher": {
      "command": "ps5launcher-mcp",
      "env": { "PS5_HOST": "IP_DO_PS5", "PS5LAUNCHER_PIN": "SEU_PIN" }
    }
  }
}
```

#### ChatGPT e Codex

O Codex CLI, o aplicativo do ChatGPT para computador e a extensão do Codex para editores usam a mesma configuração
([documentação](https://learn.chatgpt.com/docs/extend/mcp)). Basta configurar uma vez:

```shell
codex mcp add ps5launcher --env PS5_HOST=IP_DO_PS5 --env PS5LAUNCHER_PIN=SEU_PIN -- ps5launcher-mcp
```

Ou edite `~/.codex/config.toml`:

```toml
[mcp_servers.ps5launcher]
command = "ps5launcher-mcp"
env = { PS5_HOST = "IP_DO_PS5", PS5LAUNCHER_PIN = "SEU_PIN" }
```

Confira com `codex mcp list` ou, dentro do Codex, com `/mcp`. O ChatGPT na web só aceita servidores MCP remotos.

#### Google Antigravity e Gemini CLI

**Antigravity CLI e aplicativo** ([documentação](https://antigravity.google/docs/mcp)). As opções vêm antes do nome:

```shell
agy mcp add --env PS5_HOST=IP_DO_PS5 --env PS5LAUNCHER_PIN=SEU_PIN ps5launcher ps5launcher-mcp
```

Os dois leem `~/.gemini/config/mcp_config.json`, no mesmo formato JSON do Claude Desktop. Confira com `agy mcp list` ou `/mcp`.

**Gemini CLI** ([documentação](https://github.com/google-gemini/gemini-cli/blob/main/docs/tools/mcp-server.md)). Desde
junho de 2026 ele atende licenças empresariais e chaves de API pagas; contas pessoais passaram para o Antigravity CLI.

```shell
gemini mcp add -s user -e PS5_HOST=IP_DO_PS5 -e PS5LAUNCHER_PIN=SEU_PIN ps5launcher ps5launcher-mcp
```

#### GitHub Copilot e VS Code

**Copilot CLI** ([documentação](https://docs.github.com/en/copilot/how-tos/copilot-cli/customize-copilot/add-mcp-servers)):

```shell
copilot mcp add ps5launcher --env PS5_HOST=IP_DO_PS5 --env PS5LAUNCHER_PIN=SEU_PIN ps5launcher-mcp
```

**VS Code** ([documentação](https://code.visualstudio.com/docs/agent-customization/mcp-servers)): com **Copilot**
selecionado em *Session Target*, o VS Code lê a mesma configuração, em `~/.copilot/mcp-config.json`. Se você já rodou o
comando acima, está pronto. Pela interface: **MCP: Add Server > Command (stdio)**, comando `ps5launcher-mcp`, destino
**Global > Copilot Global**, e depois acrescente as duas variáveis de ambiente.

#### Cursor e Grok Build

A documentação do Cursor agora fica em docs.grok.com, com o nome Grok Build
([aplicativo](https://docs.grok.com/build/agents-window/mcp), [terminal](https://docs.grok.com/build/features/mcp-servers)).
O arquivo `~/.cursor/mcp.json`, na sua pasta de usuário, vale para os dois:

```json
{
  "mcpServers": {
    "ps5launcher": {
      "type": "stdio",
      "command": "ps5launcher-mcp",
      "env": { "PS5_HOST": "IP_DO_PS5", "PS5LAUNCHER_PIN": "SEU_PIN" }
    }
  }
}
```

Só no terminal, a alternativa é editar `~/.grok/config.toml`, com a tabela `[mcp_servers.ps5launcher]` igual à do Codex.
Confira com `grok mcp doctor ps5launcher`.

#### Devin (antigo Windsurf)

O Devin CLI e o Devin Desktop leem `%APPDATA%\devin\mcp_config.json` no Windows e `~/.config/devin/mcp_config.json` no
macOS e no Linux, no mesmo formato JSON do Claude Desktop
([documentação](https://docs.devin.ai/cli/extensibility/mcp/configuration)).

#### Outros clientes

Qualquer cliente que aceite servidores MCP locais (stdio) funciona com estes dados:

| Campo | Valor |
|---|---|
| Comando | `ps5launcher-mcp`, sem argumentos |
| `PS5_HOST` | IP do PS5 |
| `PS5LAUNCHER_PIN` | PIN da notificação |
| `PS5LAUNCHER_PORT` | Opcional; padrão 8744 |

### O que pedir

- "O que está rodando no meu PS5?"
- "Abra o PPSA99034, espere 30 segundos e feche."
- "Envie `C:\payloads\klogsrv.elf` para o PS5 e inicie."
- "Liste os processos com 'Shell' no nome."
- "Houve algum aviso ou erro nos últimos minutos?"

| Ferramenta | O que faz | Muda algo no PS5 |
|---|---|---|
| `ps5_status` | Firmware, payloads e títulos, com estado e PID | Não |
| `ps5_list_processes` | Todos os processos, com filtro por nome, PID ou tipo | Não |
| `ps5_recent_events` | Atividade recente: ações, avisos e erros | Não |
| `ps5_upload_payload` | Envia um `.elf` do PC | Sim |
| `ps5_start_payload` · `ps5_stop_payload` | Inicia · encerra um payload | Sim |
| `ps5_start_title` · `ps5_stop_title` | Abre · encerra um título; só fecha outro com `close_running` | Sim |

Encerrar um jogo perde o progresso não salvo. Prefira aprovar cada ação em vez de liberar todas as ferramentas.

### Problemas comuns

| Sintoma | O que fazer |
|---|---|
| O assistente não encontra `ps5launcher-mcp` | Rode `uv tool update-shell` e reinicie o assistente. Se continuar, use o caminho completo no campo `command`: ele aparece com `where.exe ps5launcher-mcp` (Windows) ou `which ps5launcher-mcp`. Em JSON, escreva `\\` no lugar de cada `\` |
| O PS5 não responde | Confira se o ps5launcher está aberto e se `http://<ip>:8744` abre no navegador do PC. O IP pode mudar: reserve-o no roteador |
| "PIN incorreto" | Confira [o PIN atual](#descobrir-o-pin). Cinco erros seguidos bloqueiam as ações por 30 segundos |
| As ferramentas não aparecem | Abra uma conversa nova ou reinicie o assistente e veja o estado com o comando de conferência do cliente |

Para atualizar o servidor MCP, repita o `uv tool install` com o endereço da release nova. Para remover:
`uv tool uninstall ps5launcher-mcp`.

## Avisos

Cada ação registra o pedido, os passos e o resultado na **Atividade** da página, no log do kernel (klog) e, quando
algo muda ou falha, em uma notificação na tela do PS5. Um monitor confere os processos a cada 2 segundos e avisa se
algo aberto pelo ps5launcher parar sozinho. O sistema não informa o motivo, então o aviso não distingue uma falha
de um encerramento normal. A atividade fica na memória e recomeça quando o ps5launcher é reaberto.

## HTTP

`GET` é aberto; toda ação é `POST` com o cabeçalho `X-PIN`.

| Endereço | Ação |
|---|---|
| `GET /api/status` | Firmware, payloads e títulos, com estado e PID |
| `GET /api/processes` | Todos os processos: PID, PID pai, nome, tipo, título e início |
| `GET /api/events?after=0` | Atividade: as últimas 200 mensagens (`info`, `warning`, `error`) |
| `GET /api/diag` | Dados brutos dos processos de títulos, para investigar problemas |
| `POST /api/payloads/upload?name=x.elf` | Envia o arquivo (corpo da requisição, até 64 MB) |
| `POST /api/payloads/start?name=x.elf` · `stop` | Inicia · encerra |
| `POST /api/titles/start?id=PPSA99028` · `stop` | Abre · encerra; `&replace=1` fecha antes o título aberto |

```powershell
curl.exe -X POST -H "X-PIN: 123456" "http://<ip>:8744/api/titles/start?id=PPSA99028&replace=1"
```

Resposta: `{"ok":true,"level":"info","message":"..."}`. Erros: 401 PIN, 404 não existe, 409 conflito de estado,
429 PIN bloqueado por 30 s, 502 loader fechado.

## Limites

- Só encerra payloads que ele mesmo iniciou e títulos instalados, nunca processos do sistema.
- Payloads injetados em outro processo (como o ps5debug-NG) aparecem, mas não podem ser encerrados.
- `eboot.bin` avulso, sem título instalado, não é aberto.
- O tráfego é HTTP sem criptografia: use só na rede de casa.

## O que já foi testado

Em um PS5 real, firmware 13.60: status, lista de processos, atividade e notificações, abrir e encerrar títulos, aviso de
parada inesperada, envio e início de payloads.

Ainda falta testar no console: encerrar um payload comum, trocar de um título aberto para outro e o modo de repouso.

## Compilar

Precisa do Docker Desktop e de uma cópia do [ps5debug-NG](https://github.com/Pharaoh2k/ps5debug-NG) em `..\ps5debug-NG`
(outro caminho: `-SdkRepo`), de onde vem o SDK, no commit indicado em `docker/sdk.ref`.

```powershell
.\build.ps1                       # testa e gera ps5launcher.elf e dist\*.whl
.\build.ps1 -Ps5Host IP_DO_PS5    # também envia ao PS5 (porta 9021)
```

No GitHub, a Action **Build** faz o mesmo a cada push na `main` e em pull requests. Para publicar uma release, ajuste a
versão em `src/api.h` e em `mcp/pyproject.toml`, atualize o endereço do `.whl` neste arquivo e envie a tag igual (`v0.2.0`).

## Código

`src/platform.h` separa o que depende do console: `platform_ps5.c` é a implementação real e
`platform_host.c` a simulação dos testes. Licença GPL-3.0-only (`LICENSE.txt`).
