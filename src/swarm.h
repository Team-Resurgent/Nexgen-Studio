// Murmuration: a flock of a few thousand sine voices that fly like starlings. A track's notes are not struck one by
// one; they are where the flock is pulled. Each voice keeps to a harmonic of its own and flies to that harmonic of
// whichever note is its own now, so a chord change is the same voices travelling to the next. Voices near each other in
// pitch steer alike and can draw their waves into step, which takes the sound from breath to a focused tone.
//
// The flock is flown on the processor (it is small work, and the same on every machine), and every voice is added up
// for every frame on the graphics card. The whole line is made at once, round the loop, so it depends on what comes
// before and after, and the end runs into the start.
#pragma once

#include "song.h"

#include <memory>

namespace studio
{
    extern const char* const kSwarms[];
    extern const u32 kSwarmCount;

    struct SwarmKnob
    {
        const char* name;
        const char* about;
    };
    // All 0 to 1; each may be automated on the track.
    extern const SwarmKnob kSwarmKnobs[];
    extern const u32 kSwarmKnobCount;

    // The instrument made one of them, its knobs as that preset has them.
    bool setSwarm(Instrument& instrument, const std::string& preset);

    // Every flock of the song whose notes, knobs or tempo have changed since it was last flown, flown again. It takes
    // a second or so for a long song, so it is not for the sound's thread.
    void bakeSwarms(Song& song);

    // A finger on a flying flock, in the flock's own space: across the speakers (-1 to 1) and up in pitch (octaves above
    // 1 Hz). push 1 draws the voices in, -1 drives them off, 0 is no finger.
    struct Finger
    {
        float place = 0, pitch = 0;
        float wide = 0.3f, tall = 0.5f;     // how far it reaches each way
        float push = 0;
    };

    // The finger a track's recording has at a moment, moving between its points; none (push 0) outside what was recorded.
    Finger fingerAt(const std::vector<Touch>& touches, double units);
    // A point recorded, in place of whatever was recorded after `after` up to it.
    void writeTouch(std::vector<Touch>& touches, u32 after, const Touch& point);

    // Where a voice is, to be drawn: its place and pitch, how loudly its note sounds it (0 to 1) and how much it counts.
    struct Dot
    {
        float place, pitch, loud, weight;
    };

    // The same flocks flown as they are played: a thread of its own keeps a little way ahead of the playing, the voices
    // summed on the graphics card, so that a knob turned or a note moved is heard at once. Without a card that will, it
    // gives nothing and the flocks are played as flown beforehand. An export is always flown beforehand.
    class FlockStream
    {
    public:
        static constexpr u32 kBlock = 1024;     // frames made at a time
        static constexpr u32 kLead = 4096;      // and kept ahead of the playing: 85 ms

        FlockStream();
        ~FlockStream();

        // The song as it now is. Not for the sound's thread.
        void follow(const Song& song);
        // Where the playing will go on from, while it is stopped.
        void aim(u32 position);
        // The sound's thread: count frames of a track's flock from position in a song of so many frames round, added into
        // stereo at left and right. False if there is nothing of it yet.
        bool take(size_t track, u32 position, u32 count, u32 loop, float* stereo, float left, float right);
        // A finger on a track's flock from now on, over whatever the track has recorded. To be heard again it has to be
        // recorded into the track (writeTouch).
        void touch(size_t track, const Finger& finger);
        // Notes and knobs read at this frame of the song however far the flying goes, so a stopped song drones on where it
        // stands. Under 0, as the song goes.
        void hold(double frame);
        // The voices as they were when this frame was flown (or as last flown), and the pitches of the notes pulling them.
        // False if there is no flock flying there.
        bool look(size_t track, u32 position, u32 loop, std::vector<Dot>& voices, std::vector<float>& notes) const;
        // Frames that were asked for and not ready.
        u32 missed() const;
        bool failed() const;    // there is no card to fly on

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
