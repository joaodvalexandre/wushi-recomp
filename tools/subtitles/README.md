# Making a subtitle pack

The game reads `Packs/subtitles/<lang>.txt` (`MKSM_SUBTITLES`, `game.subtitles`). The disc has no text for its spoken
lines, so a pack is made from the voices themselves: drafted by speech-to-text, timed by the speech heard, then read
through by hand. Everything here runs on the player's own disc; the voices, the transcripts and the packs are game
content and never go in this repository (the packs are published in the private `mksm-mods`, downloaded by the
launcher).

Inputs made beforehand (see `docs/research/2026-12-18-voices-and-subtitles.md`): `afs_names.tsv`, every file of the
CRI AFS archives in `GAMEDATA.WA?` (archive file, AFS offset, index, name, size, info), and `sound_names.tsv`, the
game's sound definitions (asset, hashed id, NAME, ...).

1. `python extract_voices.py <game folder> afs_names.tsv <voices>`: the voice lines (`vo_*` with five copies, one per
   dubbed language) as 16 kHz WAV in `<voices>/c0..c4`, with `index.tsv`. Then the in-game cutscenes' tracks:
   `... <cs> cs_vo 4`, and the long ones, one track a cutscene: `... <cs_long> "re:cs_[a-z0-9]+_vo\.adx" 5`.
2. `python transcribe.py <voices> <transcripts>` (faster-whisper, `pip install faster-whisper`; `--models` or
   `WHISPER_MODELS` names the models folder): each copy's language detected, every line written out,
   `<transcripts>/<lang>.tsv`. `python transcribe_cs.py <cs> <out.tsv>` for each cutscene folder: the English copy's
   sentences with their times.
3. Fixes of names the speech-to-text gets wrong: `sed -f en_fixes.sed` over the transcripts.
4. `python timing.py <timed.tsv> --lines <voices> <en.tsv> --cues <cs> <cs.tsv> --cues <cs_long> <cs_long.tsv>`:
   every subtitle timed by the speech in its file (it starts where the voice starts, ends where it stops), long ones
   cut into one-line pieces at the pauses, the speaker named where the file name tells it (`vo_rdn_...`: Raiden).
5. `python ../subtitle_pack.py build --names sound_names.tsv --index <voices>/index.tsv --text <empty file>
   --cues <timed.tsv> --language en --out Packs/subtitles/en.txt`: the pack, without the lines of grunts and laughs.

A pack is plain text, one cue a line, `<sound id> <seconds> @<start> = <text>`: the time and the words can be changed
by hand. The game reads the file again within a second when it is saved, so a cue can be tuned while the game runs;
`MKSM_TRACE_SUBTITLES=1` logs the id of every line started.
