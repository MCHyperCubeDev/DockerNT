"""Which pixels a browser has drawn itself, from commands, and which came as pictures: for commands_windows.py. It reads the messages of
pntpicture (web/native/pictures.cpp) as web/desktop/desktop.js does. Needs numpy and Pillow."""
import base64
import io
import struct
import textwrap
import zlib

import numpy as np
from PIL import Image

TILE = 64


class Shown:
    def __init__(self, width, height):
        self.width, self.height = width, height
        self.columns, self.rows = -(-width // TILE), -(-height // TILE)
        self.drawn = np.zeros((height, width), bool)

    def take(self, data):
        if not data:
            return
        _, moves, keeps, photos, _, shows, plain, _, said = struct.unpack_from('<6H3I', data)
        keeps -= 1
        places = struct.unpack_from(f'<{moves * 5 + photos * 2 + (keeps + shows) * 3}H', data, 24)
        body = zlib.decompress(data[24 + len(places) * 2:][:plain]) if plain else b''
        before = self.drawn.copy()
        for i in range(0, moves * 5, 5):
            x, y, w, h, to = places[i:i + 5]
            self.drawn[to:to + h, x:x + w] = before[y:y + h, x:x + w]
        if said:
            self.commands(body[:said])
        at = moves * 5
        tiles = [places[i:i + 2] for i in range(at, at + photos * 2, 2)]
        at += photos * 2 + keeps * 3
        tiles += [places[i:i + 2] for i in range(at, at + shows * 3, 3)]
        for column, row in tiles:
            self.drawn[row * TILE:(row + 1) * TILE, column * TILE:(column + 1) * TILE] = False
        i = said
        while i < len(body):
            column, row, x, y, w, h, added, how = struct.unpack_from('<2H4B2H', body, i)
            i += 12 + (w * h * 4 if how == 256 else added * 4 + (w * h + 3 & ~3))
            self.drawn[row * TILE + y:row * TILE + y + h, column * TILE + x:column * TILE + x + w] = False

    def commands(self, body):
        count, letters = struct.unpack_from('<2H', body)
        bits = np.unpackbits(np.frombuffer(body, np.uint8, -(-self.columns * self.rows // 8), 8), bitorder='little')[:self.columns * self.rows]
        active = bits.reshape(self.rows, self.columns).astype(bool).repeat(TILE, 0).repeat(TILE, 1)[:self.height, :self.width]
        i = 8 + -(-self.columns * self.rows // 8)
        for _ in range(letters):
            i += 6 + body[i] * body[i + 1]
        for _ in range(count):
            kind, l, t, r, b = struct.unpack_from('<B4H', body, i)
            i += 9 + 4
            if kind == 2:
                i += 8 + struct.unpack_from('<H', body, i + 4)[0] * 4
            self.drawn[t:b, l:r] |= active[t:b, l:r]

    def picture(self, pixels):
        """What is on the screen (BGRX): green where commands have drawn it, grey where it came as a picture."""
        rgb = np.frombuffer(pixels, np.uint8).reshape(self.height, self.width, 4)[:, :, 2::-1].astype(float)
        grey = rgb.mean(2, keepdims=True).repeat(3, 2) * 0.6 + 60
        green = rgb * 0.7 + np.array([90, 230, 120]) * 0.3
        return Image.fromarray(np.where(self.drawn[:, :, None], green, grey).clip(0, 255).astype(np.uint8))


def show(image, file, name):
    """Into a file, and into the log, so that it alone shows what there was to see."""
    image.save(file)
    out = io.BytesIO()
    image.save(out, 'JPEG', quality=80)
    print(f'[picture {name}]', *textwrap.wrap(base64.b64encode(out.getvalue()).decode(), 4000), f'[end of {name}]', sep='\n', flush=True)
