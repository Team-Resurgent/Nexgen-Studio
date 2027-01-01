# Things to try

## The voice model

- **Words from speech, singing from singers.** Teach the model its words from LJ Speech (public domain, one English
  reader, about a day of talking) and how singing sounds from VocalSet (CC BY 4.0, 20 singers, mostly vowels and
  scales). Untested. Both need a step that works out where each sound falls in a recording, and LJ Speech does not
  reach high sung notes.
- **PJS** (CC BY-SA 4.0): 100 short Japanese songs with their sounds labelled, commercial use allowed. Lacks some
  English sounds, and "share alike" may reach a model trained on it.
- **VCTK and LibriTTS** (CC BY 4.0): speech from many English speakers.
- **Namine Ritsu's singing database:** described as for research and similar uses; read its own terms first.
- **Ask CHiAKi's author** about commercial use of a model trained on her singing.
- **Our own recordings:** you, or a singer who gives written permission.
- **Our own trainer** on the engine's GPU compute, checked against the LibTorch one.
- **Our model as a singer in the Studio.**

## Singing

- **Say one sentence, get a singing voice from it** (`singer/speak.py` is the first go).

## Writing tunes

- **A tune helper with tune types** (dance, ballad, lullaby, chiptune and so on): pick a type, set a few knobs or roll
  them at random, and get different melodies each time.
- **"This drum beat would match"**: it offers drum beats to go with what is there, then the next parts in turn (bass,
  chords and so on), each to try and keep or reroll.
- **The aim: it feels like having an AI compose, with no AI in it.** Rules of music plus chance, running in the Studio
  itself: instant, offline, the same seed giving the same tune, and nothing trained on anyone's songs.
- Builds on what the piano roll already has: **Suggest** writes a melody, bass line, chords or arpeggio to fit (the
  `chords` and `suggest` commands). Tune types, the knobs and drum suggestions are what is new.

## Licences

Read from the licence pages on 2026-12-31; nothing was downloaded. None of the open licences says anything about
training models. Get proper advice before selling anything.

- https://sites.google.com/site/shinnosuketakamichi/research-topics/pjs_corpus
- https://zenodo.org/records/1442513
- https://keithito.com/LJ-Speech-Dataset/
- https://datashare.ed.ac.uk/handle/10283/3443
- https://www.openslr.org/60/
- https://www.canon-voice.com/terms/
- https://huggingface.co/chiakic/chiaki-diffsinger
