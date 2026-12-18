"""Times every subtitle by the speech heard in its voice file: a cue starts where the voice starts and ends where it
stops (a frame of 10 ms is speech when it is within 30 dB of the file's loudest one; 0.15 s kept after the end).
Input: the voice folders (16 kHz WAV, written by extract_voices.py), their index.tsv files, the line transcript
(stem<TAB>text) and the timed ones of the cutscene tracks (stem<TAB>start<TAB>end<TAB>text, from transcribe_cs.py).
Output: one timed transcript for tools/subtitle_pack.py --cues: stem<TAB>start<TAB>end<TAB>text.
Usage: python timing.py <out> --lines <voices folder> <en.tsv> --cues <cs folder> <cs.tsv> [--cues ...]"""
import argparse
import os
import wave

import numpy as np

FRAME = 160  # 10 ms at 16 kHz
RANGE_DB = 30.0
TAIL = 0.15


def loudness(path):
    with wave.open(path, 'rb') as w:
        samples = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(np.float32) / 32768.0
    frames = len(samples) // FRAME
    if frames == 0:
        return np.zeros(0), 0.0
    rms = np.sqrt(np.mean(samples[:frames * FRAME].reshape(frames, FRAME) ** 2, axis=1) + 1e-12)
    db = 20.0 * np.log10(rms)
    return db, len(samples) / 16000.0


def speech(db, start=0.0, end=None):
    """the first and last moments of speech between start and end (seconds), or None"""
    if len(db) == 0:
        return None
    first = max(int(start * 100), 0)
    last = len(db) if end is None else min(int(np.ceil(end * 100)), len(db))
    if last <= first:
        return None
    window = db[first:last]
    voiced = np.nonzero(window >= max(db.max() - RANGE_DB, -60.0))[0]
    if len(voiced) == 0:
        return None
    return (first + voiced[0]) / 100.0, (first + voiced[-1] + 1) / 100.0


LINE = 56  # a piece fits one line of the subtitle box (about 55 capitals of the game's font)
SHORTEST = 1.0  # seconds: a piece shown shorter joins a neighbour
JOIN = 32  # short sentences in a row stay together up to this length


def split_sentences(text):
    parts = []
    current = ''
    for word in text.split():
        current = f'{current} {word}' if current else word
        if word[-1] in '.!?' and not word.endswith('...'):
            parts.append(current)
            current = ''
    if current:
        parts.append(current)
    return parts


def split_long(sentence):
    """a sentence over a line, cut at the comma (or else the space) nearest its middle, again while too long"""
    if len(sentence) <= LINE:
        return [sentence]
    middle = len(sentence) // 2
    cuts = [i + 1 for i, c in enumerate(sentence) if c in ',;:' and i + 2 < len(sentence)]
    if not cuts:
        # a space, not inside a name ("Shang Tsung": two capitalised words stay together)
        cuts = [i for i, c in enumerate(sentence) if c == ' ' and i > 0 and i + 1 < len(sentence)
                and not (sentence[i + 1].isupper() and sentence[:i].split()[-1][:1].isupper())]
    if not cuts:
        return [sentence]
    cut = min(cuts, key=lambda i: abs(i - middle))
    return split_long(sentence[:cut].strip()) + split_long(sentence[cut:].strip())


def pieces(text):
    out = []
    for sentence in split_sentences(text):
        for part in split_long(sentence):
            if out and len(out[-1]) + 1 + len(part) <= JOIN:
                out[-1] = f'{out[-1]} {part}'
            else:
                out.append(part)
    return out


def timed_pieces(db, start, end, text):
    """the pieces of a cue with their times: the span shared by their lengths, each cut moved to the quietest
    moment within 0.4 s (the pause between them)"""
    parts = pieces(text)
    if len(parts) == 1:
        return [(start, end, text)]
    total = sum(len(p) for p in parts)
    bounds = [start]
    done = 0
    for part in parts[:-1]:
        done += len(part)
        guess = start + (end - start) * done / total
        lo = max(int((guess - 0.4) * 100), int(bounds[-1] * 100) + 30)
        hi = min(int((guess + 0.4) * 100), int(end * 100) - 30, len(db))
        if hi > lo:
            guess = (lo + int(np.argmin(db[lo:hi]))) / 100.0
        bounds.append(guess)
    bounds.append(end)
    timed = [[bounds[i], bounds[i + 1], parts[i]] for i in range(len(parts))]
    # a piece too short to read joins its neighbour (the previous one, or the next for the first) while it fits
    merged = True
    while merged and len(timed) > 1:
        merged = False
        for i, (s, e, t) in enumerate(timed):
            if e - s >= SHORTEST:
                continue
            j = i - 1 if i > 0 else 1
            first, second = (timed[j], timed[i]) if j < i else (timed[i], timed[j])
            if len(first[2]) + 1 + len(second[2]) <= LINE + 12:
                timed[min(i, j)] = [first[0], second[1], f'{first[2]} {second[2]}']
                del timed[max(i, j)]
                merged = True
                break
    return [tuple(piece) for piece in timed]


