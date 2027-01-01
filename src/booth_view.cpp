// The voice booth's screen: a voice chosen or made, then one thing to sing at a time.
#include "ui_app.h"

#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <cmath>

namespace studio
{
    namespace
    {
        const char* const kNotes[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        std::string keyName(int key) { return kNotes[key % 12] + std::to_string(key / 12 - 1); }
    }

    void App::boothOpen()
    {
        Booth& b = booth;
        b.list = exercises(b.voice.range);
        b.kept.assign(b.list.size(), -1.0f);
        for (size_t i = 0; i < b.list.size(); i++) b.kept[i] = keptTake(b.voice, b.list[i]);
        b.at = 0;
        while (b.at + 1 < b.list.size() && b.kept[b.at] >= 0) b.at++;
        boothForget();
    }

    // What was shown of the last take, gone: another exercise is up.
    void App::boothForget()
    {
        booth.take.clear();
        booth.trace.clear();
        booth.report = TakeReport();
        booth.pending = false;
        booth.sound.clear();
        booth.soundAt = 0;
    }

    void App::boothStart()
    {
        Booth& b = booth;
        if (b.voice.name.empty() || b.at >= b.list.size()) return;
        if (output ? !output->listen(true) : b.fake.empty()) { message = "There is no microphone to record from."; return; }
        std::lock_guard<std::mutex> held(lock);
        playing = false;
        boothForget();
        b.recording = true;
        b.heardAt = 0;
        b.fakeAt = 0;
        // Counted in; and the notes with it only if asked, which wants headphones.
        const Exercise& e = b.list[b.at];
        boothDrain();                   // what the meter hadn't taken is no part of the take
        b.sound = guideSound(e, true, b.guided);
        // The first note, given over the second and third clicks, and gone before the singing.
        if (!e.notes.empty())
        {
            const std::vector<float> tone = toneSound(e.notes[0].key, e.beat * 1.8f);
            const size_t from = static_cast<size_t>(e.beat * kRate);
            for (size_t i = 0; i < tone.size() && from + i < b.sound.size(); i++) b.sound[from + i] += tone[i];
        }
        message = "The clicks give you the first note: sing when all four are done. Space stops.";
    }

    // Done, or given up: looked over, and kept if it is good.
    void App::boothStop(bool abandon)
    {
        Booth& b = booth;
        if (!b.recording) return;
        b.recording = false;
        if (output) output->listen(false);
        b.metering = false;             // the meter opens it again
        {
            std::lock_guard<std::mutex> held(lock);
            b.sound.clear();
            b.soundAt = 0;
        }
        if (abandon || b.take.size() < kRate) { b.take.clear(); b.trace.clear(); return; }
        b.report = lookAtTake(b.list[b.at], b.take);
        b.pending = !b.report.good;
        if (b.report.good) boothKeep();
        message = b.report.says;
    }

    void App::boothKeep()
    {
        Booth& b = booth;
        std::string why;
        if (b.take.empty()) return;
        if (!saveTake(b.voice, b.list[b.at], b.take, b.report, why)) { message = why; return; }
        b.kept[b.at] = b.report.sung;
        b.pending = false;
    }

    // What the microphone has heard, brought to our rate with nothing dropped between one hearing and the next.
    void App::boothGather()
    {
        Booth& b = booth;
        if (!b.recording) return;
        const size_t want = static_cast<size_t>(b.list[b.at].length() * kRate);
        float heard[8192];
        if (output)
        {
            const double step = static_cast<double>(output->hearingRate() ? output->hearingRate() : kRate) / kRate;
            for (nx::u32 n; (n = output->heard(heard, 8192)) > 0 && b.take.size() < want;)
            {
                for (; b.heardAt < n && b.take.size() < want; b.heardAt += step)
                    b.take.push_back(static_cast<short>(std::max(-1.0f, std::min(1.0f, heard[static_cast<size_t>(b.heardAt)])) * 32767));
                b.heardAt = std::max(0.0, b.heardAt - n);
            }
        }
        else
        {
            // A script's own microphone: a frame of its recording at a time.
            for (u32 i = 0; i < 800 && b.take.size() < want; i++, b.fakeAt++) b.take.push_back(b.fakeAt < b.fake.size() ? b.fake[b.fakeAt] : 0);
        }
        // The pitch as it goes, to be seen.
        while (b.take.size() > (b.trace.size() + 1) * 2400 + 2048)
        {
            const float hz = pitchAt(b.take, b.trace.size() * 2400);
            b.trace.push_back(hz > 0 ? 69 + 12 * std::log2(hz / 440) : 0.0f);
        }
        if (b.take.size() >= want) boothStop(false);
    }

