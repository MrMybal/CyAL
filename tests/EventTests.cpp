#include "Host.h"
#include <limits>
// Notes, controls and the song, on every engine.
using namespace cyal;
using test::midi;
using test::off;
using test::on;
using test::show;
namespace {
using Code = DiagnosticCode;
// The same result whatever the engine and the size of the blocks.
Rendering play(const std::string& text, std::string_view entry, std::uint32_t frames,
               const BlockEvents& events, std::vector<std::vector<float>> inputs = {}) {
    std::optional<Rendering> first;
    for (const auto& engine : test::engines(text))
        for (const std::uint32_t block : {frames, 7u, 1u}) {
            const auto instance = engine.instance(entry);
            const auto result = renderEvents(*instance, inputs, frames, events, block);
            CHECK(result.result.status == ProcessStatus::ok);
            if (!first)
                first = result;
            CHECK(test::same(result, *first));
            CHECK_EQUAL(show(result.actions), show(first->actions));
        }
    return first.value_or(Rendering{});
}
std::string midiEffect(const std::string& body, const std::string& ports = {}) {
    return "module t;\npub midiEffect M { in midi x; out midi y; " + ports + body + " }\n";
}
std::string asked(const std::string& body, const std::vector<MidiEvent>& events,
                  std::uint32_t frames = 16) {
    return show(play(midiEffect(body), "M", frames, {{}, events}).actions);
}
} // namespace
#ifdef CYAL_NATIVE
TEST(Events, aMidiInputPlaysASound) {
    const std::vector<MidiEvent> notes{on(10, 69, 0.5), on(200, 81, 0.25), off(300, 69),
                                       off(400, 81)};
    const auto result = play(test::studioKeys(), "Tone", 500, {{}, notes});
    const auto& y = result.outputs[0];
    CHECK_EQUAL(y[9], 0.f);
    CHECK_EQUAL(y[10], -0.5f);
    CHECK_EQUAL(y[11], static_cast<float>(0.5 * (2.0 * (440.0 / 48000.0) - 1.0)));
    CHECK(y[200] >= -0.25f && y[200] <= 0.25f && y[250] != y[251]);
    CHECK(y[399] != 0.f); // The key 69 no longer sounds: lifting it changes nothing.
    CHECK_EQUAL(y[400], 0.f);
}
#endif
TEST(Events, argumentsKeepTheirPrecision) {
    // More than MIDI 1 can say, up to the full precision of the interface.
    const double fine = 0.123456789012345678;
    const auto text =
        "module t;\npub processor P { in midi x; out audio<1> y; state double v = 0.0;"
        " state double n = 0.0; state double c = 0.0;"
        " event x.control(number, value, channel) { v = value; n = number;"
        " c = channel; } sample { y = float((v - 0.123456789012345678) * 1.0e10 + n"
        " + 1000.0 * c); } }\n";
    const std::vector<MidiEvent> events{midi(1, CYAL_CONTROL_CHANGE, 21, fine, 0, 16)};
    const auto y = play(text, "P", 3, {{}, events}).outputs[0];
    CHECK(y == (std::vector<float>{-1234567890.f, 16021.f, 16021.f}));
}
TEST(Events, eachKindHasItsArguments) {
    const std::string all =
        "event x.noteOn(a, b, c) { y.control(1.0, a / 1000.0 + b / 10.0, c); }"
        "event x.noteOff(a, b, c) { y.control(2.0, a / 1000.0 + b / 10.0, c); }"
        "event x.notePressure(a, b, c) { y.control(3.0, a / 1000.0 + b / 10.0, c); }"
        "event x.noteBend(a, b, c) { y.control(4.0, a / 1000.0 + b / 10.0, c); }"
        "event x.control(a, b, c) { y.control(5.0, a / 1000.0 + b / 10.0, c); }"
        "event x.pressure(b, c) { y.control(6.0, b / 10.0, c); }"
        "event x.pitchBend(b, c) { y.control(7.0, b / 10.0, c); }"
        "event x.program(a, c) { y.control(8.0, a / 1000.0, c); }"
        "event x.noteVolume(a, b, c) { y.control(10.0, a / 1000.0 + b / 10.0, c); }"
        "event x.notePan(a, b, c) { y.control(11.0, a / 1000.0 + b / 10.0, c); }"
        "event x.noteTimbre(a, b, c) { y.control(12.0, a / 1000.0 + b / 10.0, c); }"
        "event x.noteExpression(a, b, c) { y.control(13.0, a / 1000.0 + b / 10.0, c); }"
        "event x.noteVibrato(a, b, c) { y.control(14.0, a / 1000.0 + b / 10.0, c); }"
        "event x.noteStop(a, c) { y.control(15.0, a / 1000.0, c); }"
        "event x { y.control(9.0, 0.0); }";
    std::vector<MidiEvent> events;
    for (std::uint32_t kind = 0; kind < CYAL_MIDI_KINDS; ++kind)
        events.push_back(midi(kind, kind, 100, 0.5, 0, kind + 1));
    CHECK_EQUAL(asked(all, events),
                "0:0 control 1 0.15 1, 0:1 control 2 0.15 2, 0:2 control 3 0.15 3, "
                "0:3 control 4 0.15 4, 0:4 control 5 0.15 5, 0:5 control 6 0.05 6, "
                "0:6 control 7 0.05 7, 0:7 control 8 0.1 8, 0:8 control 9 0 9, "
                "0:9 control 10 0.15 10, 0:10 control 11 0.15 11, 0:11 control 12 0.15 12, "
                "0:12 control 13 0.15 13, 0:13 control 14 0.15 14, 0:14 control 15 0.1 15");
    // Fewer names than values, or none.
    CHECK_EQUAL(asked("event x.noteOn { y.program(1.0); } event x.pressure(v) { y.pressure(v); }",
                      {on(0, 60), midi(1, CYAL_PRESSURE, 0, 0.25)}),
                "0:0 program 1 0 1, 0:1 pressure 0 0.25 1");
}
TEST(Events, aNoteThatStopsAlsoGoesUp) {
    // For a program that tells nothing apart, no note is left behind.
    const std::vector<MidiEvent> events{midi(0, CYAL_NOTE_STOP, 60, 0, 0, 3)};
    const std::string off = "event x.noteOff(k, v, c) { y.control(1.0, v, c); } ",
                      stop = "event x.noteStop(k, c) { y.control(2.0, 1.0, c); } ",
                      other = "event x { y.control(3.0, 0.0); } ";
    CHECK_EQUAL(asked(off, events), "0:0 control 1 0 3");
    CHECK_EQUAL(asked(off + other, events), "0:0 control 1 0 3");
    CHECK_EQUAL(asked(off + stop + other, events), "0:0 control 2 1 3");
    CHECK_EQUAL(asked(stop, events), "0:0 control 2 1 3");
    CHECK_EQUAL(asked(other, events), "0:0 control 3 0 3");
    CHECK_EQUAL(asked("event x.noteOn(k, v) { y.noteOn(k, v); }", events), "");
}
TEST(Events, whatAProgramSendsIsValid) {
    const auto send = [&](const std::string& call) {
        return asked("event x.noteOn(k, v) { " + call + " }",
                     {midi(3, CYAL_NOTE_ON, 60, 0.5, 0, 5)});
    };
    CHECK_EQUAL(send("y.noteOn(k, v);"), "0:3 on 60 0.5 5"); // The channel of the event.
    CHECK_EQUAL(send("y.noteOn(k, v, 16.0);"), "0:3 on 60 0.5 16");
    CHECK_EQUAL(send("y.noteOn(k, v, 17.0);"), "");
    CHECK_EQUAL(send("y.noteOn(k, v, 0.0);"), "");
    CHECK_EQUAL(send("y.noteOn(60.4, 2.0); y.noteOn(60.5, -1.0);"), "0:3 on 60 1 5, 0:3 on 61 0 5");
    CHECK_EQUAL(send("y.noteOn(127.4, v); y.noteOn(127.5, v); y.noteOn(-0.5, v);"
                     " y.noteOn(-0.6, v);"),
                "0:3 on 127 0.5 5, 0:3 on 0 0.5 5");
    CHECK_EQUAL(send("y.noteOn(0.0 / 0.0, v); y.noteOn(k, 0.0 / 0.0); y.control(1.0, 1.0 / 0.0);"
                     " y.noteOff(k, 0.0 / 0.0); y.noteOn(k, v, 0.0 / 0.0);"),
                "0:3 control 1 1 5, 0:3 off 60 0 5"); // A note is never left on.
    CHECK_EQUAL(send("y.noteOff(k); y.pitchBend(-2.0); y.pitchBend(0.25, 2.0); y.pressure(0.5);"
                     " y.program(4.0, 3.0);"),
                "0:3 off 60 0 5, 0:3 bend 0 -1 5, 0:3 bend 0 0.25 2, 0:3 pressure 0 0.5 5, "
                "0:3 program 4 0 3");
}
TEST(Events, oneOrderAtTheSameFrame) {
    // Song, parameters, controls, MIDI events, then the frame.
    const std::string text =
        "module t;\npub controller C { in midi x; in transport song; out midi y; out audio<1> z;"
        " param double p = 0.0 id(\"p\"); control k id(\"k\"); state double n = 0.0;"
        " event song.start { n = n * 10.0 + 1.0; } event p { n = n * 10.0 + 2.0; }"
        " event k.changed(v) { n = n * 10.0 + v; } event x.program(v) { n = n * 10.0 + v; }"
        " sample { z = float(n); } }\n";
    const std::vector<MidiEvent> notes{midi(2, CYAL_PROGRAM, 5, 0), midi(2, CYAL_PROGRAM, 6, 0)};
    const std::vector<ParameterEvent> settings{{2, 0, 1.0}};
    const std::vector<ControlChange> changes{{2, 0, 3.0}, {2, 0, 4.0}};
    const std::vector<SongPosition> song{{2, CYAL_PLAYING, 0, 0, 4, 120, 0}};
    const auto y = play(text, "C", 4, {settings, notes, changes, song}).outputs[0];
    CHECK(y == (std::vector<float>{0, 0, 123456, 123456}));
}
TEST(Events, actionsSayWhatCausedThem) {
    const std::string text =
        "module t;\npub controller C { in midi x; out midi y; param double p = 0.0 id(\"p\");"
        " control k id(\"k\"); event p { y.program(p); } event k.changed(v) { k.set(v + 1.0); }"
        " event x.noteOn(key, v) { y.noteOn(key, v); x.consume(); } state double n = 0.0;"
        " sample { n += 1.0; if (n == 3.0) { k.press(); k.release(); } } }\n";
    const std::vector<MidiEvent> notes{off(0, 1), on(1, 60), on(9, 61)};
    const std::vector<ParameterEvent> settings{{1, 0, 7.0}};
    const std::vector<ControlChange> changes{{0, 0, 3.0}, {8, 0, -4.0}};
    const auto actions = play(text, "C", 12, {settings, notes, changes}).actions;
    CHECK_EQUAL(show(actions), "0:0 set 0 4 1, 0:1 program 7 0 1, 0:1 on 60 0.5 1, "
                               "0:1 consume 0 0 1, 0:2 press 0 0 1, 0:2 release 0 0 1, "
                               "0:8 set 0 -3 1, 0:9 on 61 0.5 1, 0:9 consume 0 0 1");
    CHECK(actions.size() == 9);
    const auto is = [&](std::size_t i, std::uint32_t cause, std::uint32_t index,
                        std::uint32_t handled) {
        const auto& a = actions[i];
        return a.cause == cause && a.index == index && a.handled == handled;
    };
    CHECK(is(0, CYAL_CAUSE_CHANGE, 0, 0) && is(1, CYAL_NO_CAUSE, 0, 1));
    CHECK(is(2, CYAL_CAUSE_MIDI, 1, 2) && is(3, CYAL_CAUSE_MIDI, 1, 2));
    CHECK(is(4, CYAL_NO_CAUSE, 0, 2) && is(6, CYAL_CAUSE_CHANGE, 1, 2));
    CHECK(is(7, CYAL_CAUSE_MIDI, 2, 3));
}
TEST(Events, aFullListIsReportedAndNothingElseIsWritten) {
    const auto text = midiEffect("event x.noteOn(k, v) { y.noteOn(k, v); y.noteOn(k + 1.0, v); }"
                                 " event x.noteOff(k) { y.noteOff(k); }");
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("M");
        CHECK(instance->prepare({48000, 16, 8}));
        std::vector<Action> room(4, Action{99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99});
        const std::vector<MidiEvent> two{on(0, 1), on(1, 10)};
        ActionList list{std::span(room).first(3)};
        auto result = instance->process({}, {}, 16, {{}, two}, list);
        CHECK(result.lostActions && !result.lostRelease);
        CHECK_EQUAL(show(list.all()), "0:0 on 1 0.5 1, 0:0 on 2 0.5 1, 0:1 on 10 0.5 1");
        CHECK_EQUAL(room[3].frame, 99u);
        const std::vector<MidiEvent> up{off(0, 1)};
        list = {};
        result = instance->process({}, {}, 16, {{}, up}, list);
        CHECK(result.lostActions && result.lostRelease && list.count == 0);
        // The form without a list is the same as one without room.
        CHECK(!instance->process({}, {}, 16, {}).lostActions);
        list = {room, 3};
        CHECK(instance->process({}, {}, 17, {{}, up}, list).status == ProcessStatus::blockTooLarge);
        CHECK_EQUAL(list.count, 0u); // Nothing left from the previous block.
    }
}
TEST(Events, theEndOfTheSongIsNeverLostInSilence) {
    // No room is left to say that the notes have to end.
    const auto text = midiEffect("event x { y.send(x); }", "in transport s; ");
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("M");
        CHECK(instance->prepare({48000, 16, 8}));
        const std::vector<SongPosition> play{{0, CYAL_PLAYING, 0, 0, 4, 120, 0}},
            stop{{0, 0, 0, 0, 4, 120, 0}};
        ActionList none;
        auto result = instance->process({}, {}, 16, {{}, {}, {}, play}, none);
        CHECK(!result.lostActions && !result.lostRelease);
        result = instance->process({}, {}, 16, {{}, {}, {}, stop}, none);
        CHECK(result.lostActions && result.lostRelease);
    }
}
TEST(Events, onlyFiniteValuesReachTheApplication) {
    const std::string text = "module t;\npub controller C { in midi x; control k id(\"k\");"
                             " event x { k.set(0.0 / 0.0); k.set(1.0 / 0.0); k.set(-1.0 / 0.0);"
                             " k.set(-1000000.0); } }\n";
    CHECK_EQUAL(show(play(text, "C", 4, {{}, std::vector{on(1, 60)}}).actions),
                "0:1 set 0 -1e+06 1");
}
TEST(Events, aWrongEventRefusesTheBlock) {
    using Status = ProcessStatus;
    constexpr auto infinite = std::numeric_limits<double>::infinity();
    const std::string text = "module t;\npub controller C { in midi x; in transport s; control k"
                             " id(\"k\"); state double n = 0.0; event x { n += 1.0; }"
                             " event k.changed { n += 1.0; } }\n";
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("C");
        CHECK(instance->prepare({48000, 16, 2}));
        const auto status = [&](const BlockEvents& events) {
            ActionList none;
            return instance->process({}, {}, 16, events, none).status;
        };
        const auto notes = [&](std::vector<MidiEvent> events) { return status({{}, events}); };
        CHECK(notes({on(0, 1), on(16, 1)}) == Status::eventOutsideBlock);
        CHECK(notes({on(1, 1), on(0, 1)}) == Status::unsortedEvents);
        CHECK(notes({on(0, 1), on(0, 1), on(0, 1)}) == Status::tooManyEvents);
        CHECK(notes({on(0, 1), midi(0, 0, 1, 1, 0, 1, 1)}) == Status::unknownPort);
        CHECK(notes({on(0, 1), midi(0, CYAL_MIDI_KINDS, 1, 1)}) == Status::unknownPort);
        CHECK(notes({on(0, 1), midi(0, 0, 1, 1, 0, 17)}) == Status::unknownPort);
        CHECK(notes({on(0, 1), on(0, infinite)}) == Status::nonFiniteValue);
        CHECK(notes({on(0, 1), on(0, 1, infinite)}) == Status::nonFiniteValue);
        const auto changes = [&](std::vector<ControlChange> all) { return status({{}, {}, all}); };
        CHECK(changes({{0, 0, 1}, {0, 1, 1}}) == Status::unknownPort);
        CHECK(changes({{0, 0, 1}, {0, 0, infinite}}) == Status::nonFiniteValue);
        CHECK(changes({{0, 0, 1}, {16, 0, 1}}) == Status::eventOutsideBlock);
        CHECK(changes({{1, 0, 1}, {0, 0, 1}}) == Status::unsortedEvents);
        CHECK(changes({{0, 0, 1}, {0, 0, 1}, {0, 0, 1}}) == Status::tooManyEvents);
        const auto song = [&](std::vector<SongPosition> all) { return status({{}, {}, {}, all}); };
        CHECK(song({{16, 0, 0, 0, 4, 120, 0}}) == Status::eventOutsideBlock);
        CHECK(song({{1, 0, 0, 0, 4, 120, 0}, {0, 0, 0, 0, 4, 120, 0}}) == Status::unsortedEvents);
        for (int i = 0; i < 5; ++i) {
            SongPosition wrong{0, 0, 0, 0, 4, 120, 0};
            double* values[] = {&wrong.beat, &wrong.barStart, &wrong.beatsPerBar, &wrong.tempo,
                                &wrong.tempoIncrement};
            *values[i] = infinite;
            CHECK(song({wrong}) == Status::nonFiniteValue);
        }
        CHECK_EQUAL(instance->saveState().values.back().values.at(0), 0.0); // Nothing was handled.
        CHECK(instance->findControl("k") == 0u && !instance->findControl("x"));
        CHECK(instance->findMidi("x") == 0u && !instance->findMidi("s"));
    }
}
TEST(Events, nodesShareTheInputsAndTheOutputs) {
    const std::string text =
        "module t;\nmidiEffect Up { in midi a; out midi b; param double by = 0.0 id(\"by\");"
        " event a.noteOn(k, v) { b.noteOn(k + by, v); } }\n"
        "processor Count { in midi a; out audio<1> n; state double c = 0.0;"
        " event a.noteOn { c += 1.0; } sample { n = float(c); } }\n"
        "midiEffect Alone { in midi a; out midi b; event a { b.send(a); } }\n"
        "pub processor G { in midi first; in midi second; out midi one; out midi two;"
        " out midi copy; out audio<1> n; param double by = 12.0 id(\"by\");"
        " node up = Up() id(\"up\"); node count = Count() id(\"count\");"
        " node alone = Alone() id(\"alone\");"
        " graph { second -> up.a; first -> count.a; by -> up.by; up.b -> one; up.b -> two;"
        " first -> copy; count.n -> n; } }\n";
    const std::vector<MidiEvent> notes{on(0, 10), midi(1, CYAL_NOTE_ON, 20, 0.5, 0, 3, 1),
                                       midi(2, CYAL_OTHER_MIDI, 0, 0)};
    const std::vector<ParameterEvent> settings{{0, 0, 7.0}};
    const auto result = play(text, "G", 4, {settings, notes});
    CHECK_EQUAL(show(result.actions),
                "2:0 send 0 0 1, 0:1 on 27 0.5 3, 1:1 on 27 0.5 3, 2:2 send 0 0 1");
    CHECK(result.outputs[0] == (std::vector<float>{1, 1, 1, 1}));
}
TEST(Events, codeThatMakesEventsMayBeLong) {
    // Several functions are needed: the values still reach the events.
    std::string body = "event x.noteOn(k, v) { double a = k;";
    for (int i = 0; i < 700; ++i)
        body += " a = a * 1.0 + 0.0; if (a > 1000.0) { y.program(a); }";
    body += " y.noteOn(a, v); }";
    CHECK_EQUAL(asked(body, {on(2, 64), on(5, 65)}), "0:2 on 64 0.5 1, 0:5 on 65 0.5 1");
}
TEST(Events, argumentsEndWithTheirEvent) {
    // The next event, and the next element, may use the same names for something else.
    const std::string text =
        "module t;\nprocessor First { in midi x; out audio<1> y; state double n = 0.0;"
        " event x.noteOff(n2) { n = n2; } event x.noteOn(key, level) { n = key * level; }"
        " sample { y = float(n); } }\n"
        "pub processor P { in midi key; out audio<1> y; param double level = 2.0 id(\"level\");"
        " const double twice = sampleRate * 2.0; event key.noteOn(n2) { double n = n2; }"
        " sample { y = float(level + twice); } }\n";
    CHECK_EQUAL(play(text, "P", 2, {}).outputs[0][1], 96002.f);
}
TEST(Events, theDescriptionShowsThem) {
    const auto program = test::valid(test::studioKeys());
    const auto* keys = program->find("StudioKeys");
    CHECK(keys->role == Role::controller && keys->ports.size() == 6);
    CHECK(keys->ports[2].kind == PortKind::transport && !keys->ports[2].output);
    CHECK(keys->controls.size() == 2 && keys->controls[0].id == "track/selected/volume");
    const auto effect = test::valid(midiEffect("event x { y.send(x); }"));
    CHECK(effect->find("M")->role == Role::midiEffect);
    CHECK(toJson(*effect).find("\"role\": \"midiEffect\"") != std::string::npos);
    CHECK_EQUAL(program->find("StudioKeys")->fields.back().format,
                std::string("cyal.song.float64.1"));
    const auto json = toJson(*program);
    for (const auto* part : {"\"schema\": 7", "\"role\": \"controller\"", "\"type\": \"transport\"",
                             "{\"name\": \"play\", \"id\": \"transport/play\"}"})
        CHECK(json.find(part) != std::string::npos);
    for (const auto& engine : test::engines(program)) {
        const auto& e = engine.instance("StudioKeys")->entry();
        CHECK(e.midiInputs == 2 && e.midiOutputs == 3 && e.controlCount == 2);
        CHECK(e.role == CYAL_CONTROLLER && e.ports[2]->kind == CYAL_TRANSPORT);
        CHECK_EQUAL(std::string(e.controls[1]->id), "transport/play");
    }
}
// --- The song ---
TEST(Song, positionsFollowTheTempo) {
    const std::string text =
        "module t;\npub processor P { in transport s; out audio<5> y; out audio<1> a;"
        " out audio<1> b; out audio<1> c; out audio<1> d; out audio<1> e; out audio<1> f;"
        " sample { y = 0.0; double all = s.beat; f = float((all - double(float(all))) * 1.0e6);"
        " a = float(s.beat); b = float(s.tempo); c = float(s.barStart);"
        " d = float(s.beatsPerBar); e = 0.0; if (s.playing) { e = 1.0; } } }\n";
    for (const double increment : {0.0, 0.001, -0.002}) {
        constexpr std::uint32_t frames = 3000;
        test::Song host{48000, 1500, increment, 3};
        host.beat = 2.5;
        auto reference = host;
        const auto start = host.block(frames);
        const auto result = play(text, "P", frames, {{}, {}, {}, start});
        for (std::uint32_t i = 0; i < frames; ++i) {
            const auto bar = std::floor(reference.beat / 3 + 1e-12) * 3;
            CHECK(std::fabs(result.outputs[5][i] - reference.beat) < 1e-5);
            CHECK(std::fabs(result.outputs[6][i] - reference.tempo) < 1e-3);
            CHECK(std::fabs(result.outputs[7][i] - bar) < 1e-6);
            (void)reference.block(1);
        }
        CHECK(result.outputs[8][0] == 3 && result.outputs[9][0] == 1);
        // A host that repeats the position at each block changes nothing.
        for (const std::uint32_t block : {64u, 100u, 333u}) {
            test::Song again{48000, 1500, increment, 3};
            again.beat = 2.5;
            std::vector<SongPosition> all;
            for (std::uint32_t at = 0; at < frames; at += block)
                for (auto position : again.block(std::min(block, frames - at))) {
                    position.frame += at;
                    all.push_back(position);
                }
            CHECK(all.size() >= frames / block);
            CHECK(test::same(play(text, "P", frames, {{}, {}, {}, all}), result));
        }
    }
}
TEST(Song, withoutPositionOrSignature) {
    const std::string text =
        "module t;\nprocessor In { in transport s; out audio<1> y; state double n = 0.0;"
        " event s.start { n += 100.0; } sample { y = float(s.beat + 10.0 * s.barStart + n); } }\n"
        "pub processor P { in transport s; out audio<1> y; out audio<1> z; node a = In() id(\"a\");"
        " node b = In() id(\"b\"); graph { s -> a.s; a.y -> y; b.y -> z; } }\n";
    auto result = play(text, "P", 4, {});
    CHECK(result.outputs[0] == (std::vector<float>{0, 0, 0, 0}));
    // One beat per frame, without bars. Nothing reaches the second node.
    const std::vector<SongPosition> song{{1, CYAL_PLAYING, 5, 2, 0, 60 * 48000.0, 0}};
    result = play(text, "P", 4, {{}, {}, {}, song});
    CHECK(result.outputs[0] == (std::vector<float>{0, 125, 126, 127}));
    CHECK(result.outputs[1] == (std::vector<float>{0, 0, 0, 0}));
}
TEST(Song, eventsTellStartsStopsAndJumps) {
    const auto text =
        midiEffect("event s.start { y.program(1.0); } event s.stop { y.program(2.0); }"
                   " event s.jump { y.program(s.beat); }",
                   "in transport s; ");
    const auto at = [](std::uint32_t frame, std::uint32_t flags, double beat, double tempo = 60) {
        return SongPosition{frame, flags, beat, 0, 4, tempo, 0};
    };
    const double step = 1.0 / 48000;
    const std::vector<SongPosition> song{
        at(0, 0, 0),
        at(1, 0, 8),                           // Moved while stopped: nothing to tell.
        at(2, CYAL_PLAYING | CYAL_JUMP, 8),    // Start.
        at(3, CYAL_PLAYING, 8 + step),         // As expected.
        at(4, CYAL_PLAYING, 8 + 2 * step, 90), // Another tempo.
        at(5, CYAL_PLAYING | CYAL_JUMP, 4),    // Jump.
        at(6, 0, 4 + step),
        at(7, 0, 0),                            // Stop.
        at(8, CYAL_PLAYING, 0),                 // Start.
        at(9, CYAL_PLAYING | CYAL_JUMP, step)}; // A jump to the same place is still a jump.
    CHECK_EQUAL(show(play(text, "M", 12, {{}, {}, {}, song}).actions),
                "0:2 program 1 0 1, 0:5 end 0 0 1, 0:5 program 4 0 1, 0:6 end 0 0 1, "
                "0:6 program 2 0 1, 0:8 program 1 0 1, 0:9 end 0 0 1, 0:9 program 0 0 1");
}
#ifdef CYAL_NATIVE
TEST(Song, theMetronomeFollowsALoop) {
    for (const auto& engine : test::engines(test::studioKeys())) {
        const auto instance = engine.instance("Metronome");
        CHECK(instance->prepare({48000, 480, 8}));
        test::Song song{48000, 6000, 0, 4, 2, 6}; // A beat is 480 frames.
        std::vector<Action> room(64);
        std::vector<std::string> notes;
        for (int block = 0; block < 9; ++block) {
            const auto positions = song.block(480);
            ActionList list{room};
            CHECK(instance->process({}, {}, 480, {{}, {}, {}, positions}, list).status ==
                  ProcessStatus::ok);
            for (const auto& a : list.all())
                if (a.kind == CYAL_NOTE_ON)
                    notes.push_back(test::number(a.number) + '@' + std::to_string(a.frame));
        }
        // Beats 0 to 5, then 2 again: 0 and 4 start a bar.
        CHECK(notes == (std::vector<std::string>{"88@0", "76@0", "76@0", "76@0", "88@0", "76@0",
                                                 "76@0", "76@0", "88@0"}));
    }
}
#endif
TEST(Song, theStateContinuesElsewhere) {
    const std::string text = "module t;\npub processor P { in transport s; out audio<1> y;"
                             " state double n = 0.0; event s.start { n += 1000.0; }"
                             " sample { y = float(s.beat + n); } }\n";
    const auto engines = test::engines(text);
    for (const auto& from : engines)
        for (const auto& to : engines) {
            const auto a = from.instance("P"), b = to.instance("P");
            CHECK(a->prepare({48000, 8, 1}) && b->prepare({48000, 8, 1}));
            const std::vector<SongPosition> song{{0, CYAL_PLAYING, 1, 0, 4, 60 * 48000.0, 0}};
            std::vector<float> y(8);
            float* out = y.data();
            ActionList none;
            CHECK(a->process({}, {&out, 1}, 8, {{}, {}, {}, song}, none).status ==
                  ProcessStatus::ok);
            CHECK(y[0] == 1001 && y[7] == 1008);
            CHECK(b->restoreState(a->saveState()));
            CHECK(b->process({}, {&out, 1}, 8, {}).status == ProcessStatus::ok);
            CHECK(y[0] == 1009 && y[7] == 1016);
            b->reset(); // The host has to give the position again.
            CHECK(b->process({}, {&out, 1}, 8, {}).status == ProcessStatus::ok);
            CHECK(y[0] == 0 && y[7] == 0);
        }
}
// --- Errors ---
TEST(Events, mistakesAreExplained) {
    const auto effect = [](const std::string& body, const std::string& ports = {}) {
        return midiEffect(body, ports);
    };
    const std::string pass = " event x { y.send(x); }";
    REFUSED(effect("event z { }" + pass), Code::unknownName, "z");
    REFUSED(effect("event x.noteAn { }" + pass), Code::unknownName, "noteAn");
    REFUSED(effect("event y.noteOn { }" + pass), Code::unknownName, "noteOn");
    REFUSED(effect("event p.changed { }" + pass, "param double p = 0.0 id(\"p\"); "),
            Code::unknownName, "changed");
    REFUSED(effect("event s { }" + pass, "in transport s; "), Code::unknownName, "s");
    REFUSED(effect("event s.begin { }" + pass, "in transport s; "), Code::unknownName, "begin");
    REFUSED(effect("event x.noteOn(a, b, c, d) { }" + pass), Code::invalidArguments, "d");
    REFUSED(effect("event x.program(a, b, c) { }" + pass), Code::invalidArguments, "c");
    REFUSED(effect("event s.start(a) { }" + pass, "in transport s; "), Code::invalidArguments, "a");
    REFUSED(effect("event x.noteOn { } event x.noteOn { y.send(x); }"), Code::invalidBody,
            "x.noteOn");
    REFUSED(effect("event x.noteOn(x) { }" + pass), Code::duplicateName, "x");
    REFUSED(effect("event x.noteOn { y.play(1.0); }"), Code::unknownName, "play");
    REFUSED(effect("event x.noteOn { y.noteOn(1.0); }"), Code::invalidArguments, "y.noteOn(1.0)");
    REFUSED(effect("event x.noteOn { y.noteOn(1.0, 1.0, 1.0, 1.0); }"), Code::invalidArguments,
            "y.noteOn(1.0, 1.0, 1.0, 1.0)");
    REFUSED(effect("event x.noteOn { y.noteOn(true, 1.0); }"), Code::invalidType, "true");
    REFUSED(effect("event x.noteOn { x.noteOn(1.0, 1.0); }"), Code::unknownName, "noteOn");
    REFUSED(effect("event x.noteOn { y.send(y); }"), Code::invalidArguments, "y");
    REFUSED(effect("event x.noteOn { y.send(1.0); }"), Code::invalidArguments, "1.0");
    REFUSED(effect("event z { y.send(x); }", "in midi z; "), Code::wrongRate, "x");
    REFUSED(effect("event z { x.consume(); }", "in midi z; "), Code::wrongRate, "consume");
    REFUSED(effect("sample { y.send(x); }"), Code::wrongRate, "x");
    REFUSED(effect("event x { y = 1.0; }"), Code::invalidTarget, "y");
    REFUSED(effect("event x { double a = y.noteOn(1.0, 1.0); }"), Code::invalidType,
            "y.noteOn(1.0, 1.0)");
    REFUSED(effect("event x { y.program(s); }", "in transport s; "), Code::invalidType, "s");
    REFUSED(effect("event x { y.program(s.bar); }", "in transport s; "), Code::unknownName, "bar");
    REFUSED(effect("event x { y.program(x.beat); }"), Code::unknownName, "x");
    REFUSED(effect("const double b = s.beat;" + pass, "in transport s; "), Code::wrongRate, "s");
    REFUSED(effect(pass, "in transport s; in transport t; "), Code::invalidType, "transport");
    REFUSED(effect(pass, "out transport s; "), Code::invalidType, "transport");
    REFUSED(effect(pass, "control k id(\"k\"); "), Code::invalidType, "k");
    REFUSED("module t;\npub midiEffect M { in midi x; event x { } }\n", Code::invalidType, "M");
    REFUSED("module t;\npub controller C { out midi y; event y { } }\n", Code::invalidType, "C");
    const auto controller = [](const std::string& body) {
        return "module t;\npub controller C { in midi x; control k id(\"a/b\"); " + body + " }\n";
    };
    CHECK(test::valid(controller("event x { k.set(1.0); }")) != nullptr);
    REFUSED(controller("event x { k = 1.0; }"), Code::invalidTarget, "k");
    REFUSED(controller("event x { k.set(k); }"), Code::invalidType, "k");
    REFUSED(controller("event x { k.set(); }"), Code::invalidArguments, "k.set()");
    REFUSED(controller("event x { k.press(1.0); }"), Code::invalidArguments, "k.press(1.0)");
    REFUSED(controller("event x { k.move(1.0); }"), Code::unknownName, "move");
    REFUSED(controller("event k { }"), Code::unknownName, "k");
    REFUSED(controller("event k.changed(a, b) { }"), Code::invalidArguments, "b");
    REFUSED(controller("control m id(\"a b\"); event x { }"), Code::invalidIdentifier, "\"a b\"");
    REFUSED(controller("event x { }") +
                "pub processor P { in midi x; node c = C() id(\"c\"); graph { x -> c.x; } }\n",
            Code::invalidType, "C");
    REFUSED("module t;\nmidiEffect A { in midi x; out midi y; event x { y.send(x); } }\n"
            "pub midiEffect M { in midi x; out midi y; node a = A() id(\"a\");"
            " node b = A() id(\"b\"); graph { x -> a.x; a.y -> b.x; b.y -> y; } }\n",
            Code::notSupported, "b.x");
}
