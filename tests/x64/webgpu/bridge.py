#!/usr/bin/env python3
"""The gateway without a session: only the way from pntgpu to the browser's GPU, for `pntgpu --replay` and tests.

    tests/x64/webgpu/bridge.py NAME PORT     WEBNT_COOKIE is what the browser is known by
"""
import asyncio
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'web/desktop'))
import gateway  # noqa: E402


class Bridge(gateway.Gateway):
    async def show(self, web):
        self.gpus = gateway.Gpus(web.send, lambda: asyncio.sleep(0))
        try:
            while (text := await web.receive()) is not None:
                if text in ('g', 'g 0'):
                    await self.gpus.start(self.name, text == 'g')
                    print('ready', flush=True)
        finally:
            self.gpus.stop()


async def main():
    server = await gateway.listen(Bridge(sys.argv[1], 'unused', False, os.environ['WEBNT_COOKIE']), '127.0.0.1', int(sys.argv[2]))
    async with server:
        await server.serve_forever()

asyncio.run(main())
