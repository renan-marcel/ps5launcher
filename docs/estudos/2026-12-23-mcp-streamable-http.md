# Estudo: MCP Streamable HTTP direto no console

**Conclusão:** é viável e simples o bastante para valer a pena. O PS5 passaria a atender `POST /mcp` na mesma
porta 8744, e o Claude Code se conectaria sem Python no PC. A API continua, porque a página web depende dela.
Nada disto foi implementado no ps5launcher; só um protótipo descartável rodou, no PC.

## Hoje e depois

    Hoje:    Claude Code --stdio--> MCP em Python (PC) --HTTP /api--> ps5launcher (PS5)
    Depois:  Claude Code --------------HTTP /mcp--------------------> ps5launcher (PS5)

## O que o protocolo exige

Na versão atual (2026-07-28), cada mensagem é um `POST` independente. Não há mais sessão nem canal `GET`, e o
servidor pode responder com um único JSON em vez de SSE. Isso combina com o servidor HTTP que já temos, que fecha
a conexão a cada resposta.

| Exigência | Situação no ps5launcher |
| --- | --- |
| `server/discover`, `tools/list`, `tools/call` | Falta |
| `initialize`, `notifications/initialized` e `ping`, para clientes até 2025-11-25 | Falta |
| Ler JSON | Falta: hoje só geramos JSON. É a maior parte do trabalho |
| Recusar `Origin` inválido com 403 | Falta |
| Conferir `MCP-Protocol-Version`, `Mcp-Method` e `Mcp-Name` com o corpo (400, erro -32020) | Falta |
| Responder 202 sem corpo, 404 com erro -32601 e versão não aceita com -32022 | Falta |
| Autenticação | O PIN já existe; falta aceitá-lo em `Authorization: Bearer` |
| Ações, avisos, processos | Pronto: as ferramentas chamariam as mesmas funções da API |

## O que o protótipo mostrou

Servidor mínimo no PC, só `POST` + JSON, sem sessão e sem SSE:

- O SDK oficial em Python conectou, listou e chamou ferramentas no protocolo atual e no antigo (2025-11-25).
- O Claude Code 2.1.356 conectou no protocolo atual e listou as ferramentas. A chamada de ferramenta por ele não
  foi testada.
- Todos os pedidos vieram com `Content-Length`, que o nosso servidor exige, e nenhum com `Origin`.
- Com PIN errado, o Claude Code mostra a causa, mas faz **dois** pedidos por conexão. Com o bloqueio atual
  (5 erros), a terceira tentativa bloquearia também a página por 30 segundos. O `/mcp` precisa de contagem própria.

## Comparação

| | Python no PC (hoje) | Direto no console |
| --- | --- | --- |
| Instalação no PC | Python e o pacote | Nenhuma: só o endereço e o PIN |
| Atualização | ELF e pacote | Só o ELF |
| PS5 desligado | Ferramentas aparecem e explicam o erro | O servidor aparece como desconectado |
| Enviar um `.elf` do PC | Funciona | **Não funciona**: o console não lê arquivos do PC |
| Mudanças no protocolo MCP | O SDK acompanha | Nós precisamos acompanhar |
| Risco | Falha fica no PC | Mais código em C lendo dados da rede dentro do console |

Para o envio de `.elf`, passar o arquivo em base64 pelo modelo não é prático. A página continua servindo para isso,
ou o Claude Code pode usar `curl` com a API.

O PIN viaja sem criptografia nos dois casos; serve para a rede de casa, não para expor à internet. Conectores do
claude.ai na web partem da nuvem e não alcançariam o endereço local do PS5.

## Recomendação

Colocar o `/mcp` no console e manter o MCP em Python enquanto o envio de arquivos fizer falta.

1. Leitor de JSON pequeno, com limite de tamanho e profundidade, testado com entradas inválidas.
2. `/mcp` com os dois protocolos, `Origin`, PIN por `Authorization` e contagem de erros separada.
3. As ferramentas atuais, menos o envio de arquivo.
4. Testes com o SDK oficial contra o servidor simulado; depois, teste no PS5 com o Claude Code.

A configuração ficaria assim:

    claude mcp add --transport http ps5launcher http://IP_DO_PS5:8744/mcp --header "Authorization: Bearer SEU_PIN"

Fontes: [Streamable HTTP](https://modelcontextprotocol.io/specification/2026-07-28/basic/transports/streamable-http),
[versões e compatibilidade](https://modelcontextprotocol.io/specification/2026-07-28/basic/versioning),
[server/discover](https://modelcontextprotocol.io/specification/2026-07-28/server/discover).
