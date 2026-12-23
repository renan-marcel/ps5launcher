# SPDX-License-Identifier: GPL-3.0-only
"""Cliente HTTP do ps5launcher. Não depende do MCP."""
import json
import os
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

MAX_PAYLOAD = 64 * 1024 * 1024
# O PS5 está na rede local: ignora um proxy configurado no sistema.
_opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))


class LauncherError(Exception):
    """Falha com uma mensagem que faz sentido para quem está usando."""


def _request(method: str, path: str, query: dict | None = None, body: bytes | None = None) -> dict:
    host = os.environ.get("PS5_HOST", "").strip()
    port = os.environ.get("PS5LAUNCHER_PORT", "").strip() or "8744"
    if not host:
        raise LauncherError("Defina PS5_HOST com o IP do PS5 na configuração do servidor MCP.")
    url = f"http://{host}:{port}/api/{path}"
    if query:
        url += "?" + urllib.parse.urlencode(query)
    headers = {}
    if method == "POST":
        pin = os.environ.get("PS5LAUNCHER_PIN", "").strip()
        if not pin:
            raise LauncherError("Defina PS5LAUNCHER_PIN com o PIN mostrado na notificação do PS5.")
        headers = {"X-PIN": pin, "Content-Type": "application/octet-stream"}
        body = body or b""
    try:
        # Trocar de título pode levar mais de 10 s no console.
        with _opener.open(urllib.request.Request(url, body, headers, method=method), timeout=40) as r:
            reply = json.load(r)
    except urllib.error.HTTPError as e:
        try:
            detail = json.load(e)
            message = detail["message"]
        except (ValueError, KeyError, TypeError):
            raise LauncherError(f"O ps5launcher respondeu com erro HTTP {e.code}.") from None
        if detail.get("running"):
            message += f" Título aberto: {detail['running']}."
        raise LauncherError(message) from None
    except ValueError:
        raise LauncherError(f"{host}:{port} respondeu, mas não parece ser o ps5launcher.") from None
    except OSError as e:
        reason = getattr(e, "reason", e)
        raise LauncherError(
            f"Sem resposta do ps5launcher em {host}:{port} ({reason}). Se era uma ação, ela pode ter sido "
            "executada: confira o status antes de repetir.") from None
    if not isinstance(reply, dict):
        raise LauncherError(f"{host}:{port} respondeu, mas não parece ser o ps5launcher.")
    return reply


def status() -> dict:
    return _request("GET", "status")


def processes() -> list[dict]:
    return _request("GET", "processes")["processes"]


def events() -> list[dict]:
    return _request("GET", "events")["events"]


def _message(reply: dict) -> str:
    return ("Aviso: " if reply.get("level") == "warning" else "") + reply["message"]


def payload_action(verb: str, name: str) -> str:
    return _message(_request("POST", f"payloads/{verb}", {"name": name}))


def title_action(verb: str, title_id: str, replace: bool = False) -> str:
    query = {"id": title_id}
    if replace:
        query["replace"] = "1"
    return _message(_request("POST", f"titles/{verb}", query))


def upload(path: str) -> str:
    file = Path(path).expanduser()
    try:
        # Só arquivos .elf que são mesmo ELF saem do computador.
        if file.suffix.lower() != ".elf" or not file.is_file():
            raise LauncherError(f"{file} não é um arquivo .elf existente.")
        if file.stat().st_size > MAX_PAYLOAD:
            raise LauncherError("O arquivo passa de 64 MB.")
        data = file.read_bytes()
    except OSError as e:
        raise LauncherError(f"Não foi possível ler {file}: {e.strerror}.") from None
    if data[:4] != b"\x7fELF":
        raise LauncherError(f"{file} não é um ELF.")
    return _request("POST", "payloads/upload", {"name": file.stem + ".elf"}, data)["message"]
