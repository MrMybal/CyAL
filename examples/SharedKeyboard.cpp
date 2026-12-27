// Two keyboards and a control surface shared by a bass, a lead and the application: what a host
// does with a controller. Everything is simulated: the devices, the clock, the song and the
// application. The program is edited while a key is held.
//
// SharedKeyboard <StudioKeys.cyal> [sound.wav]
//
// Tells what happens, and succeeds when each note ends once and nothing is echoed.
#include <algorithm>
#include <cmath>
#include <cyal/CyAL.h>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
namespace {
constexpr double sampleRate = 48000;
constexpr std::uint32_t blockFrames = 64;
// Names and devices belong to the application. The program only knows its own ports.
enum Device : std::uint32_t { application, firstKeyboard, secondKeyboard, surface };
const char* const devices[] = {"the application", "the first keyboard", "the second keyboard",
                               "the surface"};
enum Output : std::uint32_t { bass, lead, feedback, outputCount };

// The part of the application that can be controlled, and who last changed each value.
struct Application {
    double volume = 0.5;
    bool playing = false;
    int volumeChanges = 0, playCommands = 0;
    // For the program, at the next block. origins: who made each change.
    std::vector<cyal::ControlChange> changes;
    std::vector<Device> origins;

    void setVolume(double value, Device origin, std::uint32_t control) {
        const auto wanted = std::clamp(value, 0.0, 1.0);
        if (wanted == volume)
            return; // Nothing changed: nobody has to be told, and no loop can last.
        volume = wanted;
        ++volumeChanges;
        std::cout << "    volume " << volume << ", by " << devices[origin] << '\n';
        changes.push_back({0, control, volume});
        origins.push_back(origin);
    }
};
// 16-bit mono sound.
void writeWave(const char* path, const std::vector<float>& sound) {
    std::string data;
    const auto put = [&](std::uint32_t value, int bytes) {
        for (int i = 0; i < bytes; ++i)
            data += static_cast<char>(value >> (8 * i) & 0xFF);
    };
    const auto size = static_cast<std::uint32_t>(2 * sound.size());
    data += "RIFF";
    put(36 + size, 4);
    data += "WAVEfmt ";
    put(16, 4);
    put(1, 2);
    put(1, 2);
    put(48000, 4);
    put(96000, 4);
    put(2, 2);
    put(16, 2);
    data += "data";
    put(size, 4);
    for (const auto x : sound)
        put(static_cast<std::uint32_t>(std::lround(std::clamp(x, -1.f, 1.f) * 32767)), 2);
    std::ofstream(path, std::ios::binary) << data;
}
cyal::MidiEvent note(bool down, double key, Device device) {
    return {0,
            0,
            down ? 0u : 1u,
            1,
            static_cast<std::uint32_t>(device),
            CYAL_NO_NOTE,
            key,
            down ? 0.8 : 0.0};
}
cyal::MidiEvent controller(double number, double value) {
    return {0, 1, CYAL_CONTROL_CHANGE, 1, surface, CYAL_NO_NOTE, number, value};
}
} // namespace
int main(int count, char** values) {
    if (count < 2) {
        std::cerr << "usage: SharedKeyboard <StudioKeys.cyal> [sound.wav]\n";
        return 2;
    }
    std::ifstream file(values[1], std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(file), {}};
    cyal::Document document(values[1], text);
    if (!document.isValid()) {
        for (const auto& d : document.diagnostics())
            std::cerr << cyal::format(document.source(), d);
        return 1;
    }
    const cyal::PlayerOptions options{{sampleRate, blockFrames, 64}};
    const auto keys = cyal::Player::create(document.program(), "StudioKeys", options);
    // Two instruments of one voice each. They read the notes that the router gives them.
    const std::unique_ptr<cyal::Player> instruments[] = {
        cyal::Player::create(document.program(), "Tone", options),
        cyal::Player::create(document.program(), "Tone", options)};
    if (!keys || !instruments[bass] || !instruments[lead])
        return 1;
    const auto volume = keys->findControl("track/selected/volume").value();
    const auto play = keys->findControl("transport/play").value();
    const auto transpose = keys->findParameter("transpose").value();

    cyal::NoteRouter router({outputCount});
    Application app;
    std::vector<cyal::Action> room(256);
    std::vector<float> sound;
    std::map<std::pair<std::uint32_t, double>, int> attacks, releases;
    int echoes = 0, faderMoves = 0;
    double beat = 0;

    struct Block {
        std::vector<cyal::MidiEvent> midi;
        std::vector<cyal::ParameterEvent> settings;
        std::optional<Device> unplugged;
    };
    // One turn of the audio callback.
    const auto run = [&](Block block) {
        auto& [midi, settings, unplugged] = block;
        router.begin();
        if (unplugged)
            router.endSource(*unplugged);
        const cyal::SongPosition song{
            0, app.playing ? 1u : 0u, beat, std::floor(beat / 4) * 4, 4, 120, 0};
        const auto changes = std::exchange(app.changes, {});
        const auto origins = std::exchange(app.origins, {});
        cyal::ActionList actions{room};
        const auto result =
            keys->process({}, {}, blockFrames, {settings, midi, changes, {&song, 1}}, actions);
        // A change is never returned to the device that made it.
        std::vector<cyal::Action> kept;
        for (const auto& action : actions.all())
            if (action.cause == CYAL_CAUSE_CHANGE && action.port == feedback &&
                action.kind < CYAL_MIDI_KINDS && origins[action.index] == surface)
                ++echoes;
            else
                kept.push_back(action);
        router.route(midi, kept, result.lostRelease);
        // What the program asks to the application. The control thread would do it.
        for (const auto& action : kept) {
            const auto from = action.cause == CYAL_CAUSE_MIDI
                                  ? static_cast<Device>(midi[action.index].source)
                                  : application;
            if (action.kind == CYAL_SET && action.port == volume)
                app.setVolume(action.value, from, volume);
            if (action.kind == CYAL_PRESS && action.port == play) {
                app.playing = true;
                ++app.playCommands;
                std::cout << "    play, by " << devices[from] << '\n';
            }
        }
        const auto start = sound.size();
        sound.resize(start + blockFrames);
        for (const auto output : {bass, lead}) {
            float samples[blockFrames];
            float* out = samples;
            cyal::ActionList none;
            auto notes = router.output(output);
            for (const auto& e : notes) {
                if (e.kind > CYAL_NOTE_OFF)
                    continue;
                ++(e.kind == CYAL_NOTE_ON ? attacks : releases)[{output, e.number}];
                std::cout << "    " << (output == bass ? "bass" : "lead")
                          << (e.kind == CYAL_NOTE_ON ? " plays " : " ends ") << e.number << '\n';
            }
            // An instrument has a single MIDI input.
            std::vector<cyal::MidiEvent> own(notes.begin(), notes.end());
            for (auto& e : own)
                e.port = 0;
            (void)instruments[output]->process({}, {&out, 1}, blockFrames, {{}, own}, none);
            for (std::uint32_t i = 0; i < blockFrames; ++i)
                sound[start + i] += static_cast<float>(0.4 * app.volume) * samples[i];
        }
        for (const auto& e : router.output(feedback)) {
            ++faderMoves;
            std::cout << "    the surface shows " << e.value << " on " << e.number << '\n';
        }
        if (app.playing)
            beat += 120 / (60 * sampleRate) * blockFrames;
        keys->collect();
    };
    const auto wait = [&] {
        for (int i = 0; i < 150; ++i) // 0.2 s
            run({});
    };
    const auto say = [&](const std::string& what) {
        std::cout << std::lround(1000.0 * static_cast<double>(sound.size()) / sampleRate) << " ms  "
                  << what << '\n';
    };

    say("the first keyboard presses 48, transposed by 12");
    run({{note(true, 48, firstKeyboard)}, {}, {}});
    wait();
    say("the transposition becomes 7 while 48 is held");
    run({{}, {{0, transpose, 7.0}}, {}});
    wait();
    say("the program is rewritten as well: the lead plays an octave higher");
    const std::string from = "lead.send(keys);\n        }\n    }",
                      to = "lead.noteOn(key + 12.0, velocity);\n        }\n    }";
    text.replace(text.find(from), from.size(), to);
    document.setText(document.revision(), text);
    bool good = document.isValid() && keys->publish(document.program(), document.revision()) ==
                                          cyal::PublishStatus::accepted;
    run({{note(true, 72, firstKeyboard)}, {}, {}});
    wait();
    say("48 and 72 are lifted");
    run({{note(false, 48, firstKeyboard), note(false, 72, firstKeyboard)}, {}, {}});
    wait();
    say("both keyboards hold 50, then the first one is unplugged");
    run({{note(true, 50, firstKeyboard), note(true, 50, secondKeyboard)}, {}, {}});
    run({{}, {}, firstKeyboard});
    good = good && router.heldNotes() == 1;
    wait();
    say("the second keyboard lifts 50");
    run({{note(false, 50, secondKeyboard)}, {}, {}});
    say("the fader 21 moves");
    run({{controller(21, 0.75)}, {}, {}});
    run({});
    good = good && app.volumeChanges == 1 && faderMoves == 0 && echoes == 1;
    say("the volume moves on the screen");
    app.setVolume(0.25, application, volume);
    run({});
    good = good && app.volumeChanges == 2 && faderMoves == 1;
    say("the play button is pressed, then released");
    run({{controller(41, 1)}, {}, {}});
    run({{controller(41, 0)}, {}, {}});
    good = good && app.playCommands == 1 && faderMoves == 2;

    // 48 + 12 once, 72 + 12 once, 50 + 7 twice, for its two keys.
    const std::map<std::pair<std::uint32_t, double>, int> expected{
        {{bass, 60}, 1}, {{lead, 84}, 1}, {{bass, 57}, 2}};
    good = good && attacks == expected && releases == expected && router.heldNotes() == 0;
    if (count > 2)
        writeWave(values[2], sound);
    std::cout << (good ? "each note ended once, each gesture acted once\n"
                       : "SOMETHING IS WRONG\n");
    return good ? 0 : 1;
}
