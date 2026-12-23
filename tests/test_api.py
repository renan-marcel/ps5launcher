# SPDX-License-Identifier: GPL-3.0-only
"""Testa o servidor de ponta a ponta contra um console simulado e um ELF loader falso."""
import concurrent.futures, fcntl, http.client, json, os, socket, subprocess, sys, tempfile, threading, time, unittest

ELF = b"\x7fELF\x02\x01\x01" + b"\0" * 11 + b"\x3e\0" + b"\0" * 200
BASE = "10 1 1 0 0 - SceShellCore\n20 1 1 0 0 - elfldr.elf\n"


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Loader:
    """Recebe o ELF como a porta 9021 e cria processos na tabela simulada."""
    def __init__(self, port, procs):
        self.procs, self.spawn, self.hold, self.received, self.conns = procs, [], True, b"", []
        self.srv = socket.create_server(("127.0.0.1", port))
        threading.Thread(target=self.run, daemon=True).start()

    def run(self):
        while True:
            try:
                c, _ = self.srv.accept()
            except OSError:
                return
            data = b""
            while chunk := c.recv(65536):
                data += chunk
            self.received = data
            self.procs("".join(self.spawn), "a")
            if self.hold:
                self.conns.append(c)
            else:
                c.close()


class ApiTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        self.dir = f"{self.root}/data/ps5launcher"
        os.makedirs(f"{self.root}/data")
        for t, name in (("PPSA99028", "Meu Homebrew"), ("CUSA00001", None)):
            os.makedirs(f"{self.root}/user/app/{t}")
            if name:
                os.makedirs(f"{self.root}/user/appmeta/{t}")
                with open(f"{self.root}/user/appmeta/{t}/param.json", "w") as f:
                    json.dump({"localizedParameters": {"defaultLanguage": "en-US", "en-US": {"titleName": name}}}, f)
        os.makedirs(f"{self.root}/user/app/NPXS40112")
        self.procs(BASE)
        self.port, self.lport, self.dport = free_port(), free_port(), free_port()
        self.loader = Loader(self.lport, self.procs)
        self.start_server()

    def start_server(self):
        env = dict(os.environ, PS5L_ROOT=self.root, PS5L_PORT=str(self.port),
                   PS5L_LOADER=str(self.lport), PS5L_DEBUG=str(self.dport))
        self.proc = subprocess.Popen(["build/host"], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        for line in self.proc.stdout:
            if line.startswith("PIN: "):
                self.pin = line.split()[1]
                return
        self.fail(self.proc.stderr.read())

    def stop_server(self):
        self.assertIsNone(self.proc.poll(), "o servidor caiu")
        self.proc.kill()
        _, err = self.proc.communicate()
        self.assertNotIn("Sanitizer", err)
        self.assertNotIn("runtime error", err)

    def tearDown(self):
        self.stop_server()
        self.loader.srv.close()
        for c in self.loader.conns:
            c.close()
        self.tmp.cleanup()

    def procs(self, text, mode="r+"):
        path = f"{self.root}/procs"
        if not os.path.exists(path):
            open(path, "w").close()
        with open(path, mode) as f:
            fcntl.flock(f, fcntl.LOCK_EX)
            f.write(text)
            f.truncate()

    def call(self, method, path, body=None, pin=None, headers=None):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=20)
        h = dict(headers or {})
        if method == "POST":
            h["X-PIN"] = self.pin if pin is None else pin
        c.request(method, path, body, h)
        r = c.getresponse()
        data = r.read()
        c.close()
        return r.status, json.loads(data) if "json" in r.getheader("Content-Type") else data

    def status(self):
        code, s = self.call("GET", "/api/status")
        self.assertEqual(code, 200)
        return s

    def payload(self, name):
        return next(p for p in self.status()["payloads"] if p["name"] == name)

    def title(self, tid):
        return next(t for t in self.status()["titles"] if t["id"] == tid)

    def upload(self, name="ftp.elf", data=ELF):
        return self.call("POST", f"/api/payloads/upload?name={name}", data)

    def test_page_and_titles(self):
        code, page = self.call("GET", "/")
        self.assertEqual(code, 200)
        self.assertTrue(page.rstrip().endswith(b"</html>"))
        self.assertEqual([(t["id"], t["name"], t["state"]) for t in self.status()["titles"]],
                         [("CUSA00001", "CUSA00001", "stopped"), ("PPSA99028", "Meu Homebrew", "stopped")])
        with open("assets/icon.png", "rb") as f:
            self.assertEqual(self.call("GET", "/icon.png"), (200, f.read()))
        self.assertEqual(self.call("GET", "/etc/passwd")[0], 404)
        self.assertEqual(self.call("DELETE", "/")[0], 405)

    def test_payload_lifecycle(self):
        self.assertEqual(self.upload()[0], 200)
        self.assertEqual(self.payload("ftp.elf")["state"], "stopped")
        self.loader.spawn = ["91 20 500 7 0 - payload.elf\n"]
        code, r = self.call("POST", "/api/payloads/start?name=ftp.elf")
        self.assertEqual((code, r["message"]), (200, "ftp.elf iniciado (PID 91)."))
        self.assertEqual(self.loader.received, ELF)
        self.assertEqual(self.payload("ftp.elf"),
                         {"name": "ftp.elf", "state": "running", "pid": 91, "canStart": False, "canStop": True})
        # O processo 91 aparece uma vez só, com o nome do arquivo; o loader aparece como externo.
        self.assertEqual([(p["name"], p["state"]) for p in self.status()["payloads"]],
                         [("ftp.elf", "running"), ("elfldr.elf", "external")])
        self.assertEqual(self.call("POST", "/api/payloads/start?name=ftp.elf")[0], 409)
        self.stop_server()              # o estado sobrevive a uma troca de instância
        self.start_server()
        self.assertEqual(self.payload("ftp.elf")["pid"], 91)
        self.assertEqual(self.call("POST", "/api/payloads/stop?name=ftp.elf")[0], 200)
        self.assertEqual(self.payload("ftp.elf")["state"], "stopped")
        self.assertEqual(self.call("POST", "/api/payloads/stop?name=ftp.elf")[0], 409)

    def test_recycled_pid_is_never_killed(self):
        self.upload()
        self.loader.spawn = ["91 20 500 7 0 - payload.elf\n"]
        self.call("POST", "/api/payloads/start?name=ftp.elf")
        self.procs(BASE + "91 1 999 0 0 - outro\n")
        self.assertEqual(self.call("POST", "/api/payloads/stop?name=ftp.elf")[0], 409)
        self.assertIn("91 1 999", open(f"{self.root}/procs").read())

    def test_ambiguous_pid(self):
        self.upload()
        self.loader.spawn = ["91 1 500 7 0 - a.bin\n", "92 1 500 8 0 - b.bin\n"]
        code, r = self.call("POST", "/api/payloads/start?name=ftp.elf")
        self.assertEqual(code, 200)
        self.assertIn("PID não foi identificado", r["message"])
        p = self.payload("ftp.elf")
        self.assertEqual((p["state"], p["pid"], p["canStop"]), ("running", 0, False))
        self.assertEqual(self.call("POST", "/api/payloads/stop?name=ftp.elf")[0], 409)
        self.loader.conns.pop().close()  # a saída fechou: o payload terminou
        time.sleep(0.3)
        self.assertEqual(self.payload("ftp.elf")["state"], "stopped")

    def test_payload_that_finishes(self):
        self.upload()
        self.loader.hold = False
        code, r = self.call("POST", "/api/payloads/start?name=ftp.elf")
        self.assertEqual((code, r["message"]), (200, "ftp.elf foi executado e já terminou."))
        self.assertEqual(self.payload("ftp.elf")["state"], "stopped")

    def test_loader_closed(self):
        self.upload()
        self.loader.srv.shutdown(socket.SHUT_RDWR)
        self.loader.srv.close()
        code, r = self.call("POST", "/api/payloads/start?name=ftp.elf")
        self.assertEqual(code, 502)
        self.assertIn("loader", r["message"])
        self.assertEqual(self.payload("ftp.elf")["state"], "stopped")

    def test_external_and_injected(self):
        self.upload()
        self.procs(BASE + "50 1 3 0 0 - ftp.elf\n51 1 3 0 0 - klogsrv.elf\n"
                   "5 1 1 0 0 - mini-syscore.elf\n6 1 1 0 0 - qafutkn_util_mk2.elf\n"
                   "7 1 1 0 0 - SceSysCore.elf\n")
        self.assertEqual([p["name"] for p in self.status()["payloads"]],    # sem os do sistema
                         ["ftp.elf", "elfldr.elf", "klogsrv.elf"])
        self.assertEqual(self.payload("ftp.elf")["state"], "external")
        self.assertEqual(self.payload("klogsrv.elf")["pid"], 51)
        self.assertEqual(self.call("POST", "/api/payloads/start?name=ftp.elf")[0], 409)
        self.assertEqual(self.call("POST", "/api/payloads/stop?name=klogsrv.elf")[0], 403)
        self.assertFalse(self.status()["ps5debug"])
        self.stop_server()
        with socket.create_server(("127.0.0.1", self.dport)):
            self.start_server()
            self.assertTrue(self.status()["ps5debug"])

    def test_bad_uploads(self):
        for name in ("..%2Fx.elf", "", "x.bin", "a" * 70 + ".elf", ".x.elf"):
            self.assertEqual(self.upload(name)[0], 400, name)
        self.assertEqual(self.upload()[0], 200)
        self.assertEqual(self.upload(data=b"nao e elf")[0], 400)
        self.assertEqual(self.upload(data=b"")[0], 400)
        with socket.create_connection(("127.0.0.1", self.port)) as s:   # interrompido no meio
            s.sendall(f"POST /api/payloads/upload?name=ftp.elf HTTP/1.1\r\nX-PIN: {self.pin}\r\n"
                      f"Content-Length: 5000\r\n\r\n".encode() + ELF)
            s.shutdown(socket.SHUT_WR)
            self.assertIn(b" 400 ", s.recv(4096))
        self.assertEqual(self.call("POST", "/api/payloads/upload?name=a.elf",
                                   headers={"Content-Length": str(65 * 1024 * 1024)})[0], 413)
        self.assertEqual(os.listdir(f"{self.dir}/payloads"), ["ftp.elf"])
        self.assertEqual(open(f"{self.dir}/payloads/ftp.elf", "rb").read(), ELF)

    def test_large_upload(self):
        big = ELF + os.urandom(8 * 1024 * 1024)
        self.assertEqual(self.upload("big.elf", big)[0], 200)
        self.assertEqual(open(f"{self.dir}/payloads/big.elf", "rb").read(), big)

    def test_pin(self):
        path = "/api/titles/start?id=PPSA99028"
        for _ in range(8):
            self.assertEqual(self.call("POST", path, pin="")[0], 401)    # sem PIN não bloqueia
        for _ in range(5):
            self.assertEqual(self.call("POST", path, pin="000000x")[0], 401)
        self.assertEqual(self.call("POST", path)[0], 429)
        self.assertEqual(self.title("PPSA99028")["state"], "stopped")
        self.assertEqual(oct(os.stat(f"{self.dir}/pin.txt").st_mode & 0o777), "0o600")

    def test_title_lifecycle(self):
        self.assertEqual(self.call("POST", "/api/titles/start?id=PPSA99028")[0], 200)
        self.assertEqual(self.title("PPSA99028")["pid"], 900)
        self.assertEqual(self.call("POST", "/api/titles/start?id=PPSA99028&replace=1")[0], 409)
        code, r = self.call("POST", "/api/titles/start?id=CUSA00001")
        self.assertEqual((code, r["running"]), (409, "PPSA99028"))
        self.assertEqual(self.title("PPSA99028")["state"], "running")
        self.assertEqual(self.call("POST", "/api/titles/start?id=CUSA00001&replace=1")[0], 200)
        self.assertEqual(self.title("PPSA99028")["state"], "stopped")
        self.assertEqual(self.title("CUSA00001")["state"], "running")
        self.assertEqual(self.call("POST", "/api/titles/stop?id=CUSA00001")[0], 200)
        self.assertEqual(self.call("POST", "/api/titles/stop?id=CUSA00001")[0], 409)

    def test_title_errors(self):
        self.assertEqual(self.call("POST", "/api/titles/start?id=PPSA00000")[0], 404)
        self.assertEqual(self.call("POST", "/api/titles/stop?id=NPXS40112")[0], 400)
        open(f"{self.root}/launch_fail", "w").close()
        code, r = self.call("POST", "/api/titles/start?id=PPSA99028")
        self.assertEqual(code, 500)
        self.assertIn("0x80940008", r["message"])

    def events(self, after=0):
        return [(e["level"], e["message"]) for e in self.call("GET", f"/api/events?after={after}")[1]["events"]]

    def wait_event(self, text):
        for _ in range(40):
            for e in self.events():
                if text in e[1]:
                    return e
            time.sleep(0.2)
        self.fail(f"sem evento '{text}': {self.events()}")

    def test_processes(self):
        self.procs(BASE + "40 1 5 0 7 PPSA99028 eboot.bin\n30 1 5 0 0 - ftpsrv.elf\n")
        code, r = self.call("GET", "/api/processes")
        self.assertEqual(code, 200)
        self.assertEqual([(p["pid"], p["name"], p["kind"], p["titleId"]) for p in r["processes"]],
                         [(10, "SceShellCore", "system", ""), (20, "elfldr.elf", "payload", ""),
                          (30, "ftpsrv.elf", "payload", ""), (40, "eboot.bin", "title", "PPSA99028")])
        self.assertEqual(r["processes"][3]["ppid"], 1)

    def test_events_of_actions(self):
        self.call("POST", "/api/titles/start?id=PPSA99028")
        self.call("POST", "/api/titles/start?id=CUSA00001&replace=1")
        code, r = self.call("POST", "/api/titles/stop?id=PPSA99028")
        self.assertEqual((code, r["level"]), (409, "warning"))
        self.call("POST", "/api/titles/stop?id=CUSA00001")
        expected = [
            ("info", "Pedido: abrir PPSA99028."), ("info", "Meu Homebrew (PPSA99028) aberto (PID 900)."),
            ("info", "Pedido: abrir CUSA00001."),
            ("warning", "Encerrando Meu Homebrew (PPSA99028) para abrir CUSA00001."),
            ("info", "CUSA00001 aberto (PID 900)."),
            ("info", "Pedido: encerrar PPSA99028."), ("warning", "Meu Homebrew (PPSA99028) não está rodando."),
            ("info", "Pedido: encerrar CUSA00001."), ("info", "CUSA00001 encerrado.")]
        self.assertEqual(self.events()[1:], expected)
        time.sleep(2.5)                                 # o monitor não repete o que foi pedido
        self.assertEqual(self.events()[1:], expected)
        self.assertEqual(self.events(9), expected[-1:])
        self.assertEqual(len(self.events(9999)), 10)    # contagem de uma instância anterior

    def test_events_outside_actions(self):
        time.sleep(0.5)                                 # primeira leitura do monitor
        self.procs(BASE + "50 1 3 0 0 - klogsrv.elf\n")
        self.assertEqual(self.wait_event("klogsrv.elf foi aberto por fora")[0], "info")
        self.procs(BASE)
        self.assertEqual(self.wait_event("klogsrv.elf foi encerrado por fora")[0], "info")
        self.call("POST", "/api/titles/start?id=PPSA99028")
        time.sleep(2.5)
        self.procs(BASE)
        self.assertEqual(self.wait_event("parou sem que o ps5launcher pedisse"),
                         ("warning", "Meu Homebrew (PPSA99028) parou sem que o ps5launcher pedisse (PID 900)."))

    def test_garbage_does_not_crash(self):
        for raw in (b"\r\n\r\n", b"GET\r\n\r\n", b"A" * 9000, b"GET / HTTP/1.1\r\nContent-Length: -1\r\n\r\n",
                    b"GET /" + b"a" * 600 + b" HTTP/1.1\r\n\r\n", b"POST /api/ HTTP/1.1\r\n\r\n"):
            with socket.create_connection(("127.0.0.1", self.port)) as s:
                try:
                    s.sendall(raw)
                    s.shutdown(socket.SHUT_WR)
                    s.recv(100)
                except OSError:     # o servidor pode recusar e fechar a conexão a qualquer momento
                    pass
        self.status()


def run_one(name):
    """Cada teste em um processo próprio, com limite de tempo."""
    try:
        p = subprocess.run([sys.executable, __file__, f"ApiTest.{name}"], capture_output=True, text=True, timeout=60)
        return name, p.returncode, p.stderr
    except subprocess.TimeoutExpired as e:
        return name, -1, f"passou de 60 s\n{e.stderr or ''}"


if __name__ == "__main__":
    if len(sys.argv) > 1:
        unittest.main()
    names = unittest.TestLoader().getTestCaseNames(ApiTest)
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        results = list(pool.map(run_one, names))
    for name, code, log in results:
        print("ok    " if code == 0 else "FALHOU", name)
        if code:
            print(log)
    failed = sum(code != 0 for _, code, _ in results)
    print(f"API: {len(names) - failed} de {len(names)} passaram")
    sys.exit(bool(failed))