    // What has been heard and not taken, let go: a recording begins from now.
    void App::boothDrain()
    {
        if (!booth.metering) return;
        booth.metering = false;
        float old[8192];
        while (output->heard(old, 8192)) {}
    }

    // In the booth the chosen microphone is listened to all along, to show that it is the one that hears.
    void App::boothMeter()
    {
        Booth& b = booth;
        const bool here = view == 3 && !recording;
        float top = 0;
        if (b.recording)
        {
            for (size_t i = b.take.size() > 800 ? b.take.size() - 800 : 0; i < b.take.size(); i++) top = std::max(top, std::fabs(b.take[i] / 32768.0f));
        }
        else if (!here)
        {
            if (b.metering && !recording) output->listen(false);
            b.metering = b.deaf = false;
        }
        else if (output)
        {
            if (!b.metering && !b.deaf) { b.metering = output->listen(true); b.deaf = !b.metering; }
            float heard[8192];
            if (b.metering)
                for (nx::u32 n; (n = output->heard(heard, 8192)) > 0;)
                    for (nx::u32 i = 0; i < n; i++) top = std::max(top, std::fabs(heard[i]));
        }
        else
        {
            for (u32 i = 0; i < 800 && !b.fake.empty(); i++) top = std::max(top, std::fabs(b.fake[(b.fakeMeter++) % b.fake.size()] / 32768.0f));
        }
        b.level = std::max(top, b.level * 0.9f);   // up at once, down gently
    }

    namespace
    {
        std::string microphoneFile() { return voicesFolder() + "\\..\\microphone.txt"; }
    }

    // The microphones there are, and the one kept from last time made the one listened to.
    void App::boothMicrophones()
    {
        Booth& b = booth;
        nx::AudioOutput* asked = output ? output : nx::createAudioOutput();
        if (!asked) return;
        char names[16][128] = {};
        const u32 count = std::min<u32>(16, asked->devices(true, names, 16));
        b.microphones.assign(names, names + count);
        std::string saved;
        if (readWhole(microphoneFile(), saved)) b.microphone = saved.substr(0, saved.find_first_of("\r\n"));
        // One no longer plugged in gives way to the system's own.
        if (std::find(b.microphones.begin(), b.microphones.end(), b.microphone) == b.microphones.end()) b.microphone.clear();
        if (output) output->choose(true, b.microphone.c_str());
        else nx::destroy(asked);
    }

