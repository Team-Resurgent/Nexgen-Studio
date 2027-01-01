"""What our pitch and timing models are told about a song, the same for learning and for singing."""
import struct
import numpy as np
from make_data import PHONES, grouped

PITCH_INPUTS, TIMING_INPUTS = 7, 7


def timing_inputs(groups):
    """A column a sound: (ids, inputs [TIMING_INPUTS, n], which sounds the model is asked about)."""
    ids, rows, asked = [], [], []
    for g, (sounds, total, key) in enumerate(groups):
        following = groups[g + 1][2] if g + 1 < len(groups) else key
        for i, sound in enumerate(sounds):
            ids.append(PHONES.index(sound))
            rows.append([i == 0, i / 4, len(sounds) / 4, np.log(total) / 5, (key - 66) / 12, (following - key) / 12, sounds[0] == "SP"])
            asked.append(i > 0)                 # the first takes what the others leave
    return np.array(ids, np.int32), np.array(rows, np.float32).T.copy(), np.array(asked, np.float32)


def spans(groups, lengths):
    """(sound, first frame, end frame), from how long the model says each consonant lasts (as CHiAKi's sing() shares
    a group out)."""
    out, k, frame = [], 0, 0
    for sounds, total, _ in groups:
        cons = np.maximum(np.round(lengths[k + 1:k + len(sounds)]), 2)
        if cons.sum() > 0.6 * total:
            cons = np.maximum(np.floor(cons * 0.6 * total / cons.sum()), 1)
        for sound, d in zip(sounds, [max(1, int(total - cons.sum()))] + [int(v) for v in cons]):
            out.append((sound, frame, frame + d))
            frame += d
        k += len(sounds)
    return out


def pitch_inputs(groups, placed):
    """A column a frame: (ids, inputs [PITCH_INPUTS, n], the plain tune in semitones that the model bends)."""
    n = placed[-1][2]
    ids = np.zeros(n, np.int32)
    for sound, a, b in placed:
        ids[a:b] = PHONES.index(sound)
    rows, key, k = np.zeros((PITCH_INPUTS, n), np.float32), np.zeros(n), 0
    for g, (sounds, _, note) in enumerate(groups):
        a, b = placed[k][1], placed[k + len(sounds) - 1][2]
        k += len(sounds)
        key[a:b] = note
        rows[1, a:b] = (note - groups[max(0, g - 1)][2]) / 12
        rows[2, a:b] = (groups[min(len(groups) - 1, g + 1)][2] - note) / 12
        rows[3, a:b] = np.minimum(np.arange(b - a) / 50, 3)
        rows[4, a:b] = np.minimum(np.arange(b - a)[::-1] / 50, 3)
        rows[5, a:b] = np.log(b - a) / 5
        rows[6, a:b] = sounds[0] == "SP"
    window = np.hanning(9) / np.hanning(9).sum()
    base = np.convolve(np.pad(key, 4, mode="edge"), window, "valid")
    rows[0] = (base - 66) / 12
    return ids, rows, base


def write_header(f, inputs):
    f.write(struct.pack("<4sii", b"NXCV", len(PHONES), inputs))


def write_line(f, ids, rows, curve=None, counts=None):
    f.write(struct.pack("<i", len(ids)))
    for column in (ids, rows, curve, counts):
        if column is not None:
            f.write(np.ascontiguousarray(column).tobytes())
