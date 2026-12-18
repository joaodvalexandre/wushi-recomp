"""Extracts the localized voice lines (the vo_* files with five or more copies) from the disc's AFS archives and
decodes each copy (CRI ADX type 3) to a 16 kHz mono WAV, the first five copies in disc order as c0..c4.
Usage: python extract_voices.py <game folder> <afs_names.tsv> <output folder>"""
import collections
import math
import os
import re
import struct
import sys
import wave

import numpy as np


def decode_adx(data):
    if data[0:2] != b'\x80\x00':
        raise ValueError('not ADX')
    offset = struct.unpack('>H', data[2:4])[0] + 4
    block, channels = data[5], data[7]
    rate, samples = struct.unpack('>II', data[8:16])
    cutoff = struct.unpack('>H', data[16:18])[0]
    a = math.sqrt(2.0) - math.cos(2.0 * math.pi * cutoff / rate)
    b = math.sqrt(2.0) - 1.0
    c = (a - math.sqrt((a + b) * (a - b))) / b
    c1, c2 = c * 2.0, -(c * c)
    per_block = (block - 2) * 2
    out = np.zeros((samples, channels), dtype=np.float64)
    hist = [[0.0, 0.0] for _ in range(channels)]
    pos, done = offset, 0
    while done < samples and pos + block * channels <= len(data):
        for ch in range(channels):
            blk = data[pos + ch * block: pos + (ch + 1) * block]
            scale = struct.unpack('>H', blk[0:2])[0] + 1
            nib = np.frombuffer(blk[2:], dtype=np.uint8)
            vals = np.empty(per_block, dtype=np.int64)
            vals[0::2] = nib >> 4
            vals[1::2] = nib & 15
            vals[vals >= 8] -= 16
            h1, h2 = hist[ch]
            n = min(per_block, samples - done)
            for i in range(n):
                s = vals[i] * scale + c1 * h1 + c2 * h2
                s = max(-32768.0, min(32767.0, s))
                out[done + i, ch] = s
                h2, h1 = h1, s
            hist[ch] = [h1, h2]
        pos += block * channels
        done += per_block
    return rate, out.mean(axis=1)


def write_wav16k(path, rate, pcm):
    n = int(len(pcm) * 16000 / rate)
    x = np.interp(np.linspace(0, len(pcm) - 1, n), np.arange(len(pcm)), pcm) if len(pcm) > 1 else pcm
    with wave.open(path, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes(np.clip(x, -32768, 32767).astype('<i2').tobytes())


game, names_tsv, out_dir = sys.argv[1:4]
prefix = sys.argv[4] if len(sys.argv) > 4 else 'vo_'
minimum = int(sys.argv[5]) if len(sys.argv) > 5 else 5
copies = collections.defaultdict(list)
for line in open(names_tsv, encoding='utf-8'):
    f = line.rstrip('\n').split('\t')
    if len(f) >= 4 and (re.fullmatch(prefix[3:], f[3].lower()) if prefix.startswith('re:') else f[3].lower().startswith(prefix)):
        copies[f[3]].append((f[0], int(f[1], 16), int(f[2])))
os.makedirs(out_dir, exist_ok=True)
handles = {}
count = 0
with open(os.path.join(out_dir, 'index.tsv'), 'w', encoding='utf-8') as index:
    for name, where in sorted(copies.items()):
        if len(where) < minimum:
            continue
        stem = name[:-4] if name.endswith('.adx') else name
        for copy, (fn, afs, idx) in enumerate(sorted(where)[:5]):
            f = handles.setdefault(fn, open(os.path.join(game, fn), 'rb'))
            f.seek(afs + 8 + 8 * idx)
            off, size = struct.unpack('<II', f.read(8))
            f.seek(afs + off)
            rate, pcm = decode_adx(f.read(size))
            path = os.path.join(out_dir, f'c{copy}', stem + '.wav')
            os.makedirs(os.path.dirname(path), exist_ok=True)
            write_wav16k(path, rate, pcm)
            index.write(f'{stem}\tc{copy}\t{fn}\t{afs:#x}\t{idx}\t{len(pcm) / rate:.2f}\n')
        count += 1
print(count, 'lines')
