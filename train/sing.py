"""Our own model made to sing Homeward's tune, with its words.

    python -P -B train/sing.py data_folder model.pt out.wav [sharp.pt [curves_folder]]

With a curves folder (holding pitch.pt and timing.pt, from make_curves.py's data) our own models say how long each
consonant lasts and how the pitch moves, in place of the usual length and a written-out vibrato.

What is ours here: how long each sound lasts (the usual length of that sound in the training data), the pitch (the
notes, slid into, with vibrato), and the model that turns both into a spectrum. Borrowed: the CHiAKi bank's vocoder
(Apache 2.0), which turns the spectrum into sound.
"""
import struct, subprocess, sys, tempfile, wave
from pathlib import Path
import numpy as np

sys.dont_write_bytecode = True
here = Path(__file__).resolve().parent
sys.path[:0] = [str(here), str(here.parent / "singer")]
import chiaki as c
import curves
from make_data import PHONES, RATE, HOP, BINS, grouped

TRAINER = here.parent / "build/train/Release/voice-trainer.exe"


def draw(model, work, inputs, ids, rows):
    with open(work / "told.bin", "wb") as f:
        curves.write_header(f, inputs)
        curves.write_line(f, ids, rows)
    subprocess.run([str(TRAINER), "draw", str(model), str(work / "told.bin"), str(work / "drawn.bin")], check=True)
    return np.frombuffer((work / "drawn.bin").read_bytes()[4:], np.float32).astype(np.float64)


def ours(folder, sung):
    """(spans, pitch in Hz) from our own timing and pitch models."""
    work = Path(tempfile.mkdtemp())
    groups = grouped(sung)
    ids, rows, _ = curves.timing_inputs(groups)
    placed = curves.spans(groups, np.exp(draw(folder / "timing.pt", work, curves.TIMING_INPUTS, ids, rows)))
    ids, rows, base = curves.pitch_inputs(groups, placed)
    key = base + draw(folder / "pitch.pt", work, curves.PITCH_INPUTS, ids, rows)
    return placed, (440 * 2 ** ((key - 69) / 12)).astype(np.float32)

BEAT = 0.6
ask = [(0, 1, 69), (1, 1, 74), (2, .5, 72), (2.5, 1.5, 69)]
again = [(0, 1, 70), (1, 1, 74), (2, .5, 72), (2.5, 1.5, 70)]
lift = [(0, 1, 69), (1, 1, 72), (2, 1, 77), (3, .5, 76), (3.5, .5, 74)]
wait = [(0, 1.5, 76), (1.5, .5, 72), (2, 2, 67)]
TUNE = [ask, again, lift, wait]
WORDS = ["the mor- ning light", "is on the hill", "a bird will sing for", "me and you"]


def usual_lengths(path):
    """The middle length, in frames, of each sound in the training data."""
    seen = {}
    with open(path, "rb") as f:
        f.seek(12)                                      # the header
        while head := f.read(4):
            n = struct.unpack("<i", head)[0]
            ids = np.frombuffer(f.read(n * 4), np.int32)
            f.seek(n * 8, 1)
            length = np.frombuffer(f.read(n * 4), np.float32)
            f.seek(n * BINS * 4, 1)
            starts = np.flatnonzero(np.r_[True, (np.diff(ids) != 0) | (np.diff(length) != 0)])
            for k in starts:
                seen.setdefault(int(ids[k]), []).append(length[k])
    return {PHONES[i]: int(np.median(v)) for i, v in seen.items()}