# the speaker of a line, from its file name (vo_<speaker>_...); the cutscene tracks do not name theirs
SPEAKERS = {'rdn': 'Raiden', 'liukang': 'Liu Kang', 'lk': 'Liu Kang', 'kunglao': 'Kung Lao', 'kl': 'Kung Lao',
            'mlna': 'Mileena', 'kit': 'Kitana', 'jc': 'Johnny Cage', 'kano': 'Kano', 'brka': 'Baraka', 'jax': 'Jax',
            'scorp': 'Scorpion', 'rpt': 'Reptile', 'erm': 'Ermac', 'sz': 'Sub-Zero', 'smoke': 'Smoke', 'jade': 'Jade'}


def speaker(stem):
    parts = stem.lower().split('_')
    if len(parts) < 2 or parts[0] != 'vo':
        return None
    if parts[1] == 'sk':
        # Shao Kahn speaks as himself in his arena, and is the announcer elsewhere (no name for the calls)
        return 'Shao Kahn' if parts[2] in ('arena', 'shaokahn') else None
    if parts[1] == 'cs':
        return SPEAKERS.get(parts[-2])  # vo_cs_goro001_rdn_3
    return SPEAKERS.get(parts[1])


def named(stem, text):
    who = speaker(stem)
    return f'{who}: {text}' if who else text


def wav_of(folder, copy, stem):
    return os.path.join(folder, copy, stem + '.wav')


def english_copy(folder, stem, preferred):
    for copy in [preferred, 'c0', 'c1', 'c2', 'c3', 'c4']:
        if os.path.exists(wav_of(folder, copy, stem)):
            return copy
    return None


parser = argparse.ArgumentParser()
parser.add_argument('out')
parser.add_argument('--lines', nargs=2, metavar=('FOLDER', 'TSV'))
parser.add_argument('--cues', nargs=2, action='append', default=[], metavar=('FOLDER', 'TSV'))
parser.add_argument('--copy', default='c0', help='the English copy of the line files')
args = parser.parse_args()

rows = []
if args.lines:
    folder, transcript = args.lines
    for line in open(transcript, encoding='utf-8'):
        stem, _, text = line.rstrip('\r\n').partition('\t')
        if not text.strip():
            continue
        db, length = loudness(wav_of(folder, args.copy, stem))
        heard = speech(db) or (0.0, length)
        rows.extend((stem, s, e, named(stem, t))
                    for s, e, t in timed_pieces(db, heard[0], min(heard[1] + TAIL, length + TAIL), text))

for folder, transcript in args.cues:
    by_stem = {}
    for line in open(transcript, encoding='utf-8'):
        fields = line.rstrip('\r\n').split('\t')
        if len(fields) >= 4 and fields[3].strip():
            by_stem.setdefault(fields[0], []).append((float(fields[1]), float(fields[2]), fields[3]))
    for stem, cues in by_stem.items():
        # the copy transcribe_cs.py chose is the first English one: the first file that exists will do, the copies of
        # one track have the same timing within a few hundredths
        copy = english_copy(folder, stem, 'c0')
        if copy is None:
            rows.extend((stem, s, e, t) for s, e, t in cues)
            continue
        db, length = loudness(wav_of(folder, copy, stem))
        cues.sort()
        for n, (start, end, text) in enumerate(cues):
            # the speech in the sentence's window, a little wider than Whisper's (its times are rounded), never into the
            # next sentence
            limit = cues[n + 1][0] if n + 1 < len(cues) else length
            floor = cues[n - 1][1] if n > 0 else 0.0
            heard = speech(db, max(start - 0.3, floor, 0.0), min(end + 0.3, limit))
            if heard is None:
                heard = (start, end)
            rows.extend((stem, s, e, t) for s, e, t in timed_pieces(db, heard[0], min(heard[1] + TAIL, limit), text))

with open(args.out, 'w', encoding='utf-8', newline='\n') as out:
    for stem, start, end, text in sorted(rows, key=lambda r: (r[0], r[1])):
        out.write(f'{stem}\t{start:.2f}\t{end:.2f}\t{text}\n')
print(len(rows), 'cues timed')
