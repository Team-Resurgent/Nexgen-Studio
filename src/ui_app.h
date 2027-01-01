// The window's own: what it holds between frames, shared by ui.cpp (the frame, the toolbar, the sound) and
// ui_views.cpp (the channel rack, the playlist, the piano roll, the mixer and the effects).
#pragma once

#include <map>

#include "booth.h"
#include "commands.h"
#include "vocal.h"
#include "engine.h"

#include "assets/assets.h"
#include "audio/audio.h"
#include "swarm.h"
#include "canvas/canvas.h"
#include "platform/platform.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace studio
{
    using nx::Color;

    inline Color rgb(unsigned c, float a = 1) { return Color{ ((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, a }; }

    inline constexpr unsigned kTrackColours[] = { 0xd98a5b, 0x6c9fd6, 0x74bd8b, 0xc96c86, 0xa184c9, 0xc9b266, 0x5fb3b3, 0xc77fb0 };
    inline unsigned trackColour(size_t i) { return kTrackColours[i % 8]; }

    // What the mouse has hold of.
    enum class Drag { None, Move, Resize, Draw, Box, Erase, Velocity, Pan, Clip, Block, Point, Loop };

    // The voice booth's state.
    struct Booth
    {
        VoiceSet voice;                 // none until one is made or opened
        std::vector<std::string> names; // the voices there are
        std::string name;               // being typed
        int range = 1;
        bool agreed = false, guided = false;
        std::vector<Exercise> list;
        std::vector<float> kept;        // seconds sung in each kept take; under 0, none
        size_t at = 0;
        bool recording = false, pending = false;    // pending: a take with something wrong, not yet kept
        std::vector<short> take;
        std::vector<float> trace;       // its pitch every twentieth of a second, as a MIDI key; 0 none
        double heardAt = 0;
        TakeReport report;
        std::vector<float> sound;       // being played: the sound's thread reads it
        size_t soundAt = 0;
        std::vector<short> fake;        // a script's microphone
        size_t fakeAt = 0;
        std::vector<std::string> microphones;   // as last looked for
        std::string microphone;                 // the one chosen; empty, the system's own
        bool metering = false, deaf = false;    // listened to for the meter alone; or it couldn't be
        float level = 0;                        // the meter's, 0 to 1 of full scale
        size_t fakeMeter = 0;
    };

    struct App
    {
        nx::Platform* platform = nullptr;
        nx::Canvas canvas;
        nx::Assets assets;
        nx::Asset* font = nullptr;
        nx::Asset* tiny = nullptr;
        nx::AudioOutput* output = nullptr;

        Session session;
        std::mutex lock;              // the song and the renderers, which the sound's thread reads
        FlockStream flocks;           // flown as they play
        Renderer renderer;
        bool playing = false;
        std::vector<float> mixed, tried;
        float masterPeak = 0;

        // A note heard as it is put down, apart from the song.
        Renderer preview;
        Song audition;
        nx::u32 previewLeft = 0;

        std::thread worker;           // finds the gain that brings the song to its loudness
        std::atomic<bool> working{ false };
        float lufs = -70, peak = -90;
        double changed = -1;          // when the song was, and the loudness wants finding again

        float mx = 0, my = 0, wheel = 0, wheelX = 0;
        bool down = false, pressed = false, released = false;
        bool rightDown = false, rightPressed = false, middleDown = false, middlePressed = false;
        bool ctrl = false, shift = false;
        bool keys[static_cast<size_t>(nx::Key::Count)] = {}, was[static_cast<size_t>(nx::Key::Count)] = {};
        std::string typed;            // this frame's characters
        std::string dragging;         // the slider held

        int selected = 0;             // the track; -1 the master
        int view = 0;                 // 0 the playlist, 1 the piano roll, 2 the flock, 3 the voice booth

        // The flock in view and the finger on it.
        std::vector<Dot> dots, before;
        std::vector<float> pulls;     // the notes' pitches
        int flockShown = -1;          // whose dots they are
        float fingerSize = 60;        // design units
        bool touchArmed = false;      // what the finger does while the song plays is recorded
        int recTrack = -1;            // the track a stroke is being recorded into; -1 none
        nx::u32 recLast = 0;          // its latest point
        // A stopped song's flock sounded while it is touched, and dying away after. Read by the sound's thread.
        bool hovering = false;
        int hoverTrack = -1;
        float hoverLevel = 0;
        nx::u32 hoverAt = 0;
        std::vector<float> hovered;
        bool showRack = true, showMixer = true, showEffects = true;
        std::vector<int> current;     // each track's pattern being worked on
        int page = 0;                 // the bar the rack shows
        float rackScroll = 0, listScroll = 0, mixScroll = 0, panelScroll = 0;
        float listZoom = 1, listX = 0;                    // the playlist: times wider than the song, and units scrolled
        float rollZoom = 1, rollX = 0;                    // the piano roll the same
        int rollTop = 72, rollTrack = -1, rollPattern = -1;
        nx::u32 snap = kBeat / 4, lastLength = kBeat / 2, makeBars = 1;

        Drag drag = Drag::None;
        std::vector<Note> orig;       // the notes as they were when the drag began
        float grabX = 0, grabY = 0, grabUnit = 0;
        int grabKey = 0, grabClip = -1, dragTrack = -1;
        nx::u32 grabStart = 0;
        bool kept = false;            // this gesture's change is in the history
        std::vector<Note> clipboard;
        bool lyrics = false;          // typing a voice's syllables
        bool scaleGuide = false;      // the roll shades what is out of the key
        bool chordStamp = false;      // a click puts down a chord
        int keyRoot = -1, keyScale = 0;   // the key the helpers write in; -1 worked out from the notes
        int partChoice = -1;          // what Suggest writes; -1 by the track
        bool composing = false;       // the tune helper's strip is out
        int composeStyle = 0, composeBeat = 0;
        bool picking = false;         // the list of tune types is up
        float composeBusy = 0.5f, composeJumps = 0.3f;
        nx::u32 composeTake = 0;
        std::string hint;             // what the button under the pointer does, in place of the message
        nx::u32 takes = 0;            // another press, another take
        int lyricNote = -1;
        bool lyricFresh = false;

        // The automation being drawn under the playlist: a track's (or the master's, -1) effect's knob, or with no
        // effect (-1) its volume, pan or swarm knob. No knob named, none.
        int laneTrack = 0, laneEffect = -1, lanePoint = -1;
        std::string laneKnob;
        std::string soundFont;                  // the last one chosen
        std::vector<FontPreset> fontList;

        std::string message = "Open a module or MIDI file, or a sample song.";
        nx::u64 stamp = 0;
        bool recording = false, unsaved = false;
        std::vector<short> take;
        nx::u32 takeAt = 0;
        int tuneKey = 0, tuneScale = 0;
        std::string act;              // to be done when the frame is drawn and the song let go
        Booth booth;

        // booth_view.cpp
        void boothView(float x, float y, float w, float h);
        void boothOpen();
        void boothMicrophones();
        void boothDrain();
        void boothMeter();
        void microphonePicker(float x, float y);
        void boothForget();
        void boothStart();
        void boothStop(bool abandon);
        void boothKeep();
        void boothGather();

        // ui.cpp
        void touched();
        void keep();                  // the song as it is, into the history, once a gesture
        static void mix(nx::i16* stereo, nx::u32 frames, void* user);
        void findGain();
        void command(const std::string& name, const std::string& json);
        bool run(const std::string& name, const std::string& json);   // a command, the song already held
        void open(const std::string& path);
        void frame(float width, float height);
        void toolbar(float width);
        void composer(float width, float y);   // the tune helper's strip
        // The sound editor (view 4): the selected track's instrument, its knobs and its shape.
        void soundView(float x, float y, float w, float h);
        void loadSound(const std::string& path);         // a recording made the selected track's sound
        void changeSample(const std::string& how);       // reverse, louder, trim, fade
        std::vector<float> shape;                        // what is drawn of it, and of what it was made
        std::string shapeOf;
        bool soundTurned = false;                        // to be tried once the knob is let go
        // Work of the user's that the helper would write over: asked for a second time before it goes.
        std::map<std::string, nx::u64> written;    // each part as the helper last left it
        std::string asking;                    // the button pressed once, waiting for the second
        double askedAt = 0;
        nx::u64 fingerprint(const std::string& part) const;
        std::string yours(const std::vector<std::string>& parts) const;  // those changed by hand since
        void wrote(const std::vector<std::string>& parts);
        void swapSound(int track, bool back);  // the track's instrument made the next one, its notes kept
        void openWords();
        void stylePicker(float y, float w, float h);
        void shortcuts();
        void perform(const std::string& what);
        void released_();
        void record();
        void gather();
        void undo(bool back);
        void hear(const Instrument& in, float key, const std::string& lyric = "");
        void drop(const std::string& path);
        void useFont(const std::string& path);
        void fontPreset(size_t at);             // the selected track given one of the SoundFont's

        bool hit(nx::Key k) const { return keys[static_cast<size_t>(k)] && !was[static_cast<size_t>(k)]; }
        bool over(float x, float y, float w, float h) const { return mx >= x && mx < x + w && my >= y && my < y + h; }
        void text(const std::string& s, float x, float y, const Color& c, bool little = false) { canvas.text(little ? *tiny : *font, s.c_str(), x, y, c); }
        bool button(const std::string& label, float x, float y, float w, float h, bool lit = false, unsigned colour = 0x47515d);
        bool slider(const std::string& id, const std::string& label, float& value, float low, float high, float x, float y, float w, bool curved = false);
        bool fader(const std::string& id, float& value, float low, float high, float x, float y, float w, float h);

        // ui_views.cpp
        void rack(float x, float y, float w, float h);
        void playlist(float x, float y, float w, float h);
        void roll(float x, float y, float w, float h);
        void flockView(float x, float y, float w, float h);
        void unhand();                // the finger taken off the flock
        void recordTouch(int track, const Finger& finger);
        void endTouch(nx::u32 at);    // the stroke being recorded ended
        void mixer(float x, float y, float w, float h);
        void effects(float x, float y, float w, float h);
        void patternTools(float x, float y);
        void addTrack(const std::string& kind);
        void automation(float x, float y, float w, float h, float gx, float gw, float px);
        void masterRows(float x, float y, float w, float gx, float gw, float px);   // what the master's effects do along the song
        std::vector<Lane>* lanesShown();
        void showLane(int track, int effect, const std::string& knob);
        void select(int track);
        // The selected track's notes being worked on: its current pattern's, or its own.
        int patternOf(size_t track);
        std::vector<Note>& editing(size_t track);
        nx::u32 editLength(size_t track);
        void notesChanged(size_t track);
    };
}
