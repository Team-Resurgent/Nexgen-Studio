#pragma once

// Tracker music: MOD (ProTracker and the like, 4 to 32 channels) and XM (FastTracker 2), played as the trackers play
// them, into stereo at the mix rate. Small, for every platform; S3M and IT are not read.
#include "base/types.h"

namespace nx
{
    struct TrackerSong;

    // Whether these bytes are a song this reads.
    bool isTracker(const u8* file, size_t size);

    // Reads a song and makes it ready to play from its start. nullptr if it can't be read. Allocates; playing doesn't.
    TrackerSong* openTracker(const u8* file, size_t size);
    void closeTracker(TrackerSong* song);

    // Stereo frames at kMixRate, interleaved. Fewer than asked for once the song has ended: where it would go back to
    // a part it has played already, or past its last.
    u32 playTracker(TrackerSong& song, i16* stereo, u32 frames);
    void rewindTracker(TrackerSong& song);
    // From a part of the song: an order (which of its patterns, in turn) and a row of it. For an editor.
    void seekTracker(TrackerSong& song, u32 order, u32 row);
    // Where it is: the order and the row being played.
    void trackerPosition(const TrackerSong& song, u32& order, u32& row);

    // How it goes on, for an editor: as the song has it; round again when it would end, from where the song goes
    // back to; the pattern playing, again and again; or the pattern once, ending as it would go on to another.
    enum class TrackerLoop : u8 { Off, Song, Pattern, PatternOnce };
    void loopTracker(TrackerSong& song, TrackerLoop loop);
    // A channel heard or not (it plays on, unheard, so it is where it would be when heard again).
    void muteTracker(TrackerSong& song, u32 channel, bool muted);
    // The song changed as it plays, for an editor: the edited one's patterns, orders and samples taken in, the notes
    // playing carrying on with them, from where they are. False, nothing changed, if it isn't the same kind of song
    // with as many channels. The edited one is given what was, to close.
    bool updateTracker(TrackerSong& playing, TrackerSong& edited);

    // A note played now, for an editor, as a row would start it: an instrument (from 1) at a note (1 is C-0, 49 C-4) on
    // a channel. Note 0 lets the channel's note go, dying away.
    void playTrackerNote(TrackerSong& song, u32 channel, u32 instrument, u32 note);
    // The notes its channels play, mixed on, the song not going on: for notes played by themselves. Every frame asked.
    void mixTrackerNotes(TrackerSong& song, i16* stereo, u32 frames);
    // Every note let go, dying away.
    void quietTracker(TrackerSong& song);
    // Its speed (ticks a row, 1 to 31) and tempo (beats a minute, 32 to 255) now, as it plays, for an editor whose song
    // has had them changed; 0 leaves one as it is.
    void timeTracker(TrackerSong& song, u32 speed, u32 tempo);

    // For a tool that takes a song's notes out of it, to keep and change: what each channel does, tick by tick, and
    // the samples it does it with.
    struct TrackerVoice
    {
        u32 starts = 0;       // goes up each time its note starts again
        bool playing = false;
        u32 instrument = 0, sample = 0;   // from 0
        double position = 0;  // into the sample, in its frames
        double rate = 0;      // frames of the sample a second
        float level = 0;      // 0 to 1, before its left and right and before the song's own master
        float pan = 0.5f;     // 0 left to 1 right
    };
    struct TrackerSample
    {
        const i16* data = nullptr;
        u32 length = 0, loopStart = 0, loopLength = 0;
        u8 loop = 0;          // 0 none, 1 forward, 2 back and forth
        double rate = 8363;   // frames a second at middle C (note 49)
    };
    // One tick on from where it is, nothing heard: how many frames at kMixRate it lasts (0 once the song has ended),
    // the tempo it is at, and every channel's voice as that tick has it.
    u32 tickTracker(TrackerSong& song, TrackerVoice* voices, u32& tempo);
    u32 trackerInstruments(const TrackerSong& song);
    u32 trackerSamples(const TrackerSong& song, u32 instrument);
    bool trackerSample(const TrackerSong& song, u32 instrument, u32 sample, TrackerSample& into);
    // How loud playTracker makes each channel: every level is heard times this.
    float trackerMaster(const TrackerSong& song);

    // How many channels it has, and its name, for those who ask.
    u32 trackerChannels(const TrackerSong& song);
    const char* trackerName(const TrackerSong& song);
}
