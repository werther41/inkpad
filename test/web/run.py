"""Uploads books over real connections to the Mac stand-in: python3 test/web/run.py build-host/web"""
import http.client, json, os, pathlib, random, socket, subprocess, sys, tempfile, time
from urllib.parse import quote

page = pathlib.Path(__file__).parents[2] / "main/books.html"
with tempfile.TemporaryDirectory() as folder:
    s = socket.socket(); s.bind(("127.0.0.1", 0)); port = s.getsockname()[1]; s.close()
    server = subprocess.Popen([sys.argv[1], str(port), folder, str(page)], stdout=subprocess.PIPE)
    server.stdout.readline()
    def call(method, path, body=None, code="123456"):
        c = http.client.HTTPConnection("127.0.0.1", port, timeout=20)
        c.request(method, path, body, {"X-Code": code})
        r = c.getresponse(); d = r.read(); c.close()
        return r.status, d
    try:
        assert call("GET", "/", code="")[1] == page.read_bytes()
        noise = random.Random(1).randbytes(20_000_000)
        t = time.time()
        assert call("PUT", "/books?name=" + quote("Émile & co + 100%.epub"), noise)[0] == 200
        assert (pathlib.Path(folder) / "Émile & co + 100%.epub").read_bytes() == noise
        print("20 MB in %.1f s" % (time.time() - t))
        # Cut off in the middle, many times.
        for part in (0, 1, 1000, 32768, 32769, 5_000_000):
            c = socket.create_connection(("127.0.0.1", port))
            c.sendall(b"PUT /books?name=cut.epub HTTP/1.1\r\nX-Code: 123456\r\nContent-Length: 6000000\r\n\r\n" + noise[:part]); c.close()
        books = json.loads(call("GET", "/books")[1])["books"]
        assert [b["path"] for b in books] == ["Émile & co + 100%.epub"] and books[0]["problem"], books
        assert os.listdir(folder) == ["Émile & co + 100%.epub"] or len(os.listdir(folder)) == 1
        assert call("PUT", "/books?name=" + quote("../../out.md"), b"# Out")[0] == 200 and (pathlib.Path(folder) / "out.md").exists()
        assert call("DELETE", "/books?id=" + books[0]["id"])[0] == 200 and os.listdir(folder) == ["out.md"]
        for _ in range(10): assert call("GET", "/books", code="000000")[0] == 403
        assert call("GET", "/books")[0] == 429
        print("all passed")
    finally:
        server.kill()
