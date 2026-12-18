"""Builds the subtitle packs Packs/subtitles/<lang>.txt the game reads (MKSM_SUBTITLES, src/mksm_overrides.cpp).

A pack line is `<sound id in hex> <seconds> = <text>`: the game hashes a sound's NAME (0x20CB98, CRC-32 table, init 0,
no final xor) and starts the streamed voice line with that id, so the line shows for as long as it is heard.

Inputs (none of them in the repository, they come from the player's disc):
  --names  a table of the game's sound definitions: asset, hash id, NAME, ... (tab separated); a voice line's NAME
           is <bank>_AHX_<STEM>_ADX, its stem the ADX file's name
  --index  the voice files extracted from the disc's five dubbed copies: stem, copy (c0..c4), file, offset, index,
           seconds
  --text   a transcript, stem<TAB>text, one per line (a speech-to-text draft corrected by hand)
  --cues   a timed transcript of tracks with several sentences (the in-game cutscenes' cs_vo_* files),
           stem<TAB>start<TAB>end<TAB>text: a pack line `<id> <seconds> @<start> = <text>` each

    python tools/subtitle_pack.py build --names sound_names.tsv --index index.tsv --text en.tsv --language en \
        --out Packs/subtitles/en.txt
"""

import argparse
import re
import sys

# the disc's dubbed copies in their order on the disc (docs/research/2026-12-18-voices-and-subtitles.md)
COPIES = {"en": "c0", "fr": "c1", "it": "c2", "es": "c3", "de": "c4"}


def _crc_table():
    table = []
    for byte in range(256):
        value = byte
        for _ in range(8):
            value = (value >> 1) ^ 0xEDB88320 if value & 1 else value >> 1
        table.append(value)
    return table


_CRC = _crc_table()


def sound_id(name):
    """the game's id of a sound name (0x20CB98: CRC-32, reflected, init 0, no final xor)"""
    value = 0
    for byte in name.encode("ascii"):
        value = _CRC[(value ^ byte) & 0xFF] ^ (value >> 8)
    return value


# a word that is only a sound (a grunt, a laugh, a scream): a line of nothing else gets no subtitle
_SOUND_WORD = re.compile(r"^(?:(?:h+[aeiou]+)+h*|a+[gr]*h+|u+g+h+|a+r+g+h*|g+r+|m*u*a+h+|o+h+|e+h+|h+m+p*h*|h+u+h+|"
                         r"h+y+a+h*|r+a+h+|o+w+|o+u+c+h+|w+h*o+a+|y+a+h+|a+y+|e+r+g+h*|n+g+h*|n+|u+h+|ha+r+|a+w+)$",
                         re.IGNORECASE)


def is_sound(text):
    """whether a transcript line is only grunts, laughs and screams (or letters outside Latin-1: a scream misheard)"""
    if any(ord(character) > 0xFF and character not in "\u2018\u2019\u201C\u201D\u2013\u2014\u2026" for character in text):
        return True
    text = re.sub(r"^[A-Z][\w' -]{0,20}: ", "", text)  # a speaker's name before the words ("Raiden: ...")
    words = re.findall(r"[^\W\d_]+", text)
    return bool(words) and all(_SOUND_WORD.match(word) for word in words) or not words


def read_ids(path):
    """stem (lower case) -> every hash id of a sound named <bank>_AHX_<STEM>_ADX, and the voice banks"""
    ids = {}
    banks = set()
    with open(path, encoding="utf-8") as table:
        for row in table:
            fields = row.rstrip("\n").split("\t")
            if len(fields) < 3:
                continue
            name = fields[2]
            at = name.find("_AHX_")
            if at < 0 or not name.endswith("_ADX"):
                continue
            stem = name[at + 5:-4].lower()
            ids.setdefault(stem, set()).add(int(fields[1], 16))
            if stem.startswith("vo_"):
                banks.add(name[:at])
    return ids, banks


def read_seconds(path, copy):
    seconds = {}
    with open(path, encoding="utf-8") as table:
        for row in table:
            fields = row.rstrip("\n").split("\t")
            if len(fields) >= 6 and fields[1] == copy:
                seconds[fields[0]] = float(fields[5])
    return seconds


def read_text(path):
    text = {}
    with open(path, encoding="utf-8") as table:
        for row in table:
            stem, _, line = row.rstrip("\r\n").partition("\t")
            line = " ".join(line.split())
            if stem and line:
                text[stem] = line
    return text


def read_cues(path):
    cues = {}
    with open(path, encoding="utf-8") as table:
        for row in table:
            fields = row.rstrip("\r\n").split("\t")
            if len(fields) < 4:
                continue
            text = " ".join(fields[3].split())
            if text and not is_sound(text):
                cues.setdefault(fields[0], []).append((float(fields[1]), float(fields[2]), text))
    return cues


def build(names, index, transcript, language, cues=None):
    """the pack's lines, and the stems left out (no sound id)"""
    ids, banks = read_ids(names)
    seconds = read_seconds(index, COPIES.get(language, "c0"))
    lines = [f"# Subtitles ({language}): <sound id> <seconds> [@<start>] = <text>; written by tools/subtitle_pack.py"]
    missing = []
    entries = [(stem, [(0.0, None, text)]) for stem, text in read_text(transcript).items() if not is_sound(text)]
    if cues:
        entries += list(read_cues(cues).items())
    for stem, parts in sorted(entries):
        sounds = ids.get(stem.lower())
        if not sounds:
            # no definition seen with this file: its name under every voice bank (a definition of a room not read)
            if not banks:
                missing.append(stem)
                continue
            sounds = {sound_id(f"{bank}_AHX_{stem.upper()}_ADX") for bank in banks}
            lines.append(f"# {stem} (under every voice bank)")
        else:
            lines.append(f"# {stem}")
        for sound in sorted(sounds):
            for start, end, text in parts:
                if end is None:
                    lines.append(f"{sound:08X} {seconds.get(stem, 3.0):.2f} = {text}")
                else:
                    # a sentence stays up while it is spoken (the times come from the voice heard: timing.py), at
                    # most a little longer than it takes to read (a segment can run over a fight's noises)
                    shown = min(max(end - start, 0.5), 2.5 + len(text) / 8.0)
                    lines.append(f"{sound:08X} {shown:.2f} @{start:.2f} = {text}")
    return lines, missing


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    make = commands.add_parser("build", help="write a subtitle pack")
    make.add_argument("--names", required=True)
    make.add_argument("--index", required=True)
    make.add_argument("--text", required=True)
    make.add_argument("--cues")
    make.add_argument("--language", required=True)
    make.add_argument("--out", required=True)
    args = parser.parse_args(argv)
    lines, missing = build(args.names, args.index, args.text, args.language, args.cues)
    with open(args.out, "w", encoding="utf-8", newline="\n") as out:
        out.write("\n".join(lines) + "\n")
    count = sum(1 for line in lines if not line.startswith("#"))
    print(f"{args.out}: {count} lines; {len(missing)} stems without a sound id"
          + (": " + ", ".join(missing[:10]) + (" ..." if len(missing) > 10 else "") if missing else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
