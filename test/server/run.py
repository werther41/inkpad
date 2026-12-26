#!/usr/bin/env python3
"""Starts a throwaway Fast Note Sync server on this computer, fills it and runs the sync test: run.py SERVER_BINARY CONFIG LIVE_TEST"""
import json, os, re, secrets, shutil, subprocess, sys, tempfile, time, urllib.parse, urllib.request
server, config, live = map(os.path.abspath, sys.argv[1:4])
port = 19000
base = f"http://127.0.0.1:{port}"
def call(method, path, body=None, token=None):
    h = {"Content-Type": "application/json", "x-client": "webgui"}
    if token: h["token"] = token
    r = urllib.request.Request(base + path, json.dumps(body).encode() if body is not None else None, h, method=method)
    j = json.load(urllib.request.urlopen(r, timeout=15))
    if not j.get("status"): sys.exit(f"{path}: {j}")
    return j.get("data")
d = tempfile.mkdtemp(prefix="fns-")
log = open(d + "/log.txt", "w")
os.mkdir(d + "/config")
text = open(config).read()
text = re.sub(r'http-port: ".*?"', f'http-port: "127.0.0.1:{port}"', text, count=1)
open(d + "/config/config.yaml", "w").write(text)
p = subprocess.Popen([server, "run", "-d", d, "-c", d + "/config/config.yaml"], cwd=d, stdout=log, stderr=log)
try:
    for _ in range(100):
        try: urllib.request.urlopen(base + "/api/health", timeout=1); break
        except urllib.error.HTTPError: break
        except Exception:
            if p.poll() is not None: sys.exit("the server stopped:\n" + open(d + "/log.txt").read()[-3000:])
            time.sleep(0.2)
    pw = secrets.token_hex(12)
    call("POST", "/api/user/register", {"email": "test@example.com", "username": "tester", "password": pw, "confirmPassword": pw})
    web = call("POST", "/api/user/login", {"credentials": "tester", "password": pw})["token"]
    vault = "Test vault é"
    call("POST", "/api/vault", {"vault": vault}, web)
    issued = call("POST", "/api/token", {"clientType": "inkpad", "protocol": "rest", "client": "*", "function": "note_r,note_w", "expiredDays": 1, "vaults": vault}, web)
    token = issued if isinstance(issued, str) else issued.get("token") or sys.exit(f"no token in {list(issued)}")
    now = int(time.time() * 1000)
    todo = "# Home\r\n- [ ] Buy milk\r\n- [ ] Buy milk and eggs\r\n\t- [ ] $1 \\d+ (a|b)\r\n- [x] Done\r\n[ ] Bare"
    notes = [("Lists/Todo é & co.md", todo)] + [(f"Folder {'one' if i % 2 else 'two'}/Note {i}.md", f"# Note {i}\n\nText é {i}\n") for i in range(130)]
    for i, (path, content) in enumerate(notes):
        call("POST", "/api/note", {"vault": vault, "path": path, "content": content, "ctime": now - i * 1000, "mtime": now - i * 1000}, web)
    rc = subprocess.run([live, base, token, vault], timeout=50).returncode
finally:
    p.terminate()
    try: p.wait(10)
    except subprocess.TimeoutExpired: p.kill()
if rc == 0: shutil.rmtree(d)
else: print("server files kept in", d)
sys.exit(rc)
