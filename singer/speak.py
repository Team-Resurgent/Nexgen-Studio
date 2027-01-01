"""A spoken sentence, sung: each syllable found, held for its note and moved onto its pitch. Your own voice, no model.

    python -P speak.py spoken.wav "the morning light is on the hill" out.wav

spoken.wav (or m4a, mp3 and so on, with ffmpeg): the sentence, said once, clearly, in a quiet room. out.wav: mono 48 kHz, sung to the opening of Homeward
(100 beats a minute, starting on the first beat), in the octave nearest the speaker's own voice.
"""
import subprocess, sys, tempfile, wave
from pathlib import Path
import numpy as np

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "train"))
import chiaki                                       # pronunciations, and a singing to line speech up against
import make_data

R, HOP = 48000, 240
BEAT = 0.6
# Homeward's first four bars: (bar, beat, beats, MIDI key).
TUNE = [(0, 0, 1, 69), (0, 1, 1, 74), (0, 2, .5, 72), (0, 2.5, 1.5, 69),
        (1, 0, 1, 70), (1, 1, 1, 74), (1, 2, .5, 72), (1, 2.5, 1.5, 70),
        (2, 0, 1, 69), (2, 1, 1, 72), (2, 2, 1, 77), (2, 3, .5, 76), (2, 3.5, .5, 74),
        (3, 0, 1.5, 76), (3, 1.5, .5, 72), (3, 2, 2, 67)]


def read(path):
    if not str(path).lower().endswith(".wav"):      # a phone's or Sound Recorder's: ffmpeg makes it one
        made = Path(tempfile.mkdtemp()) / "spoken.wav"
        subprocess.run(["ffmpeg", "-loglevel", "error", "-i", str(path), "-ac", "1", "-ar", str(R), str(made)], check=True)
        path = made
    with wave.open(str(path), "rb") as w:
        x = np.frombuffer(w.readframes(w.getnframes()), np.int16).astype(np.float64) / 32768
        x = x.reshape(-1, w.getnchannels()).mean(1)
        rate = w.getframerate()
    if rate != R:
        x = np.interp(np.arange(int(len(x) * R / rate)) * rate / R, np.arange(len(x)), x)
    return x / max(1e-6, np.abs(x).max()) * 0.8


