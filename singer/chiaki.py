"""Sings one line for Nexgen Studio with the CHiAKi DiffSinger voice.

    python -P chiaki.py job.json out.wav

job.json: {"bank": folder, "cache": folder, "seconds": the loop's length,
           "notes": [{"start": s, "length": s, "key": midi, "lyric": str}, ...]}
out.wav: mono 16 bit 48 kHz, the loop's length; a phrase that runs over an end comes round.

A note's lyric is a word, a syllable ending in "-" that the next note continues, "+" (or "-") to hold the vowel
before it, or sounds in brackets: "[hh ah l]". No lyric is sung "la".

Vocal: CHiAKi (DiffSinger), https://chiaki.ch - her terms require that credit.
The bank is the user's own copy, found not bundled; its model files are run as they are and never changed.
"""
import hashlib, json, re, sys, wave as wavefile
from pathlib import Path

RATE, HOP, OUT_RATE = 44100, 512, 48000
FRAME = HOP / RATE
EN = 3                                                  # the bank's number for English
LEAD, TAIL = 0.5, 0.4
VOWELS = "aa ae ah ao aw ax ay eh er ey ih iy ow oy uh uw".split()
CONSONANTS = "b ch d dh dr dx f g hh jh k l m n ng p r s sh t th tr v w y z zh".split()
VERSION = "1"                                           # in the cache's names: change it when the singing changes


def words():
    """The words known by heart, each its syllables: [["m", "ao", "r"], ["n", "ih", "ng"]]."""
    known = {}
    for line in (Path(__file__).with_name("words.txt")).read_text("utf-8").splitlines():
        if line and not line.startswith("#"):
            word, sounds = line.split(None, 1)
            known[word] = [s.split(".") for s in sounds.split()]
    return known


def cmudict(folders):
    """The CMU pronouncing dictionary, if the user has put cmudict.dict in the singers folder or beside the bank."""
    known = {}
    for folder in folders:
        path = Path(folder) / "cmudict.dict"
        if not path.is_file():
            continue
        for line in path.read_text("utf-8", "replace").splitlines():
            parts = line.split("#")[0].split()
            if len(parts) < 2 or "(" in parts[0]:
                continue
            # An unstressed "ah" is the dull vowel of "the": she has it as "ax".
            phones = ["ax" if p == "AH0" else re.sub(r"\d", "", p).lower() for p in parts[1:]]
            known[parts[0]] = syllables(phones)
        break
    return known


def syllables(phones):
    """Sounds cut into syllables of one vowel each: the last consonant between two vowels begins the second."""
    at = [i for i, p in enumerate(phones) if p in VOWELS]
    if not at:
        return [phones]
    cut = [0] + [b - 1 if b - a > 1 else b for a, b in zip(at, at[1:])] + [len(phones)]
    return [phones[a:b] for a, b in zip(cut, cut[1:])]


def ending(word, known):
    """A known word with "s" or "ing" after it."""
    if word.endswith("ing"):
        for stem in (word[:-3], word[:-3] + "e", word[:-4]):
            if stem in known:
                return known[stem][:-1] + [known[stem][-1], ["ih", "ng"]]
    if word.endswith("s") and word[:-1] in known:
        last = known[word[:-1]][-1]
        return known[word[:-1]][:-1] + [last + ["s" if last[-1] in ("p", "t", "k", "f", "th") else "z"]]
    return None


def guess(word):
    """Letters to sounds, for a word nothing knows. Rough: brackets say it exactly."""
    w = re.sub(r"[^a-z]", "", word)
    if len(w) > 3 and w.endswith("e") and w[-2] not in "aeiouy" and w[-3] in "aeiou" and w[-4] not in "aeiou":
        long = {"a": "ey", "e": "iy", "i": "ay", "o": "ow", "u": "uw"}[w[-3]]
        return syllables(guess_letters(w[:-3]) + [long] + guess_letters(w[-2]))
    return syllables(guess_letters(w) or ["l", "aa"])


