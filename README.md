# Nexgen Studio

<img src="res/nexgen-studio.png" width="128" alt="Nexgen Studio's icon">

A music studio on the Nexgen engine, for tracks that loop cleanly as Ogg. Windows only for now.

```
git clone https://github.com/Team-Resurgent/Nexgen-Studio.git
cd Nexgen-Studio
git submodule update --init external/NexgenRedux
git -C external/NexgenRedux submodule update --init engine/third_party NexgenRedux-Media
cmake --preset windows
cmake --build build/windows --config Release --target nexgen-studio
build/windows/studio/Release/nexgen-studio.exe
ctest --test-dir build/windows -C Release -R studio
```

The program, its `media`, `songs` and `singer` folders go together. The engine is
[NexgenRedux](https://github.com/Team-Resurgent/NexgenRedux), as a submodule; `override/audio` holds the module player
with what the studio adds to it, built in place of the engine's.

## What it does

- **Opens** MOD, XM, S3M, IT and MIDI (with a SoundFont if you like). A module's effects become per-note curves, so it
  sounds as the engine plays it. Songs are saved as `.nxsong`, never back as what they came from.
- **Makes sound** with built-in synths, drums, and formant singers (soprano, alto, tenor, bass, child, choir, robot,
  whisper), from samples and SoundFont instruments, from the microphone or a WAV, with auto-tune, and with two synths
  run on the graphics card. See below.
- **Writes** in a channel rack (sixteen steps a bar), a piano roll (notes, velocities, lyrics) and a playlist of
  patterns, with undo and redo. See below.
- **Mixes** with volume, pan, mute and solo per track, and filter (with sweep), drive, chorus, flanger, delay, reverb,
  EQ, compressor, pump (on the beat, or ducking to another track), phaser, crush and wobble on each track and the master.
- **Automates** volume, pan, effect knobs and swarm knobs along the song.
- **Exports** the loop as `.ogg` or `.wav`: rendered twice and the second kept, so tails carry over the seam, at the
  loudness asked for (BS.1770).

**Samples...** opens the sample songs (`make_songs.py` makes them). Space plays and stops; Ctrl+S saves, Ctrl+Z undoes,
Ctrl+Y redoes.

## The window

The channel rack is top left, the playlist or piano roll beside it, the mixer below and the chosen track's sound and
effects on the right. Rack, Mixer and Effects along the top hide those.

- **Channel rack.** Click a step to put a hit there, again to take it off. `+ Synth`, `+ Drum` and `+ Voice` add a
  channel with a one-bar pattern all along the song, so what you click plays at once. `+ Pad` and `+ Flock` add the
  graphics card synths, in four-bar patterns.
- **Sounds.** `<` and `>` at the top of the effects panel step through a channel's presets. **SoundFont...** picks an
  `.sf2`; after that **Use SoundFont** gives the channel an instrument from it and `<` `>` step through them.
- **Automation.** The `~` beside volume, pan or a knob opens its line under the playlist. Click adds a point, drag moves
  it, right-click removes it; **Clear** drops the line.
- **Dropping files** on the window: a `.wav` or `.ogg` becomes a track at the playhead, an `.sf2` is taken up as the
  SoundFont, anything else is opened.
- **Playlist.** Click empty space to place the track's chosen pattern, drag a clip to move it, right-click to remove it.
  A track of plain notes can be cut into patterns with **Make patterns**. A recording is a block to drag.
- **Piano roll.** Click to add a note, drag to draw it longer; drag a note to move it, its right end to resize it;
  right-drag to erase. Ctrl+drag boxes notes, Shift+click adds one to the choice. Ctrl+A, C, V, D choose all, copy,
  paste, repeat; Ctrl+Q snaps starts; Backspace removes; arrows move (Shift: an octave). The wheel scrolls, Shift+wheel
  goes along, Ctrl+wheel zooms, the middle button drags the view. Drag in the strip below for velocity. For a singer,
  **Lyrics** then click a note and type; Tab or Space goes to the next.
- **Mixer.** Faders, pan (right-click centres it), mute and solo. The master's fader is the loudness it exports at.

## The graphics card synths

Both run as D3D11 compute shaders on the studio's own device, and on the processor where there is no such card.

- **Pad clouds** (warm, strings, choir, glass, air, metal) add thousands of partials into long wavetables that loop
  without a seam, then play them as samples. A preset is made once, when first chosen.
- **Murmuration** (presets murmuration, drift, locked, storm, vowels, and lead for tunes) is 4096 sine voices flying as a flock. Each keeps a
  harmonic and follows one of the sounding notes, so a chord change is the flock swooping to its new places. The knobs:
  `pull` to the note, `wander` off it, `flock` (moving as neighbours do), `sync` (phases locking, hiss to tone) and
  `spread` across the stereo. In the window a flock is **live**: a thread of its own flies it as it plays, 85 ms ahead,
  so a turned knob or a moved note is heard at once (about a fifth of a second with the sound device's own delay).
  An export flies the whole line beforehand, the same way every time for the same song; it is the same flock as the live
  one and sounds like it, but not wave for wave. With no card that will, the window plays that line too.
- **The flock view** (**Flock** along the top) shows the voices in the air: across the speakers from left to right, up in
  pitch. Drag to gather them to the pointer, right-drag to drive them off, wheel to change how far the pointer reaches;
  let go and they fly back. While the song is stopped, touching sounds the chord at the playhead (dry, without the
  channel's effects). **Record touches** keeps what you do while the song plays: it is saved in the song, plays back (a ring shows where
  the finger was, and a strip along the flock's row in the playlist) and is exported. Dragging again over a part records
  over it, Ctrl+Z takes back the last drag, **Clear** removes the lot. Touches made while stopped, or with recording off,
  are only heard.

## The voice booth

**Voice booth** along the top is for recording a singer, so that a voice can be learned from them. It asks for 330 short
things: held vowels, scales, and lines with every sound of English in them, sung again in other keys and speeds, about
half an hour of singing in all. Name the voice, say where it sits, and confirm it is your own or the singer has agreed in
writing. Space records and stops; four clicks count you in. A good take is kept at once; one that clipped, was faint, noisy
or off the notes is said so and kept only if you choose.

Takes are kept in `Documents\Nexgen Studio\voices\<name>\takes` (or under `NEXGEN_STUDIO_VOICES`): a 48 kHz mono WAV
each, beside a `.json` saying which syllables and sounds (ARPAbet) were asked for and when. The times are as asked, not yet
as sung. **Learning a voice from them is not built yet.**

Pick the **Microphone** at the top; the bar beside it moves when that one hears you. The choice is kept, and Record uses it too. The four clicks give you the first
note, **Give me the note** plays it again, a click on any note plays that one, and while you sing it says whether to
go higher or lower. **Play it tuned** plays your take moved onto the notes and brought up to a normal level; the take
that is kept stays as you sang it.

## For an AI

`nexgen-studio --mcp` is an MCP server, and `skill/SKILL.md` a skill that says how to use it. For Claude Code:

```
claude mcp add nexgen-studio -- "D:/path/to/nexgen-studio.exe" --mcp
```

and copy `skill` to `~/.claude/skills/nexgen-studio`. `--run script.json` runs the same commands from a file.

## Not yet

Cutting or stretching audio clips, composing helpers (scale lock, chords, ideas), recorded voice banks
for the singers, and other platforms. A pattern belongs to one track. An IT's new-note actions, filters and channel
volumes are left out.

## Checking it

`ctest -R studio` runs `--selftest`. `--input hand.txt` works the window unseen from a script of clicks and keys, with
pictures and commands between (the words are at `Script` in `ui.cpp`). `--plain song.xm out.wav` renders a module with nothing added, to compare with
`cook music render song.xm cook.wav`.

## The CHiAKi singer

**+ Singer** adds a track sung by the [CHiAKi](https://chiaki.ch) DiffSinger voice: write the tune in the piano roll,
press **Lyrics** and give each note a word (`morn-` `ing` over two notes, `+` to hold, `[hh ah l]` for exact sounds).
She sings the line after each change and it plays when she has it; export waits for her.

Studio does not carry the voicebank. Put its folder's path in `Documents\Nexgen Studio\singers\chiaki.txt` (or the
bank itself in `singers\Chiaki`, or set `NEXGEN_STUDIO_CHIAKI`). Python on the path (or `NEXGEN_STUDIO_PYTHON`) needs
numpy, scipy and onnxruntime; `singer/chiaki.py` does the singing on the processor. Words come from `singer/words.txt`;
others are guessed. For ordinary English, put the
[CMU Pronouncing Dictionary](https://github.com/cmusphinx/cmudict)'s `cmudict.dict` in `Documents\Nexgen Studio\singers`.

Her terms (in the bank's `terms.txt`): credit "Vocal: CHiAKi (DiffSinger)" with any song, do not change the model files
or her voice, do not share the bank on its own, and tell voice@chiaki.ch if a work that embeds it charges its users.

## Writing helpers

**Tune helper**, in the toolbar, writes a whole tune of a type (54 types, from eurodance and jungle to bossa nova and string quartet):
drums, bass, chords and melody, from rules of music and chance, with no AI in it. **busy** and **jumps** say how full the
tune is and how far it leaps. Write any part again until it suits, or step through the type's drum beats; **Undo** goes
back. **Edit** in the Track panel opens the sound editor: every knob of a synth or drum, your own WAV, and its shape. Drag along the playlist's ruler to loop a section (right-click it to stop). The **sounds** row changes any part's instrument by clicking it (right-click goes back) and keeps the notes. **Full song** writes intro, verse, chorus, verse, chorus, bridge, chorus and outro, each a pattern on the
playlist. The `compose` command does the same.

**Words...** opens a text file for your lyrics (`[verse]`, `[chorus]`, `[bridge]`; a line to two bars) and **Sing** has
our voice (`nexgen`) sing them, on a tune fitted to their syllables over the song's chords. The `sing_words` command
does the same.

In the piano roll: **Scale** shades the notes outside the key (worked out from the song, or chosen with **key:**),
**Chord** makes a click put down the key's chord, and **Suggest** writes a melody, bass line, chords or arpeggio to fit
the other tracks, replacing the channel's notes (**Undo** brings them back). Press it again for another take. The MCP
commands `chords` and `suggest` do the same.

## License

GPL-3.0; see [LICENSE](LICENSE). The CHiAKi voicebank is not part of this repository and has its own terms.
