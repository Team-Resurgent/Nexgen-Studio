#include "compose.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "engine.h"
#include "helpers.h"
#include "synth.h"

namespace studio
{
    namespace
    {
        // A bar of drums in sixteenths: x a hit, X a hard one, o a soft one.
        struct Beat
        {
            const char* name;
            const char* kick;
            const char* snare;
            const char* hat;
        };

        struct Style
        {
            u32 bpm;
            int scale;                          // 0 major, 1 minor
            u8 rounds[3][4];                    // chords to go round, as semitones above the key's note
            Beat beats[kBeatCount];
            const char* snare;                  // the drum the snare line is played on
            const char* hat;
            const char* bass[3];                // sparse to busy: r root, o octave, f fifth, t third, s the note under
                                                // the octave, - held on, . rest
            const char* chords[2];              // x struck, - held on, . rest
            const char* bassSynth;
            const char* chordSynth;
            const char* leadSynth;
            float pump;                         // how far the kick ducks the bass and chords
            int home;                           // the tune's middle key
            float swing;
            bool squelch = false;               // the bass is a 303 line: its own notes each take, filtered and driven
            float leadVolume = 0.55f;
            float leadBusy = 1;                 // how full the tune is, beside what is asked: less where the groove is the point
            const char* kickDrum = "kick";      // the drum the kick line is played on
        };

