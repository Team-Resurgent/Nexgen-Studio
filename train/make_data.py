"""Makes labelled singing to train our own voice from: CHiAKi sings the booth's exercises, and each frame of what comes out is
saved with its sound, its pitch and its mel spectrum.

    python -P -B train/make_data.py out_folder [range]

The booth's own exercises, all of them, as a voice of that range (0 low to 3 high; 2 if not said) is asked to sing
them: what is learned from this is what could be learned from a person's half hour in the booth.

Source audio: CHiAKi (DiffSinger), https://chiaki.ch - her terms: a model trained on it is for research and
non-commercial use, says it came from CHiAKi, and is not named CHiAKi.
"""
import json, re, struct, sys
from pathlib import Path
import numpy as np

sys.dont_write_bytecode = True
repo = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(repo / "singer"))
import chiaki as c

RATE, HOP, FFT, BINS = 44100, 512, 2048, 128
PHONES = ["SP"] + c.VOWELS + c.CONSONANTS


def mel_filters():
    """Slaney's mel scale and area-normalised triangles, as the vocoder was trained with."""
    def to_mel(f):
        return np.where(f < 1000, f * 3 / 200, 15 + np.log(np.maximum(f, 1) / 1000) / (np.log(6.4) / 27))

    def to_hz(m):
        return np.where(m < 15, m * 200 / 3, 1000 * np.exp((m - 15) * np.log(6.4) / 27))

    edges = to_hz(np.linspace(to_mel(40.0), to_mel(16000.0), BINS + 2))
    freqs = np.arange(FFT // 2 + 1) * RATE / FFT
    out = np.zeros((BINS, len(freqs)))
    for i in range(BINS):
        low, mid, high = edges[i:i + 3]
        out[i] = np.maximum(0, np.minimum((freqs - low) / (mid - low), (high - freqs) / (high - mid))) * 2 / (high - low)
    return out


FILTERS, WINDOW = mel_filters(), np.hanning(FFT + 1)[:-1]


def mel(audio, frames):
    pad = (FFT - HOP) // 2
    x = np.pad(audio, (pad, pad + FFT + frames * HOP - min(len(audio), frames * HOP)), mode="reflect")
    cut = np.stack([x[i * HOP:i * HOP + FFT] for i in range(frames)])
    return np.log(np.maximum(np.abs(np.fft.rfft(cut * WINDOW)) @ FILTERS.T, 1e-5)).astype(np.float32)


def pitch(audio, frames):
    """YIN, a value a frame in Hz; 0 where there is no pitch."""
    low, high, size = RATE // 1100, RATE // 60, 1536
    x = np.concatenate([np.zeros(size // 2), audio, np.zeros(size + high + HOP)])
    out = np.zeros(frames, np.float32)
    for k in range(frames):
        a = x[k * HOP + HOP // 2:k * HOP + HOP // 2 + size + high]
        w = a[:size]
        e = w @ w
        if e < size * 1e-5:
            continue
        cross = np.fft.irfft(np.fft.rfft(a, 4096) * np.conj(np.fft.rfft(w, 4096)))[:high + 1]
        sq = np.concatenate([[0], np.cumsum(a * a)])
        d = e + (sq[size:size + high + 1] - sq[:high + 1]) - 2 * cross
        norm = d[1:] * np.arange(1, high + 1) / np.maximum(np.cumsum(d[1:]), 1e-12)
        for lag in range(low, high - 1):
            if norm[lag - 1] < 0.25:
                while lag + 1 < high and norm[lag] < norm[lag - 1]:
                    lag += 1
                out[k] = RATE / lag
                break
    return out


def grouped(notes):
    """A phrase as CHiAKi's duration model takes it: [(sounds, frames, key)], each beginning with what lands on a beat."""
    t0 = notes[0][0] - c.LEAD
    at = lambda s: int(round((s - t0) / c.FRAME))
    groups = [(["SP"] + notes[0][3][0], at(notes[0][0]), notes[0][2])]
    for i, (start, length, key, (_, vowel, after)) in enumerate(notes):
        nxt = notes[i + 1] if i + 1 < len(notes) else None
        body, onset, end = [vowel] + after, nxt[3][0] if nxt else [], at(start + length)
        if nxt and at(nxt[0]) - end < 8:
            groups.append((body + onset, at(nxt[0]) - at(start), key))
        else:
            groups.append((body, end - at(start), key))
            groups.append((["SP"] + onset, (at(nxt[0]) - end) if nxt else int(c.TAIL / c.FRAME), nxt[2] if nxt else key))
    groups = [(g[:max(1, total // 2)], max(total, 2), key) for g, total, key in groups]
    return groups


def timings(voice, notes):
    """Each sound's first and last frame, asked of the singer's duration model exactly as its sing() asks."""
    groups = grouped(notes)
    phones = [p for g, _, _ in groups for p in g]
    ids = lambda p: voice.phonemes[p] if p in voice.phonemes else voice.phonemes["en/" + p]
    enc, mask = voice.ling_dur.run(None, dict(
        tokens=np.array([[ids(p) for p in phones]], np.int64),
        languages=np.array([[0 if p == "SP" else c.EN for p in phones]], np.int64),
        word_div=np.array([[len(g) for g, _, _ in groups]], np.int64),
        word_dur=np.array([[d for _, d, _ in groups]], np.int64)))
    said = voice.dur.run(None, dict(encoder_out=enc, x_masks=mask, spk_embed=voice.speaker("dsdur", len(phones)),
                                    ph_midi=np.array([[round(k) for g, _, k in groups for _ in g]], np.int64)))[0][0]
    spans, i, frame = [], 0, 0
    for g, total, _ in groups:
        cons = np.maximum(np.round(said[i + 1:i + len(g)]), 2)
        if cons.sum() > 0.6 * total:
            cons = np.maximum(np.floor(cons * 0.6 * total / cons.sum()), 1)
        for p, d in zip(g, [max(1, int(total - cons.sum()))] + [int(v) for v in cons]):
            spans.append((p, frame, frame + d))
            frame += d
        i += len(g)
    return spans


def exercises(vocal_range):
    """What the booth asks for, note for note: exercises() in src/booth.cpp, whose words and tunes are read from there."""
    src = (repo / "src/booth.cpp").read_text("utf-8")

    def block(a, b):
        return src[src.index(a):src.index(b, src.index(a))]

    lines = re.findall(r'^\s+"(.*)",\s*$', block("kLines[] = {", "};"), re.M)
    shapes = [[int(v) for v in s.split(",")] for s in re.findall(r"\{ ([\d, ]+) \}", block("kShapes[6][8]", "\n        };"))]
    vowels = re.findall(r'\{ "(\w+)", "(\w+)" \}', block("vowels[][2]", "};"))
    scaled = re.findall(r'\{ "(\w+)", "([\w ]+)" \}', block("scaled[][2]", "};"))
    root = 45 + 6 * vocal_range
    out = []                                            # each a list of (start, length, key, sounds)
    for high in (0, 1):
        for _, sounds in vowels:
            out.append([(2.4, 3.5, root + (10 if high else 3), sounds)])
    for fast in (0, 1):
        beat = 0.3 if fast else 0.45
        for _, sounds in scaled:
            out.append([(4 * beat + k * beat, beat, root + step, sounds)
                        for k, step in enumerate([0, 2, 4, 5, 7, 9, 11, 12, 11, 9, 7, 5, 4, 2, 0])])
    for turn, (up, beat) in enumerate(zip([0, 3, 5, 1, 4, 2], [0.6, 0.5, 0.7, 0.45, 0.65, 0.55])):
        for number, line in enumerate(lines):
            words, at, notes = line.split(), 4 * beat, []
            for i, word in enumerate(words):
                length = beat * (3 if i + 1 == len(words) else 1)
                notes.append((at, length, root + up + shapes[(number + turn) % 6][i % 8], word.split("=")[1].replace(".", " ")))
                at += length
            out.append(notes)
    return out


def varied(known, count, seed=1, focus=None):
    """Lines of words picked from the dictionary, each to its own wandering tune: far more joins between sounds than the
    booth's exercises have, which say the same few strings over and over. With focus (sounds, as "ih k s"), every other
    word is one that has them: for a string the voice says badly."""
    rng = np.random.default_rng(seed)
    words = sorted(w for w in known if w.isalpha() and 1 < len(w) < 10 and len(known[w]) <= 3)
    rich = [w for w in words if f" {focus} " in f" {' '.join(p for s in known[w] for p in s)} "] if focus else []
    out = []
    for _ in range(count):
        at, key, beat, notes = 0.6, int(rng.integers(58, 74)), float(rng.uniform(0.2, 0.7)), []
        said = int(rng.integers(3, 9))
        for i in range(said):
            pool = rich if rich and i % 2 else words
            word = pool[rng.integers(len(pool))]
            length = beat * len(known[word]) * float(rng.choice([0.7, 1, 1, 1.5, 2])) * (2 if i + 1 == said else 1)
            key = int(np.clip(key + rng.integers(-5, 6), 55, 79))
            notes.append({"start": at, "length": length, "key": key, "lyric": word})
            at += length + (float(rng.uniform(0.15, 0.5)) if rng.random() < 0.15 else 0)
        out.append(notes)
    return out


def main():
    """make_data.py out_folder [range]           the booth's exercises
    make_data.py out_folder varied lines [seed]   that many lines of different words
    make_data.py out_folder focus lines "ih k s"  the same, every other word having those sounds"""
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    bank = (Path.home() / "Documents/Nexgen Studio/singers/chiaki.txt").read_text("utf-8").strip()
    voice = c.Voice(bank)
    if len(sys.argv) > 2 and sys.argv[2] in ("varied", "focus"):
        known = c.cmudict([Path.home() / "Documents/Nexgen Studio/singers"])
        known.update(c.words())
        focus = sys.argv[4] if sys.argv[2] == "focus" else None
        seed = int(sys.argv[4]) if not focus and len(sys.argv) > 4 else 1
        asked = [(notes, c.pronounce(notes, known, [])) for notes in varied(known, int(sys.argv[3]), seed, focus)]
    else:
        asked = []
        for exercise in exercises(int(sys.argv[2]) if len(sys.argv) > 2 else 2):
            notes = [{"start": at, "length": length, "key": key, "lyric": "[" + sounds.lower() + "]"} for at, length, key, sounds in exercise]
            asked.append((notes, c.pronounce(notes, {}, [])))
    frames_made, count = 0, 0
    with open(out / "data.bin", "wb") as f:
        f.write(struct.pack("<4sii", b"NXVD", len(PHONES), BINS))
        for number, (notes, sounds) in enumerate(asked):
            for sung in c.phrases(c.line(notes, sounds, 0)):
                audio = voice.sing(sung)
                spans = timings(voice, sung)
                n = spans[-1][2]
                ids, where, length = np.zeros(n, np.int32), np.zeros(n, np.float32), np.zeros(n, np.float32)
                for p, a, b in spans:
                    ids[a:b] = PHONES.index(p)
                    where[a:b] = (np.arange(b - a) + 0.5) / (b - a)
                    length[a:b] = b - a
                f.write(struct.pack("<i", n))
                for column in (ids, pitch(audio, n), where, length, mel(audio, n)):
                    f.write(column.tobytes())
                if count < 4:                                   # a few kept whole, to check against
                    np.save(out / f"sample{count}.npy", audio.astype(np.float32))
                frames_made += n
                count += 1
            if (number + 1) % 30 == 0:
                f.flush()
                print(f"{number + 1} of {len(asked)}, {frames_made * HOP / RATE / 60:.1f} minutes", flush=True)
    (out / "phones.json").write_text(json.dumps(PHONES))
    print(f"done: {count} phrases, {frames_made * HOP / RATE / 60:.1f} minutes")


if __name__ == "__main__":
    main()
