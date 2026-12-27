#pragma once
#include "Engines.h"
#include <cmath>
// What a host brings to a program, simulated: keyboards, the song and the MIDI outputs.
namespace test {
inline cyal::MidiEvent midi(std::uint32_t frame, std::uint32_t kind, double number, double value,
                            std::uint32_t source = 0, std::uint32_t channel = 1,
                            std::uint32_t port = 0) {
    return {frame, port, kind, channel, source, CYAL_NO_NOTE, number, value};
}
inline cyal::MidiEvent on(std::uint32_t frame, double key, double velocity = 0.5,
                          std::uint32_t source = 0) {
    return midi(frame, CYAL_NOTE_ON, key, velocity, source);
}
inline cyal::MidiEvent off(std::uint32_t frame, double key, double velocity = 0,
                           std::uint32_t source = 0) {
    return midi(frame, CYAL_NOTE_OFF, key, velocity, source);
}
inline std::string number(double x) {
    char text[32];
    return {text, static_cast<std::size_t>(std::snprintf(text, sizeof text, "%g", x))};
}
// "3 on 60 0.5 1": frame, kind, number, value, channel.
inline std::string show(std::uint32_t frame, std::uint32_t kind, double a, double b,
                        std::uint32_t channel) {
    static const char* names[] = {"on",       "off",  "note-pressure", "note-bend", "control",
                                  "pressure", "bend", "program",       "other"};
    static const char* others[] = {"send", "consume", "set", "press", "release", "end"};
    return std::to_string(frame) + ' ' + (kind < 16 ? names[kind] : others[kind - 16]) + ' ' +
           number(a) + ' ' + number(b) + ' ' + std::to_string(channel);
}
inline std::string show(std::span<const cyal::MidiEvent> events) {
    std::string text;
    for (const auto& e : events)
        text += (text.empty() ? "" : ", ") + show(e.frame, e.kind, e.number, e.value, e.channel);
    return text;
}
// "bass" is the port in front of each one.
inline std::string show(std::span<const cyal::Action> actions) {
    std::string text;
    for (const auto& a : actions)
        text += (text.empty() ? "" : ", ") + std::to_string(a.port) + ':' +
                show(a.frame, a.kind, a.number, a.value, a.channel);
    return text;
}
// The example. Without the library, only its controller, which does not use it.
inline std::string studioKeys() {
    auto text = readFile(std::filesystem::path(CYAL_EXAMPLES) / "StudioKeys.cyal");
#ifndef CYAL_NATIVE
    text.resize(text.find("// One note on each beat"));
    text = replaced(text, "import cy.math.floor;", "");
    text = replaced(text, "import cy.midi.noteFrequency;", "");
#endif
    return text;
}
// A song of constant or changing tempo, with one bar length and an optional loop, computed as a
// host does: a position for each part of a block, in double precision.
struct Song {
    double sampleRate = 48000, tempo = 120, increment = 0, beatsPerBar = 4;
    double loopStart = 0, loopEnd = 0; // In beats; no loop when they are equal.
    bool playing = true;
    double beat = 0;
    bool jumped = false;
    std::vector<cyal::SongPosition> block(std::uint32_t frames) {
        std::vector<cyal::SongPosition> all;
        for (std::uint32_t at = 0; at < frames;) {
            all.push_back({at, (playing ? 1u : 0u) | (jumped ? 2u : 0u), beat,
                           beatsPerBar > 0 ? std::floor(beat / beatsPerBar) * beatsPerBar : 0,
                           beatsPerBar, tempo, playing ? increment : 0});
            jumped = false;
            if (!playing)
                break;
            for (; at < frames; ++at) {
                if (loopEnd > loopStart && beat >= loopEnd - 1e-9) {
                    beat = loopStart;
                    jumped = true;
                    break;
                }
                beat += tempo / (60 * sampleRate);
                tempo += increment;
            }
        }
        return all;
    }
};
// One program, its host and its router, block after block.
class Desk {
  public:
    explicit Desk(const std::string& text, std::string_view entry, cyal::NoteRouterOptions options,
                  double fade = 0)
        : router(options), room(256), entry_(entry) {
        player = cyal::Player::create(valid(text), entry, {{48000, 64, 64}, fade});
        CHECK(player != nullptr);
    }
    // The next versions keep the same outputs and the same router.
    void publish(const std::string& text, cyal::Start start = cyal::Start::nextBlock) {
        CHECK(player->publish(valid(text), ++revision, start) == cyal::PublishStatus::accepted);
    }
    void block(const std::vector<cyal::MidiEvent>& events,
               const std::vector<cyal::ParameterEvent>& settings = {},
               const std::vector<cyal::ControlChange>& changes = {},
               const std::vector<cyal::SongPosition>& song = {},
               std::uint32_t mark = cyal::Player::noMark) {
        router.begin();
        step(events, settings, changes, song, mark);
    }
    void step(const std::vector<cyal::MidiEvent>& events,
              const std::vector<cyal::ParameterEvent>& settings = {},
              const std::vector<cyal::ControlChange>& changes = {},
              const std::vector<cyal::SongPosition>& song = {},
              std::uint32_t mark = cyal::Player::noMark) {
        cyal::ActionList list{room};
        std::vector<float> memory(64);
        std::vector<float*> outputs(1, memory.data());
        const auto result = player->process({}, {outputs.data(), 0}, 64,
                                            {settings, events, changes, song}, list, mark);
        CHECK(result.status == cyal::ProcessStatus::ok);
        actions.assign(list.all().begin(), list.all().end());
        router.route(events, actions, result.lostRelease);
    }
    [[nodiscard]] std::string out(std::uint32_t output) const {
        return show(router.output(output));
    }
    std::unique_ptr<cyal::Player> player;
    cyal::NoteRouter router;
    std::vector<cyal::Action> room, actions;
    std::uint64_t revision = 0;

  private:
    std::string entry_;
};
} // namespace test