def periods(x):
    """The period in samples every HOP frames; 0 where not voiced."""
    lo, hi, n = R // 600, R // 60, 1536
    out = np.zeros(len(x) // HOP + 1)
    pad = np.concatenate([np.zeros(n // 2), x, np.zeros(n + hi)])
    for k in range(len(out)):
        a = pad[k * HOP:k * HOP + n + hi]
        w = a[:n]
        e = w @ w
        if e < n * 2e-5:
            continue
        cross = np.fft.irfft(np.fft.rfft(a, 8192) * np.conj(np.fft.rfft(w, 8192)))[:hi + 1]
        sq = np.concatenate([[0], np.cumsum(a * a)])
        d = e + (sq[n:n + hi + 1] - sq[:hi + 1]) - 2 * cross
        norm = d[1:] * np.arange(1, hi + 1) / np.maximum(np.cumsum(d[1:]), 1e-12)
        for lag in range(lo, hi - 1):
            if norm[lag - 1] < 0.3:
                while lag + 1 < hi and norm[lag] < norm[lag - 1]:
                    lag += 1
                out[k] = lag
                break
    return out


def features(x, keep=None):
    """What each 512 frames at 44.1 kHz sound like: 12 cepstra and their slopes, each against its own average."""
    frames = len(x) // make_data.HOP
    m = make_data.mel(x, frames)
    bins = m.shape[1]
    basis = np.cos(np.pi * np.outer(np.arange(1, 13), np.arange(bins) + 0.5) / bins)
    c = m @ basis.T
    if keep is not None:
        m, c = m[keep[:frames]], c[keep[:frames]]
    c = (c - c.mean(0)) / (c.std(0) + 1e-6)
    loud = m.mean(1, keepdims=True)
    loud = 3 * (loud - loud.mean()) / (loud.std() + 1e-6)
    return np.hstack([c, np.gradient(c, axis=0) * 2, loud])


def aligned(x, sounds, voice):
    """(start, vowel start, vowel end, end) in seconds for each syllable of sounds."""
    notes = [(0.5 + i * 0.32, 0.32, 62, chiaki.parts(y)) for i, y in enumerate(sounds)]
    model, spans = voice.sing(notes), make_data.timings(voice, notes)
    # Which syllable each sound is: those before a vowel are its own opening.
    marks, i, f = [], 0, 0
    for n, (_, _, _, (before, _, after)) in enumerate(notes):
        here = []
        for want in len(before) * ["on"] + ["vowel"] + len(after) * ["after"]:
            while spans[f][0] == "SP":
                f += 1
            here.append((want, spans[f][1], spans[f][2]))
            f += 1
        v = next(h for h in here if h[0] == "vowel")
        marks.append((here[0][1], v[1], v[2], here[-1][2]))
    t = np.arange(int(len(x) * 44100 / R)) * R / 44100
    spoken = np.interp(t, np.arange(len(x)), x)
    # Pauses are taken out before lining up: the singing has none, and they pull the cuts apart.
    count = len(spoken) // 512
    level = 10 * np.log10(np.array([np.mean(spoken[k * 512:(k + 1) * 512] ** 2) for k in range(count)]) + 1e-12)
    keep = level > level.max() - 36
    voiced_at = np.nonzero(keep)[0]
    first, last = marks[0][0], marks[-1][3]
    ref = model[first * 512:last * 512]
    a, b = features(ref), features(spoken, keep)
    cost = np.sqrt(((a[:, None, :] - b[None, :, :]) ** 2).sum(2))
    total = np.full((len(a) + 1, len(b) + 1), np.inf)
    total[0, 0] = 0
    for i in range(1, len(a) + 1):
        for j in range(1, len(b) + 1):
            total[i, j] = cost[i - 1, j - 1] + min(total[i - 1, j - 1], total[i - 1, j] + 0.2, total[i, j - 1] + 0.2)
    at = [0.0] * (len(a) + 1)
    i, j = len(a), len(b)
    at[i] = j
    while i > 0 and j > 0:
        k = int(np.argmin([total[i - 1, j - 1], total[i - 1, j], total[i, j - 1]]))
        i, j = i - (k != 2), j - (k != 1)
        at[i] = j
    def secs(frame):
        j = int(at[max(0, min(len(a), frame - first))])
        return (voiced_at[min(j, len(voiced_at) - 1)] + (j >= len(voiced_at))) * 512 / 44100
    return [tuple(secs(v) for v in m) for m in marks]


def levels(x):
    """How loud each HOP is, in dB."""
    padded = np.pad(x * x, (480, 960))
    return np.array([10 * np.log10(padded[k * HOP:k * HOP + 960].mean() + 1e-12) for k in range(len(x) // HOP + 1)])


def hissing(x):
    """How much of each HOP is high up: most of an "s" or "z", little of a vowel."""
    padded = np.pad(x, (480, 960))
    out = np.zeros(len(x) // HOP + 1)
    for k in range(len(out)):
        power = np.abs(np.fft.rfft(padded[k * HOP:k * HOP + 960] * np.hanning(960))) ** 2
        out[k] = power[80:].sum() / (power.sum() + 1e-12)      # from 4 kHz up
    return out


HISSED = ("s", "z", "sh", "zh", "f", "th", "ch", "jh")


def tidied(spans, sounds, loud, hiss):
    """The cuts made to fit the speech: each vowel the longest loud stretch near where it was put, so that a pause or
    another word's consonant is never taken for it."""
    out = []
    for (a, v0, v1, b), sound in zip(spans, sounds):
        opening, _, closing = chiaki.parts(sound)
        lo = int(v0 * 200)
        hi = min(len(loud), max(int(b * 200) + 12, lo + 4))
        heard = loud > loud.max() - 36
        while lo < len(loud) - 4 and not heard[lo]:
            lo += 1
        pause = next((k for k in range(lo, hi) if not heard[k:k + 30].any()), None)     # 150 ms of nothing
        if pause is not None:
            hi = max(pause, lo + 4)
            b = min(b, hi / 200)
        v0, v1 = max(v0, lo / 200), max(v1, lo / 200 + 0.03)
        over = (loud[lo:hi] > loud[lo:hi].max() - 15) & (hiss[lo:hi] < 0.25)
        best, run = (0, 0), 0
        for k, yes in enumerate(over):
            run = run + 1 if yes else 0
            if run > best[1] - best[0]:
                best = (k + 1 - run, k + 1)
        first, last = (lo + best[0]) / 200, (lo + best[1]) / 200
        if best[1] == 0:
            first, last = v0, v1
        hissed = bool(closing) and closing[0] in HISSED
        if not hissed and v1 - first >= 0.04:         # an "n" or "l" after it is as loud: stop where it was cut
            last = min(last, v1)
        end = max(b, last)
        if hissed:                                    # all of the hiss belongs to this syllable
            k = int(last * 200)
            while k < len(loud) - 1 and k < int(last * 200) + 60 and (hiss[k] > 0.1 or k < int(last * 200) + 4) and loud[k] > loud.max() - 36:
                k += 1
            end = k / 200
        first = max(first, out[-1][3]) if out and out[-1][3] > first else first
        begins = min(a, first) if opening else first
        if out:                                       # never back into the one before
            begins = max(begins, min(out[-1][3], first))
        out.append([begins, first, max(last, first + 0.03), max(end, first + 0.03)])
    for one, next_ in zip(out, out[1:]):
        one[3] = max(one[2], min(one[3], next_[0]))
    return [tuple(m) for m in out]


def stretches(loud, words):
    """A stretch of sound for each word, in seconds, going by the pauses; None if it was said too much in one."""
    on = (loud > loud.max() - 36).astype(int)
    edges = np.flatnonzero(np.diff(np.r_[0, on, 0]))
    found = [[a / 200, b / 200] for a, b in zip(edges[::2], edges[1::2]) if b - a > 5]
    if len(found) < words:
        return None
    while len(found) > words:                       # a "t" let go late, say: the nearest two are one word
        k = int(np.argmin([found[i + 1][0] - found[i][1] for i in range(len(found) - 1)]))
        found[k:k + 2] = [[found[k][0], found[k + 1][1]]]
    return found


def cuts(x, loud, words, voice):
    """(start, vowel start, vowel end, end) for every syllable of words, each a list of syllables."""
    sounds = [y for word in words for y in word]
    hiss = hissing(x)
    apart = stretches(loud, len(words))
    if apart is None:
        return tidied(aligned(x, sounds, voice), sounds, loud, hiss)
    spans = []
    for word, (a, b) in zip(words, apart):
        if len(word) == 1:
            spans.append((a, a, b, b))
        else:
            lo = max(0, int((a - 0.02) * R))
            inside = aligned(x[lo:int((b + 0.02) * R)], word, voice)
            spans += [tuple(min(b, max(a, v + lo / R)) for v in m) for m in inside]
    return tidied(spans, sounds, loud, hiss)


def main():
    spoken, words, out_path = sys.argv[1], sys.argv[2], sys.argv[3]
    known = chiaki.cmudict([Path.home() / "Documents/Nexgen Studio/singers"])
    known.update(chiaki.words())
    said = []                                       # each word's syllables
    for word in words.lower().split():
        word = "".join(ch for ch in word if ch.isalpha() or ch == "'")
        said.append(known.get(word) or chiaki.ending(word, known) or chiaki.guess(word))
    sounds = [y for word in said for y in word]
    count = len(sounds)
    x = read(spoken)
    per = periods(x)
    voice = chiaki.Voice((Path.home() / "Documents/Nexgen Studio/singers/chiaki.txt").read_text("utf-8").strip())
    loud = levels(x)
    spans = cuts(x, loud, said, voice)
    spoke = R / np.median(per[per > 0])
    notes = [(TUNE[i % len(TUNE)][0] + 4 * (i // len(TUNE)), *TUNE[i % len(TUNE)][1:]) for i in range(count)]
    middle = 69 + 12 * np.log2(spoke / 440)
    octave = 12 * round((middle + 3 - np.median([n[3] for n in notes])) / 12)   # a singer sits a little above speech
    starts = [(bar * 4 + beat) * BEAT + 0.3 for bar, beat, _, _ in notes]

    # The spoken words' shape, frame by frame, as the vocoder hears it.
    rate, hop = 44100, make_data.HOP
    low = np.interp(np.arange(int(len(x) * rate / R)) * R / rate, np.arange(len(x)), x)
    shape = make_data.mel(low, len(low) // hop)
    frames = int((starts[-1] + notes[-1][2] * BEAT + 0.8) * rate / hop)
    now = np.arange(frames) * hop / rate
    source = np.full(frames, -1.0)                  # which spoken second each sung frame is; under 0, silence

    def place(at, length, a, b, curve=None):
        here = (now >= at) & (now < at + length)
        u = (now[here] - at) / max(length, 1e-3)
        source[here] = a + (b - a) * (u if curve is None else curve(u, length))

    for i, ((a, v0, v1, b), (_, _, beats, key)) in enumerate(zip(spans, notes)):
        onset, coda = v0 - a, b - v1
        room = beats * BEAT
        if i + 1 < count:                           # the next one's opening consonants come before its beat
            room = min(room, starts[i + 1] - starts[i] - (spans[i + 1][1] - spans[i + 1][0]))
        hold = max(0.08, room - coda)
        glides = sounds[i] and any(v in sounds[i] for v in ("ay", "aw", "oy", "ey", "ow"))

        # Only the steadiest moment of the vowel is held. The way into it and out of it go at the speed they were
        # said: drawn out, those changes sound strange.
        def steady(lo, hi):
            f0_, f1_ = int(lo * rate / hop), max(int(lo * rate / hop) + 1, int(hi * rate / hop))
            part = shape[f0_:f1_ + 1]
            change = np.abs(np.diff(part, axis=0)).mean(1)
            change = np.convolve(np.pad(change, 2, mode="edge"), np.ones(5) / 5, "valid") if len(change) > 1 else change
            if not len(change):
                return (lo + hi) / 2
            loud = part[:-1].max(1)
            change = np.where(loud > loud.max() - 1.0, change, np.inf)    # not a quiet edge
            return (f0_ + int(np.argmin(change))) * hop / rate

        def held(u, length, a=v0, b=v1, glides=glides):
            said_for = b - a
            if length <= said_for * 1.15:
                return u
            span = b - a
            centre = steady(a + 0.2 * span, a + (0.5 if glides else 0.8) * span)
            into = max(0.0, centre - 0.01 - a)
            # A two-part vowel keeps its turn to the second sound, for the end.
            out_of = min(0.18, 0.4 * length, b - centre) if glides else min(0.06, max(0.0, b - centre - 0.01))
            turn = (centre + 0.01, b) if out_of > 0 else (centre + 0.01, centre + 0.01)
            t = u * length
            when = np.interp(t, [0, into, length - out_of, length], [a, centre - 0.01, centre + 0.01, centre + 0.01])
            end = t > length - out_of
            when[end] = np.interp(t[end], [length - out_of, length], turn)
            return (when - a) / said_for

        place(starts[i] - onset, onset, a, v0)
        place(starts[i], hold, v0, v1, held)
        place(starts[i] + hold, coda, v1, b)

    # Time in the speech only ever goes on: a step back is heard as a stutter.
    spoken_at = source[source >= 0]
    assert np.all(np.diff(spoken_at) > -0.012), "the timing runs backwards"
    said = np.arange(len(shape)) * hop / rate
    mel = np.stack([np.interp(source, said, shape[:, k]) for k in range(shape.shape[1])], 1)
    # Pauses and the room behind the words are left silent: given a pitch, the vocoder makes a buzz of them.
    gate = np.clip((np.interp(source, np.arange(len(loud)) / 200, loud) - (loud.max() - 36)) / 6 + 1, 0, 1)
    mel = np.log(1e-5) + (mel - np.log(1e-5)) * gate[:, None] ** 0.25
    mel[(source < 0) | (gate <= 0)] = np.log(1e-5)

    # The tune: each note's pitch from a little before its beat, slid into, with vibrato once it is long.
    key = np.full(frames, notes[0][3] + octave, np.float64)
    for i, (_, _, _, k) in enumerate(notes):
        key[now >= starts[i] - 0.05] = k + octave
    key = np.convolve(np.pad(key, 4, mode="edge"), np.hanning(9) / np.hanning(9).sum(), "valid")
    for i, (_, _, beats, _) in enumerate(notes):
        here = (now >= starts[i] + 0.25) & (now < starts[i] + beats * BEAT)
        t = now[here] - starts[i] - 0.25
        key[here] += 0.25 * np.sin(2 * np.pi * 5.5 * t) * np.minimum(1, t * 4)
    f0 = 440 * 2 ** ((key - 69) / 12)

    out = voice.vocoder.run(None, dict(mel=mel[None].astype(np.float32), f0=f0[None].astype(np.float32)))[0].reshape(-1)
    out = np.interp(np.arange(int(len(out) * R / rate)) * rate / R, np.arange(len(out)), out)
    out *= 0.7 / max(1e-6, np.abs(out).max())
    with wave.open(out_path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(R)
        w.writeframes(np.round(out * 32767).astype(np.int16).tobytes())
    got = periods(out)
    near = []
    for i, (_, _, beats, k) in enumerate(notes):
        at = int((starts[i] + beats * BEAT * 0.3) * R) // HOP
        if got[at] > 0:
            near.append(abs(69 + 12 * np.log2(R / got[at] / 440) - k - octave))
    print(f"{count} syllables; spoken at {spoke:.0f} Hz, sung {octave // 12:+d} octaves; {sum(n < 0.7 for n in near)} of {len(near)} notes on pitch")


if __name__ == "__main__":
    main()
