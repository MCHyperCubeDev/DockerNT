#!/usr/bin/env python3
"""Loopback-only WebNT frame and input bridge for an isolated NT test session.

It deliberately does not expose the experimental kernel to the internet, run
arbitrary programs, serve a filesystem or accept raw PocketNT input lines.
"""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import hmac
import json
from pathlib import Path
import secrets
import struct
import threading

from test_kernel_x64_gui import bmp_to_png, frame_is_drawn


def input_line(event, width, height):
    if not isinstance(event, dict):
        raise ValueError('expected object')
    if event.get('type') == 'pointer':
        x,y,b=(event.get(k) for k in ('x','y','buttons'))
        if any(type(v) is not int for v in (x,y,b)) or not (0<=x<width and 0<=y<height and 0<=b<=7):
            raise ValueError('invalid pointer')
        return f'm {x} {y} {b}\n'
    if event.get('type') == 'key':
        vk,down=event.get('vk'),event.get('down')
        if type(vk) is not int or type(down) is not bool or not 1<=vk<=254:
            raise ValueError('invalid key')
        return f'k {vk} {int(down)}\n'
    raise ValueError('unsupported event')


def make_server(frame, input_path, port=0):
    frame, input_path=Path(frame),Path(input_path)
    token=secrets.token_urlsafe(32)
    template=(Path(__file__).resolve().parents[1]/'web/desktop/live.html').read_text()
    lock=threading.Lock()
    cache={'stat':None,'png':None,'size':(0,0),'tag':None}
    class Handler(BaseHTTPRequestHandler):
        def log_message(self,*args):
            pass
        def valid_host(self):
            return self.headers_map_host()==f'127.0.0.1:{self.server.server_port}'
        def headers_map_host(self):
            return self.headers.get('Host','')
        def authorized(self):
            return self.valid_host() and hmac.compare_digest(self.headers.get('X-WebNT-Token',''),token)
        def do_GET(self):
            if not self.valid_host():
                self.reply(403);return
            if self.path=='/':
                html=template.replace('__SESSION_TOKEN__',token).encode()
                self.reply(200,html,'text/html; charset=utf-8');return
            if self.path!='/frame' or not self.authorized():
                self.reply(403);return
            with lock:
                try:
                    st=frame.stat()
                    stamp=(st.st_mtime_ns,st.st_ino,st.st_size)
                    if cache['stat']!=stamp:
                        data=frame.read_bytes()
                        if not frame_is_drawn(data):self.reply(503);return
                        w,h=struct.unpack_from('<ii',data,18)
                        cache.update(stat=stamp,png=bmp_to_png(data),size=(w,abs(h)),tag='"'+secrets.token_hex(8)+'"')
                    if self.headers.get('If-None-Match')==cache['tag']:
                        self.reply(304,etag=cache['tag']);return
                    png,tag=cache['png'],cache['tag']
                except OSError:
                    self.reply(503);return
            self.reply(200,png,'image/png',tag)
        def do_POST(self):
            if self.path!='/input' or not self.authorized() or self.headers.get('Origin')!=f'http://127.0.0.1:{self.server.server_port}':
                self.reply(403);return
            try:
                size=int(self.headers.get('Content-Length','0'))
                if not 0<size<=512:raise ValueError('body size')
                event=json.loads(self.rfile.read(size))
                with lock:
                    w,h=cache['size']
                    if not w or not h:raise ValueError('frame not initialized')
                    line=input_line(event,w,h)
                    if input_path.stat().st_size>8*1024*1024:raise ValueError('input log limit')
                    with input_path.open('a',encoding='ascii') as f:f.write(line)
            except (ValueError,OSError):
                self.reply(400);return
            self.reply(204)
        def reply(self,status,data=b'',kind='text/plain',etag=None):
            # BaseHTTPRequestHandler uses self.headers for the request mapping.
            self.send_response(status)
            self.send_header('Content-Type',kind)
            self.send_header('Content-Length',str(len(data)))
            self.send_header('Cache-Control','no-store')
            self.send_header('X-Content-Type-Options','nosniff')
            self.send_header('Cross-Origin-Resource-Policy','same-origin')
            self.send_header('Content-Security-Policy',"default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; img-src 'self' blob:")
            if etag:self.send_header('ETag',etag)
            self.end_headers()
            if data:self.wfile.write(data)
    return ThreadingHTTPServer(('127.0.0.1',port),Handler)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--frame',type=Path,required=True)
    p.add_argument('--input',type=Path,required=True)
    p.add_argument('--port',type=int,default=8765)
    a=p.parse_args()
    if not a.input.is_file():
        raise SystemExit('create a dedicated regular input file before starting')
    s=make_server(a.frame,a.input,a.port)
    print(f'WebNT live local preview: http://127.0.0.1:{s.server_port}/',flush=True)
    with s:s.serve_forever()

if __name__=='__main__':main()
