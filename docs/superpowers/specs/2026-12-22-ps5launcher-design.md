# ps5launcher: design

**Por quê:** agilizar o ciclo de teste de homebrews e payloads no PS5, sem pegar o controle.

**Objetivo:** iniciar, encerrar e ver o status de payloads (.elf) e de títulos instalados (eboot),
pelo navegador do PC/celular ou por HTTP.

**Fora do escopo:** `eboot.bin` avulso (sem título instalado), interface na TV, alterar o ps5debug-NG.

**Não pode acontecer:** encerrar processo do sistema; fechar um jogo sem confirmação.

## Abordagens

1. **Payload independente com página web (escolhida):** nada para instalar no PC; depende da rede.
2. Programa Windows falando com o ps5debug-NG: dois programas para manter, e o NG não abre títulos.
3. Homebrew com interface na TV: dispensa o PC, mas é muito mais trabalho.

## Regras

- Porta 8744. Página em `/`, API em `/api/...`. `GET` é aberto; toda ação é `POST` com `X-PIN`.
- PIN de 6 dígitos gerado na 1ª execução, em `/data/ps5launcher/pin.txt`, mostrado na notificação.
  Após 5 erros seguidos, as ações ficam bloqueadas por 30 s.
- Payloads ficam em `/data/ps5launcher/payloads` e são enviados ao ELF loader em `127.0.0.1:9021`.
- O PID é o único processo novo que não seja do sistema nem um jogo. Se houver dúvida, o payload
  aparece como rodando, mas sem PID e sem opção de encerrar.
- Um payload é identificado por PID + hora de início, para um PID reciclado nunca ser encerrado.
- Só são encerrados payloads iniciados pelo ps5launcher e títulos instalados.
- Payload aberto por fora aparece como "externo"; o ps5debug-NG (porta 744) aparece como "injetado".
- Iniciar um título com outro aberto devolve 409; só troca com `replace=1`, após confirmação.
- Abrir o ps5launcher de novo substitui a instância anterior.

## Decisões minhas

- C, um executável, sem dependências além do SDK. Licença GPL-3.
- O acesso ao console fica atrás de `platform.h`; há uma versão simulada para testar no Linux.
- Compilação em Docker (Ubuntu 24.04, Clang 18), com o SDK versionado no ps5debug-NG.
