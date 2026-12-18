"""Drafts the timed English subtitles of the in-game cutscenes' voice tracks (cs_vo_*) with faster-whisper.
Input: the folder written by `extract_voices.py <game> afs_names.tsv cs cs_vo 4` (c0..c4, 16 kHz WAV).
Each track is one cutscene shot, often with several speakers: every sentence Whisper finds is kept with its times.
The English copy is the first whose detected language is English (the copies are not always in the same order).
Output: <out>, one line per sentence: <stem>\t<start>\t<end>\t<text> (resumable).
Usage: python transcribe_cs.py <cs folder> <out file> [--model large-v3-turbo]"""
import argparse
import os
import time
import wave

import numpy as np

from faster_whisper import WhisperModel

NAMES = ("Liu Kang, Kung Lao, Raiden, Shao Kahn, Shang Tsung, Mileena, Kitana, Jade, Baraka, Scorpion, Sub-Zero, "
         "Reptile, Jax, Johnny Cage, Kano, Ermac, Goro, Smoke, Outworld, Earthrealm, Wu Shi Academy, Shaolin, "
         "Netherrealm, Tarkatan, Shokan, Living Forest, Fatality, Brutality, Multality, Kintaro, Mortal Kombat.")


def load(path):
    with wave.open(path, 'rb') as w:
        return np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(np.float32) / 32768.0


parser = argparse.ArgumentParser()
parser.add_argument('voices')
parser.add_argument('out')
parser.add_argument('--model', default='large-v3-turbo')
parser.add_argument('--models', default=os.environ.get('WHISPER_MODELS', 'models'),
                    help='the folder Whisper keeps its models in (WHISPER_MODELS)')
args = parser.parse_args()
model = WhisperModel(args.model, device='cpu', compute_type='int8', cpu_threads=os.cpu_count(),
                     download_root=args.models)
stems = sorted(f[:-4] for f in os.listdir(os.path.join(args.voices, 'c0')) if f.endswith('.wav'))
done = set()
if os.path.exists(args.out):
    done = {line.split('\t', 1)[0] for line in open(args.out, encoding='utf-8')}
start = time.time()
with open(args.out, 'a', encoding='utf-8') as out:
    for n, stem in enumerate(stems):
        if stem in done:
            continue
        chosen = None
        for copy in ['c0', 'c1', 'c2', 'c3', 'c4']:
            path = os.path.join(args.voices, copy, stem + '.wav')
            if not os.path.exists(path):
                continue
            audio = load(path)
            language, probability, _all = model.detect_language(audio)
            if language == 'en':
                chosen = (copy, audio)
                break
        if chosen is None:
            out.write(f'{stem}\t0\t0\t\n')  # no English copy found: an empty line, so a rerun skips it
            out.flush()
            print(stem, 'no English copy', flush=True)
            continue
        segments, _info = model.transcribe(chosen[1], language='en', beam_size=5, initial_prompt=NAMES,
                                           condition_on_previous_text=False, vad_filter=False)
        wrote = False
        for segment in segments:
            text = segment.text.strip()
            if text:
                out.write(f'{stem}\t{segment.start:.2f}\t{segment.end:.2f}\t{text}\n')
                wrote = True
        if not wrote:
            out.write(f'{stem}\t0\t0\t\n')
        out.flush()
        if n % 20 == 0:
            print(f'{n}/{len(stems)} {time.time() - start:.0f}s {chosen[0]}: {stem}', flush=True)
print('done', flush=True)
