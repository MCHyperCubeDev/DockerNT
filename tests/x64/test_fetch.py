"""docker/fetch.py against a server that breaks the connection."""
import contextlib
import hashlib
import http.server
import importlib.util
import io
import tempfile
import threading
import unittest
from pathlib import Path

spec = importlib.util.spec_from_file_location('fetch', Path(__file__).resolve().parents[2] / 'docker/fetch.py')
fetch = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fetch)
DATA = bytes(range(256)) * 20_000


class Server(http.server.BaseHTTPRequestHandler):
    ranges = []

    def do_GET(self):
        begin = int(self.headers['Range'].removeprefix('bytes=').rstrip('-'))
        self.ranges.append(begin)
        if self.path == '/gone':
            return self.send_error(404)
        self.send_response(206)
        self.send_header('Content-Length', str(len(DATA) - begin))
        self.end_headers()
        self.wfile.write(DATA[begin:begin + 2_000_000])  # and no more: the connection ends early

    def log_message(self, *args):
        pass


class FetchTests(unittest.TestCase):
    def setUp(self):
        self.server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Server)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.file = Path(folder.name, 'windows.esd')
        Server.ranges.clear()

    def fetch(self, path='/file', data=DATA):
        image = {'url': f'http://127.0.0.1:{self.server.server_port}{path}', 'size': len(DATA), 'sha256': hashlib.sha256(data).hexdigest()}
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            fetch.download(image, self.file, tries=3, pause=0)

    def test_goes_on_where_it_stopped(self):
        self.fetch()
        self.assertEqual(self.file.read_bytes(), DATA)
        self.assertEqual(Server.ranges, [0, 2_000_000, 4_000_000])

    def test_not_microsofts(self):
        with self.assertRaisesRegex(ValueError, 'not the file'):
            self.fetch(data=b'another')
        self.assertEqual(list(self.file.parent.iterdir()), [])

    def test_gone(self):
        with self.assertRaisesRegex(ValueError, 'any more'):
            self.fetch('/gone')

    def test_language(self):
        known = [{'language': 'en-us'}, {'language': 'zh-cn'}]
        for asked, got in (('zh-CN', 'zh-cn'), ('zh-TW', 'zh-cn'), ('en-GB', 'en-us'), ('fr-FR', 'en-us')):
            self.assertEqual(fetch.choose(asked, known)['language'], got)
        self.assertIn('en-us', [i['language'] for i in fetch.images()])


if __name__ == '__main__':
    unittest.main()
