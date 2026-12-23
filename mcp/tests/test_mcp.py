# SPDX-License-Identifier: GPL-3.0-only
"""Usa o pacote instalado, por stdio, contra o ps5launcher real compilado com o console simulado."""
import os
import socket
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from mcp import Client, StdioServerParameters

HOST_BINARY = os.environ["PS5L_HOST_BINARY"]
ELF = b"\x7fELF\x02\x01\x01" + b"\0" * 11 + b"\x3e\0" + b"\0" * 200


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class McpTest(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        for d in ("data", "user/app/PPSA99028", "user/app/CUSA00001"):
            (self.root / d).mkdir(parents=True)
        (self.root / "procs").write_text("10 1 1 0 0 - SceShellCore\n")
        self.port = free_port()
        env = dict(os.environ, PS5L_ROOT=str(self.root), PS5L_PORT=str(self.port),
                   PS5L_LOADER=str(free_port()), PS5L_DEBUG=str(free_port()))
        launcher = subprocess.Popen([HOST_BINARY], env=env, stdout=subprocess.PIPE, text=True)
        self.addCleanup(launcher.stdout.close)
        self.addCleanup(launcher.wait)
        self.addCleanup(launcher.kill)
        self.pin = next(line.split()[1] for line in launcher.stdout if line.startswith("PIN: "))

    def connect(self, **env):
        env = {"PS5_HOST": "127.0.0.1", "PS5LAUNCHER_PORT": str(self.port), "PS5LAUNCHER_PIN": self.pin, **env}
        return Client(StdioServerParameters(command=sys.executable, args=["-m", "ps5launcher_mcp"], env=env),
                      read_timeout_seconds=30)

    async def ok(self, c, tool, **args):
        r = await c.call_tool(tool, args)
        self.assertFalse(r.is_error, r.content)
        if tool == "ps5_status":
            return r.structured_content
        if tool in ("ps5_list_processes", "ps5_recent_events"):
            return r.structured_content["result"]
        return r.content[0].text

    async def fails(self, c, tool, **args):
        r = await c.call_tool(tool, args)
        self.assertTrue(r.is_error)
        return r.content[0].text

    async def test_tools_and_hints(self):
        async with self.connect() as c:
            tools = {t.name: t.annotations for t in (await c.list_tools()).tools}
        self.assertEqual(sorted(tools), ["ps5_list_processes", "ps5_recent_events", "ps5_start_payload", "ps5_start_title", "ps5_status", "ps5_stop_payload",
                                         "ps5_stop_title", "ps5_upload_payload"])
        self.assertEqual(sorted(n for n, a in tools.items() if a.read_only_hint),
                         ["ps5_list_processes", "ps5_recent_events", "ps5_status"])
        self.assertTrue(tools["ps5_stop_title"].destructive_hint)

    async def test_titles(self):
        async with self.connect() as c:
            self.assertIn("aberto (PID 900)", await self.ok(c, "ps5_start_title", title_id="PPSA99028"))
            self.assertIn("PPSA99028", await self.fails(c, "ps5_start_title", title_id="CUSA00001"))
            await self.ok(c, "ps5_start_title", title_id="CUSA00001", close_running=True)
            running = [t["id"] for t in (await self.ok(c, "ps5_status"))["titles"] if t["state"] == "running"]
            self.assertEqual(running, ["CUSA00001"])
            await self.ok(c, "ps5_stop_title", title_id="CUSA00001")
            self.assertIn("inválido", await self.fails(c, "ps5_stop_title", title_id="x&replace=1"))

    async def test_processes_and_events(self):
        async with self.connect() as c:
            self.assertEqual([(p["pid"], p["name"], p["kind"]) for p in await self.ok(c, "ps5_list_processes")],
                             [(10, "SceShellCore", "system")])
            await self.ok(c, "ps5_start_title", title_id="PPSA99028")
            self.assertEqual([p["titleId"] for p in await self.ok(c, "ps5_list_processes", kind="title")], ["PPSA99028"])
            self.assertEqual(len(await self.ok(c, "ps5_list_processes", search="shell")), 1)
            last = (await self.ok(c, "ps5_recent_events", limit=1))[0]
            self.assertEqual((last["level"], last["message"]), ("info", "PPSA99028 aberto (PID 900)."))

    async def test_payloads(self):
        good, fake, text = self.root / "meu app.elf", self.root / "falso.elf", self.root / "segredo.txt"
        good.write_bytes(ELF)
        fake.write_bytes(b"texto")
        text.write_bytes(ELF)
        async with self.connect() as c:
            await self.ok(c, "ps5_upload_payload", path=str(good))
            self.assertEqual([p["name"] for p in (await self.ok(c, "ps5_status"))["payloads"]], ["meu app.elf"])
            self.assertIn("não é um ELF", await self.fails(c, "ps5_upload_payload", path=str(fake)))
            self.assertIn(".elf", await self.fails(c, "ps5_upload_payload", path=str(text)))
            self.assertIn("loader", await self.fails(c, "ps5_start_payload", name="meu app.elf"))
            self.assertIn("não está rodando", await self.fails(c, "ps5_stop_payload", name="meu app.elf"))

    async def test_configuration_errors(self):
        async with self.connect(PS5LAUNCHER_PIN="999999x") as c:
            self.assertIn("PIN incorreto", await self.fails(c, "ps5_start_title", title_id="PPSA99028"))
        async with self.connect(PS5LAUNCHER_PIN="") as c:
            await self.ok(c, "ps5_status")      # ler o status não precisa de PIN
            self.assertIn("PS5LAUNCHER_PIN", await self.fails(c, "ps5_start_title", title_id="PPSA99028"))
        async with self.connect(PS5_HOST="") as c:
            self.assertIn("PS5_HOST", await self.fails(c, "ps5_status"))
        async with self.connect(PS5LAUNCHER_PORT=str(free_port())) as c:
            self.assertIn("Sem resposta", await self.fails(c, "ps5_status"))


if __name__ == "__main__":
    unittest.main()
