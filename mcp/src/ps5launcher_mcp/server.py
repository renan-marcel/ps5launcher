# SPDX-License-Identifier: GPL-3.0-only
"""Servidor MCP (stdio) do ps5launcher."""
from importlib.metadata import version
from typing import Any

from mcp.server import MCPServer
from mcp.server.mcpserver.exceptions import ToolError
from mcp_types import ToolAnnotations

from . import client

server = MCPServer(
    "ps5launcher",
    version=version("ps5launcher-mcp"),
    instructions=(
        "Controla payloads (.elf) e títulos instalados em um PS5 pelo ps5launcher. "
        "Consulte ps5_status antes de agir. Encerrar um título perde o progresso não salvo: só use "
        "ps5_stop_title, ou ps5_start_title com close_running=true, quando a pessoa tiver pedido isso. "
        "Se o PIN for recusado, não repita: cinco erros bloqueiam as ações por 30 segundos."
    ),
)

READ = ToolAnnotations(readOnlyHint=True, openWorldHint=False)
START = ToolAnnotations(readOnlyHint=False, destructiveHint=False, openWorldHint=False)
DESTRUCTIVE = ToolAnnotations(readOnlyHint=False, destructiveHint=True, openWorldHint=False)


def _run(func, *args) -> Any:
    try:
        return func(*args)
    except client.LauncherError as e:
        raise ToolError(str(e)) from None


@server.tool(annotations=READ)
def ps5_status() -> dict[str, Any]:
    """Mostra o firmware, os payloads e os títulos do PS5, com estado e PID.

    Estados: running (rodando), stopped (parado), external (aberto por fora; não pode ser encerrado aqui).
    """
    return _run(client.status)


@server.tool(annotations=DESTRUCTIVE)
def ps5_upload_payload(path: str) -> str:
    """Envia um arquivo .elf deste computador para o PS5, sem iniciá-lo. Substitui um de mesmo nome."""
    return _run(client.upload, path)


@server.tool(annotations=START)
def ps5_start_payload(name: str) -> str:
    """Inicia um payload que já está no PS5. name é o nome do arquivo, como em ps5_status (ex.: ftpsrv.elf)."""
    return _run(client.payload_action, "start", name)


@server.tool(annotations=DESTRUCTIVE)
def ps5_stop_payload(name: str) -> str:
    """Encerra um payload iniciado pelo ps5launcher."""
    return _run(client.payload_action, "stop", name)


@server.tool(annotations=DESTRUCTIVE)
def ps5_start_title(title_id: str, close_running: bool = False) -> str:
    """Abre um jogo ou homebrew instalado, pelo ID (ex.: PPSA99028).

    Se outro título estiver aberto, a chamada falha, a menos que close_running seja true. Nesse caso ele é
    encerrado antes, e o progresso não salvo é perdido.
    """
    return _run(client.title_action, "start", title_id, close_running)


@server.tool(annotations=DESTRUCTIVE)
def ps5_stop_title(title_id: str) -> str:
    """Encerra um jogo ou homebrew aberto. O progresso não salvo é perdido."""
    return _run(client.title_action, "stop", title_id)


def main() -> None:
    server.run()


if __name__ == "__main__":
    main()
