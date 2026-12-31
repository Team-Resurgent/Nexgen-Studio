"""Nexgen Studio's sample songs, original ones, made by the studio's own commands.

Usage: python make_songs.py path/to/nexgen-studio.exe
Writes songs/*.nxsong beside this file.
"""
import json, subprocess, sys, tempfile
from pathlib import Path

HERE = Path(__file__).parent
SONGS = HERE / "songs"

NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]


def chord(name, octave=3):
    """"Am", "F" or "Bb" as MIDI keys: root, third, fifth."""
    minor = name.endswith("m")
    root = name[:-1] if minor else name
    step = NAMES.index(root) if root in NAMES else NAMES.index({"Bb": "A#", "Eb": "D#", "Ab": "G#"}[root])
    base = 12 * (octave + 1) + step
    return [base, base + (3 if minor else 4), base + 7]


def note(bar, beat, beats, key, velocity=0.8, lyric=None):
    n = {"bar": bar, "beat": beat, "beats": beats, "key": key, "velocity": velocity}
    if lyric:
        n["lyric"] = lyric
    return n


class Song:
    def __init__(self, name, bpm, bars):
        self.steps = [["new_song", {"name": name, "bpm": bpm, "bars": bars}]]
        self.bars = bars

    def track(self, name, kind, preset, volume=0.8, pan=0.0, effects=None):
        self.steps.append(["add_track", {"name": name, "kind": kind, "preset": preset, "volume": volume, "pan": pan}])
        if effects:
            self.effects(name, effects)

    def effects(self, name, effects):
        self.steps.append(["set_effects", {"track": name, "effects": effects}])

    def notes(self, name, notes):
        self.steps.append(["write_notes", {"track": name, "notes": notes}])

    def pattern(self, name, steps, from_bar=1, bars=None, **more):
        self.steps.append(["write_pattern", {"track": name, "steps": steps, "from_bar": from_bar,
                                             "bars": bars or self.bars - from_bar + 1, **more}])

    def draw(self, track, knob, points, effect=None):
        """Automation: (bar, value) points, straight between them."""
        what = {"track": track, "knob": knob, "points": [{"bar": bar, "value": v} for bar, v in points]}
        if effect:
            what["effect"] = effect
        self.steps.append(["set_automation", what])

    def build(self, studio, file, lufs=-14):
        SONGS.mkdir(exist_ok=True)
        self.steps.append(["set_song", {"lufs": lufs}])
        # Each track as patterns on the playlist: the drums a bar at a time, the rest in fours.
        for how, what in list(self.steps):
            if how == "add_track":
                bars = 1 if what["kind"] == "drum" else 4
                self.steps.append(["make_patterns", {"track": what["name"], "bars": bars}])
        self.steps.append(["save", {"path": str(SONGS / file)}])
        self.steps.append(["analyze", {}])
        with tempfile.TemporaryDirectory() as tmp:
            script = Path(tmp) / "script.json"
            script.write_text(json.dumps(self.steps))
            subprocess.run([studio, "--run", str(script)], check=True)


def fx(type, **knobs):
    return {"type": type, **knobs}


