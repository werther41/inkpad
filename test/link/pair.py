"""A simulated phone pairs with the device's real Bluetooth code. All scenarios run side by side.

  <ESP-IDF python> test/link/pair.py <muse-gadget-sdk folder> build-host/link/pair_address build-host/link/pair_thread
"""
import os
import queue
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor

sys.dont_write_bytecode = True
sys.path.insert(0, sys.argv[1] + "/portable/mg_link_setup/tests")
from phone import Phone  # noqa: E402

A, R = "a" * 403, "r/+" * 465
CONFIRM = "E 4 "


class Device:
    """Takes the commands phone.py gives its own simulator and passes them to the real program."""

    def __init__(self, exe, env):
        self.p = subprocess.Popen([exe], env={**os.environ, **env}, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.q, self.notes, self.log, self.err = queue.Queue(), [], [], []
        threading.Thread(target=lambda: [self.q.put(x.rstrip("\n")) for x in self.p.stdout] + [self.q.put(None)], daemon=True).start()
        threading.Thread(target=lambda: self.err.extend(self.p.stderr), daemon=True).start()
        self.until("NAME ")

    def take(self, wait):
        x = self.q.get(timeout=wait)
        if x is None:
            raise RuntimeError("the program ended")
        self.log.append(x)
        if x.startswith("N "):
            self.notes.append(bytes.fromhex(x[2:]))
        return x

    def until(self, start, wait=20):
        end = time.time() + wait
        while True:
            x = self.take(max(0.01, end - time.time()))
            if x.startswith(start):
                return x

    def cmd(self, line):
        word = line.split()[0]
        if word == "poll":  # wait for something, then for quiet
            wait = 1.5
            try:
                while True:
                    if self.take(wait).startswith("N "):
                        wait = 0.15
            except queue.Empty:
                return []
        self.p.stdin.write({"presskey": "press", "connect": "connect"}.get(word, line) + "\n")
        self.p.stdin.flush()
        return ["R press 2"] if word == "presskey" else []

    def done(self, wait=20):
        return self.until("DONE ", wait)[5:].split("|")


def phone(d, mtu=247):
    p = Phone(d, mtu)
    p.connect()
    return p


def full(d, mtu=247, extra=None):
    p = phone(d, mtu)
    info = p.get_device_info()
    assert info["node_id"] == "gadget-f7051a" and info["wifi"] == "none", info
    confirmed = p.pair()
    assert confirmed.get("sdk_token") == "mgst_test", confirmed
    assert p.provision(A, R, extra)["status"] == "auth_ok"


GOOD = ["", "gadget-f7051a", A, R]


def adv(d):
    return next(x for x in d.log if x.startswith("ADV "))


def first(d):
    assert "NAME MuseGadget-F7051A" in d.log and adv(d).endswith("02"), d.log
    full(d, extra={"username": "x@example.com", "api_url": "https://api.muse.ai/hatch"})
    assert d.done() == GOOD
    assert any(x.startswith(CONFIRM) for x in d.log)


def small_packets(d):
    full(d, 23)
    assert d.done() == GOOD


def large_packets(d):
    full(d, 512)
    assert d.done() == GOOD


def busy_radio(d):
    d.cmd("busy 25")
    full(d)
    assert d.done() == GOOD


def again(d):
    assert adv(d).endswith("03"), d.log
    full(d)
    assert d.done() == GOOD


def twice(d):
    full(d)
    assert d.done() == GOOD
    d.until("NAME ")
    full(d)
    assert d.done() == GOOD


def save_fails(d):
    p = phone(d)
    p.pair()
    assert p.provision(A, R)["status"] == "error_storage"
    assert "couldn't save" in d.done()[0]


def phone_leaves(d):
    phone(d).pair(press=False)
    d.cmd("disconnect")
    d.until("NAME ")
    full(d)
    assert d.done() == GOOD


def cancel_waiting(d):
    d.cmd("cancel")
    start = time.time()
    assert d.done()[1:] == ["", "", ""] and time.time() - start < 3


def cancel_prompt(d):
    p = phone(d)
    p.pair(press=False)
    d.cmd("cancel")
    d.cmd("press")  # too late: must not connect
    assert d.done()[1:] == ["", "", ""]
    p._drain()
    assert "pairing_confirmed" not in str([p.open(m) for m in p.inbox])


def no_phone(d):
    assert "within 5 minutes" in d.done()[0]


def no_press(d):
    phone(d).pair(press=False)
    got = d.done(40)
    assert got[0] and got[1:] == ["", "", ""], got


CASES = [(first, {}), (small_packets, {}), (large_packets, {}), (busy_radio, {}), (again, {"PAIRED": "1"}), (twice, {"ROUNDS": "2"}),
         (save_fails, {"SAVE_FAILS": "1"}), (phone_leaves, {}), (cancel_waiting, {}), (cancel_prompt, {}),
         (no_phone, {"SPEED": "60"}), (no_press, {"SPEED": "40"})]


def run(exe, case, env):
    d = Device(exe, env)
    problem = None
    try:
        case(d)
        d.p.wait(10)
        assert d.p.returncode == 0, f"exit code {d.p.returncode}"
        assert not [x for x in d.log if x.startswith("X ")], "a write was refused"
        assert "Sanitizer" not in "".join(d.err), "sanitizer report"
    except Exception as e:  # noqa: BLE001
        d.p.kill()
        problem = f"{type(e).__name__}: {str(e)[:300]}\n      last: {[x[:90] for x in d.log[-6:]]}\n      " + "      ".join(d.err[-45:])
    print(("ok    " if not problem else "FAIL  ") + f"{case.__name__} ({os.path.basename(exe)})" + (f"\n      {problem}" if problem else ""))
    return not problem


with ThreadPoolExecutor(4) as pool:
    results = list(pool.map(lambda j: run(*j), [(exe, c, e) for exe in sys.argv[2:] for c, e in CASES]))
print(f"{sum(results)} of {len(results)} scenarios passed")
sys.exit(not all(results))
