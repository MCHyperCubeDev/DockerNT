"""web/desktop/relay.py against a server that answers as Cloudflare's documentation says: what is asked, what pntudp gets, the count and its limit.
No account is needed. python3 tests/x64/desktop/relay.py"""
import asyncio
import contextlib
import http.server
import io
import json
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'web/desktop'))
import relay  # noqa: E402
import udp  # noqa: E402

asked, status = [], 201


class Server(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        asked.append((self.path, self.headers['Authorization'], json.loads(self.rfile.read(int(self.headers['Content-Length'])))))
        self.send_response(status)
        self.end_headers()
        self.wfile.write(json.dumps({'iceServers': [
            {'urls': ['stun:stun.cloudflare.com:3478', 'stun:stun.cloudflare.com:443']},
            {'urls': ['turn:turn.cloudflare.com:3478?transport=udp', 'turn:turn.cloudflare.com:3478?transport=tcp', 'turns:turn.cloudflare.com:5349?transport=tcp',
                      'turn:turn.cloudflare.com:443?transport=udp', 'turn:turn.cloudflare.com:80?transport=tcp'], 'username': 'us', 'credential': 'pw'}]}).encode())

    def log_message(self, *_):
        pass


server = http.server.HTTPServer(('127.0.0.1', 0), Server)
threading.Thread(target=server.serve_forever, daemon=True).start()
relay.CLOUDFLARE = relay.CLOUDFLARE.replace('https://rtc.live.cloudflare.com', f'http://127.0.0.1:{server.server_port}')
folder = tempfile.TemporaryDirectory()
file = Path(folder.name) / 'relayed.json'
env = {'WEBNT_TURN_KEY_ID': 'abc123', 'WEBNT_TURN_KEY': 'topsecret', 'WEBNT_RELAYED': str(file)}
there = lambda r: asyncio.run(r.there())  # noqa: E731

log = io.StringIO()
with contextlib.redirect_stderr(log):
    assert there(relay.Relay({})) == [] and not asked, 'without a key nobody is asked'
    one = relay.Relay(env)
    assert there(one) == [{'urls': ['turn:turn.cloudflare.com:3478?transport=udp'], 'username': 'us', 'credential': 'pw'}]
    assert asked == [('/v1/turn/keys/abc123/credentials/generate-ice-servers', 'Bearer topsecret', {'ttl': 172800})]
    assert there(one) and len(asked) == 1, 'it is good for some time'
    assert one.most == 950e9 and one.used(949_000_000_000) and not one.used(1_000_000_000), 'the limit'
    assert there(one) == [] and there(relay.Relay(env)) == [], 'also after a restart'
    one.month = '2001-01'
    assert there(one), 'until the next month'
    file.write_text('broken')
    assert there(relay.Relay(env)) == [], 'a count that is lost is not 0'
    assert there(relay.Relay(dict(env, WEBNT_RELAYED='/proc/nowhere'))) == [], 'nor one that cannot be kept'
    file.unlink()
    status = 401
    assert there(relay.Relay(env)) == [], 'a wrong key'
assert '401' in log.getvalue() and 'topsecret' not in log.getvalue(), log.getvalue()


async def slowly():
    """Cloudflare does not answer for a while: what the page says is taken all the same, and a way that is slow is not used for sound."""
    async def there():
        await asyncio.sleep(0.5)
        return []
    one = udp.Udp(None, None)
    one.the_relay = lambda: type('', (), {'there': staticmethod(there)})
    begin = time.monotonic()
    one.heard('~ w relay')
    one.heard('~ o "an offer"')
    one.heard('~ c {}')
    assert time.monotonic() - begin < 0.1
    await one.working
    assert one.way == 'relay' and not one.process and time.monotonic() - begin >= 0.5
    one.up = True
    assert not one.quick(0.3), 'nothing is known yet'
    one.lately.extend([0.4] * 40)
    assert one.quick(0.3), 'chosen, and somewhat longer'
    one.lately.extend([3.0] * 40)
    assert not one.quick(0.3), 'things wait on it'

asyncio.run(slowly())
print('PASS: the relay for UDP')
