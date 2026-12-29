"""Makes decode_sample.h: a second each of VP9, H.264 and AV1, as a program gives them to a video decoder of Direct3D, frame by
frame, and what has to come out. Half of the frames are not shown when they are decoded but later. Needs ffmpeg.
    python3 tests/guest/src/decode_sample.py > tests/guest/src/decode_sample.h"""
import base64
import pathlib
import struct
import subprocess
import tempfile

import av1
import h264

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
        run('-i', 's.y4m', *'-c:v libx264 -preset slow -bf 3 -b:v 40k -g 14 -x264-params slices=2:cqm=jvt:info=0'.split(), 's.h264')
        run('-i', 's.h264', '-f', 'rawvideo', '-pix_fmt', 'nv12', 't.nv12')
        run('-i', 's.y4m', *'-c:v libaom-av1 -b:v 40k -cpu-used 4 -lag-in-frames 19 -g 14'.split(), 'a.ivf')
        run('-i', 'a.ivf', '-f', 'rawvideo', '-pix_fmt', 'nv12', 'a.nv12')
        files = [(pathlib.Path(folder) / n).read_bytes() for n in ('s.ivf', 's.nv12', 's.h264', 't.nv12', 'a.ivf', 'a.nv12')]
        return *files, list(av1.frames(f'{folder}/a.ivf', files[4]))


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


def vp9(ivf, nv12):
    places, steps, stream = {}, [], b''
    look = looks(nv12)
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
            steps.append((layer, 0, next(look)))
    return steps, stream


def looks(nv12):
    size = W * H * 3 // 2
    for at in range(0, len(nv12), size):
        yield checksum(nv12[at:at + size])


def avc(video, nv12):
    """Before each frame come its parameters, and before the first the matrices, which are the same for all."""
    steps, waiting, used = [], [], []
    look = looks(nv12)
    all = h264.frames(video)
    stream = all[0]['matrices']

    def show(before):
        for w in sorted(w for w in waiting if w[:2] < before):
            waiting.remove(w)
            steps.append((w[2], 0, next(look)))
            used.append(w[2])
    for i, f in enumerate(all):
        assert f['matrices'] == all[0]['matrices']
        layer = min(set(range(LAYERS)) - {w[2] for w in waiting} - set(used[-4:]))
        data = b''.join(b'\0\0\1' + u for u in f['slices'])
        steps.append((layer, len(data), 0))
        stream += f['params'] + data
        waiting.append((f['group'], f['order'], layer))
        # All is looked at that comes before the rest: also at the end of a group of B-frames, when a decoder may still hold some back.
        show(min(((g['group'], g['order']) for g in all[i + 1:]), default=(len(all), 0)))
    return steps, stream


def av01(all, nv12):
    """Before each frame come its parameters. It is all one tile."""
    steps, stream = [], b''
    look = looks(nv12)
    for given, layer, shown in all:
        if given:
            params, data = given
            assert params[912:916] == b'\1\0\0\0'
            steps.append((layer, len(data), 0))
            stream += params[:912] + data
        if shown:
            steps.append((layer, 0, next(look)))
    return steps, stream


def put(name, steps, stream):
    text = base64.b64encode(stream).decode()
    print(f'static const Step k{name}Steps[] = {{')
    for i in range(0, len(steps), 6):
        print('    ' + ' '.join(f'{{{l}, {n}, {s:#x}}},' for l, n, s in steps[i:i + 6]))
    print(f'}};\nstatic const char k{name}Stream[] =')
    print('\n'.join(f'    "{text[i:i + 150]}"' for i in range(0, len(text), 150)) + ';')


ivf, nv12, video, nv12_2, _, nv12_3, pictures = made()
print('// Made by decode_sample.py.')
print(f'enum {{ W = {W}, H = {H}, LAYERS = {LAYERS} }};')
print('struct Step { int layer, bytes; unsigned sum; };  // to decode so many bytes, or to look at what is there')
put('Vp9', *vp9(ivf, nv12))
put('H264', *avc(video, nv12_2))
put('Av1', *av01(pictures, nv12_3))
