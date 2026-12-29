#!/usr/bin/env python3
"""Does what a user does on the page of web/desktop/setup.py, and waits for the desktop's page to take its place.

    WEBNT_PASSWORD=... tests/x64/choose.py http://127.0.0.1:8080 local|download [LANGUAGE]
"""
import http.cookiejar
import json
import os
import sys
import time
import urllib.parse
import urllib.request

url, source, language = (*sys.argv[1:], 'en-US')[:3]
opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
opener.open(url + '/login', urllib.parse.urlencode({'password': os.environ['WEBNT_PASSWORD']}).encode())
request = urllib.request.Request(url + '/install', json.dumps({'source': source, 'language': language}).encode(), {'X-WebNT': '1'})
print('install:', opener.open(request).status, flush=True)
before, until = None, time.monotonic() + 1500
answered = time.monotonic()
while time.monotonic() < until:
    try:
        state = json.load(opener.open(url + '/state', timeout=10))
        answered = time.monotonic()
    except OSError as e:  # between the one page and the other
        state = {'phase': f'nobody answers ({type(e).__name__})'}
        if time.monotonic() - answered > 240:  # a public one starts Windows once before
            sys.exit('nobody answers any more')
    setup = state.get('setup', {})
    now = (state['phase'], setup.get('step'), int(10 * setup.get('done', 0) / (setup.get('total') or 1)))
    if now != before:
        print(*now, setup.get('total', ''), flush=True)
        before = now
    if state['phase'] == 'desktop':
        sys.exit(0)
    if state['phase'] == 'choose':
        sys.exit('it failed: ' + setup['error'])
    time.sleep(1)
sys.exit('it takes too long')