        const Style kAll[kStyleCount] = {
            { 138, 1, { { 0, 8, 3, 10 }, { 0, 10, 8, 10 }, { 8, 10, 0, 0 } },
              { { "four to the floor", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "driving", "x...x...x...x...", "....x.......x..o", "x.xox.xox.xox.xo" },
                { "gallop", "x...x...x...x.x.", "....X.......X...", "..xo..xo..xo..xo" } },
              "clap", "openhat", { "..r...r...r...r.", "..r...r...r..or.", ".rrr.rrr.rrr.rrr" },
              { "x-----x-----x---", "x--x--x---x--x--" }, "bass", "supersaw", "lead", 0.65f, 69, 0 },
            { 124, 1, { { 0, 8, 5, 7 }, { 0, 5, 8, 10 }, { 0, 3, 10, 5 } },
              { { "deep", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "shuffled", "x...x...x...x...", "....x.......x...", "x.oxx.oxx.oxx.ox" },
                { "broken", "x...x..x..x.x...", "....x.......x...", "..x...x...x...xx" } },
              "clap", "hat", { "r.....r.......r.", "..r..r....r..r..", "r.o.r.f.r.o.f.o." },
              { "..x...x...x...x.", "x..x..x....x..x." }, "sub", "epiano", "pluck", 0.55f, 67, 0.15f },
            { 76, 0, { { 0, 7, 9, 5 }, { 0, 9, 5, 7 }, { 9, 5, 0, 7 } },
              { { "slow eight", "x.......x.x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "brushed", "x.........x.....", "....o.......o...", "o...o...o...o..." },
                { "half time", "x......x........", "........x.......", "x.o.x.o.x.o.x.o." } },
              "snare", "hat", { "r---------------", "r-------f-------", "r-----r-f---o---" },
              { "x---------------", "x-------x-------" }, "bass", "strings", "piano", 0, 67, 0 },
            { 82, 1, { { 5, 10, 3, 8 }, { 0, 5, 10, 3 }, { 8, 7, 0, 0 } },
              { { "boom bap", "x.........x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "lazy", "x......x..x.....", "....x.......x...", "x.o.x.oox.o.x.o." },
                { "sparse", "x.........o.....", "....o.......x...", "..x...x...x...x." } },
              "rim", "hat", { "r-------r-------", "r------r..r-----", "r--.r..f..r--.o." },
              { "x-------x-------", "x---------x-----" }, "sub", "epiano", "flute", 0.3f, 66, 0.3f },
            { 150, 0, { { 0, 7, 9, 5 }, { 0, 5, 7, 7 }, { 9, 5, 7, 0 } },
              { { "bouncy", "x.....x.x.....x.", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "run", "x...x...x...x...", "....x.......x.xx", "xxxxxxxxxxxxxxxx" },
                { "skip", "x..x....x..x....", "....x.......x...", "..x...x...x...x." } },
              "snare", "hat", { "r...o...r...o...", "r.o.r.o.r.o.r.o.", "r.ror.ror.roforo" },
              { "x.x.x.x.x.x.x.x.", "..x...x...x...x." }, "square", "chip", "square", 0, 72, 0 },
            { 72, 0, { { 0, 5, 0, 7 }, { 0, 9, 5, 7 }, { 0, 7, 5, 0 } },
              { { "hush", "x...............", "................", "x...x...x...x..." },
                { "heartbeat", "x..o............", "................", "........o......." },
                { "none", "................", "................", "................" } },
              "rim", "shaker", { "r---------------", "r-------f-------", "r---f---o---f---" },
              { "x---------------", "x-------x-------" }, "sub", "pad", "flute", 0, 67, 0, false, 0.4f, 0.7f },
            // acid
            { 128, 1, { { 0, 0, 0, 0 }, { 0, 0, 10, 0 }, { 0, 0, 8, 10 } },
              { { "warehouse", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "rolling", "x...x...x...x...", "....x.......x..o", "xxoxxxoxxxoxxxox" },
                { "jack", "x...x...x..xx...", "....x.......x...", "..xo..x...xo..x." } },
              "clap", "openhat", { "r..r..o.r..s..o.", "r.ro.sr.or.tr.os", "rroxrsorrtorsrof" },
              { "..........x.....", "......x.......x." }, "acid", "pad", "pluck", 0.35f, 67, 0, true, 0.3f, 0.5f },
            // trance
            { 140, 1, { { 0, 8, 10, 0 }, { 0, 5, 8, 10 }, { 8, 10, 0, 7 } },
              { { "uplifting", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "rolling", "x...x...x...x...", "....x.......x...", "oox.oox.oox.oox." },
                { "build", "x...x...x...x...", "....x...x...x.xx", "..x...x...x...x." } },
              "clap", "openhat", { "..r...r...r...r.", "..rr..rr..rr..rr", ".rrr.rrr.rro.rrr" },
              { "x---------------", "x-x--x-x--x-x-x-" }, "bass", "supersaw", "pluck", 0.7f, 70, 0 },
            // techno
            { 132, 1, { { 0, 0, 0, 0 }, { 0, 0, 0, 10 }, { 0, 0, 8, 8 } },
              { { "machine", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "hypnotic", "x...x...x...x...", "............x...", "x.xxx.xxx.xxx.xx" },
                { "stomp", "x...x...x...x.x.", "....X.......X...", ".x.x.x.x.x.x.x.x" } },
              "rim", "hat", { "..r...r...r...r.", ".rr..rr..rr..rr.", ".rrr.rrr.rrr.rro" },
              { "......x.........", "...x......x....." }, "reese", "strings", "pluck", 0.6f, 64, 0, false, 0.35f, 0.5f },
            // drum and bass
            { 172, 1, { { 0, 8, 3, 10 }, { 0, 5, 8, 7 }, { 8, 10, 0, 0 } },
              { { "two step", "x.........x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "breaks", "x.x.......xx....", "....x..o.o..x...", "x.x.x.x.x.x.x.x." },
                { "roller", "x.........x.....", "....x..o....x..o", "xxxoxxxoxxxoxxxo" } },
              "snare", "hat", { "r---------------", "r---------o-----", "r-----r---f-o---" },
              { "x---------------", "x---------x-----" }, "reese", "pad", "pluck", 0.3f, 69, 0 },
            // synthwave
            { 100, 1, { { 0, 8, 3, 10 }, { 8, 10, 0, 0 }, { 0, 10, 8, 10 } },
              { { "night drive", "x.......x.......", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "neon", "x...x...x...x...", "....X.......X...", "..x...x...x...x." },
                { "chase", "x.....x.x.......", "....x.......x...", "xxxxxxxxxxxxxxxx" } },
              "snare", "hat", { "r.r.r.r.r.r.r.r.", "r.r.o.r.r.r.o.r.", "rrorrrorrrorrror" },
              { "x---------------", "x-------x-------" }, "bass", "pad", "lead", 0.3f, 69, 0 },
            // trap
            { 142, 1, { { 0, 0, 8, 7 }, { 0, 8, 5, 7 }, { 0, 3, 8, 10 } },
              { { "half time", "x......x..x.....", "........x.......", "x.x.x.x.x.x.x.x." },
                { "rolls", "x.........x..x..", "........x.......", "x.x.xxxxx.x.x.xx" },
                { "bounce", "x..x......x.....", "........x.......", "x.x.x.xxx.x.xxxx" } },
              "clap", "hat", { "r---------------", "r------r--o-----", "r--r------r-o-r-" },
              { "x---------------", "x-------x-------" }, "808", "strings", "flute", 0, 67, 0, false, 0.45f, 0.75f },
            // pop
            { 112, 0, { { 0, 7, 9, 5 }, { 9, 5, 0, 7 }, { 0, 5, 9, 7 } },
              { { "straight", "x.......x.x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "clappy", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "bounce", "x..x....x.x.....", "....x.......x..o", "x.x.x.xxx.x.x.x." } },
              "clap", "hat", { "r-------r-------", "r.....r.r.....r.", "r.r.r.r.r.r.f.o." },
              { "x-------x-------", "x..x..x.x..x..x." }, "bass", "epiano", "piano", 0, 69, 0 },
            // rock
            { 128, 0, { { 0, 5, 7, 5 }, { 0, 10, 5, 0 }, { 9, 5, 0, 7 } },
              { { "backbeat", "x.......x.x.....", "....X.......X...", "x.x.x.x.x.x.x.x." },
                { "driving", "x.x.....x.x.....", "....X.......X...", "x.x.x.x.x.x.x.x." },
                { "big", "x.....x.x.......", "....X.......X.XX", "x...x...x...x..." } },
              "snare", "openhat", { "r...r...r...r...", "r.r.r.r.r.r.r.r.", "r.r.r.r.r.f.o.f." },
              { "x-----x-x-------", "x.x.x.x.x.x.x.x." }, "bass", "square", "lead", 0, 69, 0 },
            // disco
            { 118, 1, { { 0, 5, 10, 3 }, { 0, 8, 10, 0 }, { 5, 10, 3, 8 } },
              { { "floor", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "sixteens", "x...x...x...x...", "....x.......x...", "xxoxxxoxxxoxxxox" },
                { "handclaps", "x...x...x...x...", "....x..o....x...", "x.xxx.xxx.xxx.xx" } },
              "clap", "openhat", { "r.o.r.o.r.o.r.o.", "r.o.r.o.r.ofr.os", "roroofroroorfosr" },
              { "..x...x...x...x.", "x.x...x.x.x...x." }, "bass", "strings", "brass", 0.25f, 69, 0 },
            // funk
            { 104, 1, { { 0, 5, 0, 5 }, { 0, 0, 5, 7 }, { 0, 10, 5, 0 } },
              { { "pocket", "x.x.......x..x..", "....x..o.o..x...", "x.x.x.x.x.x.x.x." },
                { "busy", "x..x..x...x.....", "....x..o....x.oo", "xxxxxxxxxxxxxxxx" },
                { "open", "x.........xx....", "....x.......x...", "x.x.x.x.x.x.x.xx" } },
              "snare", "hat", { "r.....o...r.....", "r..o..r.s.r..f..", "r.or.sf.r.o.tfs." },
              { "..x..x....x..x..", ".x..x..x.x..x..x" }, "bass", "epiano", "epiano", 0, 64, 0.12f, false, 0.3f, 0.5f },
            // reggae
            { 80, 0, { { 0, 5, 7, 5 }, { 0, 7, 9, 5 }, { 9, 7, 0, 5 } },
              { { "one drop", "........x.......", "........x.......", "x.x.x.x.x.x.x.x." },
                { "rockers", "x...x...x...x...", "........x.......", "x.xox.xox.xox.xo" },
                { "steppers", "x...x...x...x...", "....x.......x...", "..x...x...x...x." } },
              "rim", "hat", { "r.......f.......", "r.....r.f...o...", "r..r..f...o.f..." },
              { "....x.......x...", "....x.x.....x.x." }, "sub", "organ", "flute", 0, 67, 0.1f },
            // hip hop
            { 90, 1, { { 0, 8, 5, 7 }, { 5, 7, 0, 0 }, { 0, 10, 8, 7 } },
              { { "head nod", "x......x..x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "dusty", "x.x.......x..x..", "....x.......x...", "x.o.x.o.x.o.x.oo" },
                { "heavy", "x.....x.x.......", "....X.......X...", "..x...x...x...x." } },
              "snare", "hat", { "r-------r-------", "r.....r...r.....", "r..r..r...o..f.." },
              { "x---------------", "x-------x-------" }, "808", "epiano", "flute", 0, 62, 0.2f, false, 0.28f, 0.4f },
            // club
            { 126, 1, { { 0, 0, 8, 10 }, { 0, 10, 8, 7 }, { 0, 3, 0, 10 } },
              { { "main room", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "tribal", "x...x...x...x...", "...x..x....x..x.", "x.xxx.xxx.xxx.xx" },
                { "peak time", "x...x...x...x...", "....x.......x.xx", "oox.oox.oox.oox." } },
              "clap", "openhat", { "..r...r...r...r.", "..r...o...r..ro.", "r.o..ro.r.o..ros" },
              { "x..x..x.........", "x..x..x...x..x.." }, "reese", "organ", "pluck", 0.6f, 67, 0.08f, false, 0.4f, 0.6f },
            // edm
            { 128, 1, { { 0, 8, 3, 10 }, { 8, 10, 0, 0 }, { 0, 5, 8, 10 } },
              { { "festival", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "big room", "x...x...x...x...", "....X.......X...", "x.x.x.x.x.x.x.x." },
                { "drop", "x...x...x...x.x.", "....x.......x.xx", "..x...x...x...xx" } },
              "clap", "openhat", { "..r...r...r...r.", "..rr..r...rr..r.", ".rrr.rrr.rrr.rro" },
              { "x--x--x-x--x--x-", "x-----x-----x---" }, "bass", "supersaw", "lead", 0.75f, 70, 0 },
            // progressive
            { 124, 1, { { 8, 10, 0, 0 }, { 0, 8, 3, 10 }, { 5, 8, 0, 10 } },
              { { "build", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "flowing", "x...x...x...x...", "....x.......x...", "x.oxx.oxx.oxx.ox" },
                { "deep pulse", "x...x...x...x...", "............x...", "..x...x...x...x." } },
              "clap", "hat", { "..r...r...r...r.", "..rr..rr..rr..rr", "r.rr.rr.r.rr.ro." },
              { "x---------------", "x-------x-------" }, "bass", "pad", "pluck", 0.6f, 69, 0, false, 0.45f, 0.8f },
            // ambient
            { 66, 0, { { 0, 5, 9, 7 }, { 0, 9, 7, 5 }, { 0, 5, 0, 5 } },
              { { "drift", "x...............", "................", "................" },
                { "pulse", "x.......x.......", "................", "....o.......o..." },
                { "none", "................", "................", "................" } },
              "rim", "shaker", { "r---------------", "r---------------", "r-------f-------" },
              { "x---------------", "x---------------" }, "sub", "pad", "flute", 0, 67, 0, false, 0.35f, 0.35f },
            // big beat
            { 126, 1, { { 0, 0, 3, 5 }, { 0, 10, 8, 10 }, { 0, 5, 0, 3 } },
              { { "stomp", "x..x......xx....", "....x.......x..x", "x.x.x.x.x.x.x.x." },
                { "breaks", "x.x.......x..x..", "....x..o.o..x...", "x.x.x.x.x.x.x.x." },
                { "block", "x...x...x...x...", "....X.......X...", "..x.x.x...x.x.x." } },
              "snare", "openhat", { "r..r..o.r..r.f..", "r..r..t.r..or.s.", "rr.r.rtr.r.or.sr" },
              { "x.......x.x.....", "..x..x....x..x.." }, "reese", "organ", "square", 0.2f, 67, 0, false, 0.4f, 0.7f },
            // blood rave
            { 140, 1, { { 0, 0, 8, 7 }, { 0, 10, 0, 8 }, { 0, 0, 0, 0 } },
              { { "warehouse", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "pound", "x...x...x...x.x.", "....X.......X...", "xxoxxxoxxxoxxxox" },
                { "heart", "x..o....x..o....", "............x...", "..x...x...x...x." } },
              "clap", "openhat", { "..r...r...r...r.", ".rr..rr..rr..rr.", ".rrr.rrr.rrr.rro" },
              { "x---------------", "x.....x.....x..." }, "reese", "strings", "square", 0.65f, 64, 0, false, 0.35f, 0.6f },
            // bongo flava
            { 102, 1, { { 0, 8, 3, 10 }, { 0, 5, 8, 10 }, { 8, 10, 0, 0 } },
              { { "sway", "x..x....x..x....", "....x.......x...", "x.xxx.xxx.xxx.xx" },
                { "drum talk", "x.....x...x.....", "...x..x....x..x.", "xxoxxxoxxxoxxxox" },
                { "light", "x.......x.......", "....x.......x...", "x.x.x.x.x.x.x.x." } },
              "rim", "shaker", { "r.....r.....r...", "r..r..o...r..f..", "r..r..o.r..r.fo." },
              { "..x..x....x..x..", "x..x..x...x..x.." }, "sub", "epiano", "pluck", 0, 69, 0.1f },
            // bossa nova
            { 126, 0, { { 2, 7, 0, 0 }, { 0, 9, 2, 7 }, { 5, 4, 2, 7 } },
              { { "cafe", "x..xx..xx..xx..x", "x..x..x...x..x..", "x.x.x.x.x.x.x.x." },
                { "soft", "x..xx..xx..xx..x", "..x...x...x...x.", "xxxxxxxxxxxxxxxx" },
                { "rim only", "x.......x.......", "x..x..x...x..x..", "x.x.x.x.x.x.x.x." } },
              "rim", "shaker", { "r-----f-r-----f-", "r--r--f-r--r--f-", "r--fr--fr--fo-f-" },
              { "x..x..x...x..x..", "x.x..x..x..x.x.." }, "sub", "epiano", "flute", 0, 67, 0.08f, false, 0.4f, 0.7f },
            // bounce
            { 115, 1, { { 0, 0, 8, 10 }, { 0, 10, 0, 8 }, { 0, 0, 0, 5 } },
              { { "club", "x.....x.x.......", "....x.......x...", "..x.x.x...x.x.x." },
                { "knock", "x..x....x.x..x..", "....x..o....x...", "x.x.x.x.x.x.x.x." },
                { "sparse", "x.........x.....", "....x.......x...", "x...x...x...x..." } },
              "clap", "hat", { "r..r..o.........", "r..r..o.r..o.f..", "r.or..o.r.ors.f." },
              { "..x.....x.x.....", "x..x..x..x..x..." }, "808", "brass", "square", 0.3f, 65, 0, false, 0.35f, 0.6f },
            // breakbeat
            { 126, 1, { { 0, 8, 10, 0 }, { 0, 5, 3, 10 }, { 0, 0, 8, 8 } },
              { { "classic", "x.x.......xx....", "....x..o.o..x..o", "x.x.x.x.x.x.x.x." },
                { "shuffle", "x.......x.x.....", "....x..o....x.o.", "x.oxx.oxx.oxx.ox" },
                { "heavy", "x..x......x..x..", "....X.......X...", "x.x.x.x.x.x.x.x." } },
              "snare", "hat", { "r-----r-o-------", "r..r..o...r..fs.", "r.or.sf.r.o.tfs." },
              { "x---------------", "x.....x........." }, "sub", "pad", "pluck", 0, 69, 0, false, 0.55f, 0.7f },
            // burundi
            { 112, 1, { { 0, 0, 0, 0 }, { 0, 0, 10, 0 }, { 0, 8, 0, 10 } },
              { { "great drums", "x..x..x.x..x..x.", "....x.......x...", "x.xx.xx.x.xx.xx." },
                { "answering", "x.x...x.x.x...x.", "...x...x...x..xx", "xx.xx.xxxx.xx.xx" },
                { "slow call", "x.......x.x.....", "......x.......x.", "x...x...x...x..." } },
              "conga", "shaker", { "r...............", "r.......r...r...", "r..r..r.r..r..r." },
              { "x---------------", "x-------x-------" }, "boom", "choir", "flute", 0, 66, 0, false, 0.45f, 0.6f, "tom" },
            // celtic
            { 114, 0, { { 0, 5, 0, 7 }, { 0, 7, 9, 5 }, { 9, 7, 0, 0 } },
              { { "frame drum", "x..ox.o.x..ox.o.", "................", "x.x.x.x.x.x.x.x." },
                { "reel", "x.ooxoo.x.ooxoo.", "............x...", "................" },
                { "march", "x...o...x...o...", "....x.......x.xx", "................" } },
              "rim", "shaker", { "r-------f-------", "r---f---r---f---", "r-f-o-f-r-f-o-f-" },
              { "x---------------", "x---x---x---x---" }, "bass", "strings", "flute", 0, 72, 0.12f, false, 0.6f, 1.3f, "tom" },
            // cinematic
            { 84, 1, { { 0, 8, 3, 10 }, { 0, 5, 8, 7 }, { 8, 10, 0, 0 } },
              { { "swell", "x...............", "................", "................" },
                { "march", "x.....x.x.......", "....x.......x.xx", "................" },
                { "thunder", "x..x....x..x.x..", "........X.......", "x.x.x.x.x.x.x.x." } },
              "snare", "ride", { "r---------------", "r-------r-------", "r.r.r.r.r.r.r.r." },
              { "x---------------", "x.x.x.x.x.x.x.x." }, "boom", "strings", "brass", 0, 67, 0, false, 0.45f, 0.6f },
            // country
            { 108, 0, { { 0, 5, 0, 7 }, { 0, 7, 5, 0 }, { 9, 5, 0, 7 } },
              { { "two step", "x.......x.......", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "train", "x...x...x...x...", "..x.x.x...x.x.x.", "x.x.x.x.x.x.x.x." },
                { "slow", "x.......x.......", "............x...", "x...x...x...x..." } },
              "snare", "hat", { "r-------f-------", "r...f...r...f...", "r...f...r...t.f." },
              { "....x.......x...", "..x...x...x...x." }, "bass", "piano", "pluck", 0, 69, 0.15f },
            // cyberpunk
            { 100, 1, { { 0, 0, 8, 10 }, { 0, 1, 0, 0 }, { 0, 8, 0, 7 } },
              { { "street", "x..x......x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "machine", "x.x.....x.x..x..", "....X.......X...", "xx.xxx.xxx.xxx.x" },
                { "crawl", "x...........x...", "........X.......", "..x...x...x...x." } },
              "clap", "hat", { "r-------r--r----", "r.r.r.r.r.r.o.r.", "rr.rr.rro.rr.rr." },
              { "x---------------", "x.....x........." }, "reese", "pad", "square", 0.45f, 64, 0, false, 0.35f, 0.6f },
            // darksynth
            { 112, 1, { { 0, 0, 8, 7 }, { 0, 8, 10, 7 }, { 0, 5, 8, 7 } },
              { { "engine", "x...x...x...x...", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "charge", "x...x...x...x.x.", "....X.......X...", "xxxxxxxxxxxxxxxx" },
                { "tomb", "x.......x.......", "........X.......", "..x...x...x...x." } },
              "snare", "hat", { "r.r.r.r.r.r.r.r.", "r.rrr.rrr.rrr.rr", "rrorrrorrrorrror" },
              { "x---------------", "x-------x-------" }, "reese", "pad", "lead", 0.5f, 65, 0 },
            // future bass
            { 150, 0, { { 5, 7, 4, 9 }, { 9, 5, 0, 7 }, { 0, 4, 9, 5 } },
              { { "halftime", "x.........x.....", "........x.......", "xxxxxxxxxxxxxxxx" },
                { "skip", "x.....x...x.....", "........x.......", "x.x.xxx.x.x.xxx." },
                { "light", "x.........x.....", "........x.......", "x.x.x.x.x.x.x.x." } },
              "clap", "hat", { "r------r--r-----", "r------r--r--o--", "r--r---r--r-o-f-" },
              { "x..x..x...x..x..", "x.-x.-x.x.-x.-x." }, "808", "supersaw", "pluck", 0.6f, 69, 0, false, 0.4f, 0.7f },
            // garage
            { 132, 1, { { 0, 8, 5, 7 }, { 0, 3, 8, 10 }, { 5, 7, 0, 0 } },
              { { "two step", "x.........x.....", "....x.......x...", "..xx..xx..xx..xx" },
                { "skippy", "x......x..x.....", "....x.......x...", "..xx..x..xx...xx" },
                { "four", "x...x...x...x...", "....x.......x...", "..x...xx..x...xx" } },
              "snare", "hat", { "r.....o....f....", "r....o..r..f..r.", "r..r.o..r.sf..o." },
              { "...x..x....x....", "..x...x..x....x." }, "sub", "organ", "pluck", 0.25f, 69, 0.35f, false, 0.55f, 0.7f },
            // goa
            { 142, 1, { { 0, 0, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 10, 0 } },
              { { "portal", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "pulse", "x...x...x...x...", "................", "xxxxxxxxxxxxxxxx" },
                { "ritual", "x...x...x...x...", "....x.......x.x.", "oox.oox.oox.oox." } },
              "clap", "openhat", { ".rrr.rrr.rrr.rrr", ".rro.rro.rro.rro", ".rrr.rrr.rro.rfs" },
              { "x---------------", "x---------------" }, "bass", "pad", "pluck", 0.4f, 67, 0, false, 0.55f, 1.4f },
            // hard house
            { 148, 1, { { 0, 0, 8, 10 }, { 0, 10, 8, 10 }, { 0, 0, 0, 3 } },
              { { "bounce", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "hoover", "x...x...x...x...", "....X.......X...", "xxoxxxoxxxoxxxox" },
                { "roll", "x...x...x...x...", "....x...x...x.xx", "..x...x...x...x." } },
              "clap", "openhat", { "..r...r...r...r.", "..r...o...r...o.", "..ro..ro..ro..rr" },
              { "x.....x.....x...", "..x...x...x...x." }, "reese", "brass", "supersaw", 0.7f, 69, 0, false, 0.4f, 0.8f },
            // hardstyle
            { 150, 1, { { 0, 8, 3, 10 }, { 0, 8, 10, 0 }, { 8, 10, 0, 0 } },
              { { "reverse", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "raw", "x...x...x...x.x.", "....X.......X...", "..x...x...x...x." },
                { "anthem", "x...x...x...x...", "....x.......x...", "..x...x...x...x." } },
              "clap", "openhat", { "..r...r...r...r.", "..r...r...r...rr", ".rr..rr..rr..rrr" },
              { "x---------------", "x--x--x---x-----" }, "808", "supersaw", "lead", 0.75f, 70, 0, false, 0.55f, 1.0f, "boom" },
            // italo
            { 124, 1, { { 0, 8, 10, 0 }, { 0, 10, 8, 10 }, { 0, 3, 10, 5 } },
              { { "spacesynth", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "syndrum", "x...x...x...x...", "....X.......X...", "x.x.x.x.x.x.x.x." },
                { "cosmic", "x...x...x...x...", "....x.......x.x.", "..x...x...x...x." } },
              "clap", "openhat", { "rororororororor.", "r.o.r.o.r.o.r.o.", "roroforororofor." },
              { "x---------------", "..x...x...x...x." }, "bass", "strings", "square", 0.3f, 69, 0 },
            // jazz
            { 122, 0, { { 2, 7, 0, 9 }, { 2, 7, 0, 0 }, { 0, 9, 2, 7 } },
              { { "swing", "o.......o.......", "..........o.....", "x...x.x.x...x.x." },
                { "brushes", "o.......o.......", "....o.......o...", "x..xx..xx..xx..x" },
                { "up", "x.........o.....", "......o..o....o.", "x...x.x.x...x.x." } },
              "snare", "ride", { "r---f---o---f---", "r---t---f---s---", "r---t---f---o-r-" },
              { "....x.........x.", "x.....x........." }, "bass", "piano", "flute", 0, 69, 0.3f, false, 0.45f, 0.9f },
            // jungle
            { 166, 1, { { 0, 0, 8, 10 }, { 0, 10, 0, 8 }, { 0, 5, 0, 3 } },
              { { "amen", "x.x.......xx....", "....x..x.x..x..x", "x.x.x.x.x.x.x.x." },
                { "chopped", "x.x.......x.....", "....x..x.x...x..", "x.x.x.x.x.x.x.x." },
                { "roller", "x.......x.x.....", "....x.x.....x..x", "xxxxxxxxxxxxxxxx" } },
              "snare", "ride", { "r-------r-o-----", "r---------o---f-", "r-----r---o-s---" },
              { "x---------------", "x---------------" }, "808", "pad", "square", 0.2f, 67, 0, false, 0.35f, 0.6f },
            // keygen
            { 136, 0, { { 0, 9, 5, 7 }, { 9, 5, 0, 7 }, { 0, 4, 5, 7 } },
              { { "cracktro", "x...x...x...x...", "....x.......x...", "..xx..xx..xx..xx" },
                { "bleeps", "x...x...x...x...", "....x.......x...", "xxxxxxxxxxxxxxxx" },
                { "halting", "x.....x.x.......", "....x.......x...", "x.x.x.x.x.x.x.x." } },
              "snare", "hat", { "r.o.r.o.r.o.r.o.", "roroforororofor.", "rofororoforofoso" },
              { "xxxxxxxxxxxxxxxx", "x.x.x.x.x.x.x.x." }, "square", "chip", "chip", 0, 72, 0, false, 0.35f, 1.0f },
            // liquid
            { 172, 1, { { 0, 8, 3, 10 }, { 8, 10, 0, 0 }, { 5, 10, 3, 8 } },
              { { "rolling", "x.........x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "ghosts", "x.........x.....", "....x..o.o..x...", "x.x.x.x.x.x.x.x." },
                { "ride", "x.........x.....", "....x.......x...", "..x...x...x...x." } },
              "snare", "hat", { "r-----r---------", "r-----r---f-----", "r-----r---f---o-" },
              { "x---------------", "x---------x-----" }, "sub", "epiano", "pluck", 0.3f, 69, 0, false, 0.55f, 0.7f },
            // metal
            { 168, 1, { { 0, 0, 8, 10 }, { 0, 1, 0, 10 }, { 0, 8, 5, 7 } },
              { { "gallop", "x.xxx.xxx.xxx.xx", "....X.......X...", "x...x...x...x..." },
                { "double kick", "xxxxxxxxxxxxxxxx", "....X.......X...", "x.x.x.x.x.x.x.x." },
                { "half", "x.x.......x.x...", "........X.......", "x.x.x.x.x.x.x.x." } },
              "snare", "openhat", { "r.r.r.r.r.r.r.r.", "r.rrr.rrr.rrr.rr", "rrrrrrrrrrorrrfr" },
              { "x.xxx.xxx.xxx.xx", "x-------x-------" }, "bass", "square", "lead", 0, 66, 0 },
            // music box
            { 92, 0, { { 0, 5, 7, 0 }, { 0, 9, 5, 7 }, { 5, 0, 7, 0 } },
              { { "clockwork", "................", "................", "x...x...x...x..." },
                { "tick", "................", "................", "x.x.x.x.x.x.x.x." },
                { "none", "................", "................", "................" } },
              "rim", "rim", { "r---------------", "r-------f-------", "r---f---o---f---" },
              { "x...x...x...x...", "x.x.x.x.x.x.x.x." }, "piano", "piano", "piano", 0, 74, 0, false, 0.5f, 1.0f },
            // orchestral
            { 96, 0, { { 0, 5, 7, 0 }, { 0, 9, 5, 7 }, { 9, 5, 0, 7 } },
              { { "timpani", "x.......x.......", "................", "................" },
                { "parade", "x...x...x...x...", "....x.xx....x.xx", "................" },
                { "none", "................", "................", "................" } },
              "snare", "ride", { "r-------f-------", "r---f---r---f---", "r-----r-f---o---" },
              { "x---------------", "x-x-x-x-x-x-x-x-" }, "strings", "strings", "brass", 0, 69, 0, false, 0.45f, 1.0f, "boom" },
            // phonk
            { 130, 1, { { 0, 0, 8, 10 }, { 0, 8, 7, 7 }, { 0, 3, 0, 1 } },
              { { "drift", "x.....x...x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "cowbell", "x..x......x..x..", "....x.......x...", "x..x..x.x..x.x.." },
                { "heavy", "x.....x.x.....x.", "....X.......X...", "x.x.x.x.x.x.x.x." } },
              "clap", "cowbell", { "r------r--r-----", "r--r---r--r-o---", "r.r..o.r.r..so.." },
              { "x---------------", "x---------------" }, "808", "pad", "square", 0, 65, 0, false, 0.3f, 0.6f },
            // piano
            { 88, 0, { { 0, 7, 9, 5 }, { 0, 4, 5, 7 }, { 9, 5, 0, 7 } },
              { { "none", "................", "................", "................" },
                { "soft pulse", "................", "................", "o...o...o...o..." },
                { "none", "................", "................", "................" } },
              "rim", "shaker", { "r-------f-------", "r---f---o---f---", "r-f-o-f-r-f-o-f-" },
              { "x---x---x---x---", "x-------x-------" }, "piano", "piano", "piano", 0, 72, 0, false, 0.6f, 1.0f },
            // string quartet
            { 100, 0, { { 0, 5, 7, 0 }, { 0, 9, 2, 7 }, { 5, 7, 4, 9 } },
              { { "none", "................", "................", "................" },
                { "none", "................", "................", "................" },
                { "none", "................", "................", "................" } },
              "rim", "shaker", { "r-------f-------", "r---f---r---f---", "r-f-o-f-r-f-o-f-" },
              { "x---x---x---x---", "x-x-x-x-x-x-x-x-" }, "strings", "strings", "strings", 0, 72, 0, false, 0.55f, 1.0f },
            // rave
            { 145, 1, { { 0, 0, 8, 10 }, { 0, 3, 8, 10 }, { 0, 0, 5, 3 } },
              { { "alarm", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "breaks", "x.x.......xx....", "....x..o.o..x...", "x.x.x.x.x.x.x.x." },
                { "stab", "x...x...x...x...", "....x.......x.xx", "xxoxxxoxxxoxxxox" } },
              "clap", "openhat", { "..r...r...r...r.", "..ro..ro..ro..ro", ".rro.rro.rro.rro" },
              { "x..x..x.........", "x.x...x..x.x...." }, "reese", "brass", "supersaw", 0.5f, 69, 0, false, 0.4f, 0.7f },
            // reggaeton
            { 94, 1, { { 0, 8, 3, 10 }, { 0, 5, 8, 7 }, { 8, 10, 0, 0 } },
              { { "dembow", "x...x...x...x...", "...x..x....x..x.", "x.x.x.x.x.x.x.x." },
                { "perreo", "x...x...x...x...", "...x..x....x..xx", "xxxxxxxxxxxxxxxx" },
                { "soft", "x...x...x...x...", "...x..x....x..x.", "..x...x...x...x." } },
              "snare", "hat", { "r.....o.r.......", "r..r..o.r..r..f.", "r..r..o.r..r.fo." },
              { "x..x..x.x..x..x.", "x---------------" }, "808", "pad", "pluck", 0.2f, 69, 0, false, 0.55f, 0.8f },
            // uplifting
            { 138, 1, { { 8, 10, 0, 0 }, { 0, 8, 3, 10 }, { 5, 8, 3, 10 } },
              { { "anthem", "x...x...x...x...", "....x.......x...", "..x...x...x...x." },
                { "lift", "x...x...x...x...", "....x.......x...", "oox.oox.oox.oox." },
                { "breakdown", "x...x...x...x...", "....x...x...x.xx", "..x...x...x...x." } },
              "clap", "openhat", { "..r...r...r...r.", "..rr..rr..rr..rr", ".rrr.rrr.rrr.rro" },
              { "x---------------", "x-x--x-x--x-x-x-" }, "bass", "supersaw", "supersaw", 0.7f, 71, 0, false, 0.4f, 1.0f },
            // vaporwave
            { 84, 0, { { 5, 4, 2, 0 }, { 0, 9, 5, 4 }, { 5, 2, 0, 9 } },
              { { "mall", "x.......x.x.....", "....x.......x...", "x.x.x.x.x.x.x.x." },
                { "slow jam", "x......x..x.....", "....x.......x...", "x.o.x.o.x.o.x.o." },
                { "float", "x...............", "........x.......", "x...x...x...x..." } },
              "snare", "hat", { "r-----r-o-------", "r-----r-r-------", "r--r--o-r-----f-" },
              { "x---------------", "x-------x-------" }, "sub", "epiano", "epiano", 0, 67, 0.15f, false, 0.4f, 0.6f },
        };

        struct Random
        {
            u32 state;
            explicit Random(u32 seed) : state(seed * 2654435761u + 0x9e3779b9u) { if (!state) state = 1; for (int i = 0; i < 4; i++) next(2); }
            u32 next(u32 below)
            {
                state ^= state << 13;
                state ^= state >> 17;
                state ^= state << 5;
                return below ? state % below : 0;
            }
            bool chance(float p) { return next(10000) < static_cast<u32>(std::max(0.0f, p) * 10000); }
        };

        constexpr u32 kStep = kBeat / 4;

        u32 styleNumber(const std::string& name)
        {
            for (u32 i = 0; i < kStyleCount; i++)
                if (name == kStyles[i]) return i;
            return kStyleCount;
        }

        // The track of that name, made if need be, with this instrument if it is new or the whole tune is being written.
        size_t trackFor(Song& song, const char* name, const char* kind, const std::string& preset, float volume, bool whole)
        {
            int at = findTrack(song, name);
            const bool fresh = at < 0;
            if (fresh || whole)
            {
                Instrument in;
                if (!setPreset(in, kind, preset)) setPreset(in, "synth", "lead");
                in.name = preset;
                song.instruments.push_back(std::move(in));
                if (fresh)
                {
                    Track t;
                    t.name = name;
                    t.volume = volume;
                    song.tracks.push_back(std::move(t));
                    at = static_cast<int>(song.tracks.size()) - 1;
                }
                song.tracks[static_cast<size_t>(at)].instrument = static_cast<u16>(song.instruments.size() - 1);
            }
            return static_cast<size_t>(at);
        }

        void put(Song& song, size_t track, std::vector<Note>&& notes)
        {
            Track& t = song.tracks[track];
            for (Note& n : notes) n.instrument = t.instrument;
            t.patterns.clear();
            t.clips.clear();
            t.notes = std::move(notes);
            sortNotes(t);
        }

        Note note(u32 start, u32 length, int key, float velocity)
        {
            Note n;
            n.start = start;
            n.length = std::max(1u, length);
            n.key = static_cast<float>(std::max(0, std::min(127, key)));
            n.velocity = velocity;
            return n;
        }

        // How many sixteenths a struck one lasts: itself and the "-" that follow.
        u32 held(const char* steps, u32 from)
        {
            u32 n = 1;
            while (from + n < 16 && steps[from + n] == '-') n++;
            return n;
        }

        std::vector<Note> drumLine(const char* steps, int bars, float swing)
        {
            std::vector<Note> out;
            for (int bar = 0; bar < bars; bar++)
                for (u32 i = 0; i < 16; i++)
                {
                    const char c = steps[i];
                    const float velocity = c == 'X' ? 1.0f : c == 'x' ? 0.75f : c == 'o' ? 0.45f : 0.0f;
                    if (velocity > 0)
                        out.push_back(note(bar * kBar + i * kStep + (i % 2 ? static_cast<u32>(swing * kStep) : 0), kStep, 60, velocity));
                }
            return out;
        }

        bool fits(const Chord& c, int key)
        {
            for (int tone : c.tones)
                if (((key - c.root - tone) % 12 + 12) % 12 == 0) return true;
            return false;
        }

        int toChord(const Chord& c, int key)
        {
            for (int d = 0; d < 7; d++)
            {
                if (fits(c, key - d)) return key - d;
                if (fits(c, key + d)) return key + d;
            }
            return key;
        }

        int walk(const Mode& mode, int key, int steps)
        {
            const int way = steps < 0 ? -1 : 1;
            for (int left = std::abs(steps), guard = 0; left > 0 && guard < 100; guard++)
            {
                key += way;
                if (inScale(mode, key)) left--;
            }
            return key;
        }

        // A bar of tune: where its notes start, and how each moves from the one before.
        struct Motif
        {
            std::vector<u32> at;
            std::vector<int> move;
        };

        Motif motif(Random& random, float busy, float jumps)
        {
            Motif m;
            // Notes fall on eighths, the beats likeliest, with a sixteenth here and there when busy.
            for (u32 i = 0; i < 16; i++)
            {
                const float likely = i == 0 ? 0.95f : i % 4 == 0 ? 0.4f + busy * 0.5f : i % 2 == 0 ? 0.15f + busy * 0.55f : std::max(0.0f, busy - 0.6f) * 0.5f;
                if (random.chance(likely)) m.at.push_back(i);
            }
            if (m.at.size() < 2) m.at = { 0, 8 };
            for (size_t i = 0; i < m.at.size(); i++)
            {
                const int size = random.chance(jumps * 0.6f) ? 2 + static_cast<int>(random.next(3)) : random.chance(0.15f) ? 0 : 1;
                m.move.push_back(random.next(2) ? size : -size);
            }
            return m;
        }

        // Eight bars: an idea, a second, the idea again, an ending that stays open; then the same with an ending home.
        std::vector<Note> melodyLine(const Style& style, const Mode& mode, const std::vector<Chord>& chords, int bars, Random& random, float busy, float jumps)
        {
            const Motif a = motif(random, busy, jumps), b = motif(random, busy, jumps);
            const int opening = static_cast<int>(random.next(3));       // which chord note the idea starts on
            std::vector<Note> out;
            for (int bar = 0; bar < bars; bar++)
            {
                const Chord& c = chords[bar % chords.size()];
                const bool ending = bar % 4 == 3 || bar + 1 == bars;
                const bool last = bar + 1 == bars || bar % 8 == 7;
                const Motif& m = bar % 4 == 1 ? b : a;
                int key = toChord(c, style.home - 3 + opening * 3);
                for (size_t i = 0; i < m.at.size(); i++)
                {
                    const u32 at = m.at[i];
                    if (ending && at >= 8) break;
                    if (i) key = walk(mode, key, m.move[i]);
                    if (key > style.home + 9) key = walk(mode, key, -4);
                    if (key < style.home - 7) key = walk(mode, key, 4);
                    const u32 next = i + 1 < m.at.size() && !(ending && m.at[i + 1] >= 8) ? m.at[i + 1] : ending ? 8 : 16;
                    if (at % 4 == 0 || next - at >= 4) key = toChord(c, key);       // the weighty ones belong to the chord
                    out.push_back(note(bar * kBar + at * kStep, (next - at) * kStep * 9 / 10, key, at == 0 ? 0.85f : at % 4 ? 0.65f : 0.75f));
                }
                if (ending)
                {
                    const int tonic = style.home - ((style.home - mode.root) % 12 + 12) % 12;
                    const int rest = last ? (fits(c, tonic) ? tonic : toChord(c, tonic)) : toChord(c, walk(mode, key, 1));
                    out.push_back(note(bar * kBar + 8 * kStep, 6 * kStep, rest, 0.8f));
                }
            }
            return out;
        }

        std::vector<Note> bassLine(const char* steps, const Mode& mode, const std::vector<Chord>& chords, int bars, float swing)
        {
            std::vector<Note> out;
            for (int bar = 0; bar < bars; bar++)
            {
                const Chord& c = chords[bar % chords.size()];
                const int root = 36 + c.root - (c.root > 7 ? 12 : 0);
                const int low = root < 31 ? root + 12 : root;
                for (u32 i = 0; i < 16; i++)
                {
                    const char s = steps[i];
                    if (s != 'r' && s != 'o' && s != 'f' && s != 't' && s != 's') continue;
                    const u32 start = bar * kBar + i * kStep + (i % 2 ? static_cast<u32>(swing * kStep) : 0);
                    out.push_back(note(start, held(steps, i) * kStep * 9 / 10, s == 't' ? walk(mode, low, 2) : s == 's' ? walk(mode, low + 12, -1) : low + (s == 'o' ? 12 : s == 'f' ? 7 : 0), i ? 0.75f : 0.9f));
                }
            }
            return out;
        }

        std::vector<Note> chordLine(const char* steps, const std::vector<Chord>& chords, int bars)
        {
            std::vector<Note> out;
            for (int bar = 0; bar < bars; bar++)
            {
                const Chord& c = chords[bar % chords.size()];
                const int base = 55 + ((c.root - 55) % 12 + 12) % 12;
                for (u32 i = 0; i < 16; i++)
                {
                    if (steps[i] != 'x') continue;
                    for (int tone : c.tones)
                        out.push_back(note(bar * kBar + i * kStep, held(steps, i) * kStep * 19 / 20, base + tone > 67 ? base + tone - 12 : base + tone, 0.55f));
                }
            }
            return out;
        }

        // A 303 line: which steps sound and which note each is are chosen anew for a take.
        std::string squelchSteps(Random& random, float busy)
        {
            static const char kNotes[] = "rrrrooofst";
            std::string steps;
            for (u32 i = 0; i < 16; i++)
                steps += i == 0 ? 'r' : random.chance(0.35f + busy * 0.55f) ? kNotes[random.next(10)] : steps.back() != '.' && random.chance(0.3f) ? '-' : '.';
            return steps;
        }

        Effect effect(const char* type, std::initializer_list<Param> knobs, const char* source = "")
        {
            Effect e = newEffect(type);
            for (const Param& want : knobs)
                for (Param& p : e.params)
                    if (p.name == want.name) p.value = want.value;
            e.source = source;
            return e;
        }
    }

    const char* beatName(const std::string& style, u32 beat)
    {
        const u32 s = styleNumber(style);
        return s < kStyleCount ? kAll[s].beats[beat % kBeatCount].name : "";
    }

    namespace
    {
        // A typical song, section by section; like sections are written alike, so a chorus comes back as itself.
        struct Section
        {
            const char* name;
            int bars;
        };
        const Section kSong[] = { { "intro", 4 }, { "verse", 8 }, { "chorus", 8 }, { "verse", 8 }, { "chorus", 8 }, { "bridge", 8 }, { "chorus", 8 }, { "outro", 4 } };

        bool isSection(const std::string& name)
        {
            return name == "intro" || name == "verse" || name == "chorus" || name == "bridge" || name == "outro";
        }

        // The six tracks, in order.
        const char* const kLines[] = { "kick", "snare", "hat", "bass", "chords", "melody" };
        constexpr u32 kLineCount = 6;

        const char* partOf(u32 line) { return line < 3 ? "drums" : kLines[line]; }

        struct Written
        {
            u32 round, beat, strike;            // the choices a take makes
            std::vector<Chord> chords;          // those of a single loop, or of the song as it stands; else by the section
        };

        std::vector<Chord> roundOf(const Style& style, const Mode& mode, u32 round)
        {
            std::vector<Chord> out;
            for (int i = 0; i < 4; i++)
            {
                const std::vector<int> notes = chordOn(mode, 48 + (mode.root + style.rounds[round % 3][i]) % 12);
                out.push_back({ notes[0] % 12, { 0, (notes[1] - notes[0]) % 12, (notes[2] - notes[0]) % 12 } });
            }
            return out;
        }

        // One line's notes over a section ("" for a plain loop), from its start.
        std::vector<Note> writeLine(u32 line, const std::string& kind, int bars, const Style& style, const Mode& mode, const Written& w,
                                    const Tune& tune, float busy, float jumps)
        {
            const bool intro = kind == "intro", verse = kind == "verse", chorus = kind == "chorus", bridge = kind == "bridge", outro = kind == "outro";
            const std::vector<Chord> chords = !w.chords.empty() ? w.chords : roundOf(style, mode, w.round + (chorus ? 1 : bridge ? 2 : 0));
            const Beat& b = style.beats[w.beat];
            // Drums and bass come in part of the way through an intro, and the kick after half a bridge.
            const auto from = [](std::vector<Note> notes, int bar) {
                notes.erase(std::remove_if(notes.begin(), notes.end(), [&](const Note& n) { return n.start < static_cast<u32>(bar) * kBar; }), notes.end());
                return notes;
            };
            const float swing = style.swing * 0.5f;
            if (line == 0) return from(drumLine(b.kick, bars, 0), intro || bridge ? bars / 2 : 0);
            if (line == 1) return intro || outro ? std::vector<Note>() : from(drumLine(b.snare, bars, swing), bridge ? bars / 2 : 0);
            if (line == 2) return drumLine(b.hat, bars, swing);
            if (line == 3)
            {
                Random random(tune.seed + 41 + (chorus ? 5 : bridge ? 9 : 0));
                const float full = chorus ? busy + 0.15f : busy;
                const u32 which = std::min(2u, static_cast<u32>(full * 2.2f + (Random(tune.seed + 11).next(100) < 35 ? 1.0f : 0.0f)));
                const std::string steps = style.squelch ? squelchSteps(random, full) : std::string(style.bass[bridge ? 0 : which]);
                return from(bassLine(steps.c_str(), mode, chords, bars, style.swing), intro ? bars / 2 : 0);
            }
            if (line == 4) return chordLine(style.chords[bridge || intro || outro ? 0 : w.strike], chords, bars);
            if (intro) return {};
            // The verse, the chorus and the bridge each have their own tune; the chorus sits higher and is fuller.
            Style higher = style;
            if (chorus) higher.home += 3;
            Random random(tune.seed + (chorus ? 57 : bridge ? 91 : 23));
            const float full = style.leadBusy * (verse ? busy * 0.8f : chorus ? std::min(1.0f, busy + 0.15f) : bridge ? busy * 0.6f : busy);
            std::vector<Note> notes = melodyLine(higher, mode, chords, bars, random, full, bridge ? std::min(1.0f, jumps + 0.2f) : jumps);
            if (outro)
            {
                // The tune comes to rest: the key's own note, held.
                const int tonic = style.home - ((style.home - mode.root) % 12 + 12) % 12;
                notes = { note(0, 2 * kBar, tonic, 0.7f) };
            }
            return notes;
        }

        // Where the sections are, read off the song's patterns: (name, start, bars).
        struct Placed
        {
            std::string name;
            u32 start;
            int bars;
        };
        std::vector<Placed> sectionsOf(const Song& song)
        {
            std::vector<Placed> out;
            for (const char* line : kLines)
            {
                const int at = findTrack(song, line);
                if (at < 0) continue;
                const Track& t = song.tracks[static_cast<size_t>(at)];
                for (const Clip& c : t.clips)
                    if (c.pattern < t.patterns.size() && isSection(t.patterns[c.pattern].name)
                        && std::none_of(out.begin(), out.end(), [&](const Placed& p) { return p.start == c.start; }))
                        out.push_back({ t.patterns[c.pattern].name, c.start, static_cast<int>(t.patterns[c.pattern].length / kBar) });
            }
            std::sort(out.begin(), out.end(), [](const Placed& a, const Placed& b) { return a.start < b.start; });
            return out;
        }

        // A line given a pattern to each kind of section, placed where the sections are.
        void putSections(Song& song, size_t track, u32 line, const std::vector<Placed>& placed, const Style& style, const Mode& mode,
                         const Written& written, const std::vector<Chord>& heard, const Tune& tune, float busy, float jumps)
        {
            Track& t = song.tracks[track];
            t.patterns.clear();
            t.clips.clear();
            t.notes.clear();
            for (const Placed& p : placed)
            {
                size_t which = 0;
                while (which < t.patterns.size() && t.patterns[which].name != p.name) which++;
                if (which == t.patterns.size())
                {
                    Written w = written;
                    // Written again alone, a line takes the chords the others have in that section.
                    for (u32 bar = p.start / kBar; !heard.empty() && bar < p.start / kBar + static_cast<u32>(p.bars); bar++)
                        w.chords.push_back(heard[std::min<size_t>(bar, heard.size() - 1)]);
                    Pattern made;
                    made.name = p.name;
                    made.length = static_cast<u32>(p.bars) * kBar;
                    made.notes = writeLine(line, p.name, p.bars, style, mode, w, tune, busy, jumps);
                    for (Note& n : made.notes) n.instrument = t.instrument;
                    t.patterns.push_back(std::move(made));
                }
                t.clips.push_back({ p.start, static_cast<u16>(which) });
            }
            arrange(t);
        }
    }

    bool compose(Song& song, const Tune& tune, std::string& said)
    {
        const bool whole = tune.part.empty();
        if (!whole && std::none_of(std::begin(kTuneParts), std::end(kTuneParts), [&](const char* p) { return tune.part == p; }))
        {
            said = "part is drums, bass, chords or melody";
            return false;
        }
        u32 s = styleNumber(tune.style);
        if (s == kStyleCount)
        {
            if (!tune.style.empty())
            {
                said = "the types are";
                for (const char* known : kStyles) said += std::string(" ") + known + ",";
                said.pop_back();
                return false;
            }
            s = 0;
            for (u32 i = 1; i < kStyleCount; i++)
                if (std::fabs(kAll[i].bpm - song.tempo[0].bpm) < std::fabs(kAll[s].bpm - song.tempo[0].bpm)) s = i;
        }
        const Style& style = kAll[s];
        const float busy = std::max(0.0f, std::min(1.0f, tune.busy)), jumps = std::max(0.0f, std::min(1.0f, tune.jumps));

        Random choose(tune.seed);
        Written written;
        written.round = choose.next(3);
        written.beat = choose.next(kBeatCount - (std::string(style.beats[2].name) == "none" ? 1 : 0));
        written.strike = choose.next(2);
        if (tune.beat >= 0) written.beat = static_cast<u32>(tune.beat) % kBeatCount;
        static const int kRoots[2][5] = { { 0, 7, 5, 2, 3 }, { 9, 4, 2, 7, 0 } };        // easy keys, major and minor
        const int root = tune.root >= 0 ? tune.root % 12 : kRoots[style.scale][choose.next(5)];
        Mode mode{ root, style.scale };

        // The sections: a typical song's if one is asked for, or those the song already has.
        std::vector<Placed> placed;
        if (whole && tune.sections)
        {
            u32 at = 0;
            for (const Section& section : kSong)
            {
                placed.push_back({ section.name, at, section.bars });
                at += static_cast<u32>(section.bars) * kBar;
            }
        }
        else if (!whole) placed = sectionsOf(song);

        int bars = std::max(1, std::min(64, tune.bars));
        std::vector<Chord> heard;
        if (whole)
        {
            song.tempo = { { 0, static_cast<float>(style.bpm) } };
            song.length = placed.empty() ? static_cast<u32>(bars) * kBar : placed.back().start + static_cast<u32>(placed.back().bars) * kBar;
            if (placed.empty()) written.chords = roundOf(style, mode, written.round);
        }
        else
        {
            bars = static_cast<int>(std::max(1u, (song.length + kBar - 1) / kBar));
            if (tune.part != "drums")
            {
                // What is already there says the key and the chords: the part being written does not get a say.
                const int self = findTrack(song, tune.part == "chords" ? "melody" : tune.part);
                mode = guessKey(song, tune.part == "chords" ? -1 : self);
                heard = guessChords(song, mode, tune.part == "chords" ? -1 : self);
                if (placed.empty()) written.chords = heard;
            }
        }

        const std::string drums[3] = { style.kickDrum, style.snare, style.hat };
        const float volume[kLineCount] = { 0.9f, 0.5f, 0.25f, 0.6f, 0.3f, style.leadVolume };
        const char* const synth[3] = { style.bassSynth, style.chordSynth, style.leadSynth };
        for (u32 line = 0; line < kLineCount; line++)
        {
            if (!whole && tune.part != partOf(line)) continue;
            const size_t at = trackFor(song, kLines[line], line < 3 ? "drum" : "synth", line < 3 ? drums[line] : std::string(synth[line - 3]), volume[line], whole);
            if (!placed.empty()) putSections(song, at, line, placed, style, mode, written, heard, tune, busy, jumps);
            else put(song, at, writeLine(line, "", bars, style, mode, written, tune, busy, jumps));
            if (!whole || line < 3) continue;
            if (line == 5) song.tracks[at].volume = style.leadVolume;
            std::vector<Effect>& effects = song.tracks[at].effects;
            effects.clear();
            if (line == 3 && style.squelch)
                effects = { effect("filter", { { "cutoff", 500 }, { "resonance", 6 }, { "sweepTo", 3500 }, { "sweepBars", static_cast<float>(std::min(32, bars)) } }),
                            effect("drive", { { "amount", 3 } }), effect("delay", { { "mix", 0.18f }, { "beats", 0.75f } }) };
            if (line < 5 && style.pump > 0) effects.push_back(effect("pump", { { "depth", style.pump } }, "kick"));
            if (line == 4) effects.push_back(effect("reverb", { { "mix", 0.25f } }));
            if (line == 5) effects = { effect("delay", { { "mix", 0.2f } }), effect("reverb", { { "mix", 0.2f } }) };
        }

        std::string wrote = whole ? " drums (\"" + std::string(style.beats[written.beat].name) + "\") bass chords melody"
                                  : tune.part == "drums" ? " drums (\"" + std::string(style.beats[written.beat].name) + "\")" : " " + tune.part;
        if (whole && !placed.empty()) wrote += ", as intro, verse, chorus, verse, chorus, bridge, chorus, outro";
        said = std::string(kStyles[s]) + " in " + modeName(mode) + ", take " + std::to_string(tune.seed) + ": wrote" + wrote;
        return true;
    }

    // --- Words sung ---

    int guessSyllables(const std::string& word)
    {
        int count = 0;
        bool vowel = false;
        std::string w;
        for (char c : word)
            if (isalpha(static_cast<unsigned char>(c))) w += static_cast<char>(tolower(static_cast<unsigned char>(c)));
        for (char c : w)
        {
            const bool is = std::string("aeiouy").find(c) != std::string::npos;
            if (is && !vowel) count++;
            vowel = is;
        }
        // A last "e" is not said ("time"), except in "-le" ("little").
        if (count > 1 && w.size() > 2 && w.back() == 'e' && w[w.size() - 2] != 'l' && std::string("aeiouy").find(w[w.size() - 2]) == std::string::npos) count--;
        return std::max(1, count);
    }

    namespace
    {
        // A lyric line as the syllables the singer is given: a long word's letters shared out, "-" joining them.
        std::vector<std::string> sungAs(const std::string& line, const std::function<int(const std::string&)>& syllables)
        {
            std::vector<std::string> out;
            std::string word;
            for (size_t i = 0; i <= line.size(); i++)
            {
                const char c = i < line.size() ? line[i] : ' ';
                if (isalpha(static_cast<unsigned char>(c)) || c == '\'')
                {
                    word += static_cast<char>(tolower(static_cast<unsigned char>(c)));
                    continue;
                }
                if (word.empty()) continue;
                const size_t n = std::min(word.size(), static_cast<size_t>(std::max(1, std::min(8, syllables(word)))));
                for (size_t k = 0; k < n; k++)
                {
                    const size_t a = word.size() * k / n, b = word.size() * (k + 1) / n;
                    out.push_back(word.substr(a, b - a) + (k + 1 < n ? "-" : ""));
                }
                word.clear();
            }
            return out;
        }

        // Where a line of so many syllables falls in its two bars (32 sixteenths): on eighths while they fit, leaning
        // to the beats, the last one held.
        std::vector<u32> rhythm(size_t count, Random& random)
        {
            const u32 grid = count <= 12 ? 2 : 1, room = 24;     // the last syllable starts within the first 12 beats' eighths
            std::vector<u32> at;
            double place = 0;
            const double each = std::min(4.0, static_cast<double>(room) / std::max<size_t>(1, count));
            for (size_t i = 0; i < count; i++)
            {
                u32 p = static_cast<u32>(place / grid + 0.5) * grid;
                if (i && random.chance(0.25f)) p += grid;        // pushed off the beat
                if (!at.empty() && p <= at.back()) p = at.back() + grid;
                if (p > 30) break;
                at.push_back(p);
                place += each;
            }
            return at;
        }
    }

    bool singWords(Song& song, const std::string& words, u32 seed, const std::string& singer,
                   const std::function<int(const std::string&)>& syllables, std::string& said)
    {
        // The lines under their headings.
        std::vector<std::vector<std::string>> verse, chorus, bridge;
        std::vector<std::vector<std::string>>* into = &verse;
        for (size_t at = 0; at < words.size();)
        {
            const size_t end = std::min(words.find('\n', at), words.size());
            const std::string line = words.substr(at, end - at);
            at = end + 1;
            const size_t first = line.find_first_not_of(" \t\r");
            if (first == std::string::npos || line[first] == '#') continue;
            if (line[first] == '[')
            {
                into = line.compare(first, 8, "[chorus]") == 0 ? &chorus : line.compare(first, 8, "[bridge]") == 0 ? &bridge : &verse;
                continue;
            }
            std::vector<std::string> sung = sungAs(line, syllables);
            if (!sung.empty()) into->push_back(std::move(sung));
        }
        if (verse.empty() && chorus.empty() && bridge.empty())
        {
            said = "there are no words to sing";
            return false;
        }

        // Where to sing: the song's verses, choruses and bridge, or all of a song without sections.
        std::vector<Placed> placed = sectionsOf(song);
        const u32 bars = std::max(1u, (song.length + kBar - 1) / kBar);
        const bool plain = placed.empty();
        if (plain) placed = { { "verse", 0, static_cast<int>(bars) } };

        int own = findTrack(song, "vocal");
        const Mode mode = guessKey(song, own);
        const std::vector<Chord> chords = guessChords(song, mode, own);

        Instrument in;
        if (!setPreset(in, "singer", singer))
        {
            said = "there is no singer \"" + singer + "\"";
            return false;
        }
        in.name = singer;
        song.instruments.push_back(std::move(in));
        if (own < 0)
        {
            Track t;
            t.name = "vocal";
            t.volume = 1.25f;
            t.effects = { effect("eq", { { "low", -4 }, { "mid", 1 }, { "high", 3 } }), effect("compressor", { { "threshold", -20 }, { "ratio", 3 }, { "makeup", 4 } }),
                          effect("delay", { { "mix", 0.12f } }), effect("reverb", { { "mix", 0.18f } }) };
            song.tracks.push_back(std::move(t));
            own = static_cast<int>(song.tracks.size()) - 1;
        }
        Track& vocal = song.tracks[static_cast<size_t>(own)];
        vocal.instrument = static_cast<u16>(song.instruments.size() - 1);

        // The key's own note at the bottom of a comfortable singing range, about A3 to G4.
        int home = 57;
        while (home % 12 != mode.root) home++;
        if (home > 64) home -= 12;

        std::vector<Note> notes;
        size_t verseLine = 0, cut = 0;
        for (const Placed& p : placed)
        {
            const bool isChorus = p.name == "chorus";
            const std::vector<std::vector<std::string>>& lines = isChorus ? chorus : p.name == "bridge" ? bridge : verse;
            if ((!plain && p.name != "verse" && !isChorus && p.name != "bridge") || lines.empty()) continue;
            const int here = std::max(1, p.bars / 2);
            for (int k = 0; k < here; k++)
            {
                // A verse goes on through the words; a chorus and a bridge are the same each time.
                const size_t which = (p.name == "verse" ? verseLine++ : static_cast<size_t>(k)) % lines.size();
                const std::vector<std::string>& sung = lines[which];
                // The same line has the same tune wherever it is; lines one and three of a four share theirs.
                Random shape(seed + (isChorus ? 500 : p.name == "bridge" ? 900 : 100) + static_cast<u32>(k % 4 == 2 ? 0 : k % 4));
                const std::vector<u32> at = rhythm(sung.size(), shape);
                cut += sung.size() - at.size();
                const u32 from = p.start + static_cast<u32>(k) * 2 * kBar;
                int key = home + (isChorus ? 5 : 2) + static_cast<int>(shape.next(3));
                for (size_t i = 0; i < at.size(); i++)
                {
                    const u32 bar = (from + at[i] * kStep) / kBar;
                    const Chord& c = chords[std::min<size_t>(bar, chords.size() - 1)];
                    if (i)
                    {
                        static const int kMoves[] = { -2, -1, -1, 0, 0, 1, 1, 2 };
                        key = walk(mode, key, kMoves[shape.next(8)]);
                    }
                    while (key > home + 10) key = walk(mode, key, -2);
                    while (key < home - 2) key = walk(mode, key, 2);
                    const bool last = i + 1 == at.size();
                    if (at[i] % 8 == 0 || last) key = toChord(c, key);
                    if (last && k % 4 == 3) key = fits(c, home) ? home : toChord(c, home + 2);
                    const u32 next = last ? 30 : at[i + 1];
                    const u32 long_ = last ? std::min(next - at[i], 12u) : next - at[i];
                    Note n = note(from + at[i] * kStep, long_ * kStep - kStep / 6, key, 0.9f);
                    n.lyric = sung[i];
                    n.instrument = vocal.instrument;
                    notes.push_back(std::move(n));
                }
            }
        }
        if (notes.empty())
        {
            said = "the words' headings match no part of the song";
            return false;
        }
        vocal.patterns.clear();
        vocal.clips.clear();
        vocal.notes = std::move(notes);
        sortNotes(vocal);
        const int melody = findTrack(song, "melody");
        if (melody >= 0) song.tracks[static_cast<size_t>(melody)].mute = true;
        said = "the vocal is written, " + std::to_string(song.tracks[static_cast<size_t>(own)].notes.size()) + " syllables"
            + (cut ? "; " + std::to_string(cut) + " left out of lines too long for two bars" : "") + (melody >= 0 ? "; the melody track is muted" : "");
        return true;
    }
}
