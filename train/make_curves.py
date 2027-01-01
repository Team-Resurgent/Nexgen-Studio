"""Has CHiAKi's timing and pitch models sing lines of different words, and saves what they did, for ours to learn.
No sound is made, so it is many times quicker than make_data.py.

    python -P -B train/make_curves.py out_folder lines [seed]

Source: CHiAKi (DiffSinger), https://chiaki.ch - a model trained on this is for research and non-commercial use, says
it came from CHiAKi, and is not named CHiAKi.
"""
import sys
from pathlib import Path
import numpy as np

sys.dont_write_bytecode = True
here = Path(__file__).resolve().parent
sys.path[:0] = [str(here), str(here.parent / "singer")]
import chiaki as c
import curves
from make_data import BINS, grouped, timings, varied


class Skip:
    """Stands where one of her models would run that isn't needed here, and keeps what it was given."""
    def __init__(self, answer):
        self.answer, self.given = answer, {}

    def run(self, _, feed):
        self.given = feed
        return self.answer(feed)


def main():
    out, count, seed = Path(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3]) if len(sys.argv) > 3 else 1
    out.mkdir(parents=True, exist_ok=True)
    voice = c.Voice((Path.home() / "Documents/Nexgen Studio/singers/chiaki.txt").read_text("utf-8").strip())
    frames = lambda feed: feed["f0"].shape[1]
    voice.var = Skip(lambda feed: [np.zeros((1, feed["pitch"].shape[1]), np.float32)] * 2)
    voice.ling_var = Skip(lambda feed: [None, None])
    voice.acoustic = Skip(lambda feed: [np.zeros((1, frames(feed), BINS), np.float32)])
    voice.vocoder = Skip(lambda feed: [np.zeros(1, np.float32)])
    known = c.cmudict([Path.home() / "Documents/Nexgen Studio/singers"])
    known.update(c.words())
    with open(out / "pitch.bin", "wb") as pitch, open(out / "timing.bin", "wb") as timing:
        curves.write_header(pitch, curves.PITCH_INPUTS)
        curves.write_header(timing, curves.TIMING_INPUTS)
        for number, notes in enumerate(varied(known, count, seed)):
            for sung in c.phrases(c.line(notes, c.pronounce(notes, known, []), 0)):
                voice.sing(sung)
                f0 = voice.vocoder.given["f0"].reshape(-1)
                groups, placed = grouped(sung), timings(voice, sung)
                ids, rows, asked = curves.timing_inputs(groups)
                long = np.array([b - a for _, a, b in placed], np.float32)
                curves.write_line(timing, ids, rows, np.log(long), asked)
                ids, rows, base = curves.pitch_inputs(groups, placed)
                bend = np.clip(69 + 12 * np.log2(f0 / 440) - base, -6, 6).astype(np.float32)
                curves.write_line(pitch, ids, rows, bend, np.ones(len(ids), np.float32))
            if (number + 1) % 100 == 0:
                pitch.flush()
                timing.flush()
                print(f"{number + 1} of {count}", flush=True)
    print("done")


if __name__ == "__main__":
    main()
