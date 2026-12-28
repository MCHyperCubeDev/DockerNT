"""Takes the headers of an H.264 video apart, as a player does that decodes with Direct3D."""
import struct


class Bits:
    def __init__(self, data):
        self.data, self.at = data.replace(b'\0\0\3', b'\0\0'), 0

    def u(self, n):
        v = 0
        for _ in range(n):
            v = v << 1 | self.data[self.at >> 3] >> (7 - (self.at & 7)) & 1
            self.at += 1
        return v

    def ue(self):
        n = 0
        while not self.u(1):
            n += 1
        return (1 << n | self.u(n)) - 1

    def se(self):
        v = self.ue()
        return (v + 1) // 2 if v & 1 else -(v // 2)

    def more(self):
        rest = int.from_bytes(self.data[self.at >> 3:], 'big') & ((1 << (len(self.data) * 8 - self.at)) - 1)
        return rest & (rest - 1) != 0


def units(stream):
    """The parts of a stream, each without the mark of its beginning."""
    out = stream.split(b'\0\0\1')[1:]
    return [u.rstrip(b'\0') for u in out]


FALL4 = [[6, 13, 13, 20, 20, 20, 28, 28, 28, 28, 32, 32, 32, 37, 37, 42], [10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34]]
FALL8 = [[6, 10, 10, 13, 11, 13, 16, 16, 16, 16, 18, 18, 18, 18, 18, 23, 23, 23, 23, 23, 23, 25, 25, 25, 25, 25, 25, 25, 27, 27, 27, 27,
          27, 27, 27, 27, 29, 29, 29, 29, 29, 29, 29, 31, 31, 31, 31, 31, 31, 33, 33, 33, 33, 33, 36, 36, 36, 36, 38, 38, 38, 40, 40, 42],
         [9, 13, 13, 15, 13, 15, 17, 17, 17, 17, 19, 19, 19, 19, 19, 21, 21, 21, 21, 21, 21, 22, 22, 22, 22, 22, 22, 22, 24, 24, 24, 24,
          24, 24, 24, 24, 25, 25, 25, 25, 25, 25, 25, 27, 27, 27, 27, 27, 27, 28, 28, 28, 28, 28, 30, 30, 30, 30, 32, 32, 32, 33, 33, 35]]


def scaling(b, count, before):
    """The lists that a header has, and for the others those that hold instead."""
    out = []
    for i in range(count):
        size, first = (16, i % 3 == 0) if i < 6 else (64, i < 8)
        fall = (before[i] if before else (FALL4[i // 3] if i < 6 else FALL8[i % 2])) if first else out[i - (1 if i < 6 else 2)]
        if not b.u(1):
            out.append(fall)
            continue
        last = following = 8
        values = []
        for k in range(size):
            if following:
                following = (last + b.se()) & 255
                if not k and not following:
                    values = FALL4[i // 3] if i < 6 else FALL8[i % 2]
                    break
            last = following or last
            values.append(last)
        out.append(values)
    return out + (before or [[16] * 64] * 8)[len(out):]


def sequence(unit):
    b, s = Bits(unit[1:]), {}
    profile = b.u(8)
    b.u(16), b.ue()
    s['chroma'], s['lists'], s['own'] = 1, [[16] * 16] * 6 + [[16] * 64] * 2, False
    if profile >= 100:
        s['chroma'] = b.ue()
        b.ue(), b.ue(), b.u(1)
        if b.u(1):
            s['lists'], s['own'] = scaling(b, 8, None), True
    s['frame_bits'], s['order_type'], s['order_bits'], s['no_delta'] = b.ue(), b.ue(), 0, 0
    assert s['order_type'] != 1
    if s['order_type'] == 0:
        s['order_bits'] = b.ue()
    s['references'] = b.ue()
    b.u(1)
    s['width'], s['height'] = b.ue(), b.ue()
    assert b.u(1)  # not interlaced
    s['direct'] = b.u(1)
    return s


def picture(unit, s):
    b, p = Bits(unit[1:]), {}
    p['id'] = b.ue()
    b.ue()
    p['cabac'], p['order_present'] = b.u(1), b.u(1)
    assert b.ue() == 0
    p['l0'], p['l1'], p['weighted'], p['bipred'] = b.ue(), b.ue(), b.u(1), b.u(2)
    p['qp'], p['qs'], p['chroma_qp'] = b.se(), b.se(), b.se()
    p['deblocking'], p['constrained'], p['redundant'] = b.u(1), b.u(1), b.u(1)
    p['eight'], p['lists'], p['chroma_qp2'] = 0, s['lists'], p['chroma_qp']
    if b.more():
        p['eight'] = b.u(1)
        if b.u(1):
            p['lists'] = scaling(b, 6 + 2 * p['eight'], s['lists'] if s['own'] else None)
        p['chroma_qp2'] = b.se()
    return p


def frames(stream):
    """What comes for each picture: {first, order, group, slices, params, matrices}. Its order counts within its group."""
    s, sets, out, group = None, {}, [], -1
    high = low = number_before = wraps = 0
    for u in units(stream):
        kind, kept = u[0] & 31, u[0] >> 5 & 3
        if kind == 7:
            s = sequence(u)
        elif kind == 8:
            p = picture(u, s)
            sets[p['id']] = p
        elif kind in (1, 5):
            b = Bits(u[1:64])
            begins, slice_kind, p = b.ue() == 0, b.ue(), sets[b.ue()]
            if not begins:
                out[-1]['slices'].append(u)
                continue
            number = b.u(s['frame_bits'] + 4)
            if kind == 5:
                b.ue()
                group, high, low, wraps, number_before = group + 1, 0, 0, 0, 0
            if s['order_type'] == 0:
                size = 1 << s['order_bits'] + 4
                v = b.u(s['order_bits'] + 4)
                top = high + (size if v < low and low - v >= size // 2 else -size if v > low and v - low > size // 2 else 0)
                order = top + v
                if kept:
                    high, low = top, v
            else:
                wraps += (1 << s['frame_bits'] + 4) if number < number_before else 0
                number_before = number
                order = 2 * (wraps + number) - (not kept)
            bits = s['chroma'] << 4 | bool(kept) << 6 | p['constrained'] << 7 | p['weighted'] << 8 | p['bipred'] << 9 | 1 << 11 | 1 << 12 | p['eight'] << 13 | (slice_kind % 5 == 2) << 15
            params = struct.pack('<HHBBHBBHI16B2i32i3bBb3B16HIHH11B', s['width'], s['height'], 0, s['references'], bits, 0, 0, 3, 1, *[255] * 16, order, order, *[0] * 32,
                                 p['qs'], p['chroma_qp'], p['chroma_qp2'], 1, p['qp'], p['l0'], p['l1'], 0, *[0] * 16, 0, 0, number,
                                 s['frame_bits'], s['order_type'], s['order_bits'], s['no_delta'], s['direct'], p['cabac'], p['order_present'], 0, 0, p['deblocking'], p['redundant'])
            out.append({'first': kind == 5, 'order': order, 'group': group, 'slices': [u], 'params': params, 'matrices': bytes(v for x in p['lists'] for v in x)})
    return out
