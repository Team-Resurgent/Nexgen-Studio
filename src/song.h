// Nexgen Studio's song: instruments, tracks of notes and each track's effects. A module or a MIDI file is made into
// one to begin with; it is kept as .nxsong, never written back as what it came from.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "base/types.h"

namespace studio
{
    using nx::u8;
    using nx::u16;
    using nx::u32;

    constexpr u32 kRate = 48000;
    constexpr u32 kBeat = 96;            // song units a beat
    constexpr u32 kBar = kBeat * 4;

    struct Sample
    {
        std::shared_ptr<const std::vector<short>> data;   // mono
        u32 loopStart = 0, loopLength = 0;                // a length of 0, no loop
        bool pingpong = false;
        double rate = kRate;                              // frames a second at key 60
    };

    struct Param
    {
        std::string name;
        float value;
    };

    struct Instrument
    {
        std::string name;
        std::string kind = "synth";     // "synth", "drum", "voice" or "sample"
        std::string preset;             // the synth's, the drum's or the voice's
        std::vector<Sample> samples;    // a drum's is made from its preset; a sample instrument's are kept in the song
        u8 map[128] = {};               // which sample each key plays
        float attack = 0.002f, decay = 0.1f, sustain = 1, release = 0.08f;
        float gain = 1;
        std::vector<Param> knobs;       // a swarm's
    };

    // One moment of a note taken from a module: its pitch, loudness and place from here until the next.
    struct Point
    {
        u32 at;        // units from the note's start
        float key;     // semitones, 60 the sample's own rate
        float level;   // 0 to 1, everything counted
        float pan;     // 0 left to 1 right
    };

    struct Note
    {
        u32 start = 0, length = kBeat;
        float key = 60;
        float velocity = 0.8f;
        u16 instrument = 0;
        u16 sample = 0;          // a module's note: which sample
        float offset = 0;        // frames into it
        std::string lyric;       // a voice's syllable
        std::vector<Point> curve;   // a module's: how it went, tick by tick; a written note has none
        bool selected = false;      // in the piano roll; not kept
    };

    // A knob turned along the song: its value at points, straight between them.
    struct Key
    {
        u32 at;
        float value;
    };

    struct Lane
    {
        std::string knob;
        std::vector<Key> keys;      // by at
    };

    float laneValue(const Lane& lane, double units, float otherwise);
    const Lane* findLane(const std::vector<Lane>& lanes, const std::string& knob);

    struct Effect
    {
        std::string type;
        std::vector<Param> params;
        std::string source;      // pump: the track whose notes duck this one, empty for the beat
        std::vector<Lane> lanes; // knobs automated

        float get(const char* name, float otherwise) const
        {
            for (const Param& p : params)
                if (p.name == name) return p.value;
            return otherwise;
        }
        void set(const std::string& name, float value)
        {
            for (Param& p : params)
                if (p.name == name) { p.value = value; return; }
            params.push_back({ name, value });
        }
    };

    // Notes written once and placed as often as wanted: change the pattern and every place it is changes.
    struct Pattern
    {
        std::string name;
        u32 length = kBar;
        std::vector<Note> notes;
    };

    struct Clip
    {
        u32 start;
        u16 pattern;
    };

    // A finger on a flock as it was recorded (swarm.h): where it was at a moment of the song, how far it reached and
    // whether it drew (1) or drove (-1). 0 is where it was lifted.
    struct Touch
    {
        u32 at;
        float place, pitch, wide, tall, push;
    };

    struct Track
    {
        std::string name;
        u16 instrument = 0;
        float volume = 1;        // 1 as it is
        float pan = 0;           // -1 left to 1 right, added to the notes' own
        bool mute = false, solo = false;
        std::vector<Effect> effects;
        std::vector<Lane> lanes;    // "volume" and "pan" automated
        std::vector<Note> notes;    // by start; of a track with patterns, made from its clips (arrange)
        std::vector<Pattern> patterns;
        std::vector<Clip> clips;
        // A swarm's whole line as last flown (swarm.h): not kept in the file, made again from the notes.
        std::vector<Touch> touches;  // by at
        std::shared_ptr<const std::vector<float>> baked;
        nx::u64 bakedKey = 0;
    };

    struct Tempo
    {
        u32 at;
        float bpm;
    };

    struct Song
    {
        std::string name = "Untitled";
        std::vector<Tempo> tempo{ { 0, 120 } };
        u32 length = kBar * 8;       // where it comes round
        std::vector<Instrument> instruments;
        std::vector<Track> tracks;
        std::vector<Effect> master;
        float lufs = -14;            // how loud it is exported
    };

    // The units as frames from the song's start, through its tempo changes.
    double framesAt(const Song& song, double units);
    double unitsAt(const Song& song, double frames);
    void sortNotes(Track& track);
    int findTrack(const Song& song, const std::string& name);

    // A track with patterns: its notes made again from where they are placed. To be done after any change to either.
    void arrange(Track& track);
    // Its notes cut into patterns so many bars long, those alike made one; and back to notes alone.
    void makePatterns(Track& track, u32 bars);
    void unmakePatterns(Track& track);

    // .nxsong. False, with why, if it can't be.
    bool saveSong(const Song& song, const std::string& path, std::string& why);
    bool loadSong(Song& song, const std::string& path, std::string& why);

    // Files by UTF-8 paths.
    bool readWhole(const std::string& path, std::string& into);
    bool writeWhole(const std::string& path, const std::string& bytes);
    nx::u64 fileStamp(const std::string& path);

    // A SoundFont's presets, and one of them as an instrument (bank 128 the drum kits).
    struct FontPreset
    {
        int bank, program;
        std::string name;
    };
    bool fontPresets(const std::string& path, std::vector<FontPreset>& into, std::string& why);
    bool fontInstrument(const std::string& path, int bank, int program, Instrument& into, std::string& why);

    // A module (MOD, XM, S3M, IT) or a MIDI file (its instruments a SoundFont's, if one is given) as a song.
    bool importFile(Song& song, const std::string& path, const std::string& soundFont, std::string& why);
}