    // "Microphone: ..." with a step either way through those there are.
    void App::microphonePicker(float x, float y)
    {
        Booth& b = booth;
        text("Microphone", x, y + 4, rgb(0x8d98a6), true);
        int step = 0;
        if (button("<", x + 86, y, 26, 22)) step = -1;
        if (button(">", x + 456, y, 26, 22)) step = 1;
        canvas.roundRect(x + 116, y, 336, 22, 4, rgb(0x2b323b));
        std::string shown = b.microphone.empty() ? "Windows' default" : b.microphone;
        if (shown.size() > 48) shown = shown.substr(0, 46) + "...";
        text(shown, x + 124, y + 4, rgb(0xe6eaf0), true);
        // How loud it hears, from -60 dB to full scale.
        const float loud = std::max(0.0f, std::min(1.0f, 1 + 20 * std::log10(std::max(b.level, 0.000001f)) / 60));
        canvas.rect(x + 498, y + 5, 240, 12, rgb(0x2b323b));
        canvas.rect(x + 498, y + 5, 240 * loud, 12, rgb(b.level > 0.97f ? 0xd96a5b : 0x8fd16a));
        text(b.deaf ? "This one can't be opened" : b.level > 0.01f ? "Hearing you" : "Speak to test it", x + 748, y + 4, rgb(b.deaf ? 0xe8b06a : 0x8d98a6), true);
        if (!step || b.recording) return;
        if (b.metering) output->listen(false);  // the meter opens the next one
        b.metering = b.deaf = false;
        b.level = 0;
        boothMicrophones();                     // one may have been plugged in since
        const int count = static_cast<int>(b.microphones.size()) + 1;
        const auto found = std::find(b.microphones.begin(), b.microphones.end(), b.microphone);
        const int now = found == b.microphones.end() ? 0 : static_cast<int>(found - b.microphones.begin()) + 1;
        const int next = (now + step + count) % count;
        b.microphone = next ? b.microphones[static_cast<size_t>(next - 1)] : std::string();
        writeWhole(microphoneFile(), b.microphone + "\n");
        if (output) output->choose(true, b.microphone.c_str());
    }

