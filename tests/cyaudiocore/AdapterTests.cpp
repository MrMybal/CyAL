#include "../Host.h"
#include <CyAudioCore.h>
#include <atomic>
#include <cstdlib>
#include <cyaudio/modules/EventModule.h>
#include <new>
namespace {
std::atomic<long> allocations{0};
void* allocate(std::size_t size) {
    ++allocations;
    if (void* memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}
} // namespace
void* operator new(std::size_t size) {
    return allocate(size);
}
void* operator new[](std::size_t size) {
    return allocate(size);
}
void operator delete(void* memory) noexcept {
    std::free(memory);
}
void operator delete[](void* memory) noexcept {
    std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept {
    std::free(memory);
}
using namespace cyal;
using cyaudio::Status;
namespace {
constexpr std::uint32_t frames = 64;
enum Port : std::uint16_t { firstKeyboard, secondKeyboard, surface, tablet, own, portCount };
// track: what the usual routing does with the rest.
enum Destination : std::size_t { bass, lead, faders, track, destinationCount };
enum Target : std::uint32_t { volume = 100, play = 200 };
std::string example(const char* name) {
    return test::readFile(std::string(CYAL_EXAMPLES) + '/' + name);
}
cyaudio::ProcessEvent bytes(std::uint32_t frame, Port port, int status, int first, int second) {
    const std::uint8_t all[] = {static_cast<std::uint8_t>(status), static_cast<std::uint8_t>(first),
                                static_cast<std::uint8_t>(second)};
    const auto length = status >> 4 == 0xC || status >> 4 == 0xD ? 2u : 3u;
    return cyaudio::midiEvent(frame, {port, 0}, {all, length});
}
std::string show(std::span<const cyaudio::ProcessEvent> events) {
    std::vector<MidiEvent> all;
    for (const auto& e : events)
        all.push_back(cyaudiocore::toMidi(e, 0));
    return test::show(all);
}
cyaudio::EventClaim usualRouting(void*, const cyaudio::ProcessEvent& e,
                                 cyaudio::EventContext& context) noexcept {
    using cyaudio::EventClaim;
    if (e.kind == cyaudio::ProcessEventKind::sourceReleased ||
        e.kind == cyaudio::ProcessEventKind::control)
        return EventClaim::passed;
    const auto action = cyaudio::noteGesture(e).action;
    (void)(action == cyaudio::NoteAction::release || action == cyaudio::NoteAction::choke
               ? context.router->release(e)
               : context.router->send(track, e));
    return EventClaim::claimed;
}
// The services of a host around one controller.
struct Studio {
    std::unique_ptr<Player> player;
    std::unique_ptr<cyaudiocore::ControllerPath> rule;
    cyaudio::EventRouter router;
    cyaudio::EventChain chain;
    cyaudio::ControlOutbox outbox;
    std::uint64_t renderFrame = 0, revision = 0;
    Studio(const std::string& text, std::string_view entry,
           cyaudiocore::ControllerOptions options) {
        player = Player::create(test::valid(text), entry, {{48000, frames, 1024}});
        CHECK(player != nullptr);
        options.ownPort = own;
        rule = std::make_unique<cyaudiocore::ControllerPath>(*player, std::move(options));
        const cyaudio::EventPath paths[] = {rule->path(), {nullptr, nullptr, usualRouting}};
        CHECK(router.prepare({destinationCount, portCount}) == Status::ok);
        CHECK(chain.prepare(paths) == Status::ok);
        CHECK(outbox.prepare() == Status::ok);
    }
    static Studio keys() {
        const auto none = cyaudiocore::ControllerOptions::none;
        cyaudiocore::ControllerOptions options;
        options.inputs = {0, 0, 1, none, none};
        options.destinations = {bass, lead, faders};
        options.devices = {none, none, surface};
        options.targets = {volume, play};
        return {example("StudioKeys.cyal"), "StudioKeys", options};
    }
    void publish(const std::string& text) {
        CHECK(player->publish(test::valid(text), ++revision) == PublishStatus::accepted);
    }
    void block(std::span<const cyaudio::ProcessEvent> events,
               std::span<const cyaudio::ControlChange> changes = {},
               std::span<const ParameterEvent> settings = {},
               std::span<const cyaudio::ProcessSegment> timeline = {}) {
        router.begin(frames);
        cyaudio::EventContext context{frames, 48000, renderFrame, timeline, &router, &outbox};
        status = rule->process(chain, events, context, changes, settings);
        renderFrame += frames;
    }
    void block(std::initializer_list<cyaudio::ProcessEvent> events) {
        block(std::span(events.begin(), events.size()));
    }
    [[nodiscard]] std::string out(Destination destination) const {
        return show(router.output(destination).events());
    }
    Status status = Status::ok;
};
} // namespace
TEST(CyAudioCore, eachMessageIsReadWithItsPrecision) {
    const auto read = [](const cyaudio::ProcessEvent& e) { return show({&e, 1}); };
    CHECK_EQUAL(read(bytes(3, surface, 0x92, 60, 127)), "3 on 60 1 3");
    CHECK_EQUAL(read(bytes(0, surface, 0x90, 60, 0)).substr(0, 8), "0 off 60");
    CHECK_EQUAL(read(bytes(0, surface, 0xA0, 60, 127)), "0 note-pressure 60 1 1");
    CHECK_EQUAL(read(bytes(0, surface, 0xB1, 7, 127)), "0 control 7 1 2");
    CHECK_EQUAL(read(bytes(0, surface, 0xC0, 9, 0)), "0 program 9 0 1");
    CHECK_EQUAL(read(bytes(0, surface, 0xD0, 127, 0)), "0 pressure 0 1 1");
    CHECK_EQUAL(read(bytes(0, surface, 0xE0, 0, 64)), "0 bend 0 0 1");
    CHECK_EQUAL(read(bytes(0, surface, 0xE0, 0, 0)), "0 bend 0 -1 1");
    CHECK_EQUAL(read(bytes(0, surface, 0xE0, 127, 127)), "0 bend 0 1 1");
    const auto packet = [&](const cyaudio::UmpPacket& p) {
        return read(cyaudio::umpEvent(0, {surface, 0}, p));
    };
    CHECK_EQUAL(packet(cyaudio::umpNote(true, 0, 2, 61, 65535)), "0 on 61 1 2");
    CHECK_EQUAL(packet(cyaudio::umpNote(true, 0, 2, 61, 0)), "0 on 61 0 2");
    CHECK_EQUAL(packet(cyaudio::umpController(0, 1, 21, 0xFFFFFFFFu)), "0 control 21 1 1");
    CHECK_EQUAL(packet(cyaudio::umpPressure(0, 1, 0xFFFFFFFFu, 60)), "0 note-pressure 60 1 1");
    CHECK_EQUAL(packet(cyaudio::umpPressure(0, 1, 0xFFFFFFFFu)), "0 pressure 0 1 1");
    CHECK_EQUAL(packet(cyaudio::umpPitch(0, 1, 0x80000000u)), "0 bend 0 0 1");
    CHECK_EQUAL(packet(cyaudio::umpPitch(0, 1, 0)), "0 bend 0 -1 1");
    CHECK_EQUAL(packet(cyaudio::umpPitch(0, 1, 0xFFFFFFFFu)), "0 bend 0 1 1");
    CHECK_EQUAL(packet(cyaudio::umpProgram(0, 1, 9)), "0 program 9 0 1");
    CHECK_EQUAL(packet(cyaudio::umpPerNoteController(true, 0, 1, 60, 3, 1)), "0 other 0 0 0");
    CHECK_EQUAL(packet(cyaudio::umpPerNoteController(false, 0, 1, 60, 74, 1)), "0 other 0 0 0");
    const auto one = [&](unsigned controller, std::uint32_t value) {
        return cyaudiocore::toMidi(
            cyaudio::umpEvent(0, {surface, 0},
                              cyaudio::umpPerNoteController(true, 0, 3, 60, controller, value)),
            0);
    };
    const auto is = [](const MidiEvent& m, std::uint32_t kind, double value) {
        return m.kind == kind && m.number == 60 && m.value == value && m.channel == 3 &&
               m.note == CYAL_NO_NOTE;
    };
    CHECK(is(one(1, 0xFFFFFFFFu), CYAL_NOTE_VIBRATO, 1));
    CHECK(is(one(10, 0x80000000u), CYAL_NOTE_PAN, 0.5) && is(one(10, 0), CYAL_NOTE_PAN, 0));
    CHECK(is(one(11, 0xFFFFFFFFu), CYAL_NOTE_EXPRESSION, 1));
    CHECK(is(one(74, 0), CYAL_NOTE_TIMBRE, 0));
    cyaudio::UmpPacket bend = cyaudio::umpPerNoteController(true, 0, 3, 60, 0, 0xFFFFFFFFu);
    bend.words[0] = (bend.words[0] & 0xFF0FFF00u) | 0x00600000u;
    CHECK(is(cyaudiocore::toMidi(cyaudio::umpEvent(0, {surface, 0}, bend), 0), CYAL_NOTE_BEND, 48));
    cyaudio::ProcessEvent tuning;
    tuning.kind = cyaudio::ProcessEventKind::noteExpression;
    tuning.id = static_cast<std::uint32_t>(cyaudio::NoteExpression::tuning);
    tuning.channel = 1;
    tuning.key = 60;
    tuning.value = -0.5;
    CHECK_EQUAL(read(tuning), "0 note-bend 60 -0.5 1");
    using Expression = cyaudio::NoteExpression;
    const std::pair<Expression, std::uint32_t> all[] = {
        {Expression::volume, CYAL_NOTE_VOLUME},     {Expression::pan, CYAL_NOTE_PAN},
        {Expression::vibrato, CYAL_NOTE_VIBRATO},   {Expression::expression, CYAL_NOTE_EXPRESSION},
        {Expression::brightness, CYAL_NOTE_TIMBRE}, {Expression::pressure, CYAL_NOTE_PRESSURE}};
    // The identity is enough: a plug-in may leave the key out.
    for (const auto& [expression, kind] : all) {
        auto e = tuning;
        e.id = static_cast<std::uint32_t>(expression);
        e.key = -1;
        CHECK_EQUAL(cyaudiocore::toMidi(e, 0).kind, std::uint32_t{CYAL_OTHER_MIDI});
        e.noteId = 7;
        const auto m = cyaudiocore::toMidi(e, 2);
        CHECK(m.kind == kind && m.note == 7 && m.port == 2 && m.value == -0.5);
    }
    cyaudio::ProcessEvent choke;
    choke.kind = cyaudio::ProcessEventKind::noteChoke;
    choke.noteId = 9;
    const auto stop = cyaudiocore::toMidi(choke, 0);
    CHECK(stop.kind == CYAL_NOTE_STOP && stop.note == 9);
}
TEST(CyAudioCore, whatAProgramSendsComesBackUnchanged) {
    const auto back = [](std::uint32_t kind, double number, double value) {
        const Action a{5, kind, 0, 3, CYAL_NO_CAUSE, 0, 0, CYAL_NO_NOTE, 0, 0, number, value};
        const auto e = cyaudiocore::toMessage(a, {own, 0});
        CHECK(e.valid());
        return cyaudiocore::toMidi(e, 0);
    };
    for (const double value : {0.0, 0.25, 0.5, 1.0}) {
        CHECK(std::abs(back(CYAL_CONTROL_CHANGE, 21, value).value - value) < 1e-9);
        CHECK(std::abs(back(CYAL_PRESSURE, 0, value).value - value) < 1e-9);
        for (const double sign : {-1.0, 1.0})
            CHECK(std::abs(back(CYAL_PITCH_BEND, 0, sign * value).value - sign * value) < 1e-9);
    }
    const auto program = back(CYAL_PROGRAM, 9, 0);
    CHECK_EQUAL(program.number, 9.0);
    CHECK_EQUAL(program.channel, 3u);
    CHECK_EQUAL(program.frame, 5u);
}
TEST(CyAudioCore, aReleaseFollowsTheNoteReallyStarted) {
    auto studio = Studio::keys();
    const auto transpose = studio.player->findParameter("transpose").value();
    studio.block({bytes(3, firstKeyboard, 0x90, 48, 127)});
    CHECK_EQUAL(studio.out(bass), "3 on 60 1 1");
    // The setting, then the program itself.
    const ParameterEvent setting[] = {{0, transpose, 7.0}};
    studio.block({}, {}, setting);
    studio.publish(test::replaced(example("StudioKeys.cyal"), "key + transpose", "key - 12.0"));
    studio.block({bytes(0, firstKeyboard, 0x90, 50, 127)});
    CHECK_EQUAL(studio.out(bass), "0 on 38 1 1");
    studio.block({bytes(9, firstKeyboard, 0x80, 48, 0), bytes(10, firstKeyboard, 0x80, 50, 0)});
    CHECK_EQUAL(studio.out(bass), "9 off 60 0 1, 10 off 38 0 1");
    CHECK_EQUAL(studio.out(lead) + studio.out(track), "");
    CHECK_EQUAL(studio.router.heldNotes(), 0u);
    CHECK_EQUAL(studio.router.counters().unmatchedReleases, 0u);
}
TEST(CyAudioCore, anEventPassedOnKeepsItsBits) {
    auto studio = Studio::keys();
    const auto packet = cyaudio::umpNote(true, 0, 1, 72, 0x1234);
    const auto pressure = cyaudio::umpPressure(0, 1, 0x12345678u, 72);
    studio.block({cyaudio::umpEvent(0, {firstKeyboard, 0}, packet),
                  cyaudio::umpEvent(1, {firstKeyboard, 0}, pressure)});
    const auto events = studio.router.output(lead).events();
    CHECK_EQUAL(events.size(), 2u);
    CHECK(events.size() == 2 && events[0].packet.words == packet.words &&
          events[1].packet.words == pressure.words);
}
TEST(CyAudioCore, twoKeyboardsAndALostConnection) {
    auto studio = Studio::keys();
    studio.block({bytes(0, firstKeyboard, 0x90, 50, 127), bytes(0, secondKeyboard, 0x90, 50, 127),
                  bytes(1, firstKeyboard, 0xB0, 64, 127)});
    CHECK_EQUAL(studio.router.heldPedals(), 2u); // For the bass and for the lead.
    cyaudio::ProcessEvent lost;
    lost.kind = cyaudio::ProcessEventKind::sourceReleased;
    lost.source = {firstKeyboard, 1};
    studio.block({lost});
    CHECK_EQUAL(studio.router.heldNotes(), 1u);
    CHECK_EQUAL(studio.router.heldPedals(), 0u);
    CHECK_EQUAL(studio.out(bass), "0 control 64 0 1"); // The other key still holds the note.
    studio.block({bytes(4, secondKeyboard, 0x80, 50, 0)});
    CHECK_EQUAL(studio.out(bass), "4 off 62 0 1");
}
TEST(CyAudioCore, theUsualRoutingGetsTheRest) {
    auto studio = Studio::keys();
    studio.block({bytes(0, surface, 0xB0, 21, 127), bytes(1, surface, 0xB0, 22, 127),
                  bytes(2, surface, 0x90, 36, 127)});
    CHECK_EQUAL(studio.out(track), "1 control 22 1 1, 2 on 36 1 1");
    studio.block({bytes(0, surface, 0x80, 36, 0)});
    CHECK_EQUAL(studio.out(track), "0 off 36 0 1");
    CHECK_EQUAL(studio.router.counters().unmatchedReleases, 0u);
}
// Surface, tablet and screen control one volume. Each one is told of the changes of the others.
TEST(CyAudioCore, aChangeIsNotReturnedToItsOrigin) {
    auto studio = Studio::keys();
    cyaudio::ControlFeedback feedback;
    CHECK(feedback.prepare() == Status::ok);
    CHECK(feedback.subscribe(tablet, volume) == Status::ok);
    // The control thread: what was asked, applied by the application, then told to everybody.
    std::vector<cyaudio::ControlChange> told;
    const auto apply = [&](const cyaudio::ControlChange& change) {
        if (feedback.accept(change)) {
            CHECK(feedback.publish(change) == Status::ok);
            told.push_back(change);
        }
    };
    const auto shown = [&] {
        std::string text;
        for (cyaudio::ControlChange c; feedback.next(tablet, c);)
            text += test::number(c.value) + ' ';
        return text;
    };
    studio.block({bytes(5, surface, 0xB0, 21, 0), bytes(6, surface, 0xB0, 21, 127)});
    cyaudio::ControlChange change;
    CHECK(studio.outbox.next(change)); // Only the last value of a block.
    CHECK_EQUAL(change.target, std::uint32_t{volume});
    CHECK_EQUAL(change.origin, std::uint32_t{surface});
    CHECK_EQUAL(change.value, 1.0);
    CHECK_EQUAL(change.renderFrame, 6u);
    CHECK(!studio.outbox.next(change));
    apply(change);
    CHECK_EQUAL(shown(), "1 ");
    studio.block({}, std::exchange(told, {}));
    CHECK_EQUAL(studio.out(faders), "");
    // The tablet speaks to the application, not to the program.
    apply({volume, tablet, cyaudio::ControlGesture::value, 0.25});
    CHECK_EQUAL(shown(), "");
    studio.block({}, std::exchange(told, {}));
    CHECK_EQUAL(studio.out(faders), "0 control 21 0.25 1");
    apply({volume, cyaudio::hostOrigin, cyaudio::ControlGesture::value, 0.5});
    CHECK_EQUAL(shown(), "0.5 ");
    studio.block({}, std::exchange(told, {}));
    CHECK_EQUAL(studio.out(faders), "0 control 21 0.5 1");
    CHECK(!studio.outbox.next(change)); // Nothing came back: no loop.
}
TEST(CyAudioCore, aButtonActsOnce) {
    auto studio = Studio::keys();
    studio.block({bytes(2, surface, 0xB0, 41, 127), bytes(3, surface, 0xB0, 41, 0)});
    cyaudio::ControlChange change;
    CHECK(studio.outbox.next(change));
    CHECK(change.target == play && change.gesture == cyaudio::ControlGesture::press);
    CHECK(studio.outbox.next(change));
    CHECK(change.target == play && change.gesture == cyaudio::ControlGesture::release);
    CHECK(!studio.outbox.next(change));
}
// The project loops over one bar of 4 beats, at 960 beats a minute to stay short: 3000 frames
// for a beat, 12000 for a bar.
TEST(CyAudioCore, theSongDrivesAProgram) {
    cyaudiocore::ControllerOptions options;
    options.inputs = {0};
    options.destinations = {track};
    Studio studio(example("StudioKeys.cyal"), "Metronome", options);
    cyaudio::TempoMap map;
    const cyaudio::TempoPoint tempo[] = {{0, 960, 4, 4}};
    CHECK(map.prepare(48000, tempo) == Status::ok);
    cyaudio::ProcessTimeline timeline;
    CHECK(timeline.prepare(map) == Status::ok);
    CHECK(timeline.setLoop(0, 12000) == Status::ok);
    timeline.play(true);
    std::vector<std::string> attacks;
    int ends = 0;
    const auto run = [&](std::uint32_t blocks) {
        for (std::uint32_t i = 0; i < blocks; ++i) {
            CHECK(timeline.advance(frames) == Status::ok);
            const auto start = timeline.renderFrame();
            studio.block({}, {}, {}, timeline.segments());
            for (const auto& e : studio.router.output(track).events()) {
                const auto note = cyaudiocore::toMidi(e, 0);
                if (note.kind == CYAL_NOTE_ON)
                    attacks.push_back(std::to_string(start + note.frame) + ':' +
                                      test::number(note.number));
                else
                    ++ends;
            }
        }
    };
    run(375); // Two bars.
    const std::vector<std::string> expected{"0:88",     "3000:76",  "6000:76",  "9000:76",
                                            "12000:88", "15000:76", "18000:76", "21000:76"};
    CHECK(attacks == expected);
    CHECK_EQUAL(ends, 8);
    run(1);
    CHECK_EQUAL(studio.router.heldNotes(), 1u);
    timeline.play(false);
    run(1);
    CHECK_EQUAL(studio.router.heldNotes(), 0u);
    CHECK_EQUAL(ends, 9);
}
namespace {
using Module = cyaudio::ProcessModule<float>;
// A module host with the signals of its ports, block after block.
struct Track {
    using Signals = std::vector<std::vector<float>>; // By channel.
    cyaudio::ProcessModuleHost<float> host;
    std::vector<Signals> in, out, sound; // By port.
    std::vector<cyaudio::ProcessInput<float>> from;
    std::vector<cyaudio::ProcessOutput<float>> to;
    std::uint64_t frame = 0;
    Status status = Status::ok;
    explicit Track(const Module& module, std::size_t latency = 0)
        : sound(module.outputs.size()), from(module.inputs.size()), to(module.outputs.size()) {
        const auto make = [](std::span<const cyaudio::AudioPort> ports, auto& signals,
                             auto& addresses, auto& blocks) {
            for (const auto& port : ports)
                signals.emplace_back(port.channels, std::vector<float>(frames));
            for (std::size_t p = 0; p < ports.size(); ++p) {
                addresses.emplace_back();
                for (auto& channel : signals[p])
                    addresses.back().push_back(channel.data());
                blocks[p].audio = {addresses.back().data(), ports[p].channels, frames};
            }
        };
        make(module.inputs, in, inputs_, from);
        make(module.outputs, out, outputs_, to);
        for (std::size_t p = 0; p < out.size(); ++p)
            sound[p].resize(out[p].size());
        CHECK(host.prepare({48000,
                            frames,
                            {module.inputs.begin(), module.inputs.end()},
                            {module.outputs.begin(), module.outputs.end()},
                            latency}) == Status::ok);
    }
    // channel: counted over all the ports.
    static float sample(std::size_t channel, std::uint64_t at) {
        return static_cast<float>(static_cast<int>((at * (37 + 14 * channel)) % 201) - 100) / 100;
    }
    void play(int blocks, std::span<const cyaudio::ProcessEvent> events = {}) {
        for (int block = 0; block < blocks; ++block) {
            std::size_t number = 0;
            for (std::size_t p = 0; p < in.size(); ++p)
                for (auto& channel : in[p]) {
                    for (std::uint32_t i = 0; i < frames; ++i)
                        channel[i] = from[p].silent ? 0 : sample(number, frame + i);
                    ++number;
                }
            cyaudio::ProcessView<float> view;
            view.frames = frames;
            view.events = block ? std::span<const cyaudio::ProcessEvent>() : events;
            view.inputs = from;
            view.outputs = to;
            status = host.process(view);
            frame += frames;
            for (std::size_t p = 0; p < out.size(); ++p)
                for (std::size_t c = 0; c < out[p].size(); ++c)
                    sound[p][c].insert(sound[p][c].end(), out[p][c].begin(), out[p][c].end());
        }
    }

  private:
    std::vector<std::vector<const float*>> inputs_;
    std::vector<std::vector<float*>> outputs_;
};
cyaudio::ProcessEvent setting(std::uint32_t frame, std::optional<std::uint32_t> parameter,
                              double value, bool modulation = false, std::uint32_t ramp = 0) {
    cyaudio::ProcessEvent e;
    e.frame = frame;
    e.kind = modulation ? cyaudio::ProcessEventKind::parameterModulation
                        : cyaudio::ProcessEventKind::parameterValue;
    e.id = parameter.value_or(999);
    e.value = value;
    e.ramp = ramp;
    return e;
}
} // namespace
TEST(CyAudioCore, anEffectGoesOnAcrossVersions) {
    const std::string text = "module m; pub effect Smooth { in audio<1> x; out audio<1> y;"
                             " state double z = 0.0;"
                             " sample { z += 0.01 * (double(x) - z); y = float(z); } }";
    const auto program = test::valid(text);
    const auto alone = Instance::create(program, "Smooth");
    CHECK(alone->prepare({48000, frames, 16}));
    std::optional<Track> track;
    const auto publish = [&](std::uint64_t revision, const std::string& source) {
        const auto module =
            cyaudiocore::makeProcessModule(test::valid(source), "Smooth", {48000, frames, 1024});
        CHECK(module.process != nullptr);
        if (!track)
            track.emplace(module);
        CHECK(track->host.publish(module, revision) == Status::ok);
    };
    publish(1, text);
    std::vector<float> expected(frames);
    float* wanted = expected.data();
    double worst = 0;
    for (int block = 0; block < 40; ++block) {
        if (block == 20)
            publish(2, "// Another text, the same program.\n" + text);
        track->play(1);
        CHECK(track->status == Status::ok);
        const float* in = track->in[0][0].data();
        (void)alone->process({&in, 1}, {&wanted, 1}, frames, {});
        for (std::uint32_t i = 0; i < frames; ++i)
            worst = std::max(worst, double(std::abs(track->out[0][0][i] - expected[i])));
    }
    CHECK_EQUAL(track->host.activeRevision(), 2u);
    CHECK(worst < 1e-6); // The host mixes both during its fade.
    (void)track->host.collect();
    CHECK(cyaudiocore::makeProcessModule(program, "Nothing", {48000, frames}).process == nullptr);
}
TEST(CyAudioCore, theSettingsOfTheHostReachTheProgram) {
    const std::string text =
        "module m; pub effect P { in audio<1> x; out audio<1> y;"
        " param float gain = 1.0 range(0.0, 4.0) id(\"gain\");"
        " param float plain = 0.0 modulation(off) id(\"plain\");"
        " param float soft = 0.0 smooth(0.01) id(\"soft\"); sample { y = gain + plain + soft; } }";
    const auto program = test::valid(text);
    const PrepareInfo info{48000, frames, 16};
    const auto module = cyaudiocore::makeProcessModule(program, "P", info);
    const auto* shown = cyaudiocore::instanceOf(module);
    CHECK(shown != nullptr);
    const auto gain = shown->findParameter("gain"), plain = shown->findParameter("plain"),
               soft = shown->findParameter("soft");
    Track track(module);
    CHECK(track.host.publish(module, 1) == Status::ok);
    const cyaudio::ProcessEvent events[] = {
        setting(3, gain, 2),
        setting(5, gain, 0.5, true),
        setting(6, plain, 100, true),   // Takes no modulation: left out,
        setting(7, std::nullopt, 1),    // as a parameter that does not exist,
        setting(8, gain, std::nan("")), // or a value that is not one.
        setting(9, plain, 1),
        setting(10, soft, 1)};
    track.play(1, events);
    CHECK(track.status == Status::ok);
    const auto& y = track.sound[0][0];
    CHECK_EQUAL(y[2], 1.f);
    CHECK_EQUAL(y[3], 2.f);
    CHECK_EQUAL(y[8], 2.5f);
    CHECK_EQUAL(y[9], 3.5f);
    CHECK(y[63] > 3.5f && y[63] < 4.5f);
    // The next version goes on, in the middle of the smoothing: 480 frames.
    CHECK(track.host.publish(
              cyaudiocore::makeProcessModule(test::valid("// Edited.\n" + text), "P", info), 2) ==
          Status::ok);
    track.play(9);
    CHECK_EQUAL(track.host.activeRevision(), 2u);
    for (std::size_t i = 11; i < y.size(); ++i)
        CHECK(std::abs(y[i] - (3.5 + std::min(double(i) - 10, 480.0) / 480)) < 1e-5);
}
TEST(CyAudioCore, aRampFollowsItsLineAcrossBlocksAndVersions) {
    const std::string text = "module m; pub effect P { in audio<1> x; out audio<1> y;"
                             " param double gain = 0.0 range(-4.0, 4.0) id(\"gain\");"
                             " sample { y = float(gain); } }";
    const PrepareInfo info{48000, frames, 16};
    const auto module = cyaudiocore::makeProcessModule(test::valid(text), "P", info);
    const auto gain = cyaudiocore::instanceOf(module)->findParameter("gain");
    Track track(module);
    CHECK(track.host.publish(module, 1) == Status::ok);
    const cyaudio::ProcessEvent events[] = {setting(10, gain, 2, false, 256),
                                            setting(20, gain, -1, true, 128)};
    track.play(2, events);
    CHECK(track.host.publish(
              cyaudiocore::makeProcessModule(test::valid("// Edited.\n" + text), "P", info), 2) ==
          Status::ok);
    track.play(4);
    const auto line = [](std::size_t i, std::size_t start, double length) {
        return i < start ? 0 : std::min(double(i - start) / length, 1.0);
    };
    const auto& y = track.sound[0][0];
    for (std::size_t i = 0; i < y.size(); ++i)
        CHECK(std::abs(y[i] - (2 * line(i, 10, 256) - line(i, 20, 128))) < 1e-6);
    CHECK_EQUAL(track.host.activeRevision(), 2u);
}
TEST(CyAudioCore, everyPortHasItsPlace) {
    const auto program = test::valid(example("Compressor.cyal"));
    const PrepareInfo info{48000, frames, 16};
    using cyaudiocore::ControlOutputs;
    enum class Side { connected, silent, missing };
    const auto play = [&](Side side, ControlOutputs controls) {
        const auto module = cyaudiocore::makeProcessModule(program, "Compressor", info, {controls});
        const auto port = [](const char* id, cyaudio::ChannelFormat format) {
            return cyaudio::AudioPort::named(cyaudiocore::portNumber(id), format);
        };
        using enum cyaudio::ChannelFormat;
        CHECK_EQUAL(module.inputs.size(), 2u);
        CHECK(module.inputs[0] == port("x", stereo) && module.inputs[1] == port("side", stereo));
        CHECK_EQUAL(module.outputs.size(), controls == ControlOutputs::ports ? 2u : 1u);
        CHECK(module.outputs[0] == port("y", stereo));
        if (controls == ControlOutputs::ports)
            CHECK(module.outputs[1] ==
                  cyaudio::AudioPort::discrete(cyaudiocore::portNumber("reduction"), 1));
        Track track(module);
        track.from[1].connected = side != Side::missing;
        track.from[1].silent = side == Side::silent;
        CHECK(track.host.publish(module, 1) == Status::ok);
        track.play(20);
        CHECK(track.status == Status::ok);
        return track.sound;
    };
    const auto wanted = [&](std::uint32_t side) {
        std::vector<std::vector<float>> in(4, std::vector<float>(20 * frames));
        for (std::size_t c = 0; c < 4; ++c)
            for (std::size_t i = 0; i < in[c].size(); ++i)
                in[c][i] = Track::sample(c, i);
        const auto instance = Instance::create(program, "Compressor");
        RenderOptions options;
        options.inputStates = {0, side};
        return renderEvents(*instance, in, 20 * frames, BlockEvents{}, options).outputs;
    };
    const auto both = [](const std::vector<Track::Signals>& ports) {
        auto all = ports.at(0);
        all.insert(all.end(), ports.at(1).begin(), ports.at(1).end());
        return all;
    };
    const auto connected = play(Side::connected, ControlOutputs::ports),
               silent = play(Side::silent, ControlOutputs::ports),
               missing = play(Side::missing, ControlOutputs::ports);
    CHECK(both(connected) == wanted(0));
    CHECK(both(silent) == wanted(CYAL_SILENT));
    CHECK(both(missing) == wanted(CYAL_UNCONNECTED));
    CHECK(connected != silent && silent != missing && missing != connected);
    CHECK(play(Side::connected, ControlOutputs::leftOut)[0] == connected[0]);
}
TEST(CyAudioCore, silenceIsTold) {
    const auto module = cyaudiocore::makeProcessModule(
        test::valid("module m; pub effect E { in audio<1> x; out audio<1> y; out audio<2> z;"
                    " sample { y = x; z[0] = 0.0; z[1] = 0.25; } }"),
        "E", {48000, frames, 16});
    Track track(module);
    CHECK(track.host.publish(module, 1) == Status::ok);
    track.play(1);
    CHECK(!track.to[0].silent && !track.to[1].silent);
    track.from[0].silent = true;
    track.play(1);
    CHECK(track.to[0].silent && !track.to[1].silent);
}
// The fast version is delayed by the host, and the one that looks ahead replaces it in time.
TEST(CyAudioCore, aVersionWithAnotherLatencyStaysAligned) {
    const PrepareInfo info{48000, frames, 16};
    const auto make = [&](const std::string& late) {
        return cyaudiocore::makeProcessModule(
            test::valid(
                "module m; pub effect E { in audio<1> x; out audio<1> y; latency = " + late +
                "; tail = 10.0; state delay<1> line(64.0);"
                " sample { line.write(x); y = line.read(" +
                late + "); } }"),
            "E", info);
    };
    const auto fast = make("0.0"), slow = make("48.0");
    CHECK_EQUAL(fast.timing.latencyFrames, 0u);
    CHECK_EQUAL(slow.timing.latencyFrames, 48u);
    CHECK_EQUAL(slow.timing.tailFrames, 10u);
    Track track(fast, 48);
    CHECK(track.host.publish(fast, 1) == Status::ok);
    track.play(3);
    CHECK(track.host.publish(slow, 2) == Status::ok);
    track.play(12);
    CHECK_EQUAL(track.host.activeRevision(), 2u);
    CHECK_EQUAL(track.host.timing().latencyFrames, 48u);
    const auto& y = track.sound[0][0];
    double worst = 0;
    for (std::size_t i = 48; i < y.size(); ++i)
        worst = std::max(worst, std::abs(double(y[i]) - Track::sample(0, i - 48)));
    CHECK(worst < 1e-6);
    // Too late for its host.
    Track narrow(fast, 10);
    const auto refused = make("48.0");
    CHECK(narrow.host.publish(refused, 1) == Status::block_too_large);
    refused.destroy(refused.context);
}
TEST(CyAudioCore, aLongDelayGoesOnInItsPlayer) {
    const auto text = example("Echo.cyal");
    const PrepareInfo info{48000, frames, 16};
    const auto play = [&](bool edited) {
        const auto player = Player::create(test::valid(text), "Echo", {info});
        const auto module = cyaudiocore::makeProcessModule(*player, info);
        Track track(module);
        CHECK(track.host.publish(module, 1) == Status::ok);
        const cyaudio::ProcessEvent events[] = {setting(0, player->findParameter("time"), 1.5),
                                                setting(0, player->findParameter("feedback"), 0.9)};
        for (auto& channel : track.sound[0])
            channel.reserve(3000 * frames);
        track.play(1500, events);
        if (edited)
            CHECK(player->publish(test::valid("// Edited.\n" + text), 1) ==
                  PublishStatus::accepted);
        const auto before = allocations.load();
        track.play(1500);
        CHECK_EQUAL(allocations.load() - before, 0);
        CHECK_EQUAL(player->playingRevision(), edited ? 1u : 0u);
        return track.sound[0];
    };
    const auto plain = play(false), edited = play(true);
    double worst = 0, loudest = 0;
    for (std::size_t c = 0; c < 2; ++c)
        for (std::size_t i = 0; i < plain[c].size(); ++i) {
            worst = std::max(worst, std::abs(double(plain[c][i]) - edited[c][i]));
            loudest = std::max(loudest, std::abs(double(plain[c][i])));
        }
    CHECK(loudest > 0.5);
    CHECK(worst < 1e-6); // Both are mixed during the fade.
    // Alone, such a program has no state for the host: the next version starts from silence.
    const auto module = cyaudiocore::makeProcessModule(test::valid(text), "Echo", info);
    CHECK_EQUAL(module.state.kind, 0u);
    CHECK_EQUAL(module.timing.tailFrames, cyaudio::endlessTail);
    module.destroy(module.context);
    const auto limiter =
        cyaudiocore::makeProcessModule(test::valid(example("Limiter.cyal")), "Limiter", info);
    CHECK_EQUAL(limiter.timing.latencyFrames, 64u);
    limiter.destroy(limiter.context);
}
TEST(CyAudioCore, anInstrumentReadsTheNotesOfItsTrack) {
    const auto module = cyaudiocore::makeProcessModule(test::valid(example("StudioKeys.cyal")),
                                                       "Tone", {48000, frames, 1024});
    Track track(module);
    CHECK(track.host.publish(module, 1) == Status::ok);
    const cyaudio::ProcessEvent events[] = {bytes(10, firstKeyboard, 0x90, 69, 127),
                                            bytes(50, firstKeyboard, 0x80, 69, 0)};
    track.play(1, events);
    CHECK(track.status == Status::ok);
    const auto& output = track.sound[0][0];
    CHECK_EQUAL(output[9], 0.f);
    CHECK_EQUAL(output[10], -1.f); // A saw starts at its lowest point.
    CHECK(output[49] > output[11]);
    CHECK_EQUAL(output[50], 0.f);
}
namespace {
struct Ends {
    std::vector<cyaudio::ProcessEvent> all;
    static void ended(void* self, const cyaudio::ProcessEvent& e) noexcept {
        static_cast<Ends*>(self)->all.push_back(e);
    }
};
cyaudio::ProcessEvent note(cyaudio::ProcessEventKind kind, std::uint32_t frame, int key,
                           std::int32_t identity, double value) {
    cyaudio::ProcessEvent e;
    e.kind = kind;
    e.frame = frame;
    e.source = {firstKeyboard, 0};
    e.channel = 1;
    e.key = static_cast<std::int16_t>(key);
    e.noteId = identity;
    e.value = value;
    return e;
}
} // namespace
TEST(CyAudioCore, anInstrumentGoesOnInItsPlayer) {
    using Kind = cyaudio::ProcessEventKind;
    const auto text = example("Synth.cyal");
    const PrepareInfo info{48000, frames, 64, Quality::direct, 4};
    const auto play = [&](bool edited, bool modulated) {
        const auto player = Player::create(test::valid(text), "Synth", {info});
        Ends ends;
        ends.all.reserve(16);
        const auto module = cyaudiocore::makeProcessModule(
            *player, info, {.listener = &ends, .ended = Ends::ended});
        CHECK_EQUAL(module.state.kind, 0u);
        Track track(module);
        CHECK(track.host.publish(module, 1) == Status::ok);
        for (auto& channel : track.sound[0])
            channel.reserve(1200 * frames);
        // The same key twice. One of the notes is bent, and its filter opened, alone.
        std::vector<cyaudio::ProcessEvent> events{note(Kind::noteOn, 0, 57, 1, 0.8),
                                                  note(Kind::noteOn, 5, 57, 2, 0.8)};
        auto bend = note(Kind::noteExpression, 9, 57, 2, 4);
        bend.id = static_cast<std::uint32_t>(cyaudio::NoteExpression::tuning);
        events.push_back(bend);
        if (modulated) {
            auto open = setting(12, player->findParameter("cutoff"), 3000, true);
            open.noteId = 1;
            events.push_back(open);
        }
        track.play(100, events);
        if (edited)
            CHECK(player->publish(test::valid("// Edited.\n" + text), 1) ==
                  PublishStatus::accepted);
        const auto before = allocations.load();
        const cyaudio::ProcessEvent off[] = {note(Kind::noteOff, 3, 57, 1, 0)};
        track.play(900, off); // The release of its envelope is over.
        CHECK_EQUAL(ends.all.size(), 1u);
        const cyaudio::ProcessEvent choke[] = {note(Kind::noteChoke, 0, -1, 2, 0)};
        track.play(100, choke);
        CHECK_EQUAL(allocations.load() - before, 0);
        CHECK(track.status == Status::ok);
        CHECK_EQUAL(ends.all.size(), 2u);
        for (std::size_t i = 0; i < ends.all.size(); ++i) {
            const auto& e = ends.all[i];
            CHECK(e.kind == Kind::noteEnd && e.key == 57 && e.channel == 1 &&
                  e.noteId == static_cast<int>(i) + 1 && e.source.port == firstKeyboard);
        }
        CHECK_EQUAL(track.sound[0][0].back(), 0.f);
        return track.sound[0];
    };
    const auto plain = play(false, false), edited = play(true, false);
    CHECK(plain != play(false, true));
    double worst = 0, loudest = 0;
    for (std::size_t c = 0; c < 2; ++c)
        for (std::size_t i = 0; i < plain[c].size(); ++i) {
            worst = std::max(worst, std::abs(double(plain[c][i]) - edited[c][i]));
            loudest = std::max(loudest, std::abs(double(plain[c][i])));
        }
    CHECK(loudest > 0.1);
    CHECK(worst < 1e-6);
}
TEST(CyAudioCore, aResourceReachesAModule) {
    using Kind = cyaudio::ProcessEventKind;
    const auto text = example("Sampler.cyal");
    const PrepareInfo info{48000, frames, 64};
    const auto flat = [](float level) {
        std::vector<Resource::Sound> sounds(1);
        sounds[0].channels = {std::vector<float>(40000, level)};
        return Resource::multisample(std::move(sounds), {Resource::Zone{}});
    };
    const cyaudio::ProcessEvent press[] = {note(Kind::noteOn, 0, 60, -1, 1)};
    // Given before the module is published.
    const auto module = cyaudiocore::makeProcessModule(test::valid(text), "Sampler", info);
    CHECK_EQUAL(module.state.kind, 0u);
    CHECK(cyaudiocore::giveResource(module, "nothing", flat(1)) == ResourceStatus::unknown);
    CHECK(cyaudiocore::giveResource(module, "sounds", Resource::sample({{{1.f, 1.f}}})) ==
          ResourceStatus::wrongContent);
    CHECK(cyaudiocore::giveResource(module, "sounds", flat(0.5f)) == ResourceStatus::ok);
    Track track(module);
    CHECK(track.host.publish(module, 1) == Status::ok);
    track.play(20, press);
    CHECK(std::abs(track.sound[0][0].back() - 0.5f) < 1e-3f);
    // Replaced at any time in a player: the note that is held ends with its own.
    const auto player = Player::create(test::valid(text), "Sampler", {info});
    CHECK(player->give("sounds", flat(0.5f)));
    const auto lasting = cyaudiocore::makeProcessModule(*player, info);
    CHECK(cyaudiocore::giveResource(lasting, "sounds", flat(1)) == ResourceStatus::unknown);
    Track other(lasting);
    CHECK(other.host.publish(lasting, 1) == Status::ok);
    other.play(20, press);
    CHECK(player->give("sounds", flat(-0.25f)));
    other.play(20);
    CHECK(std::abs(other.sound[0][0].back() - 0.5f) < 1e-3f);
    CHECK_EQUAL(player->contents(), 2u);
    other.play(20, press);
    CHECK(std::abs(other.sound[0][0].back() - 0.25f) < 1e-3f);
    const cyaudio::ProcessEvent lift[] = {note(Kind::noteOff, 0, 60, -1, 0)};
    other.play(600, lift);
    other.play(600, lift);
    CHECK_EQUAL(other.sound[0][0].back(), 0.f);
    (void)player->collect();
    CHECK_EQUAL(player->contents(), 1u);
}
TEST(CyAudioCore, aVoiceIsPlayedByTheSynthesizer) {
    constexpr std::size_t voices = 4;
    const auto text = example("ReferenceVoice.cyal");
    cyaudio::VoiceModuleHost<float> host;
    CHECK(host.prepare({voices}) == Status::ok);
    const auto publish = [&](std::uint64_t revision, const std::string& source) {
        const auto module = cyaudiocore::makeVoiceModule(test::valid(source), "ReferenceVoice",
                                                         {48000, frames, 3}, voices);
        CHECK(module.render != nullptr);
        CHECK(host.publish(module, revision) == Status::ok);
    };
    const auto play = [&](bool edited) {
        cyaudio::Synthesizer<float> synth;
        CHECK(synth.prepare({48000, frames, 1}, voices) == Status::ok);
        CHECK(synth.setRenderer(host.renderer()) == Status::ok);
        std::vector<float> sound;
        for (int block = 0; block < 60; ++block) {
            if (edited && block == 20)
                publish(3, "// The same voice.\n" + text);
            std::vector<cyaudio::ProcessEvent> events;
            if (block == 0)
                events = {bytes(0, firstKeyboard, 0x90, 57, 100),
                          bytes(7, firstKeyboard, 0x90, 64, 100)};
            if (block == 40)
                events = {bytes(3, firstKeyboard, 0x80, 57, 0)};
            std::vector<float> output(frames);
            float* out = output.data();
            host.beginBlock(frames);
            CHECK(synth.processEvents({&out, 1, frames}, events) == Status::ok);
            sound.insert(sound.end(), output.begin(), output.end());
        }
        CHECK_EQUAL(host.endingVoices(), 0u); // They all moved to the new version.
        return sound;
    };
    publish(2, text);
    const auto plain = play(false);
    const auto edited = play(true);
    CHECK_EQUAL(host.activeRevision(), 3u);
    CHECK(*std::max_element(plain.begin(), plain.end()) > 0.01f);
    CHECK(plain == edited); // To the bit: the voices kept their state.
}
TEST(CyAudioCore, nothingIsAllocatedWhilePlaying) {
    auto studio = Studio::keys();
    std::vector<cyaudio::ProcessEvent> events;
    for (int i = 0; i < 20; ++i) { // Keys on both sides of the split, and a fader.
        const auto frame = static_cast<std::uint32_t>(3 * i);
        events.push_back(bytes(frame, surface, 0xB0, 21, i));
        events.push_back(bytes(frame + 1, firstKeyboard, 0x90, 50 + i, 100));
        events.push_back(bytes(frame + 2, firstKeyboard, 0x80, 50 + i, 0));
    }
    const cyaudio::ControlChange changes[] = {
        {volume, cyaudio::hostOrigin, cyaudio::ControlGesture::value, 0.5}};
    const auto before = allocations.load();
    for (int i = 0; i < 100; ++i)
        studio.block(events, changes);
    CHECK_EQUAL(allocations.load() - before, 0);
    CHECK(before > 0);
    CHECK(studio.status == Status::ok);
    CHECK_EQUAL(studio.router.output(bass).size(), 20u);
    CHECK_EQUAL(studio.router.output(lead).size(), 20u);
    CHECK_EQUAL(studio.router.heldNotes(), 0u);
}
