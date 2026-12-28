"""What a program gives a video decoder of Direct3D for a video in AV1 (DXVA_PicParams_AV1, sizes of tiles, tiles), as ffmpeg reads
its headers."""
import re
import struct
import subprocess

STILL = [0, 0, 65536, 0, 0, 65536]


def packets(ivf):
    at = 32
    while at < len(ivf):
        size, = struct.unpack_from('<I', ivf, at)
        yield ivf[at + 12:at + 12 + size]
        at += 12 + size


def obus(packet):
    at = 0
    while at < len(packet):
        kind, size, shift = packet[at] >> 3 & 15, 0, 0
        at += 1
        while True:
            b = packet[at]
            at += 1
            size |= (b & 127) << shift
            shift += 7
            if b < 128:
                break
        yield kind, packet[at:at + size]
        at += size


def headers(path):
    """For each header in the file: (its first word, [(bit, name, value)])"""
    text = subprocess.run(['ffmpeg', '-hide_banner', '-i', path, '-c', 'copy', '-bsf:v', 'trace_headers', '-f', 'null', '-'], capture_output=True, text=True).stderr
    text = text[text.index('Packet: '):]
    now = None
    for line in text.split('\n'):
        line = re.sub(r'^\[\w+ @ \w+\] ', '', line)
        if line in ('Sequence Header', 'Frame Header', 'Tile Group', 'Temporal Delimiter', 'OBU header', 'Metadata'):
            if now and now[0] in ('Sequence Header', 'Frame Header'):
                yield now
            now = line, []
        elif m := re.match(r'(\d+)\s+(\S+)\s+([01]*) = (-?\d+)$', line):
            now[1].append((int(m[1]) + len(m[3]), m[2], int(m[4])))
    if now and now[0] == 'Frame Header':
        yield now


def nearest(v, low, high, r):
    """The number that v stands for: it is told as how far it is from r."""
    n, r = high - low, r - low

    def inverse(r, v):
        return v if v > 2 * r else r - (v + 1 >> 1) if v & 1 else r + (v >> 1)
    return (inverse(r, v) if 2 * r <= n else n - 1 - inverse(n - 1 - r, v)) + low