def main():
    data, model, out = Path(sys.argv[1]) / "data.bin", sys.argv[2], sys.argv[3]
    usual = usual_lengths(data)
    notes = []
    for bar, (phrase, words) in enumerate(zip(TUNE, WORDS)):
        for (beat, beats, key), word in zip(phrase, words.split()):
            notes.append({"start": 0.5 + (bar * 4 + beat) * BEAT, "length": beats * BEAT * 0.96, "key": key, "lyric": word})
    known = c.cmudict([Path.home() / "Documents/Nexgen Studio/singers"])
    known.update(c.words())
    sung = c.line(notes, c.pronounce(notes, known, []), 0)
    at = lambda seconds: int(round(seconds * RATE / HOP))

    # (sound, first frame, end frame): each vowel on its beat, the consonants before it taken from the one before.
    spans, ready = [], 0
    for i, (start, length, key, (before, vowel, after)) in enumerate(sung):
        onset = [usual.get(p, 6) for p in before]
        begin = max(ready, at(start) - sum(onset))
        if begin > ready:
            spans.append(("SP", ready, begin))
        for p, d in zip(before, onset):
            spans.append((p, begin, begin + d))
            begin += d
        following = sum(usual.get(p, 6) for p in sung[i + 1][3][0]) if i + 1 < len(sung) else 0
        end = at(start + length)
        if i + 1 < len(sung):
            end = min(end, at(sung[i + 1][0]) - following)
        coda = [usual.get(p, 6) for p in after]
        room = max(2, end - begin)
        if sum(coda) > room * 0.6:
            coda = [max(1, int(d * room * 0.6 / sum(coda))) for d in coda]
        spans.append((vowel, begin, begin + room - sum(coda)))
        begin += room - sum(coda)
        for p, d in zip(after, coda):
            spans.append((p, begin, begin + d))
            begin += d
        ready = begin
    frames = ready + at(0.5)
    spans.append(("SP", ready, frames))

    drawn = None
    if len(sys.argv) > 5:
        spans, drawn = ours(Path(sys.argv[5]), sung)
        frames = spans[-1][2]

    ids, where, length = np.zeros(frames, np.int32), np.zeros(frames, np.float32), np.ones(frames, np.float32)
    for p, a, b in spans:
        ids[a:b] = PHONES.index(p)
        where[a:b] = (np.arange(b - a) + 0.5) / max(1, b - a)
        length[a:b] = max(1, b - a)
    now = np.arange(frames) * HOP / RATE                # (the written-out pitch, used when there is no model of it)
    key = np.full(frames, sung[0][2], np.float64)
    for start, _, k, _ in sung:
        key[now >= start - 0.05] = k
    key = np.convolve(np.pad(key, 4, mode="edge"), np.hanning(9) / np.hanning(9).sum(), "valid")
    for start, long, _, _ in sung:
        held = (now >= start + 0.25) & (now < start + long)
        t = now[held] - start - 0.25
        key[held] += 0.25 * np.sin(2 * np.pi * 5.5 * t) * np.minimum(1, t * 4)
    f0 = (440 * 2 ** ((key - 69) / 12)).astype(np.float32) if drawn is None else drawn
    # In the training data a frame with no pitch is a rest or a consonant without voice.
    silent = np.isin(ids, [PHONES.index(p) for p in ("SP", "p", "t", "k", "f", "th", "s", "sh", "ch", "hh") if p in PHONES])

    work = Path(tempfile.mkdtemp())
    with open(work / "features.bin", "wb") as f:
        f.write(struct.pack("<4sii", b"NXVD", len(PHONES), BINS))
        f.write(struct.pack("<i", frames))
        for column in (ids, np.where(silent, 0, f0).astype(np.float32), where, length):
            f.write(column.tobytes())
    subprocess.run([str(TRAINER), "sing", model, str(work / "features.bin"), str(work / "mel.bin"), *sys.argv[4:5]], check=True)
    raw = (work / "mel.bin").read_bytes()
    mel = np.frombuffer(raw[4:], np.float32).reshape(struct.unpack("<i", raw[:4])[0], BINS)

    import onnxruntime as ort
    bank = Path((Path.home() / "Documents/Nexgen Studio/singers/chiaki.txt").read_text("utf-8").strip())
    vocoder = ort.InferenceSession(str(next((bank / "dsvocoder").glob("*.onnx"))), providers=["CPUExecutionProvider"])
    audio = vocoder.run(None, dict(mel=mel[None].astype(np.float32), f0=f0[None]))[0].reshape(-1)
    audio *= 0.6 / max(1e-6, np.abs(audio).max())
    with wave.open(out, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(np.round(audio * 32767).astype(np.int16).tobytes())
    print(f"sung {len(sung)} syllables, {frames * HOP / RATE:.1f} s: {out}")


if __name__ == "__main__":
    main()
