"""Makes decode_sample.h: a second of VP9 as a program gives it to a video decoder of Direct3D, frame by frame, and what has to
come out. Half of the frames are not shown when they are decoded but later, as in the videos of YouTube. Needs ffmpeg.
    python3 tests/guest/src/decode_sample.py > tests/guest/src/decode_sample.h"""
import base64
import pathlib
import struct
import subprocess
import tempfile

W, H, LAYERS = 128, 72, 12


def made():
    with tempfile.TemporaryDirectory() as folder:
        def run(*a):
            subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', *a], check=True, cwd=folder)
        run('-t', '1', '-f', 'lavfi', '-i', f'testsrc2=s={W}x{H}:r=20', '-pix_fmt', 'yuv420p', 's.y4m')
        to_vp9 = '-c:v libvpx-vp9 -b:v 40k -auto-alt-ref 6 -lag-in-frames 25 -cpu-used 2'.split()
        run('-i', 's.y4m', *to_vp9, '-pass', '1', '-f', 'null', '-')
        run('-i', 's.y4m', *to_vp9, '-pass', '2', 's.ivf')
        run('-i', 's.ivf', '-f', 'rawvideo', '-pix_fmt', 'nv12', 's.nv12')
        return [(pathlib.Path(folder) / n).read_bytes() for n in ('s.ivf', 's.nv12')]


def frames(ivf):
    at = 32
    while at < len(ivf):
        size, = struct.unpack_from('<I', ivf, at)
        packet = ivf[at + 12:at + 12 + size]
        at += 12 + size
        mark = packet[-1]
        if mark & 0xE0 == 0xC0:  # several in one: their sizes are at the end
            count, wide = (mark & 7) + 1, (mark >> 3 & 3) + 1
            sizes = packet[-1 - count * wide:-1]
            begin = 0
            for i in range(count):
                n = int.from_bytes(sizes[i * wide:i * wide + wide], 'little')
                yield packet[begin:begin + n]
                begin += n
        else:
            yield packet


def header(frame):
    """(the place of a kept frame to show, whether this one is shown, a mask of the places where it is kept)"""
    bits = iter(''.join(f'{b:08b}' for b in frame[:8]))
    take = lambda n: int(''.join(next(bits) for _ in range(n)), 2)
    take(4)
    if take(1):
        return take(3), True, 0
    key, shown, resilient = not take(1), bool(take(1)), take(1)
    if key:
        return None, shown, 255
    intra = 0 if shown else take(1)
    if not resilient:
        take(2)
    if intra:
        take(24)
    return None, shown, take(8)


def checksum(data):
    h = 0x811C9DC5
    for b in data:
        h = (h ^ b) * 0x01000193 & 0xFFFFFFFF
    return h


ivf, nv12 = made()
places, steps, stream, seen = {}, [], b'', 0
for f in frames(ivf):
    again, shown, kept = header(f)
    if again is None:
        layer = min(set(range(LAYERS)) - set(places.values()))
        steps.append((layer, len(f), 0))
        stream += f
        places.update({i: layer for i in range(8) if kept >> i & 1})
    else:
        layer = places[again]
    if shown:
        size = W * H * 3 // 2
        steps.append((layer, 0, checksum(nv12[seen * size:seen * size + size])))
        seen += 1
text = base64.b64encode(stream).decode()
print('// Made by decode_sample.py.')
print(f'enum {{ W = {W}, H = {H}, LAYERS = {LAYERS} }};')
print('static const struct { int layer, bytes; unsigned sum; } kSteps[] = {  // to decode so many bytes, or to look at what is there')
for i in range(0, len(steps), 6):
    print('    ' + ' '.join(f'{{{l}, {n}, {s:#x}}},' for l, n, s in steps[i:i + 6]))
print('};\nstatic const char kStream[] =')
print('\n'.join(f'    "{text[i:i + 150]}"' for i in range(0, len(text), 150)) + ';')
