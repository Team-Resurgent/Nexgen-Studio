// The voice booth: what a singer is asked to sing so that a voice can later be learned from it, the guide they are given,
// a look over each take, and where takes are kept. Each take is a WAV beside a file saying what was meant to be sung and
// when, sound by sound.
#pragma once

#include "song.h"

namespace studio
{
    // One note of an exercise: seconds from the take's start, a MIDI key, and what is sung on it in the sounds of
    // English (ARPAbet).
    struct SungNote
    {
        float start, length, key;
        std::string text, phones;       // "morn", "M AO R"
    };

    struct Exercise
    {
        std::string id;                 // also its file's name
        std::string title;
        std::vector<SungNote> notes;
        float beat = 0.6f;              // seconds; four are counted in before the first note
        float leadIn() const { return beat * 4; }
        float length() const;           // of the whole take, a little after the last note
    };

    extern const char* const kRanges[];     // "low", "mid-low", "mid-high", "high"
    extern const u32 kRangeCount;
    // Everything to be sung by a voice of one of the ranges: held vowels, scales, then lines, again in other keys and
    // speeds. The first pass through the lines has every sound of English in it.
    std::vector<Exercise> exercises(int range);
    // The sounds there are.
    extern const char* const kPhones[];
    extern const u32 kPhoneCount;

    // A note to take the pitch from.
    std::vector<float> toneSound(float key, float seconds);
    // Mono at kRate. clicks counts the beats in; notes plays what is to be sung.
    std::vector<float> guideSound(const Exercise& e, bool clicks, bool notes);

    struct TakeReport
    {
        float peak = -90, loud = -90, noise = -90;  // dB of full scale: the top, the singing, the room
        float sung = 0;                             // seconds with a pitch in them
        float off = 0;                              // semitones from the notes, octaves forgiven
        float late = 0;                             // seconds after the first note that the voice was first heard
        bool good = false;
        std::string says;                           // what is wrong, or "Good take."
    };
    TakeReport lookAtTake(const Exercise& e, const std::vector<short>& take);

    // A take as it might have been: each note moved onto the one asked for, in the octave it was sung in, and a quiet
    // one brought up. For listening to; what is kept is what was sung.
    std::vector<short> tuneTake(const Exercise& e, const std::vector<short>& take);

    // Where voices are kept: NEXGEN_STUDIO_VOICES, or "Nexgen Studio\voices" in the user's documents.
    std::string voicesFolder();
    std::vector<std::string> voiceNames();
    // A name that can be a folder's; empty if nothing of it can.
    std::string voiceFileName(const std::string& name);

    struct VoiceSet
    {
        std::string name, folder;
        int range = 1;
    };
    // A new voice, or false with why. agreed: the singer is the user, or has agreed in writing.
    bool makeVoice(VoiceSet& voice, const std::string& name, int range, bool agreed, std::string& why);
    bool openVoice(VoiceSet& voice, const std::string& name, std::string& why);
    bool saveTake(const VoiceSet& voice, const Exercise& e, const std::vector<short>& take, const TakeReport& report, std::string& why);
    // Seconds sung in a kept take; under 0 if there is none.
    float keptTake(const VoiceSet& voice, const Exercise& e);
    bool readTake(const VoiceSet& voice, const Exercise& e, std::vector<short>& into);
}