def guess_letters(w):
    pairs = {"tion": "sh ah n", "igh": "ay", "ch": "ch", "sh": "sh", "th": "th", "ph": "f", "ng": "ng", "ck": "k", "wh": "w",
             "qu": "k w", "ee": "iy", "ea": "iy", "oo": "uw", "ou": "aw", "ow": "ow", "ai": "ey", "ay": "ey", "oa": "ow",
             "oi": "oy", "oy": "oy", "ar": "aa r", "er": "er", "ir": "er", "ur": "er", "or": "ao r"}
    ones = {"a": "ae", "b": "b", "c": "k", "d": "d", "e": "eh", "f": "f", "g": "g", "h": "hh", "i": "ih", "j": "jh", "k": "k",
            "l": "l", "m": "m", "n": "n", "o": "aa", "p": "p", "q": "k", "r": "r", "s": "s", "t": "t", "u": "ah", "v": "v",
            "w": "w", "x": "k s", "y": "iy", "z": "z"}
    out, i = [], 0
    while i < len(w):
        for n in (4, 3, 2):
            if w[i:i + n] in pairs:
                out += pairs[w[i:i + n]].split()
                i += n
                break
        else:
            if i and w[i] == w[i - 1] and w[i] not in "aeiou":
                pass                                    # a doubled consonant is said once
            elif w[i] == "y" and i == 0:
                out.append("y")
            else:
                out += ones.get(w[i], "").split()
            i += 1
    return out


def parts(syllable):
    """(consonants before, vowel, consonants after)."""
    for i, p in enumerate(syllable):
        if p in VOWELS:
            return syllable[:i], p, syllable[i + 1:]
    return syllable, "ax", []


def pronounce(notes, known, guessed):
    """Each note given its syllables: [(before, vowel, after), ...], one usually, more if a long word sits on one note."""
    hold = lambda t: t in ("+", "-", "_")
    texts = [n["lyric"].strip() for n in notes]
    out = [None] * len(notes)
    i = 0
    while i < len(notes):
        text = texts[i]
        if hold(text):
            i += 1
            continue
        if text.startswith("["):
            phones = [p for p in text.strip("[]").lower().split() if p in VOWELS or p in CONSONANTS]
            out[i] = [parts(s) for s in syllables(phones or ["l", "aa"])]
            i += 1
            continue
        # The notes of one word: those joined by "-", and any that hold after them.
        span, pieces = [i], [text]
        while pieces[-1].endswith("-") and span[-1] + 1 < len(notes):
            j = span[-1] + 1
            while j < len(notes) and hold(texts[j]):
                j += 1
            if j >= len(notes) or texts[j].startswith("["):
                break
            span.append(j)
            pieces.append(texts[j])
        word = re.sub(r"[^a-z']", "", "".join(p.rstrip("-") for p in pieces).lower()) or "la"
        found = known.get(word) or ending(word, known)
        if found is None:
            found = guess(word)
            if word not in guessed:
                guessed.append(word)
        end = span[-1] + 1
        while end < len(notes) and hold(texts[end]):
            end += 1
        takers = list(range(i, end))
        # A syllable to each written piece, and to each hold while there are syllables left over.
        spare = len(found) - len(pieces)
        given = []
        for k in takers:
            if k in span:
                given.append(k)
            elif spare > 0:
                given.append(k)
                spare -= 1
        for n, k in enumerate(given[:len(found)]):
            out[k] = [parts(found[n])]
        if len(found) > len(given):
            out[given[-1]] += [parts(s) for s in found[len(given):]]
        i = end
    # Holds: the vowel before goes on, and its closing consonants wait until the last of them.
    last = None
    for k in range(len(notes)):
        if out[k] is None:
            if last is None:
                out[k] = [(["l"], "aa", [])]
            else:
                before, vowel, after = out[last][-1]
                out[last][-1] = (before, vowel, [])
                out[k] = [([], vowel, after)]
        last = k
    return out


def line(notes, sounds, seconds):
    """One note at a time, in order, long enough to be sung: (start, length, midi, (before, vowel, after))."""
    sung = []
    for n, s in zip(notes, sounds):
        length = n["length"] / len(s)
        for k, syllable in enumerate(s):
            sung.append((n["start"] + k * length, length, n["key"], syllable))
    out = []
    for start, length, key, syllable in sung:
        if out and start - out[-1][0] < 0.08:
            continue                                    # too close on the last one's heels: one voice can't
        if out:
            a = out[-1]
            out[-1] = (a[0], min(a[1], start - a[0]), a[2], a[3])
        out.append((start, max(length, 0.08), key, syllable))
    return out


