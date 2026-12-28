#!/usr/bin/env python3
"""Shows why dockerNT did not start, in the browser: some platforms do not show what an image writes to its log.

    web/desktop/notice.py PORT TEXT...       each TEXT is a paragraph. Everybody can read them, so nothing secret may be in them
"""
import html
import http.server
import sys


class Notice(http.server.BaseHTTPRequestHandler):
    PAGE = ('<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width"><title>dockerNT</title>'
            '<body style="font:16px/1.6 system-ui,sans-serif;max-width:40em;margin:3em auto;padding:0 1em">'
            + ''.join(f'<p>{html.escape(text)}</p>' for text in sys.argv[2:])).encode()

    def do_GET(self):
        self.send_response(503)
        for name, value in (('Content-Type', 'text/html; charset=utf-8'), ('Content-Length', str(len(self.PAGE))), ('Cache-Control', 'no-store'),
                            ('Content-Security-Policy', "default-src 'none'; style-src 'unsafe-inline'")):
            self.send_header(name, value)
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(self.PAGE)

    do_HEAD = do_POST = do_GET

    def log_message(self, *_):
        pass


if __name__ == '__main__':
    http.server.ThreadingHTTPServer(('0.0.0.0', int(sys.argv[1])), Notice).serve_forever()
