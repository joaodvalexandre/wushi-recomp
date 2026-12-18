"""Drafts the subtitle transcripts of the game's dubbed voice lines with faster-whisper, on this PC.
Input: the folder written by extract_voices.py (c0..c4, one copy per language, 16 kHz WAV) and its index.tsv.
Output: <out>/<lang>.tsv, one line per voice file: <stem>\t<text>, and languages.txt (which copy is which language).
Usage: python transcribe.py <voices folder> <out folder> [--model large-v3-turbo] [--limit n]"""
import argparse
import collections
import os
import sys
import time
import wave

import numpy as np

from faster_whisper import WhisperModel

NAMES = ("Liu Kang, Kung Lao, Raiden, Shao Kahn, Shang Tsung, Mileena, Kitana, Jade, Baraka, Scorpion, Sub-Zero, "
         "Reptile, Jax, Johnny Cage, Kano, Ermac, Goro, Smoke, Outworld, Earthrealm, Wu Shi Academy, Shaolin, "
         "Netherrealm, Tarkatan, Shokan, Living Forest, Fatality, Brutality, Mortal Kombat.")

def load(path):
    # the WAV files are 16 kHz mono 16-bit: given to Whisper as samples (its own decoder needs PyAV)
    with wave.open(path, 'rb') as w:
        return np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(np.float32) / 32768.0


parser = argparse.ArgumentParser()
parser.add_argument('voices')
parser.add_argument('out')
parser.add_argument('--model', default='large-v3-turbo')
parser.add_argument('--models', default=os.environ.get('WHISPER_MODELS', 'models'),
                    help='the folder Whisper keeps its models in (WHISPER_MODELS)')
parser.add_argument('--limit', type=int, default=0)
args = parser.parse_args()
here = os.path.dirname(os.path.abspath(__file__))
model = WhisperModel(args.model, device='cpu', compute_type='int8', cpu_threads=os.cpu_count(),
                     download_root=args.models)
os.makedirs(args.out, exist_ok=True)

stems = sorted(f[:-4] for f in os.listdir(os.path.join(args.voices, 'c0')) if f.endswith('.wav'))
if args.limit:
    stems = stems[:args.limit]

# which copy is which language: Whisper's detection on the longest lines of each copy
durations = {}
for line in open(os.path.join(args.voices, 'index.tsv'), encoding='utf-8'):
    stem, copy, *_rest, seconds = line.rstrip('\n').split('\t')
    if copy == 'c0':
        durations[stem] = float(seconds)
probe = sorted(durations, key=lambda s: -durations[s])[:6]
languages = {}
with open(os.path.join(args.out, 'languages.txt'), 'w', encoding='utf-8') as report:
    for copy in ['c0', 'c1', 'c2', 'c3', 'c4']:
        votes = collections.Counter()
        for stem in probe:
            _segments, info = model.transcribe(load(os.path.join(args.voices, copy, stem + '.wav')), beam_size=1)
            votes[info.language] += 1
        languages[copy] = votes.most_common(1)[0][0]
        report.write(f'{copy}\t{languages[copy]}\t{dict(votes)}\n')
        print(copy, languages[copy], dict(votes), flush=True)

for copy, lang in languages.items():
    path = os.path.join(args.out, f'{lang}.tsv')
    done = set()
    if os.path.exists(path):
        done = {l.split('\t', 1)[0] for l in open(path, encoding='utf-8')}
    start = time.time()
    with open(path, 'a', encoding='utf-8') as out:
        for n, stem in enumerate(stems):
            if stem in done:
                continue
            segments, _info = model.transcribe(load(os.path.join(args.voices, copy, stem + '.wav')), language=lang,
                                               beam_size=5, initial_prompt=NAMES,
                                               condition_on_previous_text=False, vad_filter=False)
            text = ' '.join(s.text.strip() for s in segments).strip()
            out.write(f'{stem}\t{text}\n')
            out.flush()
            if n % 50 == 0:
                print(f'{lang} {n}/{len(stems)} {time.time() - start:.0f}s: {stem} = {text[:60]}', flush=True)
    print(lang, 'done', flush=True)