def frames(path, data):
    """(parameters and tiles, the texture) of what is decoded; (None, the texture) for what is only to be seen now. And whether it is
    seen when it is decoded."""
    texts = headers(path)
    places = [None] * 8
    texture = seq = None
    for packet in packets(data):
        for kind, payload in obus(packet):
            if kind not in (1, 3, 6):
                continue
            title, items = next(texts)
            h = {}
            for _, k, v in items:
                h.setdefault(k, v)
            get = lambda k, d=0: h.get(k, d)
            if kind == 1:
                seq = h
                continue
            if get('show_existing_frame'):
                p = places[get('frame_to_show_map_idx')]
                yield None, p['texture'], True
                if p['type'] == 0:
                    places = [p] * 8
                continue
            assert kind == 6, 'frames in one piece'
            type_ = get('frame_type')
            intra, shown = type_ in (0, 2), get('show_frame')
            used = {p['texture'] for p in places if p} | {texture}
            texture = next(t for t in range(12) if t not in used)
            width, height = get('frame_width_minus_1', seq['max_frame_width_minus_1']) + 1, get('frame_height_minus_1', seq['max_frame_height_minus_1']) + 1
            large, bits = seq['use_128x128_superblock'], seq['order_hint_bits_minus_1'] + 1 if seq['enable_order_hint'] else 0
            primary = get('primary_ref_frame', 7)
            past = places[get(f'ref_frame_idx[{primary}]')] if primary < 7 else None
            unit = 5 if large else 4
            columns, rows = ((2 * (n + 7 >> 3) + (1 << unit) - 1) >> unit for n in (width, height))

            def spread(count, log, name):
                if not h['uniform_tile_spacing_flag']:
                    out = []
                    while sum(out) < count:
                        out.append(h[f'{name}_in_sbs_minus_1[{len(out)}]'] + 1)
                    return out
                step = count + (1 << log) - 1 >> log
                return [min(step, count - i) for i in range(0, count, step)]
            # What ffmpeg says of a logarithm that is told bit by bit: its value.
            wide, high = spread(columns, get('tile_cols_log2'), 'width'), spread(rows, get('tile_rows_log2'), 'height')
            deltas = list(past['deltas']) if past else [1, 0, 0, 0, -1, 0, -1, -1, 0, 0]
            for i in range(8):
                deltas[i] = get(f'loop_filter_ref_deltas[{i}]', deltas[i])
            for i in range(2):
                deltas[8 + i] = get(f'loop_filter_mode_deltas[{i}]', deltas[8 + i])
            if get('segmentation_enabled'):
                if get('segmentation_update_data', 0 if past else 1):
                    segments = [[(get(f'feature_enabled[{i}][{k}]'), get(f'feature_value[{i}][{k}]')) for k in range(8)] for i in range(8)]
                else:
                    segments = past['segments']
            else:
                segments = [[(0, 0)] * 8] * 8
            # The motion of the whole picture.
            motion = []
            precise = get('allow_high_precision_mv')
            it = iter([(k, v) for _, k, v in items if k.startswith(('is_global', 'is_rot_zoom', 'is_translation', 'gm_params'))])

            def take(name):
                k, v = next(it)
                assert k.startswith(name), (k, name)
                return v
            for i in range(7):
                m = [0, list(STILL)]
                if not intra and take('is_global'):
                    m[0] = 2 if take('is_rot_zoom') else 1 if take('is_translation') else 3
                    before = past['motion'][i][1] if past else STILL
                    for k in {1: [0, 1], 2: [2, 3, 0, 1], 3: [2, 3, 4, 5, 0, 1]}[m[0]]:
                        reach, precision = (12, 15) if k > 1 else (12, 6) if m[0] > 1 else (9 - (not precise), 3 - (not precise))
                        less, one = 16 - precision, 65536 if k in (2, 5) else 0
                        m[1][k] = (nearest(take('gm_params'), -(1 << reach), (1 << reach) + 1, (before[k] >> less) - (one >> less)) << less) + one
                        if m[0] == 2 and k == 3:
                            m[1][4], m[1][5] = -m[1][3], m[1][2]
                motion.append(m)
            restore = [[0, 3, 1, 2][get(f'lr_type[{i}]')] for i in range(3)]
            size = 6 + get('lr_unit_shift')  # with all that is told of it
            whole = get('force_integer_mv')
            grain = {k: get(k) for k in ('grain_seed', 'num_y_points', 'num_cb_points', 'num_cr_points')}
            assert not (get('apply_grain') and get('update_grain', 1) == 0), 'grain as before'
            tools = 0
            for i, v in enumerate([large, seq['enable_intra_edge_filter'], seq['enable_interintra_compound'], seq['enable_masked_compound'], get('allow_warped_motion'), seq['enable_dual_filter'], seq.get('enable_jnt_comp', 0),
                                   get('allow_screen_content_tools'), whole, seq['enable_cdef'], seq['enable_restoration'], seq['film_grain_params_present'], get('allow_intrabc'), precise,
                                   get('is_motion_mode_switchable'), seq['enable_filter_intra'], get('disable_frame_end_update_cdf', 1), get('disable_cdf_update'), get('reference_select'), get('skip_mode_present'),
                                   get('reduced_tx_set'), get('use_superres')]):
                tools |= v << i
            tools |= (get('tx_mode')) << 22 | get('use_ref_frame_mvs') << 24 | seq.get('enable_ref_frame_mvs', 0) << 25 | 1 << 26
            p = struct.pack('<4I4B2BH64H64HI4B', width, height, seq['max_frame_width_minus_1'] + 1, seq['max_frame_height_minus_1'] + 1, texture, 8, 8 + 2 * seq['high_bitdepth'], seq['seq_profile'], len(wide), len(high),
                            get('context_update_tile_id'), *(wide + [0] * 64)[:64], *(high + [0] * 64)[:64], tools, type_ | shown << 2 | get('showable_frame', shown) << 3 | 3 << 4 | seq['mono_chrome'] << 6, primary, get('order_hint'), bits)
            for i in range(7):
                if intra:
                    p += struct.pack('<2I6i2BH', 0, 0, *[0] * 6, 0, 255, 0)
                else:
                    r = get(f'ref_frame_idx[{i}]')
                    p += struct.pack('<2I6i2BH', *places[r]['size'], *motion[i][1], (motion[i][0] == 0) | motion[i][0] << 1, r, 0)
            p += bytes(255 if q is None else q['texture'] for q in places)
            p += struct.pack('<6B10b4B4H', *(get(f'loop_filter_level[{i}]') for i in range(4)), get('loop_filter_sharpness'),
                             get('loop_filter_delta_enabled') | get('loop_filter_delta_update') << 1 | get('delta_lf_multi') << 2 | get('delta_lf_present') << 3, *deltas, get('delta_lf_res'), *restore, size, size - get('lr_uv_shift'), size - get('lr_uv_shift'), 0)
            q = lambda k, d=0: get(f'delta_q_{k}.delta_q', d)
            both = get('diff_uv_delta')
            matrices = [get('qm_y'), get('qm_u'), get('qm_v', get('qm_u'))] if get('using_qmatrix') else [255] * 3
            p += struct.pack('<2B5b3BH', get('delta_q_present') | get('delta_q_res') << 1, get('base_q_idx'), q('y_dc'), q('u_dc'), q('v_dc') if both else q('u_dc'), q('u_ac'), q('v_ac') if both else q('u_ac'), *matrices, 0)
            p += bytes([get('cdef_damping_minus_3') | get('cdef_bits') << 2])
            for plane in ('y', 'uv'):
                p += bytes(get(f'cdef_{plane}_pri_strength[{i}]') | get(f'cdef_{plane}_sec_strength[{i}]') << 6 for i in range(8))
            p += bytes([4 if get('is_filter_switchable') else get('interpolation_filter')])
            p += bytes([get('segmentation_enabled') | get('segmentation_update_map', 0 if past else get('segmentation_enabled')) << 1 | get('segmentation_update_data') << 2 | get('segmentation_temporal_update') << 3, 0, 0, 0])
            p += bytes(sum(on << k for k, (on, _) in enumerate(s)) for s in segments) + struct.pack('<64h', *(v for s in segments for _, v in s))
            p += struct.pack('<2H', get('apply_grain') | get('grain_scaling_minus_8') << 1 | get('chroma_scaling_from_luma') << 3 | get('ar_coeff_lag') << 4 | get('ar_coeff_shift_minus_6') << 6 | get('grain_scale_shift') << 8 |
                             get('overlap_flag') << 10 | get('clip_to_restricted_range') << 11, grain['grain_seed'])
            for plane, n in (('y', 14), ('cb', 10), ('cr', 10)):
                p += bytes(get(f'point_{plane}_{w}[{i}]') for i in range(n) for w in ('value', 'scaling')) + bytes([grain[f'num_{plane}_points']])
            for plane, n in (('y', 24), ('cb', 25), ('cr', 25)):
                p += bytes(get(f'ar_coeffs_{plane}_plus_128[{i}]') for i in range(n))
            p += struct.pack('<5B2h2I', get('cb_mult'), get('cb_luma_mult'), get('cr_mult'), get('cr_luma_mult'), 0, get('cb_offset'), get('cr_offset'), 0, 0)
            assert len(p) == 912, len(p)

            # The tiles: ffmpeg counts the bits from the block's own header.
            count = len(wide) * len(high)
            end = max(b for b, k, _ in items if k not in ('tile_start_and_end_present_flag', 'tile_start_and_end_present_flag'))
            first = min(b for b, k, _ in items if k == 'show_existing_frame') - 1
            at = (end - first + 7) // 8
            if count > 1:
                at += 1
            sizes, tiles = [], b''
            for i in range(count):
                n = len(payload) - at
                if i < count - 1:
                    b = get('tile_size_bytes_minus1') + 1
                    n = int.from_bytes(payload[at:at + b], 'little') + 1
                    at += b
                sizes.append(n)
                tiles += payload[at:at + n]
                at += n
            this = {'texture': texture, 'type': type_, 'size': (width, height), 'deltas': deltas, 'segments': segments, 'motion': motion}
            yield (p + struct.pack(f'<{count + 1}I', count, *sizes), tiles), texture, bool(shown)
            mask = 255 if type_ == 3 or type_ == 0 and shown else get('refresh_frame_flags')
            places = [this if mask >> i & 1 else q for i, q in enumerate(places)]
