---
name: nexgen-studio
description: Make, remix, mix and export music with Nexgen Studio over its MCP server - write tunes with built-in synths, drums, singers, SoundFont instruments and graphics card pads and swarms, import MOD/XM/S3M/IT/MIDI, add effects and automation and export seamless looping OGG. Use when asked to compose, remix or master a track.
---

# Making music with Nexgen Studio

The MCP server is `nexgen-studio --mcp`. It keeps one song in memory. Call `presets` once to see the synths, drums,
voices, clouds, swarms and effects, with each knob's range.

## A new tune

1. `new_song` with a name, bpm and bars (a loop of 8 or 16 bars is a good start).
2. `add_track` for each part: drums (kind `drum`), bass, chords, melody (kind `synth`), singers (kind `voice`).
3. Drums: `write_pattern`, sixteenths, e.g. kick `x...x...x...x...`, snare `....x.......x...`, hats `..x...x...x...x.`;
   `swing` 0.2 to 0.35 for lo-fi and house.
4. Everything else: `write_notes`. bar and beat count from 1; beats is the length; keys like `C4`, `F#3`; middle C is C4.
5. `set_effects` per track, then `analyze`, then `save` and `export` to `.ogg`.

## More sounds

- **SoundFont** instruments (real piano, strings, brass, a full kit): `soundfont_presets` with the `.sf2` `path`, then
  `add_track` with kind `soundfont`, `path`, `bank` and `program`. Drum kits are bank 128.
- **Pad clouds**: kind `cloud` (warm, strings, choir, glass, air, metal). Wide held chords.
- **Murmuration**: kind `swarm` (murmuration, drift, locked, storm, vowels, lead). A flock of 4096 voices that flies from one
  chord to the next, so give it long notes that change, and reverb. `set_swarm` turns `pull`, `wander`, `flock`, `sync`
  and `spread`; automating `sync` up or `wander` down makes a mist settle into a chord. The mist presets are beds, not
  tunes: for a melody use `lead`, one note at a time, and double it quietly with a `pluck` for the attack.

A person can also record pushes on a flock with the mouse in the window's Flock view; `info` says "touches recorded".
They are exported with it. There is no command to write them.

## Singing with CHiAKi

`add_track` with kind `singer`, preset `chiaki`, then `write_notes` with a `lyric` to each note: a word; `morn-` then
`ing` for a word over two notes; `+` to hold the vowel; `[hh ah l]` to give the sounds. One note at a time, about C4 to
G5. She is sung when the song is exported (about a minute for a verse the first time); `export` says which words were
sounded out by guess: give those in brackets. Credit her wherever the song goes: "Vocal: CHiAKi (DiffSinger),
https://chiaki.ch". It needs her voicebank and Python with numpy, scipy and onnxruntime.

## Writing helpers

`compose` writes a whole tune of a type (`style`: one of 54, listed in the command) with its drums,
bass, chords and melody; `part` writes one of them again, another `seed` another way; `song: true` writes a whole song in sections. Then `sing_words` with `words` (lines under `[verse]`, `[chorus]`) gives
it a vocal. A starting point to edit.

`chords` reports the key and a chord to each bar, worked out from the notes. `suggest` writes a `melody`, `bass`,
`chords` or `arp` part onto a track, replacing its notes: give `chords` ("Am F C G") and `key` ("A minor") for the first
part, then leave them out so that later parts follow it. Another `seed`, another take. It is a starting point: listen,
and edit with `write_notes`.



`set_automation` with `track` (or `master`), `knob` and `points` of `{bar, beat, value}`. Without `effect` the knob is the
track's `volume`, `pan` or a swarm knob; with `effect` (the type, e.g. `filter`) it is that effect's knob. The value holds
before the first point and after the last. In a loop, end where you began.

## Patterns and the playlist

Plain notes are fine for a whole tune. Patterns are worth it when parts repeat and a person will go on editing:

- `write_pattern` or `write_notes` with `"pattern": "Verse"` writes into that pattern (made if new), bars counted within it.
- `place_clip` puts it at a bar, `times` over; `remove_clip` takes one off. Editing the pattern changes every clip.
- `make_patterns` cuts a track's existing notes into patterns; `unmake: true` flattens them again. A track with patterns
  only takes notes into a named pattern.
- `read_notes` shows what is there; `info` lists patterns and where they are placed. `undo` and `redo` take changes back.

## Remixing a module or MIDI file

`open` the file, then `info` for the track names. Module tracks keep the module's own samples and effects. Add your own
drum and synth tracks alongside, mute what you replace, and give each track effects. A MIDI file can be opened with a
`soundfont`.

## Writing something that sounds good

- Pick a key and stay in it. Common loops: Am F C G, C G Am F, Dm Bb F C, and for lo-fi Fmaj7 Em7 Dm7 Cmaj7.
- Ranges: bass C2 to C3, chords C3 to C5, melody C4 to C6, sub one note at a time.
- Build it up: chords alone, then drums, then bass, the melody last. Leave rests in the melody; repeat a motif and vary it.
- Vary velocity (0.5 to 0.9) so it isn't mechanical.
- Effects: reverb on snare, pads and voices, little or none on kick and bass; delay on leads and plucks (beats 0.75);
  `pump` with `source` the kick's track on bass and pads for dance music; chorus on pads and keys.
- Track volumes: kick 0.9, bass 0.7, chords 0.4 to 0.5, lead 0.55. `analyze` shows each track's peak.
- Loudness: -14 LUFS for music on its own, about -18 to -21 under a game's sounds (`set_song` lufs).

## Singing

Voices: soprano, alto, tenor, bass, child, choir, robot, whisper. Give each note a `lyric` of one syllable ("la", "shine",
"night"). They are synthesised, stylised rather than lifelike: long notes and simple syllables sound best. Melodies in the
voice's range: soprano C4 to A5, alto G3 to D5, tenor C3 to A4, bass E2 to D4. For a real voice, the window records the
microphone or takes a WAV, and `autotune` snaps it to a key.

## The open window

Start `nexgen-studio song.nxsong` beside the server: once the server has saved or opened that `.nxsong`, each change is
saved to it and the window reloads it. The window doesn't reload over changes of its own that aren't saved.
