#include "Contents.h"
#include "cyal/Player.h"
// Sounds and models given by the host, replaced while the program reads them.
using namespace cyal;
using Code = DiagnosticCode;
using test::Gift;
using test::Given;
using test::listen;
using test::off;
using test::on;
using test::ramp;
using test::shown;
using test::Signal;
using test::sound;
namespace {
// Reads a resource named r where the input x says.
std::string reader(const std::string& kind, const std::string& body,
                   const std::string& channels = "1") {
    return "module t;\npub processor E { in audio<1> x; out audio<" + channels + "> y; resource " +
           kind + " r id(\"r\"); sample { " + body + " } }\n";
}
// An instrument made of a voice that has a player p of the resource r.
std::string player(const std::string& type, const std::string& body,
                   const std::string& rules = "voices(4)", const std::string& channels = "1") {
    const std::string kind = type == "SamplePlayer" ? "sample" : "multisample";
    return "module t;\nimport cy.sample." + type + ";\nvoice V { in note note; out audio<" +
           channels + "> y; resource " + kind + "<" + channels + "> r id(\"r\"); state " + type +
           " p(r); " + body + " }\npub instrument E { in midi keys; out audio<" + channels +
           "> y; node v = V() " + rules + " id(\"v\"); publish v.r as r id(\"r\");" +
           " graph { keys -> v.note; v.y -> y; } }\n";
}
const std::string startsAtOnce = "event note.on { p.start(0.0); } event note.off { p.release(); } ";
const std::string untilTheEnd =
    "sample { y = p.next(note.pitch); if (!p.active()) { note.end(); } }";
const std::string startsZones = "event note.on { p.start(note.key, note.velocity, note.turn); } "
                                "event note.off { p.release(); } ";
Signal constant(std::size_t count, float value) {
    return Signal(count, value);
}
double largestStep(const Signal& all) {
    double most = 0;
    for (std::size_t i = 1; i < all.size(); ++i)
        most = std::max(most, std::abs(static_cast<double>(all[i]) - all[i - 1]));
    return most;
}
// Ready for blocks of 64 frames.
std::unique_ptr<Instance> prepared(const test::Engine& engine) {
    auto instance = engine.instance("E");
    CHECK(instance->prepare({48000, 64, 256}));
    return instance;
}
} // namespace
TEST(Resources, aSoundIsReadAnywhere) {
    const auto text = reader("sample<3>", "y = r.read(x[0]);", "3");
    const Signal a{1, 2, 4, 8, 16}, b{-1, -2, -4, -8, -16};
    const std::vector<Gift> gifts{{0, "r", sound({a, b})}};
    // Its frames, silence around, and the last channel for the one that is missing.
    const auto whole = listen(text, 9, {}, gifts, {{0, 1, 2, 3, 4, 5, -1, 1e30f, -1e30f}});
    CHECK_EQUAL(shown(whole.outputs[0]), "1 2 4 8 16 0 0 0 0");
    CHECK_EQUAL(shown(whole.outputs[1]), "-1 -2 -4 -8 -16 0 0 0 0");
    CHECK(whole.outputs[1] == whole.outputs[2]);
    // Between two frames: the curve of Catmull and Rom, with the silence around.
    const auto between = listen(text, 5, {}, gifts, {{1.5f, 1.25f, -0.5f, 4.5f, -1.5f}});
    CHECK_EQUAL(shown(between.outputs[0]), "2.8125 2.38281 0.4375 8.5 -0.0625");
    // Without a content.
    const auto nothing = listen(text, 3, {}, {}, {{0, 1, 2}});
    CHECK_EQUAL(shown(nothing.outputs[0]), "0 0 0");
}
TEST(Resources, aProgramKnowsWhatItReads) {
    const auto text = reader("sample",
                             "y = 0.0; if (r.loaded) { y[0] = 1.0; } y[1] = float(r.frames);"
                             " y[2] = float(r.channels); y[3] = float(r.sampleRate);"
                             " y[4] = float(r.key); y[5] = float(r.loopStart); y[6] = "
                             "float(r.loopEnd);",
                             "7");
    const auto line = [](const test::Listening& l) {
        std::string all;
        for (const auto& channel : l.outputs)
            all += (all.empty() ? "" : " ") + test::number(channel[0]);
        return all;
    };
    CHECK_EQUAL(line(listen(text, 1, {}, {}, {{0}})), "0 0 0 48000 60 0 0");
    Resource::Sound s;
    s.channels = {ramp(100), ramp(100)};
    s.sampleRate = 44100;
    s.key = 57.5;
    s.loopStart = 20;
    s.loopEnd = 90;
    CHECK_EQUAL(line(listen(text, 1, {}, {{0, "r", Resource::sample(s)}}, {{0}})),
                "1 100 2 44100 57.5 20 90");
    const auto table =
        reader("wavetable", "y[0] = float(r.frames); y[1] = float(r.waves); y[2] = 0.0;", "3");
    CHECK_EQUAL(line(listen(table, 1, {}, {{0, "r", Resource::wavetable({ramp(64)}, 16)}}, {{0}})),
                "16 4 0");
    const auto zones = reader("multisample<2>", "y = float(r.zones);");
    std::vector<Resource::Zone> three(3);
    CHECK_EQUAL(line(listen(zones, 1, {}, {{0, "r", Resource::multisample({s}, three)}}, {{0}})),
                "3");
    const auto model = reader("neural",
                              "y[0] = float(r.rows); y[1] = float(r.values); y[2] = r.at(1, 2);"
                              " y[3] = r.at(-1, 99);",
                              "4");
    CHECK_EQUAL(
        line(listen(model, 1, {},
                    {{0, "r", Resource::model(ResourceKind::neural, {{1, 2, 3}, {4, 5, 6}}, "")}},
                    {{0}})),
        "2 3 6 3");
}
TEST(Resources, aReplacementIsNotHeardAsAJump) {
    const auto text = reader("sample", "y = r.read(x[0]);");
    const auto one = sound({constant(8, 1)}), three = sound({constant(8, 3)});
    const std::vector<Signal> middle{constant(1500, 4)};
    // 10 ms at 48000 Hz: 480 frames, in a straight line.
    const auto result =
        listen(text, 1500, {}, {{0, "r", one}, {100, "r", three}, {700, "r", nullptr}}, middle);
    CHECK_EQUAL(shown(result.y(), 98, 3), "1 1 1.00417");
    CHECK_EQUAL(result.y()[100 + 239], 2.f);
    CHECK_EQUAL(shown(result.y(), 100 + 478, 3), "2.99583 3 3");
    CHECK_EQUAL(shown(result.y(), 700 + 479, 2), "0 0");
    CHECK(largestStep(result.y()) < 0.0063);
    // Each old one is free at the end of its change.
    CHECK_EQUAL(result.freed.size(), 2u);
    CHECK_EQUAL(result.freed[0], 580u);
    CHECK_EQUAL(result.freed[1], 1180u);
}
TEST(Resources, aPlayerFollowsThePitch) {
    const auto text = player("SamplePlayer", startsAtOnce + untilTheEnd);
    const auto content = sound({ramp(400)});
    const auto play = [&](double key, const Given& given) {
        return listen(text, 500, {on(2, key)}, {{0, "r", given}});
    };
    const auto same = play(60, content);
    CHECK_EQUAL(shown(same.y(), 0, 6), "0 0 1 2 3 4");
    CHECK_EQUAL(shown(same.y(), 400, 4), "399 400 0 0");
    // The voice ends when nothing is left to play.
    CHECK_EQUAL(same.actions.size(), 1u);
    CHECK_EQUAL(same.actions[0].frame, 401u);
    // An octave higher, a frame out of two of the first level that has no treble to fold back.
    const auto high = play(72, content);
    const auto& s = *content->content().sounds;
    CHECK(s.levels > 1);
    bool alike = true;
    for (std::size_t i = 0; i < 200; ++i)
        alike = alike && high.y()[2 + i] == s.samples[1][i];
    CHECK(alike);
    CHECK_EQUAL(shown(high.y(), 100, 3), "197 199 201");
    CHECK_EQUAL(high.actions[0].frame, 201u);
    // Three octaves higher: one out of eight, of the third one.
    const auto higher = play(96, content);
    CHECK(s.levels > 3);
    for (std::size_t i = 0; i < 50; ++i)
        alike = alike && higher.y()[2 + i] == s.samples[3][i];
    CHECK(alike);
    // An octave lower, between the frames. The rate of the sound and its key count as well.
    CHECK_EQUAL(shown(play(48, content).y(), 10, 4), "5 5.5 6 6.5");
    CHECK_EQUAL(shown(play(60, sound({ramp(400)}, 72)).y(), 10, 4), "5 5.5 6 6.5");
    CHECK_EQUAL(shown(play(60, sound({ramp(400)}, 60, 24000)).y(), 10, 4), "5 5.5 6 6.5");
}
TEST(Resources, aLoopLastsAsLongAsItsNote) {
    Resource::Sound s;
    s.channels = {{1, 2, 3, 4, 5, 6, 7, 8, 9, 10}};
    s.loopStart = 4;
    s.loopEnd = 8;
    const auto text = player("SamplePlayer", startsAtOnce + untilTheEnd);
    const std::vector<MidiEvent> notes{on(0, 60), off(14, 60)};
    const auto forever = listen(text, 24, notes, {{0, "r", Resource::sample(s)}});
    CHECK_EQUAL(shown(forever.y(), 0, 24), "1 2 3 4 5 6 7 8 5 6 7 8 5 6 7 8 5 6 7 8 5 6 7 8");
    s.loopUntilRelease = true;
    const auto released = listen(text, 24, notes, {{0, "r", Resource::sample(s)}});
    CHECK_EQUAL(shown(released.y(), 0, 24), "1 2 3 4 5 6 7 8 5 6 7 8 5 6 7 8 9 10 0 0 0 0 0 0");
    // At the very frame where the loop starts again, it does.
    CHECK_EQUAL(
        shown(listen(text, 24, {on(0, 60), off(8, 60)}, {{0, "r", Resource::sample(s)}}).y(), 6, 9),
        "7 8 5 6 7 8 9 10 0");
    // The end of the loop goes little by little into what comes before its start.
    s.loopFade = 2;
    const auto faded = listen(text, 24, notes, {{0, "r", Resource::sample(s)}});
    CHECK_EQUAL(shown(faded.y(), 0, 14), "1 2 3 4 5 6 7 6 5 6 7 6 5 6");
    // Between two frames, what follows the end of the loop is its start, and the other way round.
    s.loopFade = 0;
    s.channels = {{0, 0, 0, 0, 1, 1, 1, 1, 9, 9}};
    const auto half = listen(text, 60, {on(0, 48)}, {{0, "r", Resource::sample(s)}});
    CHECK(half.y() != Signal());
    CHECK_EQUAL(shown(half.y(), 9, 8), "1.0625 1 1 1 1 1 1 1");
    CHECK_EQUAL(shown(half.y(), 50, 8), "1 1 1 1 1 1 1 1");
}
TEST(Resources, aNoteKeepsTheContentItStartedWith) {
    // The note of the task sheet: held while its sample is replaced.
    const auto text = player("SamplePlayer", startsAtOnce + untilTheEnd);
    Resource::Sound looped;
    looped.channels = {ramp(200, 0, 0.005f)};
    looped.loopStart = 50;
    looped.loopEnd = 150;
    looped.loopFade = 40;
    looped.loopUntilRelease = true;
    const auto old = Resource::sample(looped);
    const auto low = sound({constant(6000, 0.25f)});
    const std::vector<MidiEvent> notes{on(10, 60), on(3000, 62), off(4000, 60)};
    const auto alone = listen(text, 6000, {on(10, 60), off(4000, 60)}, {{0, "r", old}});
    const auto both = listen(text, 6000, notes, {{0, "r", test::fragile(old)}, {1000, "r", low}});
    // Not a sample of the held note changes, and the next one plays the new content.
    CHECK(std::equal(alone.y().begin(), alone.y().begin() + 3000, both.y().begin()));
    CHECK_EQUAL(both.y()[3000] - alone.y()[3000], 0.25f);
    // The old content is free once this note is over, and not before.
    CHECK_EQUAL(both.freed.size(), 1u);
    CHECK_EQUAL(both.actions.size(), 1u);
    CHECK_EQUAL(both.freed[0], both.actions[0].frame + 1);
    CHECK(both.freed[0] > 4000);
}
TEST(Resources, aProgramMayChangeAtOnce) {
    // It starts again on the new content: the old one fades out in 5 ms, 240 frames.
    const auto text =
        player("SamplePlayer", "state float gain = 1.0; event note.on { p.start(0.0); } sample { "
                               "if (p.active() && !p.current()) { p.start(0.0); } "
                               "y = p.next(note.pitch); if (!note.held) { note.end(); } }");
    const auto one = sound({constant(9000, 1)}), quiet = sound({constant(9000, 0)});
    const auto result =
        listen(text, 3000, {on(0, 60)}, {{0, "r", test::fragile(one)}, {1000, "r", quiet}});
    CHECK_EQUAL(shown(result.y(), 998, 4), "1 1 1 0.995833");
    CHECK_EQUAL(shown(result.y(), 1238, 3), "0.00833333 0.00416667 0");
    // Read by nobody once the change of the resource is over as well.
    CHECK_EQUAL(result.freed.size(), 1u);
    CHECK_EQUAL(result.freed[0], 1480u);
}
TEST(Resources, theZonesAnswerToTheirNotes) {
    using Zone = Resource::Zone;
    const auto text = player("ZonePlayer", startsZones + untilTheEnd, "voices(4)", "2");
    std::vector<Resource::Sound> sounds(4);
    for (std::size_t i = 0; i < 4; ++i)
        sounds[i].channels = {constant(100, static_cast<float>(1 << (2 * i)))}; // 1 4 16 64
    const auto zone = [](std::uint32_t index, std::uint32_t low, std::uint32_t high) {
        Zone z;
        z.sound = index;
        z.lowKey = low;
        z.highKey = high;
        return z;
    };
    const auto play = [&](const std::vector<Zone>& zones, const std::vector<MidiEvent>& notes) {
        const auto content = Resource::multisample(sounds, zones);
        CHECK(content != nullptr);
        return listen(text, 200, notes, {{0, "r", content}});
    };
    // By key, both ends included.
    {
        std::vector<Zone> zones{zone(0, 0, 59), zone(1, 60, 64), zone(2, 64, 127)};
        zones[2].key = 127;
        CHECK_EQUAL(play(zones, {on(0, 59)}).y()[0], 1.f);
        CHECK_EQUAL(play(zones, {on(0, 60)}).y()[0], 4.f);
        zones[2].key = 64;
        CHECK_EQUAL(play(zones, {on(0, 64)}).y()[0], 20.f);
        zones[2].key = 127;
        CHECK_EQUAL(play(zones, {on(0, 127)}).y()[0], 16.f);
    }
    // Between two keys, the nearest one.
    {
        std::vector<Zone> zones{zone(0, 0, 59), zone(1, 60, 127)};
        zones[0].key = zones[1].key = 59.75;
        CHECK_EQUAL(play(zones, {on(0, 59.75)}).y()[0], 4.f);
    }
    // By velocity: the upper limit belongs to the next zone, except the last one.
    {
        std::vector<Zone> zones{zone(0, 0, 127), zone(1, 0, 127)};
        zones[0].highVelocity = zones[1].lowVelocity = 0.5;
        CHECK_EQUAL(play(zones, {on(0, 60, 0.25)}).y()[0], 1.f);
        CHECK_EQUAL(play(zones, {on(0, 60, 0.5)}).y()[0], 4.f);
        CHECK_EQUAL(play(zones, {on(0, 60, 1)}).y()[0], 4.f);
        // Mixed at equal power where they overlap.
        zones[0].highVelocity = 0.75;
        zones[0].velocityFadeOut = zones[1].velocityFadeIn = 0.25;
        const double mixed = std::sqrt(0.25) * 1 + std::sqrt(0.75) * 4;
        CHECK(std::abs(play(zones, {on(0, 60, 0.6875)}).y()[0] - mixed) < 1e-6);
    }
    // Each one in turn.
    {
        std::vector<Zone> zones{zone(0, 0, 127), zone(1, 0, 127), zone(2, 0, 127)};
        for (std::uint32_t i = 0; i < 3; ++i) {
            zones[i].turns = 3;
            zones[i].turn = i;
            zones[i].end = 5;
        }
        const auto result =
            play(zones, {on(0, 60), on(10, 60), on(20, 60), on(30, 60), on(40, 61)});
        std::string turns;
        for (const std::size_t at : {0, 10, 20, 30, 40})
            turns += test::number(result.y()[at]) + ' ';
        CHECK_EQUAL(turns, "1 4 16 1 1 ");
    }
    // Gain, pan, own limits and own fade.
    {
        std::vector<Zone> zones{zone(3, 0, 127)};
        zones[0].gain = 0.5;
        zones[0].pan = 0.25;
        zones[0].start = 10;
        zones[0].end = 18;
        zones[0].endFade = 4;
        const auto result = play(zones, {on(0, 60)});
        CHECK_EQUAL(shown(result.outputs[0], 0, 9), "24 24 24 24 24 18 12 6 0");
        CHECK_EQUAL(shown(result.outputs[1], 0, 9), "32 32 32 32 32 24 16 8 0");
        // This fade is the one of the end, never of a loop.
        zones[0] = zone(0, 0, 127);
        zones[0].loopStart = 4;
        zones[0].loopEnd = 9;
        zones[0].end = 10;
        zones[0].endFade = 4;
        zones[0].flags = CYAL_LOOP_UNTIL_RELEASE;
        CHECK_EQUAL(shown(play(zones, {on(0, 60), off(14, 60)}).y(), 8, 13),
                    "1 1 1 1 1 1 1 1 1 0.75 0.5 0.25 0");
    }
    // The end of the note, quieter when the key was held for long: 60 dB in a second.
    {
        std::vector<Zone> zones{zone(0, 0, 127), zone(1, 0, 127)};
        zones[1].trigger = CYAL_ON_RELEASE;
        zones[1].releaseDecay = 4800;
        const auto result = play(zones, {on(0, 60), off(60, 60)});
        CHECK_EQUAL(shown(result.y(), 58, 2), "1 1");
        const double level = std::pow(10, -4800.0 * 60 / 48000 / 20);
        CHECK(std::abs(result.y()[60] - (1 + 4 * level)) < 1e-6);
        CHECK(std::abs(result.y()[120] - 4 * level) < 1e-6);
        // In seconds, whatever the rate.
        const auto instance = Instance::create(test::valid(text), "E");
        CHECK(instance->prepare({24000, 200, 256}));
        auto slower = sounds;
        for (auto& one : slower)
            one.sampleRate = 24000;
        const auto slow = listen(*instance, 0, 200, 200, {on(0, 60), off(30, 60)},
                                 {{0, "r", Resource::multisample(slower, zones)}});
        CHECK(std::abs(slow.y()[30] - (1 + 4 * level)) < 1e-6);
        // No key, no zone: the voice is over at once, and its end says nothing more.
        zones[0].highKey = zones[1].highKey = 10;
        CHECK_EQUAL(shown(play(zones, {on(0, 60)}).y(), 0, 3), "0 0 0");
    }
}
TEST(Resources, aGroupSilencesAnother) {
    // A closed hat stops the open one: the program asks for it, with what the zones say.
    const auto text = player(
        "ZonePlayer",
        "event note.on { p.start(note.key, note.velocity, note.turn); note.group(p.mutedBy()); "
        "note.mute(p.group()); } " +
            untilTheEnd);
    std::vector<Resource::Sound> sounds(2);
    sounds[0].channels = {constant(3000, 1)};
    sounds[1].channels = {constant(100, 10)};
    std::vector<Resource::Zone> zones(2);
    zones[0].lowKey = zones[0].highKey = 46;
    zones[0].mutedBy = 1;
    zones[1].sound = 1;
    zones[1].lowKey = zones[1].highKey = 42;
    zones[1].group = 1;
    const auto result = listen(text, 2000, {on(0, 46), on(1000, 42)},
                               {{0, "r", Resource::multisample(sounds, zones)}});
    CHECK_EQUAL(shown(result.y(), 998, 2), "1 1");
    CHECK_EQUAL(result.y()[1500], 0.f);
    // With several zones for one key, the first one says its group.
    zones.push_back(zones[1]);
    zones[2].group = 5;
    const auto layers = listen(text, 2000, {on(0, 46), on(1000, 42)},
                               {{0, "r", Resource::multisample(sounds, zones)}});
    CHECK_EQUAL(layers.y()[1000], 21.f);
    CHECK_EQUAL(layers.y()[1500], 0.f);
}
TEST(Resources, aPlayerThatStartsAgainAndAgain) {
    // Two sounds at once: a new one takes the place of the one that is the nearest to its end.
    const std::string text =
        "module t;\nimport cy.sample.SamplePlayer;\npub processor E { in audio<1> x; out audio<1> "
        "y; resource sample r id(\"r\"); state SamplePlayer p(r); sample { if (x[0] > 0.0) { "
        "p.start(x[0]); } y = p.next(60.0); } }\n";
    Signal steps(5000), starts(400);
    for (std::size_t i = 0; i < steps.size(); ++i)
        steps[i] = static_cast<float>(1 << (i / 1000)); // 1 2 4 8 16
    for (std::size_t i = 0; i < 4; ++i)
        starts[i * 100] = static_cast<float>(1 + i * 1000);
    const auto result = listen(text, 400, {}, {{0, "r", sound({steps})}}, {starts});
    const auto left = [](int frames) { return static_cast<double>(frames) / 240; };
    CHECK_EQUAL(result.y()[99], 1.f);
    CHECK_EQUAL(result.y()[100], 3.f);
    CHECK(std::abs(result.y()[199] - (2 + left(141))) < 1e-6);
    CHECK_EQUAL(result.y()[200], 6.f); // Without the first one.
    CHECK_EQUAL(result.y()[300], 12.f);
    CHECK(std::abs(result.y()[399] - (8 + 4 * left(141))) < 1e-6);
}
TEST(Resources, aWaveKeepsOnlyWhatItsNoteCanCarry) {
    // Two waves of 64 frames: a sine, then a saw with all of its harmonics.
    constexpr double turn = 6.28318530717958647692;
    Signal waves;
    for (int i = 0; i < 64; ++i)
        waves.push_back(static_cast<float>(std::sin(turn * i / 64)));
    for (int i = 0; i < 64; ++i)
        waves.push_back(static_cast<float>(i < 32 ? i / 32.0 : i / 32.0 - 2));
    const std::vector<Gift> gifts{{0, "r", Resource::wavetable({waves}, 64)}};
    const auto text = [](const std::string& wave, const std::string& step) {
        return reader("wavetable", "y = r.read(double(x[0]), " + wave + ", " + step + ");");
    };
    Signal phases;
    for (int i = 0; i < 256; ++i)
        phases.push_back(static_cast<float>(i) / 64 - 1);
    // The frames themselves for a low note, at any turn, and a mix between two waves.
    const auto low = listen(text("0.0", "0.0"), 256, {}, gifts, {phases});
    const auto second = listen(text("1.0", "0.0"), 256, {}, gifts, {phases});
    const auto between = listen(text("0.25", "0.0"), 256, {}, gifts, {phases});
    const auto beyond = listen(text("7.0", "0.0"), 256, {}, gifts, {phases});
    bool alike = true;
    for (std::size_t i = 0; i < 256; ++i) {
        alike = alike && low.y()[i] == waves[i % 64] && second.y()[i] == waves[64 + i % 64];
        alike = alike && std::abs(between.y()[i] -
                                  (0.75 * waves[i % 64] + 0.25 * waves[64 + i % 64])) < 1e-6;
    }
    CHECK(alike);
    CHECK(beyond.y() == second.y());
    // Little by little from one to the next: 0.75 is half of the way from 0.5 to 1.
    const auto at = [&](const std::string& step) {
        return listen(text("1.0", step), 256, {}, gifts, {phases}).y();
    };
    const auto pure = at("0.00703125"), half = at("0.010546875"), poorer = at("0.0140625");
    double apart = 0, most = 0;
    for (std::size_t i = 0; i < 256; ++i) {
        apart = std::max(apart, std::abs(half[i] - (static_cast<double>(pure[i]) + poorer[i]) / 2));
        most = std::max(most, std::abs(static_cast<double>(pure[i]) - poorer[i]));
    }
    CHECK(apart < 1e-6 && most > 0.05);
    // A high one: 0.3 turn in a frame only leaves the first harmonic, 2/pi of the saw.
    const auto high = listen(text("1.0", "0.3"), 256, {}, gifts, {phases});
    double error = 0, peak = 0;
    for (std::size_t i = 0; i < 256; ++i) {
        // The wave has 32 steps for a half turn: its harmonic is a little late.
        const double n = static_cast<double>(i % 64);
        double re = 0, im = 0, mean = 0;
        for (int k = 0; k < 64; ++k) {
            mean += waves[64 + static_cast<std::size_t>(k)] / 64;
            re += waves[64 + static_cast<std::size_t>(k)] * std::cos(turn * k / 64);
            im += waves[64 + static_cast<std::size_t>(k)] * std::sin(turn * k / 64);
        }
        const double expected =
            mean + (re * std::cos(turn * n / 64) + im * std::sin(turn * n / 64)) / 32;
        error = std::max(error, std::abs(expected - high.y()[i]));
        peak = std::max(peak, std::abs(expected));
    }
    CHECK(error < 1e-6);
    CHECK(peak > 0.6);
    // Neither an infinity nor NaN comes in.
    const float infinity = std::numeric_limits<float>::infinity();
    const auto wrong = listen(text("0.0", "0.0"), 2, {}, gifts, {{infinity, -infinity}});
    CHECK_EQUAL(shown(wrong.y()), "0 0");
}
TEST(Resources, aStateContinuesElsewhere) {
    // In the middle of a held note and of a change, in every engine from every other one.
    const auto text = player("ZonePlayer", startsZones + untilTheEnd);
    std::vector<Resource::Sound> sounds(1);
    sounds[0].channels = {ramp(3000, 0, 0.001f)};
    std::vector<Resource::Zone> zones(2);
    zones[1].trigger = CYAL_ON_RELEASE;
    zones[1].releaseDecay = 20;
    const auto old = Resource::multisample(sounds, zones);
    sounds[0].channels = {constant(3000, 0.5)};
    const auto present = Resource::multisample(sounds, zones);
    const std::vector<MidiEvent> notes{on(0, 60), on(900, 67), off(1200, 60), off(1300, 67)};
    const std::vector<Gift> gifts{{0, "r", old}, {700, "r", present}};
    const auto whole = listen(text, 2500, notes, gifts);
    const auto engines = test::engines(text);
    for (const std::uint32_t cut : {800u, 1000u, 1250u})
        for (const auto& from : engines) {
            const auto first = prepared(from);
            (void)listen(*first, 0, cut, 64, notes, gifts);
            const auto state = first->saveState();
            CHECK_EQUAL(state.resources.size(), 1u);
            CHECK_EQUAL(state.resources[0].all.size(), 2u);
            for (const auto& to : engines) {
                const auto next = prepared(to);
                CHECK(next->restoreState(state));
                CHECK(next->resource(0) == present);
                CHECK(test::same(next->saveState(), state));
                CHECK(next->saveState().resources == state.resources);
                const auto rest = listen(*next, cut, 2500, 64, notes, gifts);
                CHECK(std::equal(rest.y().begin(), rest.y().end(), whole.y().begin() + cut));
            }
        }
    // In the middle of a direct change, or at its very first frame.
    const auto direct = reader("sample", "y = r.read(x[0]);");
    const std::vector<Signal> middle{constant(1500, 4)};
    const std::vector<Gift> two{{0, "r", sound({constant(8, 1)})},
                                {100, "r", sound({constant(8, 3)})}};
    const auto change = listen(direct, 1500, {}, two, middle);
    for (const std::uint32_t cut : {100u, 101u, 300u, 580u})
        for (const auto& engine : test::engines(direct)) {
            const auto first = prepared(engine), next = prepared(engine);
            (void)listen(*first, 0, cut, 64, {}, two, middle);
            CHECK(first->give(0, two[cut >= 100].content) == ResourceStatus::ok);
            CHECK(next->restoreState(first->saveState()));
            const auto rest = listen(*next, cut, 1500, 64, {}, {}, middle);
            CHECK(std::equal(rest.y().begin(), rest.y().end(), change.y().begin() + cut));
            CHECK_EQUAL(rest.y()[0], change.y()[cut]);
        }
    // A state that names another content is refused, and changes nothing.
    const auto program = test::valid(text);
    const auto instance = Instance::create(program, "E");
    CHECK(instance->prepare({48000, 64, 256}));
    CHECK(instance->give(0, present) == ResourceStatus::ok);
    auto state = instance->saveState();
    state.resources[0].all = {sound({ramp(10)})};
    CHECK(!instance->restoreState(state));
    state.resources.clear();
    CHECK(!instance->restoreState(state));
    CHECK(instance->resource(0) == present);
}
TEST(Resources, aStartWithoutASenseLeavesNoTrace) {
    // The state is saved at any time, and refuses what is not a number.
    const std::string text =
        "module t;\nimport cy.sample.{SamplePlayer, ZonePlayer};\npub processor E { in audio<1> x; "
        "out audio<1> y; resource sample r id(\"r\"); resource multisample z id(\"z\"); state "
        "SamplePlayer a(r); state ZonePlayer b(z); state int n = 0; sample { if (n == 0) { "
        "a.start(x[0]); b.start(x[0], x[0], 0); } n = 1; y = a.next(60.0) + b.next(60.0); } }\n";
    const auto content = sound({constant(100, 1)});
    std::vector<Resource::Sound> sounds(1);
    sounds[0].channels = {constant(100, 8)};
    const auto zones = Resource::multisample(sounds, {Resource::Zone{}});
    constexpr auto most = std::numeric_limits<float>::infinity();
    for (const auto& engine : test::engines(text))
        for (const float odd : {std::numeric_limits<float>::quiet_NaN(), -most, most}) {
            const auto first = prepared(engine), next = prepared(engine);
            const auto heard = listen(*first, 0, 4, 4, {}, {{0, "r", content}, {0, "z", zones}},
                                      {constant(4, odd)});
            CHECK_EQUAL(heard.y()[0], odd == most ? 0.f : 1.f); // From the start, or past the end.
            const auto state = first->saveState();
            CHECK(next->restoreState(state));
            CHECK(test::same(next->saveState(), state));
        }
}
TEST(Resources, aReleaseBelongsToTheContentOfItsNote) {
    // The sound of the key is over for long when the key goes up: whenever the host looks for what
    // it may free, the release comes from the zones that the note started with.
    const auto text =
        player("ZonePlayer", startsZones + "sample { y = p.next(note.pitch); if (!note.held && "
                                           "!p.active()) { note.end(); } }");
    const auto content = [](float value) {
        std::vector<Resource::Sound> sounds(1);
        sounds[0].channels = {constant(50, value)};
        std::vector<Resource::Zone> zones(2);
        zones[1].trigger = CYAL_ON_RELEASE;
        return Resource::multisample(sounds, zones);
    };
    const auto result = listen(text, 1500, {on(0, 60), off(1000, 60)},
                               {{0, "r", test::fragile(content(1))}, {200, "r", content(2)}});
    CHECK_EQUAL(shown(result.y(), 999, 2), "0 1");
    CHECK_EQUAL(result.freed.size(), 1u);
    CHECK_EQUAL(result.freed[0], 1050u);
}
TEST(Resources, whatAContentCannotBe) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(!Resource::sample({}));
    const auto with = [](auto change) {
        Resource::Sound s;
        s.channels = {ramp(100)};
        change(s);
        return Resource::sample(std::move(s));
    };
    CHECK(with([](auto&) {}) != nullptr);
    CHECK(!with([](auto& s) { s.channels.emplace_back(); }));
    CHECK(!with([](auto& s) { s.channels.push_back(ramp(99)); }));
    CHECK(!with([&](auto& s) { s.channels[0][50] = nan; }));
    CHECK(!with([](auto& s) { s.sampleRate = 0; }));
    CHECK(!with([](auto& s) { s.key = std::numeric_limits<double>::infinity(); }));
    CHECK(!with([](auto& s) { s.loopStart = 5; }));
    CHECK(!with([](auto& s) { s.loopEnd = 101; }));
    CHECK(!with([](auto& s) { s.loopStart = s.loopEnd = 50; }));
    CHECK(!with([](auto& s) { s.loopStart = 10, s.loopEnd = 50, s.loopFade = 11; }));
    CHECK(!with([](auto& s) { s.channels.assign(65, ramp(4)); }));
    CHECK(!Resource::wavetable({ramp(65)}, 16));
    CHECK(!Resource::wavetable({ramp(64)}, 1));
    CHECK(!Resource::model(ResourceKind::sample, {{1}}, ""));
    CHECK(!Resource::model(ResourceKind::neural, {{1, 2}, {1}}, ""));
    std::vector<Resource::Sound> sounds(1);
    sounds[0].channels = {ramp(100)};
    const auto zone = [&](auto change) {
        std::vector<Resource::Zone> zones(1);
        change(zones[0]);
        return Resource::multisample(sounds, zones);
    };
    CHECK(zone([](auto&) {}) != nullptr);
    CHECK(!zone([](auto& z) { z.sound = 1; }));
    CHECK(!zone([](auto& z) { z.end = 101; }));
    CHECK(!zone([](auto& z) { z.start = 100; }));
    CHECK(!zone([](auto& z) { z.lowKey = 61, z.highKey = 60; }));
    CHECK(!zone([](auto& z) { z.turns = 0; }));
    CHECK(!zone([](auto& z) { z.turn = 1; }));
    CHECK(!zone([](auto& z) { z.pan = 1.5; }));
    CHECK(!zone([](auto& z) { z.gain = -1; }));
    CHECK(!zone([](auto& z) { z.highVelocity = 1.01; }));
    // What an instance does not read.
    const auto text = "module t;\npub processor E { in audio<1> x; out audio<1> y; "
                      "resource neural net format(\"tiny.1\") id(\"net\"); "
                      "sample { y = x * net.at(0, 0); } }\n";
    const auto model = [](std::string format) {
        return Resource::model(ResourceKind::neural, {{2}}, std::move(format));
    };
    for (const auto& engine : test::engines(text)) {
        const auto instance = prepared(engine);
        CHECK(instance->give(0, model("tiny.2")) == ResourceStatus::wrongContent);
        CHECK(instance->give(0, sound({ramp(4)})) == ResourceStatus::wrongContent);
        CHECK(instance->give(1, model("tiny.1")) == ResourceStatus::unknown);
        CHECK(instance->resource(0) == nullptr);
        const auto good = model("tiny.1");
        CHECK(instance->give(0, good) == ResourceStatus::ok);
        CHECK(instance->give(0, good) == ResourceStatus::ok);
        CHECK(instance->resource(0) == good);
        // Another content with the number of this one.
        const auto twin =
            Resource::model(ResourceKind::neural, {{3}}, "tiny.1", good->content().revision);
        CHECK(instance->give(0, twin) == ResourceStatus::wrongContent);
        CHECK(instance->give(0, nullptr) == ResourceStatus::ok);
        CHECK(instance->resource(0) == nullptr);
        const auto& entry = instance->entry();
        CHECK(entry.examine(&entry, 0, &good->content()) == CYAL_OK);
        CHECK(entry.examine(&entry, 0, nullptr) == CYAL_WRONG_CONTENT);
        CHECK(entry.examine(&entry, 1, &good->content()) == CYAL_UNKNOWN_PORT);
    }
}
TEST(Resources, anInstanceReadsFourContentsAtMost) {
    // Each held note keeps its own: the fifth one waits for the end of a note.
    const auto text = player("SamplePlayer", startsAtOnce + untilTheEnd, "voices(8)");
    for (const auto& engine : test::engines(text)) {
        const auto instance = prepared(engine);
        std::uint32_t at = 0;
        for (int i = 0; i < 4; ++i) {
            CHECK(instance->give(0, sound({constant(2300, 1)})) == ResourceStatus::ok);
            // A change of the resource itself lasts 480 frames.
            (void)listen(*instance, at, at + 500, 64, {on(at, 60 + i)}, {});
            at += 500;
        }
        CHECK_EQUAL(instance->collectResources(), 3u);
        const auto fifth = sound({constant(2000, 4)});
        CHECK(instance->give(0, fifth) == ResourceStatus::notYet);
        // During the 10 ms of a change as well.
        (void)listen(*instance, at, at + 400, 64, {}, {});
        CHECK_EQUAL(instance->collectResources(), 2u);
        CHECK(instance->give(0, fifth) == ResourceStatus::ok);
        (void)listen(*instance, at + 400, at + 401, 64, {}, {});
        CHECK(instance->give(0, sound({ramp(3)})) == ResourceStatus::notYet);
        // From silence, nothing is read any more.
        instance->reset();
        CHECK_EQUAL(instance->collectResources(), 0u);
        CHECK(instance->resource(0) == fifth);
    }
}
TEST(Resources, whatAProgramCannotSay) {
    const auto direct = [](const std::string& declaration, const std::string& body) {
        return "module t;\nimport cy.sample.SamplePlayer;\nimport cy.sample.ZonePlayer;\npub "
               "processor E { in audio<1> x; out audio<1> y; " +
               declaration + " sample { " + body + " } }\n";
    };
    const std::string tone = "resource sample tone id(\"tone\"); ";
    CHECK(test::valid(direct(tone, "y = tone.read(0.0);")) != nullptr);
    REFUSED(direct("resource picture tone id(\"tone\"); ", "y = x;"), Code::unknownName, "picture");
    REFUSED(direct("resource sample tone; ", "y = x;"), Code::missingIdentifier, "tone");
    REFUSED(direct("resource sample<0> tone id(\"tone\"); ", "y = x;"), Code::invalidChannelCount,
            "0");
    REFUSED(direct(tone + "resource sample other id(\"tone\"); ", "y = x;"),
            Code::duplicateIdentifier, "\"tone\"");
    REFUSED(direct(tone, "y = tone;"), Code::invalidType, "tone");
    REFUSED(direct(tone, "tone = 1.0; y = x;"), Code::invalidTarget, "tone");
    REFUSED(direct(tone, "y = tone[0];"), Code::invalidType, "tone");
    REFUSED(direct(tone, "y = tone.at(0, 0);"), Code::unknownName, "at");
    REFUSED(direct(tone, "y = float(tone.waves);"), Code::unknownName, "waves");
    REFUSED(direct(tone, "y = tone.read(0.0, 1.0);"), Code::invalidArguments,
            "tone.read(0.0, 1.0)");
    REFUSED(direct(tone + "const double k = double(tone.frames); ", "y = x;"), Code::wrongRate,
            "tone");
    REFUSED(direct(tone + "state SamplePlayer p; ", "y = x;"), Code::expected, "p");
    REFUSED(direct(tone + "state SamplePlayer p(other); ", "y = x;"), Code::invalidArguments,
            "other");
    REFUSED(direct(tone + "state ZonePlayer p(tone); ", "y = x;"), Code::invalidArguments, "tone");
    // A node has one when the graph gives it.
    const auto graph = [](const std::string& more, const std::string& cable) {
        return "module t;\nprocessor P { in audio<1> x; out audio<1> y; resource sample tone "
               "id(\"tone\"); sample { y = x + tone.read(0.0); } }\npub effect E { in audio<1> "
               "x; out audio<1> y; " +
               more + " node p = P() id(\"p\"); graph { x -> p.x; p.y -> y; " + cable + " } }\n";
    };
    REFUSED(graph("", ""), Code::unconnected, "p");
    CHECK(test::valid(graph("publish p.tone as tone id(\"tone\");", "")) != nullptr);
    CHECK(test::valid(graph("resource sample own id(\"own\");", "own -> p.tone;")) != nullptr);
    REFUSED(graph("resource sample own id(\"own\"); publish p.tone as tone id(\"tone\");",
                  "own -> p.tone;"),
            Code::parameterAlreadyDriven, "p.tone");
    REFUSED(graph("resource impulse own id(\"own\");", "own -> p.tone;"),
            Code::incompatibleConnection, "p.tone");
    REFUSED(graph("", "x -> p.tone;"), Code::incompatibleConnection, "p.tone");
}
TEST(Resources, aGraphSharesOneContent) {
    // The same resource for two nodes, one of them one level below.
    const std::string text =
        "module t;\n"
        "processor Reader { in audio<1> x; out audio<1> y; resource sample tone id(\"tone\"); "
        "sample { y = tone.read(x[0]); } }\n"
        "processor Inside { in audio<1> x; out audio<1> y; node r = Reader() id(\"r\"); publish "
        "r.tone as inner id(\"inner\"); graph { x -> r.x; r.y -> y; } }\n"
        "processor Sum { in audio<1> a; in audio<1> b; out audio<1> y; sample { y = a + 10.0 * b; "
        "} }\n"
        "pub processor E { in audio<1> x; out audio<1> y; resource sample tone id(\"main\"); node "
        "one = Reader() id(\"one\"); node two = Inside() id(\"two\"); node sum = Sum() "
        "id(\"sum\"); graph { x -> one.x; x -> two.x; tone -> one.tone; tone -> two.inner; one.y "
        "-> sum.a; two.y -> sum.b; sum.y -> y; } }\n";
    const auto result = listen(text, 3, {}, {{0, "main", sound({{1, 2, 3}})}}, {{0, 1, 2}});
    CHECK_EQUAL(shown(result.y()), "11 22 33");
    // What a host reads of the program.
    const auto program = test::valid(text);
    const auto& description = *program->find("E");
    CHECK_EQUAL(description.resources.size(), 1u);
    CHECK_EQUAL(description.resources[0].id, "main");
    CHECK(description.resources[0].kind == ResourceKind::sample);
}
namespace {
// Blocks of 64 frames.
struct Stage {
    std::unique_ptr<Player> player;
    std::vector<Action> room = std::vector<Action>(64);
    Signal block(const std::vector<MidiEvent>& notes = {}, float input = 0) {
        Signal in(64, input), out(64);
        const float* inputs[]{in.data()};
        float* outputs[]{out.data()};
        ActionList actions{room};
        const auto& entry = player->entry();
        const auto result = player->process(std::span(inputs, entry.inputChannels), outputs, 64,
                                            {{}, notes}, actions);
        CHECK(result.status == ProcessStatus::ok);
        CHECK(!result.nonFiniteOutput);
        return out;
    }
};
} // namespace
TEST(Resources, aPlayerGivesTheContentsToEachVersion) {
    const auto text = player("SamplePlayer", startsAtOnce + untilTheEnd);
    const auto one = sound({constant(100000, 1)}), two = sound({constant(100000, 2)});
    Stage stage;
    stage.player = Player::create(test::valid(text), "E", {{48000, 64, 64}, 0});
    CHECK(stage.player != nullptr);
    auto& player = *stage.player;
    CHECK(player.give("r", one));
    CHECK_EQUAL(stage.block({on(0, 60)})[0], 1.f);
    CHECK(player.give("r", two));
    CHECK(player.resource("r") == two);
    CHECK_EQUAL(shown(stage.block({on(32, 64)}), 30, 4), "1 1 3 3");
    // Another program: the notes go on, each with its content.
    const auto louder =
        test::replaced(text, "y = p.next(note.pitch)", "y = 4.0 * p.next(note.pitch)");
    CHECK(player.publish(test::valid(louder), 1) == PublishStatus::accepted);
    CHECK_EQUAL(stage.block()[63], 12.f);
    CHECK_EQUAL(player.collect(), 1u);
    CHECK_EQUAL(player.contents(), 2u);
    CHECK_EQUAL(stage.block({off(0, 60)})[63], 12.f); // To the end of its sample.
    // Known before a program reads it, and by its identifier. The notes of a resource that is no
    // longer there go on with the one that they find.
    const auto ten = sound({constant(100000, 10)});
    CHECK(player.give("s", ten));
    const auto renamed = test::replaced(louder, "as r id(\"r\")", "as s id(\"s\")");
    CHECK(player.publish(test::valid(renamed), 2) == PublishStatus::accepted);
    CHECK_EQUAL(stage.block({on(0, 67)})[0], 120.f);
    // A content that does not suit is not read.
    CHECK(player.give("s", Resource::wavetable({ramp(64)}, 16)));
    CHECK_EQUAL(stage.block({on(0, 62)})[0], 160.f);
    CHECK(player.give("s", nullptr));
    CHECK_EQUAL(stage.block({on(0, 65)})[0], 160.f);
    // Unless it is for the next version, which has it from its first frame.
    stage.player = Player::create(test::valid(reader("sample", "y = r.read(1.0);")), "E",
                                  {{48000, 64, 64}, 0});
    CHECK(stage.player->give("r", sound({constant(4, 0.5f)})));
    (void)stage.block();
    CHECK(stage.player->give("r", Resource::wavetable({constant(16, 3)}, 16)));
    (void)stage.block();
    CHECK(stage.player->publish(test::valid(reader("wavetable", "y = r.read(0.25, 0.0, 0.0);")),
                                1) == PublishStatus::accepted);
    const auto table = stage.block();
    CHECK_EQUAL(table[0], 3.f);
    CHECK_EQUAL(table[63], 3.f);
}
TEST(Resources, aPlayerFreesWhatNothingReads) {
    // Direct reading, replaced at each block: a change lasts 480 frames.
    const auto text = reader("sample", "y = r.read(1.0);");
    Stage stage;
    stage.player = Player::create(test::valid(text), "E", {{48000, 64, 64}, 0});
    auto& player = *stage.player;
    std::weak_ptr<const Resource> first;
    {
        const auto given = test::fragile(sound({constant(4, 0.5f)}));
        first = given;
        CHECK(player.give("r", given));
    }
    (void)stage.block();
    double last = 0.5, step = 0;
    for (int i = 0; i < 100; ++i) {
        CHECK(player.give("r", test::fragile(sound({constant(4, i % 2 ? 0.5f : -0.5f)}))));
        for (const float x : stage.block()) {
            step = std::max(step, std::abs(x - last));
            last = x;
        }
    }
    CHECK(step < 0.0022);
    CHECK(first.expired());
    // The last one is there in the end, alone.
    for (int i = 0; i < 20; ++i)
        last = stage.block()[63];
    CHECK_EQUAL(last, 0.5);
    player.collect();
    CHECK_EQUAL(player.contents(), 1u);
    // Too many names.
    for (int i = 0; i < 63; ++i)
        CHECK(player.give("n" + std::to_string(i), nullptr));
    CHECK(!player.give("one more", nullptr));
}