    void App::boothView(float x, float y, float w, float h)
    {
        Booth& b = booth;
        canvas.rect(x, y, w, h, rgb(0x171b21));
        float px = x + 24, py = y + 18;
        const Color plain = rgb(0xe6eaf0), soft = rgb(0x8d98a6);

        if (b.voice.name.empty())
        {
            text("Voice booth", px, py, rgb(0xd9a05b));
            py += 30;
            text("Sing what you are shown, a line at a time. The takes are kept on this computer, to learn a singing voice from later.", px, py, plain, true);
            py += 18;
            text("About 30 minutes of singing gives a first rough voice; more is better. A quiet room and headphones help.", px, py, soft, true);
            py += 34;
            text("Name of the voice (type it)", px, py, soft, true);
            py += 18;
            // Typing goes here: lit round its edge, with a caret that blinks.
            canvas.roundRect(px - 2, py - 2, 324, 30, 5, rgb(0xd9a05b));
            canvas.roundRect(px, py, 320, 26, 4, rgb(0x2b323b));
            text(b.name, px + 8, py + 5, plain, true);
            if (std::fmod(platform->seconds(), 1.0) < 0.6) canvas.rect(px + 9 + canvas.measure(*tiny, b.name.c_str()).x, py + 5, 2, 16, rgb(0xffffff));
            for (char c : typed)
            {
                if (c == 8) { if (!b.name.empty()) b.name.pop_back(); }
                else if (c >= 32 && b.name.size() < 40) b.name += c;
            }
            py += 42;
            text("Where the voice sits", px, py, soft, true);
            py += 18;
            for (u32 i = 0; i < kRangeCount; i++)
                if (button(std::string(kRanges[i]) + "  from " + keyName(45 + 6 * static_cast<int>(i)), px + i * 138, py, 132, 26, b.range == static_cast<int>(i))) b.range = static_cast<int>(i);
            py += 42;
            if (button(b.agreed ? "x" : "", px, py, 22, 22, b.agreed)) b.agreed = !b.agreed;
            text("This is my own voice, or the singer has agreed in writing to it being learned.", px + 32, py + 4, plain, true);
            py += 34;
            microphonePicker(px, py);
            py += 34;
            if (button("Start recording", px, py, 160, 30, false, 0x6b5636))
            {
                std::string why;
                if (makeVoice(b.voice, b.name, b.range, b.agreed, why)) boothOpen();
                else message = why;
            }
            py += 52;
            if (!b.names.empty()) text("Carry on with", px, py, soft, true);
            py += 18;
            for (size_t i = 0; i < b.names.size() && i < 6; i++)
                if (button(b.names[i], px + i * 138, py, 132, 26))
                {
                    std::string why;
                    if (openVoice(b.voice, b.names[i], why)) boothOpen();
                    else message = why;
                }
            text("Kept in " + voicesFolder(), px, y + h - 24, soft, true);
            return;
        }

        const Exercise& e = b.list[b.at];
        size_t done = 0;
        float sung = 0;
        for (float k : b.kept)
            if (k >= 0) { done++; sung += k; }
        char line[200];
        snprintf(line, sizeof(line), "%s (%s)    %zu of %zu kept    %.1f minutes sung, of 30 for a first voice", b.voice.name.c_str(), kRanges[std::max(0, std::min(3, b.voice.range))], done,
                 b.list.size(), sung / 60);
        text(line, px, py, soft, true);
        if (button("Change voice", x + w - 128, py - 4, 104, 24) && !b.recording)
        {
            b.voice = VoiceSet();
            b.names = voiceNames();
            boothForget();
            return;
        }
        canvas.rect(px, py + 22, w - 48, 4, rgb(0x2b323b));
        canvas.rect(px, py + 22, (w - 48) * std::min(1.0f, sung / 1800), 4, rgb(0xd9a05b));
        py += 32;
        microphonePicker(px, py);
        py += 34;
        snprintf(line, sizeof(line), "%zu. %s%s", b.at + 1, e.title.c_str(), b.kept[b.at] >= 0 ? "   (kept)" : "");
        text(line, px, py, rgb(0xd9a05b));
        py += 34;

        // The words, and the notes under them, along the take's time.
        const float gx = px, gw = w - 48, gh = std::max(120.0f, std::min(300.0f, h - 310));
        const float seconds = e.length();
        const float now = b.recording ? static_cast<float>(b.take.size()) / kRate : -1;
        float low = 200, high = 0;
        for (const SungNote& n : e.notes) { low = std::min(low, n.key); high = std::max(high, n.key); }
        low -= 5;
        high += 5;
        const float gy = py + 30;
        canvas.rect(gx, gy, gw, gh, rgb(0x1e242c));
        auto across = [&](float t) { return gx + t / seconds * gw; };
        auto up = [&](float key) { return gy + (high - key) / (high - low) * gh; };
        for (int beat = 0; beat < 4; beat++)
        {
            const bool lit = now >= beat * e.beat && now < e.leadIn();
            canvas.circle(across(beat * e.beat) + 8, gy + gh - 14, 6, rgb(lit ? 0xd9a05b : 0x47515d));
        }
        for (const SungNote& n : e.notes)
        {
            const bool here = now >= n.start && now < n.start + n.length;
            const float nx0 = across(n.start), nw = n.length / seconds * gw;
            canvas.roundRect(nx0 + 1, up(n.key) - 6, std::max(3.0f, nw - 2), 12, 3, rgb(here ? 0xffd9a0 : 0x4f6480));
            if (!b.recording && pressed && over(nx0, gy, nw, gh))
            {
                b.sound = toneSound(n.key, 1.5f);        // (the screen is drawn with the song held)
                b.soundAt = 0;
            }
            text(n.text, nx0 + 3, py, here ? rgb(0xffd9a0) : plain, nw < 34);
            if (nw > 40) text(keyName(static_cast<int>(n.key + 0.5f)), nx0 + 3, up(n.key) + 8, soft, true);
        }
        // What was sung, moved by octaves to lie by the notes.
        for (size_t i = 0; i < b.trace.size(); i++)
        {
            if (b.trace[i] <= 0) continue;
            float key = b.trace[i];
            const float middle = (low + high) / 2;
            key -= 12 * std::floor((key - middle) / 12 + 0.5f);
            if (key < low || key > high) continue;
            canvas.rect(across(i * 0.05f), up(key) - 2, 4, 4, rgb(0x8fd16a));
        }
        if (now >= 0) canvas.rect(across(now), gy, 2, gh, rgb(0xd9a05b));
        py = gy + gh + 14;

        // How loud it is coming in.
        float level = 0;
        for (size_t i = b.take.size() > 2400 ? b.take.size() - 2400 : 0; i < b.take.size(); i++) level = std::max(level, std::fabs(b.take[i] / 32768.0f));
        canvas.rect(px, py, 300, 8, rgb(0x2b323b));
        if (b.recording) canvas.rect(px, py, 300 * std::min(1.0f, level), 8, rgb(level > 0.97f ? 0xd96a5b : 0x8fd16a));
        // Which way to go, while singing a note.
        if (now >= 0 && !b.trace.empty() && b.trace.back() > 0)
            for (const SungNote& n : e.notes)
                if (now >= n.start && now < n.start + n.length)
                {
                    float off = b.trace.back() - n.key;
                    off -= 12 * std::floor(off / 12 + 0.5f);        // an octave away is as good
                    const bool on = std::fabs(off) < 0.5f;
                    text(keyName(static_cast<int>(n.key + 0.5f)) + (on ? ": on the note" : off < 0 ? ": sing higher" : ": sing lower"), px + 312, py - 4, rgb(on ? 0x8fd16a : 0xe8b06a));
                }
        py += 18;
        if (!b.recording && !b.report.says.empty())
        {
            text(b.report.says, px, py, rgb(b.report.good ? 0x8fd16a : 0xe8b06a));
            snprintf(line, sizeof(line), "peak %.0f dB, voice %.0f dB, room %.0f dB, %.1f semitones from the notes%s", b.report.peak, b.report.loud, b.report.noise, b.report.off,
                     b.report.good ? "" : "   (not kept yet)");
            text(line, px, py + 26, soft, true);
        }
        py += 52;

        float bx = px;
        auto press = [&](const std::string& label, float bw, bool lit = false, unsigned colour = 0x47515d) {
            const bool hit_ = button(label, bx, py, bw, 30, lit, colour);
            bx += bw + 8;
            return hit_;
        };
        if (press(b.recording ? "Stop" : b.kept[b.at] >= 0 || b.pending ? "Record again" : "Record", 120, b.recording, 0x7a4038)) act = b.recording ? "booth-stop" : "booth-record";
        if (press("Give me the note", 130) && !b.recording && !e.notes.empty())
        {
            b.sound = toneSound(e.notes[0].key, 2.5f);
            b.soundAt = 0;
        }
        if (press("Hear the notes", 120) && !b.recording) { b.sound = guideSound(e, false, true); b.soundAt = static_cast<size_t>(e.leadIn() * kRate); }
        if (press("Play my take", 110) && !b.recording)
        {
            std::vector<short> mine = b.take;
            if (mine.empty()) readTake(b.voice, e, mine);
            b.sound.clear();
            for (short s : mine) b.sound.push_back(s / 32768.0f);
            b.soundAt = 0;
        }
        if (press("Play it tuned", 110) && !b.recording)
        {
            std::vector<short> mine = b.take;
            if (mine.empty()) readTake(b.voice, e, mine);
            b.sound.clear();
            for (short s : tuneTake(e, mine)) b.sound.push_back(s / 32768.0f);
            b.soundAt = 0;
        }
        if (b.pending && press("Keep anyway", 110)) boothKeep();
        if (press("<", 34) && !b.recording && b.at > 0) { b.at--; boothForget(); }
        if (press(">", 34) && !b.recording && b.at + 1 < b.list.size()) { b.at++; boothForget(); }
        if (press("Next not sung", 118) && !b.recording)
        {
            for (size_t k = 1; k <= b.list.size(); k++)
                if (b.kept[(b.at + k) % b.list.size()] < 0) { b.at = (b.at + k) % b.list.size(); break; }
            boothForget();
        }
        if (press(b.guided ? "Notes while I sing: on" : "Notes while I sing: off", 170, b.guided)) b.guided = !b.guided;
        text("Click a note to hear it. \"Notes while I sing\" wants headphones, or the guide gets into the recording.", px, py + 40, soft, true);
    }
}