def phrases(sung):
    """Cut at rests, and anywhere once long, so a change re-sings only its own phrase."""
    out = []
    for note in sung:
        if out:
            end = out[-1][-1][0] + out[-1][-1][1]
            if note[0] - end < 0.6 and note[0] - out[-1][0][0] < 12:
                out[-1].append(note)
                continue
        out.append([note])
    return out


class Voice:
    def __init__(self, bank):
        import numpy as np
        try:
            import onnxruntime as ort
        except ImportError as e:
            sys.exit(f"Python needs numpy, scipy and onnxruntime to sing ({e})")
        self.np, self.bank = np, Path(bank)

        def session(path):                              # DirectML fails in the acoustic model
            return ort.InferenceSession(str(self.bank / path), providers=["CPUExecutionProvider"])

        self.phonemes = json.loads((self.bank / "files/phonemes.json").read_text("utf-8"))
        self.ling_dur, self.dur = session("files/linguistic-dur.onnx"), session("files/dur.onnx")
        self.ling_pitch, self.pitch = session("files/linguistic-pitch.onnx"), session("files/pitch.onnx")
        self.ling_var, self.var = session("files/linguistic-variance.onnx"), session("files/variance.onnx")
        self.acoustic = session("files/acoustic.onnx")
        self.vocoder = session(str(next((self.bank / "dsvocoder").glob("*.onnx")).relative_to(self.bank)))
        self.spk = {d: np.fromfile(self.bank / d / "embeds/chiaki.emb", np.float32) for d in ("", "dsdur", "dspitch", "dsvariance")}

    def speaker(self, part, n):
        return self.np.repeat(self.spk[part][None, None, :], n, 1)

    def sing(self, notes):
        """notes: [(start s, length s, midi, (before, vowel, after)), ...] -> audio that begins LEAD before the first."""
        np = self.np
        run = lambda model, **feeds: model.run(None, feeds)
        t0 = notes[0][0] - LEAD
        at = lambda s: int(round((s - t0) / FRAME))
        # Groups, each beginning with the thing that lands on a beat: a vowel (or a silence).
        groups = [(["SP"] + notes[0][3][0], at(notes[0][0]), notes[0][2])]
        for i, (start, length, key, (_, vowel, after)) in enumerate(notes):
            nxt = notes[i + 1] if i + 1 < len(notes) else None
            body = [vowel] + after
            onset = nxt[3][0] if nxt else []
            end = at(start + length)
            if nxt and at(nxt[0]) - end < 8:            # joined to the next syllable
                groups.append((body + onset, at(nxt[0]) - at(start), key))
            else:
                groups.append((body, end - at(start), key))
                rest = (at(nxt[0]) - end) if nxt else int(TAIL / FRAME)
                groups.append((["SP"] + onset, rest, nxt[2] if nxt else key))
        # A short note cannot hold all its consonants.
        groups = [(g[:max(1, total // 2)], max(total, 2), key) for g, total, key in groups]
        phones = [p for g, _, _ in groups for p in g]
        ids = lambda p: self.phonemes[p] if p in self.phonemes else self.phonemes["en/" + p]
        tokens = np.array([[ids(p) for p in phones]], np.int64)
        langs = np.array([[0 if p in ("SP", "AP") else EN for p in phones]], np.int64)
        word_div = np.array([[len(g) for g, _, _ in groups]], np.int64)
        word_dur = np.array([[d for _, d, _ in groups]], np.int64)
        midi = np.array([[round(k) for g, _, k in groups for _ in g]], np.int64)

        enc, mask = run(self.ling_dur, tokens=tokens, languages=langs, word_div=word_div, word_dur=word_dur)
        said = run(self.dur, encoder_out=enc, x_masks=mask, ph_midi=midi, spk_embed=self.speaker("dsdur", len(phones)))[0][0]
        dur, i = [], 0
        for g, total, _ in groups:
            # Consonants keep the length the model gives them; the vowel or silence takes what is left.
            cons = np.maximum(np.round(said[i + 1:i + len(g)]), 2)
            if cons.sum() > 0.6 * total:
                cons = np.maximum(np.floor(cons * 0.6 * total / cons.sum()), 1)
            dur += [max(1, int(total - cons.sum()))] + [int(c) for c in cons]
            i += len(g)
        ph_dur = np.array([dur], np.int64)
        n = int(ph_dur.sum())
        word_dur = np.array([[sum(dur[a:a + len(g)]) for a, (g, _, _) in
                              zip(np.cumsum([0] + [len(g) for g, _, _ in groups[:-1]]), groups)]], np.int64)

        note_midi = np.array([[k for _, _, k in groups]], np.float32)
        steps = lambda v: np.array(v, np.int64)
        enc, _ = run(self.ling_pitch, tokens=tokens, languages=langs, ph_dur=ph_dur)
        start = np.repeat(note_midi[0], word_dur[0]).astype(np.float32)[None]
        pitch = run(self.pitch, encoder_out=enc, ph_dur=ph_dur, note_midi=note_midi, note_dur=word_dur, pitch=start,
                    expr=np.ones((1, n), np.float32), retake=np.ones((1, n), bool),
                    spk_embed=self.speaker("dspitch", n), steps=steps(10))[0].astype(np.float32)

        enc, _ = run(self.ling_var, tokens=tokens, languages=langs, ph_dur=ph_dur)
        zero = np.zeros((1, n), np.float32)
        breath, tension = run(self.var, encoder_out=enc, ph_dur=ph_dur, pitch=pitch, breathiness=zero, tension=zero,
                              retake=np.ones((1, n, 2), bool), spk_embed=self.speaker("dsvariance", n), steps=steps(20))

        f0 = (440 * 2 ** ((pitch - 69) / 12)).astype(np.float32)
        mel = run(self.acoustic, tokens=tokens, languages=langs, durations=ph_dur, f0=f0,
                  tension=tension.astype(np.float32),
                  breathiness=(breath - 6).astype(np.float32),                 # less air: a clear voice, not a hush
                  gender=zero, velocity=np.ones((1, n), np.float32), spk_embed=self.speaker("", n),
                  depth=np.array(0.3, np.float32), steps=steps(20))[0]
        return run(self.vocoder, mel=mel, f0=f0)[0].reshape(-1)


def main():
    job = json.loads(Path(sys.argv[1]).read_text("utf-8"))
    bank = Path(job["bank"])
    if not (bank / "files/acoustic.onnx").is_file():
        sys.exit(f"there is no CHiAKi voicebank in {bank}")
    try:
        import numpy as np
        from scipy import signal
    except ImportError as e:
        sys.exit(f"Python needs numpy, scipy and onnxruntime to sing ({e})")

    notes = sorted(job["notes"], key=lambda n: (n["start"], -n["key"]))
    known = cmudict([job.get("dictionary", bank.parent), bank.parent, bank, Path(__file__).parent])
    known.update(words())
    guessed = []
    sung = line(notes, pronounce(notes, known, guessed), job["seconds"])

    total = max(1, int(round(job["seconds"] * OUT_RATE)))
    out = np.zeros(total, np.float64)
    cache = Path(job["cache"])
    cache.mkdir(parents=True, exist_ok=True)
    voice = None
    for phrase in phrases(sung):
        first = phrase[0][0]
        relative = [(round(s - first, 4), round(length, 4), key, syllable) for s, length, key, syllable in phrase]
        name = hashlib.sha1(json.dumps([VERSION, str(bank), relative]).encode()).hexdigest()
        kept = cache / (name + ".npy")
        if kept.is_file():
            audio = np.load(kept)
        else:
            voice = voice or Voice(bank)
            audio = signal.resample_poly(voice.sing(relative), 160, 147).astype(np.float32)
            np.save(kept, audio)
        start = int(round((first - LEAD) * OUT_RATE))
        np.add.at(out, np.arange(start, start + len(audio)) % total, audio)

    peak = float(np.abs(out).max())
    if peak > 0:
        out *= 0.6 / peak
    with wavefile.open(sys.argv[2], "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(OUT_RATE)
        w.writeframes(np.round(out * 32767).astype(np.int16).tobytes())
    if guessed:
        print("sounded out by guess (put sounds in brackets if wrong): " + ", ".join(guessed[:12]))


if __name__ == "__main__":
    main()