def neon(studio):
    """Synthwave in A minor: pads, a driving bass, plucked arpeggios and a lead."""
    s = Song("Neon Harbour", 104, 16)
    chords = ["Am", "F", "C", "G"] * 4
    s.track("Kick", "drum", "kick", 0.9)
    s.track("Snare", "drum", "snare", 0.55, effects=[fx("reverb", mix=0.35, size=0.75)])
    s.track("Hats", "drum", "hat", 0.3, 0.25)
    s.track("Bass", "synth", "bass", 0.75, effects=[fx("pump", depth=0.55, source="Kick")])
    s.track("Pad", "synth", "pad", 0.5, effects=[fx("chorus", mix=0.6), fx("reverb", mix=0.3, size=0.8), fx("pump", depth=0.4, source="Kick")])
    s.track("Arp", "synth", "pluck", 0.5, -0.3, effects=[fx("delay", mix=0.35, beats=0.75), fx("reverb", mix=0.15)])
    s.track("Lead", "synth", "lead", 0.55, 0.1, effects=[fx("delay", mix=0.28, beats=1), fx("reverb", mix=0.3, size=0.85)])
    s.pattern("Kick", "X...x...x...x...", 5)
    s.pattern("Snare", "....x.......x...", 5)
    s.pattern("Hats", "..x...x...x...xo", 3, key="C4")
    bass, pad, arp = [], [], []
    for i, name in enumerate(chords):
        bar, c = i + 1, chord(name)
        pad += [note(bar, 1, 4, k + 12, 0.6) for k in c]
        if bar > 2:
            bass += [note(bar, 1 + e * 0.5, 0.45, c[0] - 12 + (12 if e % 4 == 3 else 0), 0.85) for e in range(8)]
        order = [0, 1, 2, 1, 0, 2, 1, 2]
        arp += [note(bar, 1 + e * 0.5, 0.4, c[order[e]] + 24, 0.55 + 0.2 * (e % 2 == 0)) for e in range(8)]
    s.notes("Bass", bass)
    s.notes("Pad", pad)
    s.notes("Arp", arp)
    tune = [[(1, 1.5, "E5"), (2.5, .5, "D5"), (3, 2, "C5")], [(1, 1.5, "C5"), (2.5, .5, "D5"), (3, 2, "A4")],
            [(1, 1.5, "G4"), (2.5, .5, "C5"), (3, 1, "E5"), (4, 1, "G5")], [(1, 3, "D5"), (4, 1, "B4")],
            [(1, 1.5, "E5"), (2.5, .5, "G5"), (3, 2, "A5")], [(1, 1.5, "G5"), (2.5, .5, "F5"), (3, 2, "C5")],
            [(1, 1, "E5"), (2, 1, "G5"), (3, 2, "C6")], [(1, 2, "B5"), (3, 2, "G5")]]
    s.notes("Lead", [note(9 + i, b, d, k, 0.8) for i, bar in enumerate(tune) for b, d, k in bar])
    s.build(studio, "Neon Harbour.nxsong")


def rain(studio):
    """Slow lo-fi in F: electric piano sevenths, soft swung drums."""
    s = Song("Rain on Glass", 78, 8)
    s.track("Kick", "drum", "kick", 0.7)
    s.track("Rim", "drum", "rim", 0.35, effects=[fx("reverb", mix=0.3)])
    s.track("Hats", "drum", "hat", 0.22, -0.2)
    s.track("Sub", "synth", "sub", 0.6)
    s.track("Keys", "synth", "epiano", 0.75, effects=[fx("chorus", mix=0.5, rate=0.25), fx("reverb", mix=0.3, size=0.7), fx("filter", cutoff=3200)])
    s.track("Bell", "synth", "bell", 0.25, 0.35, effects=[fx("delay", mix=0.4, beats=0.75), fx("reverb", mix=0.35, size=0.9)])
    s.pattern("Kick", "x.........x.....", swing=0.3)
    s.pattern("Rim", "....x.......x...")
    s.pattern("Hats", "x.o.x.o.x.o.x.oo", swing=0.33)
    chords = [("F3", "A3", "C4", "E4"), ("E3", "G3", "B3", "D4"), ("D3", "F3", "A3", "C4"), ("C3", "E3", "G3", "B3")] * 2
    keys, sub = [], []
    for i, c in enumerate(chords):
        keys += [note(i + 1, 1 + j * 0.06, 2.4, k, 0.6) for j, k in enumerate(c)]
        keys += [note(i + 1, 3.5, 1.2, k, 0.4) for k in c]
        root = c[0][0] + "2"
        sub += [note(i + 1, 1, 2.5, root, 0.8), note(i + 1, 3.66, 1.2, root, 0.6)]
    s.notes("Keys", keys)
    s.notes("Sub", sub)
    s.notes("Bell", [note(b, t, 0.5, k, 0.6) for b, t, k in
                     [(2, 3, "B5"), (2, 4, "D6"), (4, 3, "G5"), (4, 3.66, "B5"), (6, 3, "D6"), (6, 4, "E6"), (8, 2, "C6"), (8, 3, "G5")]])
    s.build(studio, "Rain on Glass.nxsong", -16)


