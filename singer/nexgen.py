"""Sings one line for Nexgen Studio with our own models.

    python -P nexgen.py job.json out.wav

The job is chiaki.py's, with "models": the folder holding timing.pt, pitch.pt, voice.pt, sharp.pt and trainer.txt (the
path of voice-trainer.exe, which runs them). The last step, spectrum to sound, is the vocoder in CHiAKi's bank
(Apache 2.0).

The models learned from CHiAKi (DiffSinger), https://chiaki.ch: what they sing is for non-commercial use and is
credited to her, and the voice is not to be passed off as her or used to impersonate her or harm her name.
"""
import hashlib, json, struct, subprocess, sys, tempfile, wave as wavefile
from pathlib import Path

sys.dont_write_bytecode = True
here = Path(__file__).resolve().parent
sys.path[:0] = [str(here), str(here.parent / "train")]
import numpy as np
from scipy import signal
import chiaki as c
import curves
from make_data import PHONES, RATE, HOP, BINS, grouped

VERSION = "1"                                           # in the cache's names: change it when the singing changes
MODELS = ("timing.pt", "pitch.pt", "voice.pt", "sharp.pt")
UNVOICED = [PHONES.index(p) for p in ("SP", "p", "t", "k", "f", "th", "s", "sh", "ch", "hh")]


def read_runs(path, width):
    """voice-trainer's answer: a count and that many frames of `width` numbers, a phrase after another."""
    raw, at, out = path.read_bytes(), 0, []
    while at < len(raw):
        n = struct.unpack_from("<i", raw, at)[0]
        out.append(np.frombuffer(raw, np.float32, n * width, at + 4).reshape(n, width))
        at += 4 + n * width * 4
    return out


def sing(phrases, models, trainer, bank):
    """Each phrase's audio at 44.1 kHz, beginning LEAD before its first note. Every model is run once for all."""
    work = Path(tempfile.mkdtemp())

    def run(*what):
        done = subprocess.run([trainer, *map(str, what)], capture_output=True, text=True, creationflags=0x08000000)
        if done.returncode:
            sys.exit(f"the voice trainer failed: {done.stderr.strip() or done.returncode}")

    def draw(model, inputs, lines):
        with open(work / "told.bin", "wb") as f:
            curves.write_header(f, inputs)
            for ids, rows in lines:
                curves.write_line(f, ids, rows)
        run("draw", models / model, work / "told.bin", work / "drawn.bin")
        return [r[:, 0].astype(np.float64) for r in read_runs(work / "drawn.bin", 1)]

    groups = [grouped(p) for p in phrases]
    asked = [curves.timing_inputs(g)[:2] for g in groups]
    placed = [curves.spans(g, np.exp(d)) for g, d in zip(groups, draw("timing.pt", curves.TIMING_INPUTS, asked))]
    told = [curves.pitch_inputs(g, p) for g, p in zip(groups, placed)]
    bent = draw("pitch.pt", curves.PITCH_INPUTS, [(ids, rows) for ids, rows, _ in told])
    pitches = [(440 * 2 ** ((base + bend - 69) / 12)).astype(np.float32) for (_, _, base), bend in zip(told, bent)]

    with open(work / "features.bin", "wb") as f:
        f.write(struct.pack("<4sii", b"NXVD", len(PHONES), BINS))
        for (ids, _, _), spans, f0 in zip(told, placed, pitches):
            where, length = np.zeros(len(ids), np.float32), np.ones(len(ids), np.float32)
            for _, a, b in spans:
                where[a:b] = (np.arange(b - a) + 0.5) / max(1, b - a)
                length[a:b] = max(1, b - a)
            f.write(struct.pack("<i", len(ids)))
            for column in (ids, np.where(np.isin(ids, UNVOICED), 0, f0).astype(np.float32), where, length):
                f.write(column.tobytes())
    run("sing", models / "voice.pt", work / "features.bin", work / "mel.bin", models / "sharp.pt")

    import onnxruntime as ort
    vocoder = ort.InferenceSession(str(next((bank / "dsvocoder").glob("*.onnx"))), providers=["CPUExecutionProvider"])
    out = [vocoder.run(None, dict(mel=mel[None].astype(np.float32), f0=f0[None]))[0].reshape(-1)
           for mel, f0 in zip(read_runs(work / "mel.bin", BINS), pitches)]
    for file in work.iterdir():
        file.unlink()
    work.rmdir()
    return out


def main():
    job = json.loads(Path(sys.argv[1]).read_text("utf-8"))
    bank, models = Path(job["bank"]), Path(job["models"])
    missing = [m for m in (*MODELS, "trainer.txt") if not (models / m).is_file()]
    if missing:
        sys.exit(f"our voice's models are not in {models} (missing {', '.join(missing)})")
    trainer = (models / "trainer.txt").read_text("utf-8").strip()
    if not Path(trainer).is_file():
        sys.exit(f"there is no voice-trainer at {trainer} (from {models / 'trainer.txt'})")

    notes = sorted(job["notes"], key=lambda n: (n["start"], -n["key"]))
    known = c.cmudict([job.get("dictionary", bank.parent), bank.parent, bank, here])
    known.update(c.words())
    guessed = []
    phrases = c.phrases(c.line(notes, c.pronounce(notes, known, guessed), job["seconds"]))

    total = max(1, int(round(job["seconds"] * c.OUT_RATE)))
    out = np.zeros(total, np.float64)
    cache = Path(job["cache"])
    cache.mkdir(parents=True, exist_ok=True)
    stamp = [VERSION, str(bank)] + [(models / m).stat().st_mtime_ns for m in MODELS]
    wanted = []                                         # (where it goes, the phrase from 0, where it is kept)
    for phrase in phrases:
        first = phrase[0][0]
        relative = [(round(s - first, 4), round(length, 4), key, syllable) for s, length, key, syllable in phrase]
        name = hashlib.sha1(json.dumps(["nexgen", stamp, relative]).encode()).hexdigest()
        wanted.append((int(round((first - c.LEAD) * c.OUT_RATE)), relative, cache / (name + ".npy")))
    fresh = {kept: relative for _, relative, kept in wanted if not kept.is_file()}
    if fresh:
        for kept, audio in zip(fresh, sing(list(fresh.values()), models, trainer, bank)):
            np.save(kept, signal.resample_poly(audio, 160, 147).astype(np.float32))
    for start, _, kept in wanted:
        audio = np.load(kept)
        np.add.at(out, np.arange(start, start + len(audio)) % total, audio)

    peak = float(np.abs(out).max())
    if peak > 0:
        out *= 0.6 / peak
    with wavefile.open(sys.argv[2], "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(c.OUT_RATE)
        w.writeframes(np.round(out * 32767).astype(np.int16).tobytes())
    if guessed:
        print("sounded out by guess (put sounds in brackets if wrong): " + ", ".join(guessed[:12]))


if __name__ == "__main__":
    main()
