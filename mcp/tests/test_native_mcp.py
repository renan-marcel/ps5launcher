"""End-to-end test validating ps5launcher's native Rust (ps5-mcp-core) Streamable HTTP
`/mcp` endpoint directly against the official MCP Python SDK `streamable_http_client`."""

from __future__ import annotations

import json
import os
import socket
import subprocess
import tempfile
from pathlib import Path

import httpx
import pytest
from mcp import ClientSession
from mcp.client.streamable_http import streamable_http_client


def _free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


@pytest.mark.asyncio
async def test_native_rust_mcp_endpoint_on_ps5launcher() -> None:
    host_bin = os.environ["PS5L_HOST_BINARY"]
    http_port = _free_port()

    with tempfile.TemporaryDirectory(prefix="ps5l-mcp-") as tmpdir:
        root = Path(tmpdir)
        for d in ("data", "user/app/PPSA99028"):
            (root / d).mkdir(parents=True)
        (root / "procs").write_text("10 1 1 0 0 - SceShellCore\n", encoding="utf-8")

        env = dict(
            os.environ,
            PS5L_ROOT=str(root),
            PS5L_PORT=str(http_port),
            PS5L_LOADER=str(_free_port()),
            PS5L_DEBUG=str(_free_port()),
        )

        proc = subprocess.Popen(
            [host_bin],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            assert proc.stdout is not None
            pin = next(line.split()[1] for line in proc.stdout if line.startswith("PIN: "))
            assert len(pin) == 6
            base = f"http://127.0.0.1:{http_port}"
            mcp_url = f"{base}/mcp"

            # 1. Missing PIN -> 401 pin_required without lockout
            async with httpx.AsyncClient() as raw:
                r_unauth = await raw.post(mcp_url, json={"jsonrpc": "2.0", "id": 1, "method": "ping"})
                assert r_unauth.status_code == 401
                assert r_unauth.json()["error"] == "pin_required"

            # 2. Full official MCP SDK Streamable HTTP session via Authorization: Bearer <PIN>
            async with httpx.AsyncClient(headers={"Authorization": f"Bearer {pin}"}, timeout=10.0) as hc:
                async with streamable_http_client(mcp_url, http_client=hc) as (r, w):
                    async with ClientSession(r, w) as s:
                        init = await s.initialize()
                        assert init.server_info.name == "ps5launcher"
                        assert init.server_info.version == "0.3.0"

                        tools = await s.list_tools()
                        names = {t.name for t in tools.tools}
                        assert len(tools.tools) == 7
                        assert {
                            "ps5_status",
                            "ps5_list_processes",
                            "ps5_recent_events",
                            "ps5_start_payload",
                            "ps5_stop_payload",
                            "ps5_start_title",
                            "ps5_stop_title",
                        } == names

                        st = await s.call_tool("ps5_status", {})
                        assert not st.is_error
                        st_json = json.loads(st.content[0].text)
                        assert st_json["version"] == "0.3.0"
                        assert st_json["mcp_endpoint"] == "/mcp"

                        procs = await s.call_tool("ps5_list_processes", {"search": "Shell"})
                        assert not procs.is_error
                        proc_list = json.loads(procs.content[0].text)
                        assert any(p["name"] == "SceShellCore" for p in proc_list)

                        ev = await s.call_tool("ps5_recent_events", {"limit": 10})
                        assert not ev.is_error
                        assert "events" in json.loads(ev.content[0].text)

            # 3. 5 wrong PINs on /mcp trigger 429 lockout WITHOUT locking out /api/* Web UI
            async with httpx.AsyncClient(headers={"X-PIN": "000000"}) as bad:
                for _ in range(4):
                    assert (await bad.post(mcp_url, json={"jsonrpc": "2.0", "id": 1, "method": "ping"})).status_code == 401
                assert (await bad.post(mcp_url, json={"jsonrpc": "2.0", "id": 1, "method": "ping"})).status_code == 429

            # Confirm Web UI /api/status still works normally while /mcp is locked out
            async with httpx.AsyncClient() as web:
                assert (await web.get(f"{base}/api/status")).status_code == 200
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