def voices(studio):
    """The built-in singers: a soprano tune over a choir, in C."""
    s = Song("Paper Lanterns", 84, 8)
    s.track("Soprano", "voice", "soprano", 0.8, effects=[fx("reverb", mix=0.35, size=0.85)])
    s.track("Choir", "voice", "choir", 0.45, effects=[fx("reverb", mix=0.45, size=0.9)])
    s.track("Low", "voice", "bass", 0.5, -0.2, effects=[fx("reverb", mix=0.25)])
    s.track("Strings", "synth", "strings", 0.35, effects=[fx("reverb", mix=0.3, size=0.8)])
    s.track("Harp", "synth", "pluck", 0.4, 0.3, effects=[fx("delay", mix=0.25, beats=0.5), fx("reverb", mix=0.3)])
    chords = ["C", "Am", "F", "G"] * 2
    choir, low, strings, harp = [], [], [], []
    for i, name in enumerate(chords):
        c = chord(name)
        choir += [note(i + 1, 1, 4, k + 12, 0.5, "oo") for k in c]
        strings += [note(i + 1, 1, 4, k, 0.5) for k in c]
        low.append(note(i + 1, 1, 3.5, c[0] - 12, 0.7, "doo"))
        harp += [note(i + 1, 1 + e * 0.5, 0.5, c[e % 3] + 12 * (1 + e // 3), 0.5) for e in range(8)]
    words = [[(1, 1, "G4", "la"), (2, 1, "C5", "lan"), (3, 2, "E5", "terns")], [(1, 2, "C5", "low"), (3, 2, "A4", "light")],
             [(1, 1, "A4", "o"), (2, 1, "C5", "ver"), (3, 2, "F5", "me")], [(1, 4, "D5", "say")],
             [(1, 1, "E5", "see"), (2, 1, "G5", "them"), (3, 2, "E5", "rise")], [(1, 2, "A5", "high"), (3, 2, "E5", "and")],
             [(1, 1, "F5", "far"), (2, 1, "E5", "a"), (3, 2, "D5", "way")], [(1, 4, "C5", "home")]]
    s.notes("Soprano", [note(i + 1, b, d, k, 0.85, w) for i, bar in enumerate(words) for b, d, k, w in bar])
    s.notes("Choir", choir)
    s.notes("Low", low)
    s.notes("Strings", strings)
    s.notes("Harp", harp)
    s.build(studio, "Paper Lanterns.nxsong", -15)


def starlings(studio):
    """The GPU sounds: a murmuration carrying the chords, a choir cloud under it, slow drums. In D minor."""
    s = Song("Starling Field", 88, 16)
    chords = ["Dm", "Bb", "F", "C"] * 2
    s.track("Flock", "swarm", "murmuration", 0.75, effects=[fx("reverb", mix=0.3, size=0.85)])
    s.track("Cloud", "cloud", "choir", 0.45, effects=[fx("chorus", mix=0.4), fx("reverb", mix=0.35, size=0.9)])
    s.track("Sub", "synth", "sub", 0.6, effects=[fx("pump", depth=0.35, source="Boom")])
    s.track("Boom", "drum", "boom", 0.6)
    s.track("Rim", "drum", "rim", 0.35, 0.2, effects=[fx("delay", mix=0.3, beats=0.75)])
    s.track("Shaker", "drum", "shaker", 0.25, -0.3)
    s.track("Bell", "synth", "bell", 0.3, 0.15, effects=[fx("delay", mix=0.35, beats=1.5), fx("reverb", mix=0.35, size=0.9)])
    flock, cloud, sub, bell = [], [], [], []
    for i, name in enumerate(chords):
        bar, c = i * 2 + 1, chord(name)
        flock += [note(bar, 1, 8, k + 12, 0.8) for k in c]
        cloud += [note(bar, 1, 8, k, 0.6) for k in c]
        if bar > 4:
            sub.append(note(bar, 1, 7.5, c[0] - 12, 0.8))
            bell += [note(bar, 3, 1.5, c[2] + 24, 0.5), note(bar + 1, 2.5, 1.5, c[1] + 24, 0.4)]
    s.notes("Flock", flock)
    s.notes("Cloud", cloud)
    s.notes("Sub", sub)
    s.notes("Bell", bell)
    s.pattern("Boom", "X.........x.....", 5)
    s.pattern("Rim", "....x.......x...", 9)
    s.pattern("Shaker", "o.x.o.x.o.x.o.xo", 9)
    # The flock gathers: loose at first, drawn into step by the middle, scattering again before the loop comes round.
    s.draw("Flock", "sync", [(1, 0.1), (9, 0.85), (13, 0.85), (17, 0.1)])
    s.draw("Flock", "wander", [(1, 0.6), (9, 0.15), (13, 0.15), (17, 0.6)])
    s.draw("Cloud", "volume", [(1, 0.25), (9, 0.5), (17, 0.25)])
    s.build(studio, "Starling Field.nxsong")


def homeward(studio):
    """A tune to hum, led by the flock: a two-bar phrase, said, moved, answered and brought home. In D minor."""
    s = Song("Homeward", 100, 16)
    chords = ["Dm", "Bb", "F", "C"] * 4
    s.track("Lead", "swarm", "lead", 0.5, effects=[fx("delay", mix=0.18, beats=0.75, feedback=0.3), fx("reverb", mix=0.2, size=0.7)])
    s.track("Pluck", "synth", "pluck", 0.4, 0.15, effects=[fx("reverb", mix=0.2, size=0.6)])
    s.track("Chords", "cloud", "warm", 0.3, effects=[fx("reverb", mix=0.3, size=0.85)])
    s.track("Bass", "synth", "bass", 0.6, effects=[fx("pump", depth=0.3, source="Kick")])
    s.track("Kick", "drum", "kick", 0.85)
    s.track("Snare", "drum", "snare", 0.5, effects=[fx("reverb", mix=0.15, size=0.5)])
    s.track("Hats", "drum", "hat", 0.25, -0.25)

    # (beat, beats, key) for each bar.
    ask = [(1, 1, "A4"), (2, 1, "D5"), (3, 0.5, "C5"), (3.5, 1.5, "A4")]
    again = [(1, 1, "A#4"), (2, 1, "D5"), (3, 0.5, "C5"), (3.5, 1.5, "A#4")]
    lift = [(1, 1, "A4"), (2, 1, "C5"), (3, 1, "F5"), (4, 0.5, "E5"), (4.5, 0.5, "D5")]
    wait = [(1, 1.5, "E5"), (2.5, 0.5, "C5"), (3, 2, "G4")]
    home = [(1, 1, "E5"), (2, 1, "C5"), (3, 2, "D5")]
    high = [(1, 2, "F5"), (3, 1, "E5"), (4, 1, "D5")]
    turn = [(1, 1.5, "D5"), (2.5, 0.5, "F5"), (3, 2, "D5")]
    fall = [(1, 2, "C5"), (3, 1, "A4"), (4, 1, "C5")]
    rest = [(1, 0.5, "D5"), (1.5, 0.5, "E5"), (2, 3, "E5")]
    end = [(1, 1, "G4"), (2, 1, "C5"), (3, 1, "E5"), (4, 1, "C#5")]
    tune = [ask, again, lift, wait,  ask, again, lift, home,  high, turn, fall, rest,  ask, again, lift, end]
    lead = [note(bar + 1, beat, beats * 0.92, key, 0.85 if beat == 1 else 0.72)
            for bar, phrase in enumerate(tune) for beat, beats, key in phrase]
    s.notes("Lead", lead)
    s.notes("Pluck", lead)

    pads, bass = [], []
    for i, name in enumerate(chords):
        bar, c = i + 1, chord(name)
        pads += [note(bar, 1, 4, k, 0.55) for k in c]
        root = c[0] - 12 if c[0] - 12 >= 34 else c[0]
        bass += [note(bar, 1, 1.4, root, 0.85), note(bar, 2.5, 0.5, root, 0.6),
                 note(bar, 3, 0.9, root + 12, 0.7), note(bar, 4, 0.9, root + 7, 0.7)]
    s.notes("Chords", pads)
    s.notes("Bass", bass)
    s.pattern("Kick", "X.......x.x.....")
    s.pattern("Snare", "....X.......X...")
    s.pattern("Hats", "x.o.x.o.x.o.x.oo")
    s.build(studio, "Homeward.nxsong")


if __name__ == "__main__":
    for make in (neon, rain, voices, starlings, homeward):
        make(sys.argv[1])
