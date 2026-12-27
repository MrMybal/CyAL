#include "Engines.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <thread>
// Programs replaced while they play.
using namespace cyal;
namespace {
using Signal = std::vector<float>;
using Status = PublishStatus;
constexpr std::uint32_t largest = 512;
constexpr PlayerOptions usual{{48000, largest, 16}, 0.001, 8}; // Fades of 48 frames.
std::unique_ptr<Player> player(const std::shared_ptr<const Executable>& first,
                               std::string_view entry = "E", const PlayerOptions& options = usual) {
    auto result = Player::create(first, entry, options, 1);
    CHECK(result != nullptr);
    return result;
}
std::uint32_t number(const Player& p, std::string_view id) {
    const auto found = p.findParameter(id);
    CHECK(found.has_value());
    return found.value_or(0);
}
// Mono, a constant at the input.
Signal play(Player& p, std::uint32_t frames, float input = 1,
            std::span<const ParameterEvent> events = {}, std::uint32_t mark = Player::noMark) {
    Signal samples(frames, input);
    const float* in = samples.data();
    float* out = samples.data(); // In place.
    const auto result = p.process({&in, 1}, {&out, 1}, frames, events, mark);
    CHECK_EQUAL(static_cast<int>(result.status), 0);
    return samples;
}
Signal play(Player& p, std::uint32_t frames, const ParameterEvent& event) {
    return play(p, frames, 1, {&event, 1});
}
std::string mono(const std::string& body, const std::string& declarations = {}) {
    return "module m;\npub effect E { in audio<1> x; out audio<1> y; " + declarations +
           " sample { " + body + " } }\n";
}
std::string gain(const std::string& initial, const std::string& range = "0.0, 4.0") {
    return mono("y = x * g;", "param float g = " + initial + " range(" + range + ") id(\"g\");");
}
const std::string counter = "state float n = 0.0;";
bool flat(const Signal& s, float value) {
    return s == Signal(s.size(), value);
}
} // namespace

TEST(Player, theSameProgramContinuesExactly) {
    const auto text = test::readFile(std::filesystem::path(CYAL_EXAMPLES) / "ReferenceVoice.cyal");
#ifdef CYAL_NATIVE
    const auto engines = test::engines(text);
    constexpr std::string_view entry = "ReferenceVoice";
#else
    const auto program = test::valid(mono("n = n * 0.5 + x; y = n;", counter));
    const std::vector<test::Engine> engines{{"one", program}, {"same", program}};
    constexpr std::string_view entry = "E";
#endif
    constexpr std::uint32_t frames = 6000, block = 37;
    const auto alone = Instance::create(engines[0].executable, entry);
    const auto replaced = player(engines[0].executable, entry);
    CHECK(alone->prepare(usual.format));
    std::size_t version = 0;
    float peak = 0;
    for (std::uint32_t at = 0; at < frames; at += block) {
        std::vector<ParameterEvent> events;
#ifdef CYAL_NATIVE
        if (at == 0)
            events = {{3, 0, 220}, {3, 1, 1}};
        if (at / block == 60)
            events = {{7, 1, 0}};
        if (at / block == 80)
            events = {{0, 0, 333}, {1, 1, 1}};
#endif
        Signal expected(block), actual(block), input(block, 0.3f);
        const float* in = input.data();
        float *a = expected.data(), *b = actual.data();
        const std::span inputs(&in, alone->inputChannels());
        (void)alone->process(inputs, {&a, 1}, block, events);
        (void)replaced->process(inputs, {&b, 1}, block, events);
        CHECK(actual == expected);
        CHECK_EQUAL(replaced->collect(), 1u); // Without any fade.
        for (const auto sample : actual)
            peak = std::max(peak, std::abs(sample));
        // Every order of the engines, sometimes twice between two blocks.
        for (std::size_t i = 0; i < 1 + at % 2; ++i) {
            version = (version + 1 + at % 3 % (engines.size() - 1)) % engines.size();
            CHECK(replaced->publish(engines[version].executable, 1) == Status::accepted);
        }
    }
    CHECK(peak > 0.1f);
}
TEST(Player, anotherProgramFadesIn) {
    for (const auto& engine : test::engines(gain("1.0"))) {
        const auto p = player(test::valid(gain("0.5")));
        CHECK(flat(play(*p, 64), 0.5f));
        CHECK_EQUAL(p->playingRevision(), 1u);
        CHECK(p->publish(engine.executable, 2) == Status::accepted);
        CHECK_EQUAL(p->playingRevision(), 1u); // Nothing changes until a block.
        const auto fade = play(*p, 64);
        CHECK_EQUAL(p->playingRevision(), 2u);
        for (std::uint32_t i = 0; i < 64; ++i) // Straight, over 48 frames.
            CHECK(std::abs(fade[i] - (0.5f + 0.5f * std::min(1.f, (i + 1) / 48.f))) < 1e-6f);
        CHECK_EQUAL(fade[47], 1.f);
        CHECK(flat(play(*p, 64), 1.f));
    }
}
TEST(Player, theSizeOfTheBlocksChangesNothing) {
    const auto before = test::valid(
        mono("n = n * 0.9 + x * g; y = n;", counter + "param float g = 1.0 id(\"g\");"));
    const auto after = test::valid(
        mono("n = n * 0.8 + x * g; y = -n;", counter + "param float g = 1.0 id(\"g\");"));
    Signal expected;
    for (const std::uint32_t block : {512u, 1u, 16u, 17u, 64u}) {
        const auto p = player(before);
        Signal all;
        const auto until = [&](std::uint32_t end) {
            while (all.size() < end) {
                const auto at = static_cast<std::uint32_t>(all.size());
                const auto count = std::min(block, end - at);
                std::vector<ParameterEvent> events; // One during the fade, one on its last frame.
                for (const std::uint32_t frame : {510u, 520u, 559u})
                    if (frame >= at && frame < at + count)
                        events.push_back({frame - at, 0, frame / 512.0});
                const auto part = play(*p, count, 0.5f, events);
                all.insert(all.end(), part.begin(), part.end());
            }
        };
        until(512);
        CHECK(p->publish(after, 2) == Status::accepted);
        until(1024);
        if (expected.empty())
            expected = all;
        CHECK(all == expected);
    }
    CHECK(expected[511] > 1 && expected[1023] < -1);
}
TEST(Player, valuesOfTheHostAreKept) {
    const auto p = player(test::valid(gain("0.5")));
    const auto g = number(*p, "g");
    const auto settle = [&] {
        (void)play(*p, 64);
        return play(*p, 1)[0];
    };
    // Never set: an edit of the initial value is heard.
    CHECK(p->publish(test::valid(gain("0.75")), 2) == Status::accepted);
    CHECK_EQUAL(settle(), 0.75f);
    CHECK_EQUAL(play(*p, 1, {0, g, 1.5})[0], 1.5f);
    CHECK(p->publish(test::valid(gain("0.25")), 3) == Status::accepted);
    CHECK_EQUAL(settle(), 1.5f);
    // Within the range of the new program, without losing what the host asked for.
    CHECK(p->publish(test::valid(gain("0.25", "0.0, 1.0")), 4) == Status::accepted);
    CHECK_EQUAL(settle(), 1.f);
    CHECK(p->publish(test::valid(gain("0.25", "0.0, 8.0")), 5) == Status::accepted);
    CHECK_EQUAL(settle(), 1.5f);
    // Even while the parameter does not exist.
    CHECK(p->publish(test::valid(mono("y = x * h;", "param float h = 3.0 id(\"h\");")), 6) ==
          Status::accepted);
    CHECK_EQUAL(settle(), 3.f);
    CHECK_EQUAL(number(*p, "g"), g);
    CHECK(number(*p, "h") != g);
    CHECK_EQUAL(play(*p, 1, {0, g, 0.1})[0], 3.f);
    CHECK(p->publish(test::valid(gain("0.25")), 7) == Status::accepted);
    CHECK_EQUAL(settle(), 0.1f); // As a float, although it was sent as a double.
    // Another name, the same identifier.
    CHECK(p->publish(test::valid(mono("y = x * level;", "param float level = 9.0 id(\"g\");")),
                     8) == Status::accepted);
    CHECK_EQUAL(settle(), 0.1f);
    CHECK(!p->findParameter("level"));
}
TEST(Player, eventsReachBothVersionsDuringAFade) {
    const auto p = player(test::valid(gain("0.5")));
    CHECK(p->publish(test::valid(mono("y = x * g * 2.0;", "param float g = 0.5 id(\"g\");")), 2) ==
          Status::accepted);
    const auto g = number(*p, "g");
    const auto faded = play(*p, 64, {24, g, 1});
    const auto mix = [](float gain, int done) {
        return gain + gain * static_cast<float>(done) / 48;
    };
    CHECK(std::abs(faded[23] - mix(0.5f, 24)) < 1e-6f);
    CHECK(std::abs(faded[24] - mix(1, 25)) < 1e-6f);
    CHECK_EQUAL(faded[63], 2.f);
}
TEST(Player, memoryFollowsPathsAndFormats) {
    const auto counting = [](const std::string& step, const std::string& states = counter) {
        return test::valid(mono("n += " + step + "; y = float(n);", states));
    };
    const auto last = [](Player& p) { return play(p, 64).back(); };
    const auto p = player(counting("1.0"));
    CHECK_EQUAL(last(*p), 64.f);
    CHECK(p->publish(counting("2.0"), 2) == Status::accepted);
    CHECK_EQUAL(last(*p), 64.f + 128);
    // One memory more: the other one goes on.
    CHECK(p->publish(counting("1.0 + z", counter + "state float z = 1.0;"), 3) == Status::accepted);
    CHECK_EQUAL(last(*p), 192.f + 128);
    // The same name with another type is something else.
    CHECK(p->publish(counting("1.0", "state double n = 0.0;"), 4) == Status::accepted);
    CHECK_EQUAL(last(*p), 64.f);
    // Another name with the same identifier is the same thing, and so is the module.
    CHECK(p->publish(test::valid("module other;\npub effect E { in audio<1> x; out audio<1> y;"
                                 " state double total = 0.0 id(\"n\");"
                                 " sample { total += 1.0; y = float(total); } }\n"),
                     5) == Status::accepted);
    CHECK_EQUAL(last(*p), 128.f);
    // The processor as well, when it has an identifier; else it is not there any more.
    const std::string renamed = "module other;\npub effect F { in audio<1> x; out audio<1> y;"
                                " sample { y = x; } }\n";
    CHECK(p->publish(test::valid(renamed), 6) == Status::noEntry);
    CHECK_EQUAL(last(*p), 192.f);
}
TEST(Player, aLongDelayIsFilledBeforeItsProgramStarts) {
    // Two seconds of echo: another program with the same delay goes on without a hole.
    const auto echo = [](const std::string& change, const std::string& seconds = "2.0") {
        return mono("float old = d.read(1.9 * sampleRate); d.write(x); y = old" + change + ";",
                    "state delay<1> d(" + seconds + " * sampleRate) id(\"d\");");
    };
    constexpr std::uint32_t length = 91200, block = 256;
    for (const auto& engine : test::engines(echo(" * 1.0")))
        for (const auto* next : {"2.0", "3.0"}) {
            const auto p = player(test::valid(echo("")));
            Signal all;
            float at = 0;
            std::uint32_t started = 0;
            const auto go = [&](std::uint32_t frames) {
                Signal samples(frames);
                for (auto& v : samples)
                    v = std::sin(at++ * 0.001f);
                const float* in = samples.data();
                float* out = samples.data();
                CHECK(p->process({&in, 1}, {&out, 1}, frames, {}).status == ProcessStatus::ok);
                all.insert(all.end(), samples.begin(), samples.end());
            };
            while (at < length + 10000)
                go(block);
            const auto version = std::string_view(next) == "2.0"
                                     ? engine.executable
                                     : test::valid(echo(" * 1.0", next));
            const auto before = static_cast<std::uint32_t>(at);
            CHECK(p->publish(version, 2) == Status::accepted);
            while (at < 3 * length) {
                go(block);
                if (!started && p->playingRevision() == 2)
                    started = static_cast<std::uint32_t>(at);
            }
            // The previous one plays alone for less than a second meanwhile.
            CHECK(started > before + block && started < before + 48000);
            CHECK_EQUAL(p->collect(), 1u);
            for (std::uint32_t i = 0; i < all.size(); ++i) {
                const auto expected = i < length ? 0 : std::sin((i - length) * 0.001f);
                if (std::abs(all[i] - expected) > 1e-5f) {
                    CHECK_EQUAL(i, length); // Shown once.
                    break;
                }
            }
        }
    // The same program, compiled another way, goes on at once and exactly.
    const auto engines = test::engines(echo(""));
    const auto p = player(engines[0].executable);
    const auto alone = Instance::create(engines[0].executable, "E");
    CHECK(alone->prepare(usual.format));
    for (std::uint32_t at = 0, version = 0; at < 2 * length; at += largest) {
        Signal a(largest), b;
        for (std::uint32_t i = 0; i < largest; ++i)
            a[i] = std::sin(static_cast<float>(at + i) * 0.01f);
        b = a;
        float *x = a.data(), *y = b.data();
        const float *u = x, *v = y;
        CHECK(p->process({&u, 1}, {&x, 1}, largest, {}).status == ProcessStatus::ok);
        CHECK(alone->process({&v, 1}, {&y, 1}, largest, {}).status == ProcessStatus::ok);
        CHECK(a == b);
        CHECK_EQUAL(p->collect(), 1u);
        CHECK(p->publish(engines[++version % engines.size()].executable, 1) == Status::accepted);
    }
}
TEST(Player, rampsAndModulationsGoOn) {
    const auto text = [](const std::string& factor) {
        return mono("y = float(g) * " + factor + ";",
                    "param double g = 0.0 range(0.0, 100.0) id(\"g\");");
    };
    for (const auto& engine : test::engines(text("1.0")))
        for (const bool same : {true, false}) {
            const auto p = player(test::valid(text("1.0")));
            const std::vector<ParameterEvent> events{
                {0, number(*p, "g"), 50, 1000},
                {0, number(*p, "g"), 10, 500, EventKind::modulation}};
            auto all = play(*p, 200, 1, events);
            CHECK(p->publish(same ? engine.executable : test::valid(text("0.5 * 2.0")),
                             same ? 1 : 2) == Status::accepted);
            for (int i = 0; i < 9; ++i) {
                const auto more = play(*p, 100);
                all.insert(all.end(), more.begin(), more.end());
            }
            for (std::uint32_t i = 0; i < all.size(); ++i) {
                const auto expected = 0.05 * std::min(i, 1000u) + 0.02 * std::min(i, 500u);
                CHECK(std::abs(all[i] - expected) < 1e-4);
            }
        }
}
TEST(Player, aNarrowerRangeCutsTheRamp) {
    const auto text = [](const std::string& range) {
        return mono("y = float(g);", "param double g = 0.0 range(0.0, " + range + ") id(\"g\");");
    };
    const auto p = player(test::valid(text("4.0")));
    const std::vector<ParameterEvent> events{{0, number(*p, "g"), 4}, {1, number(*p, "g"), 0, 400}};
    play(*p, 101, 1, events);
    CHECK(p->publish(test::valid(text("2.0")), 2) == Status::accepted);
    play(*p, 99); // The fade ends.
    const auto sound = play(*p, 150);
    for (std::uint32_t i = 0; i < sound.size(); ++i)
        CHECK(std::abs(sound[i] - std::min(4 - 0.01 * (199 + i), 2.0)) < 1e-6);
}
TEST(Player, arraysGoOnAndLostDelaysDoNot) {
    const auto text = [](const std::string& change) {
        return mono("t[n] += x; y = t[0] + t[1] * 10.0 + t[2] * 100.0 + float(d.read(20.0));"
                    " d.write(x); n = n + 1.0; if (n > 2.0) { n = 0.0; } y = y" +
                        change + ";",
                    "state float t[3] = 0.0 id(\"t\"); state double n = 0.0 id(\"n\");"
                    " state bool b[2] = false id(\"b\"); state double w[2] = 1.0 id(\"w\");"
                    " state delay<1> d(20.0) id(\"d\");");
    };
    const auto p = player(test::valid(text("")));
    play(*p, 60);
    CHECK(p->publish(test::valid(text(" * 1.0")), 2) == Status::accepted);
    play(*p, 60);
    CHECK_EQUAL(play(*p, 3).back(), 41 + 410 + 4100 + 1.f);
    // An infinity in the delay is not carried on; the rest is.
    play(*p, 2, std::numeric_limits<float>::infinity());
    CHECK(p->publish(test::valid(text(" * 1.0 * 1.0")), 3) == Status::accepted);
    CHECK_EQUAL(p->playingRevision(), 2u);
    const auto after = play(*p, 100);
    CHECK_EQUAL(p->playingRevision(), 3u);
    CHECK(std::all_of(after.begin(), after.end(), [](float v) { return std::isfinite(v); }));
}
TEST(Player, theLatencyIsTheOneOfTheLatestVersion) {
    const auto text = [](const std::string& frames) {
        return mono("d.write(x); y = d.read(" + frames + ");",
                    "latency = " + frames + "; tail = 0.0; state delay<1> d(" + frames + ");");
    };
    const auto p = player(test::valid(text("8.0")));
    CHECK(p->latency() == 8 && p->tail() == 0u);
    play(*p, 16);
    CHECK(p->publish(test::valid(text("32.0")), 2) == Status::accepted);
    CHECK_EQUAL(p->latency(), 32u);
    CHECK(p->publish(test::valid(mono("y = x + n; n = 0.0;", "state float n = 0.0;")), 3) ==
          Status::accepted);
    CHECK(p->latency() == 0 && !p->tail());
}
TEST(Player, aLostSignalIsNotContinued) {
    const auto declarations = counter + "param float g = 0.0 id(\"g\");";
    const auto p = player(test::valid(mono("n = n * 0.5 + x / g; y = n;", declarations)));
    const auto lost = play(*p, 32);
    CHECK(!std::isfinite(lost.back()));
    CHECK(p->publish(test::valid(mono("n = n * 0.5 + x; y = n;", declarations)), 2) ==
          Status::accepted);
    const auto found = play(*p, 32); // At once: infinities cannot be mixed.
    CHECK_EQUAL(found[0], 1.f);
    CHECK_EQUAL(found[1], 1.5f);
}
TEST(Player, startsAtAMark) {
    const auto p = player(test::valid(gain("0.5")));
    const auto one = test::valid(gain("1.0")), two = test::valid(gain("2.0"));
    CHECK(!p->startNow());
    CHECK(p->publish(one, 2, Start::nextMark) == Status::accepted);
    CHECK(flat(play(*p, 64), 0.5f));
    const auto g = number(*p, "g");
    const ParameterEvent around[] = {{9, g, 0.25}, {12, g, 0.75}};
    const auto marked = play(*p, 64, 1, around, 10);
    CHECK_EQUAL(p->playingRevision(), 2u);
    CHECK_EQUAL(marked[8], 0.5f);
    CHECK_EQUAL(marked[9], 0.25f);
    CHECK_EQUAL(marked[10], 0.25f); // Nothing of what comes later.
    CHECK_EQUAL(marked[12], 0.75f);
    // The first and the last frame, a mark after the block, and no block at all.
    for (const std::uint32_t mark : {0u, 63u}) {
        const auto q = player(test::valid(gain("0.5")));
        CHECK(q->publish(one, 2, Start::nextMark) == Status::accepted);
        CHECK(flat(play(*q, 64, 1, {}, 64), 0.5f));
        CHECK(flat(play(*q, 0, 1, {}, 0), 0));
        const auto s = play(*q, 64, 1, {}, mark);
        CHECK(mark == 0 || s[mark - 1] == 0.5f);
        CHECK(s[mark] > 0.5f && s[mark] < 0.52f);
    }
    // The transport stopped: the host decides.
    CHECK(p->publish(two, 3, Start::nextMark) == Status::accepted);
    CHECK(p->startNow());
    CHECK(!p->startNow());
    (void)play(*p, 1);
    CHECK_EQUAL(p->playingRevision(), 3u);
    // A version for the next block replaces the one that waits, and the reverse.
    (void)play(*p, 64);
    CHECK(p->publish(one, 4, Start::nextMark) == Status::accepted);
    CHECK(p->publish(two, 5) == Status::accepted);
    (void)play(*p, 64, 1, {}, 0);
    CHECK_EQUAL(p->playingRevision(), 5u);
    CHECK(p->publish(one, 6) == Status::accepted);
    CHECK(p->publish(two, 7, Start::nextMark) == Status::accepted);
    (void)play(*p, 64);
    CHECK_EQUAL(p->playingRevision(), 5u);
}
TEST(Player, anOlderRevisionNeverComesBack) {
    const auto half = test::valid(gain("0.5")), one = test::valid(gain("1.0")),
               two = test::valid(gain("2.0"));
    const auto settle = [](Player& p) {
        (void)play(p, 64);
        return play(p, 1)[0];
    };
    const auto p = player(half);
    CHECK(!p->goBack());
    CHECK(p->publish(two, 5) == Status::accepted);
    CHECK(p->publish(one, 4) == Status::older);
    CHECK(p->publish(two, 5) == Status::accepted); // Compiled another way, for example.
    CHECK_EQUAL(settle(*p), 2.f);
    // Returns to what was heard before, and what comes late for the revision is refused.
    CHECK(p->goBack());
    CHECK_EQUAL(settle(*p), 0.5f);
    CHECK_EQUAL(p->playingRevision(), 1u);
    CHECK(p->publish(two, 5) == Status::older);
    CHECK_EQUAL(settle(*p), 0.5f);
    // Once more: it changes its mind.
    CHECK(p->goBack());
    CHECK_EQUAL(settle(*p), 2.f);
    // Gives up a version that nobody heard.
    CHECK(p->publish(one, 8) == Status::accepted);
    CHECK(p->goBack());
    CHECK_EQUAL(settle(*p), 2.f);
    // The burst: only versions that were heard count.
    CHECK(p->publish(half, 9) == Status::accepted);
    CHECK(p->publish(one, 10) == Status::accepted);
    CHECK_EQUAL(settle(*p), 1.f);
    CHECK(p->goBack());
    CHECK_EQUAL(settle(*p), 2.f);
#ifdef CYAL_NATIVE
    // The optimized version of the same program, still waiting, is not a step back.
    const auto engines = test::engines(gain("1.0"));
    CHECK(p->publish(engines[0].executable, 20) == Status::accepted);
    CHECK_EQUAL(settle(*p), 1.f);
    CHECK(p->publish(engines[1].executable, 20) == Status::accepted);
    CHECK(p->goBack());
    CHECK_EQUAL(settle(*p), 2.f);
#endif
}
TEST(Player, aRefusedVersionChangesNothing) {
    const auto p = player(test::valid(gain("0.5")));
    const auto refused = [&](const std::string& text, Status expected) {
        CHECK(p->publish(test::valid(text), 9) == expected);
    };
    const auto ports = [](const std::string& list) {
        return "module m;\npub effect E { " + list + " sample { y = 0.0; } }\n";
    };
    refused(ports("in audio<2> x; out audio<1> y;"), Status::otherPorts);
    refused(ports("in audio<1> z; out audio<1> y;"), Status::otherPorts);
    refused(ports("in audio<1> x; in audio<1> z; out audio<1> y;"), Status::otherPorts);
    refused(ports("out audio<1> y; in audio<1> x;"), Status::otherPorts);
    std::string many;
    for (int i = 0; i < 8; ++i) // One too many, with the one that is already known.
        many += "param float p" + std::to_string(i) + " = 0.0 id(\"p" + std::to_string(i) + "\");";
    refused(mono("y = x;", many), Status::tooManyParameters);
#ifdef CYAL_NATIVE
    refused("module m;\nimport cy.dsp.{BiquadCell, PreparedBiquad};\n"
            "pub effect E { in audio<1> x; out audio<1> y; state BiquadCell f;"
            " const PreparedBiquad p = PreparedBiquad.lowPass(sampleRate, 30000.0, 0.7);"
            " sample { y = f.next(p, x); } }\n",
            Status::refusedRate);
#endif
    CHECK(p->publish(nullptr, 9) == Status::noEntry);
    CHECK(flat(play(*p, 64), 0.5f));
    CHECK_EQUAL(p->playingRevision(), 1u);
    CHECK_EQUAL(p->collect(), 1u);
    CHECK(!p->findParameter("p0"));
    // A renamed port keeps its identity.
    CHECK(p->publish(test::valid("module m;\npub effect E { in audio<1> source id(\"x\");"
                                 " out audio<1> y; sample { y = source * 2.0; } }\n"),
                     2) == Status::accepted); // Nothing was refused for good.
    // As many as announced: this one is known, and seven others.
    many.erase(0, many.find("param float p1"));
    CHECK(p->publish(test::valid(mono("y = x;", many)), 3) == Status::accepted);
    // The reasons to refuse the first one are the same.
    auto status = Status::accepted;
    CHECK(!Player::create(test::valid(gain("1.0")), "Other", usual, 0, &status));
    CHECK(status == Status::noEntry);
    CHECK(!Player::create(test::valid(gain("1.0")), "E", {{0, 64, 0}}, 0, &status));
    CHECK(status == Status::refusedRate);
}
TEST(Player, aRefusedBlockChangesNothing) {
    using Answer = ProcessStatus;
    const auto p = player(test::valid(gain("0.5")), "E", {{48000, 8, 2}, 0.001, 8});
    CHECK(p->publish(test::valid(gain("1.0")), 2) == Status::accepted);
    Signal samples(16, 1.f);
    const float* in = samples.data();
    const float* missing = nullptr;
    float* out = samples.data();
    const auto status = [&](std::uint32_t frames, std::vector<ParameterEvent> events) {
        return p->process({&in, 1}, {&out, 1}, frames, events).status;
    };
    CHECK(status(9, {}) == Answer::blockTooLarge);
    CHECK(status(8, {{0, 0, 1}, {1, 0, 1}, {2, 0, 1}}) == Answer::tooManyEvents);
    CHECK(status(8, {{8, 0, 1}}) == Answer::eventOutsideBlock);
    CHECK(status(8, {{4, 0, 1}, {3, 0, 1}}) == Answer::unsortedEvents);
    CHECK(status(8, {{0, 1, 1}}) == Answer::unknownParameter);
    CHECK(status(8, {{0, 0, std::numeric_limits<double>::infinity()}}) == Answer::nonFiniteValue);
    CHECK(p->process({&missing, 1}, {&out, 1}, 8, {}).status == Answer::wrongChannels);
    CHECK(p->process({}, {&out, 1}, 8, {}).status == Answer::wrongChannels);
    CHECK(p->process({&in, 1}, {}, 8, {}).status == Answer::wrongChannels);
    CHECK(flat(samples, 1.f));
    CHECK_EQUAL(p->playingRevision(), 1u);
    CHECK_EQUAL(play(*p, 8)[7], 0.5f + 0.5f * 8 / 48);
}
TEST(Player, versionsAreFreedLater) {
    std::vector<std::weak_ptr<const Executable>> all;
    const auto make = [&](int i) {
        const auto program = test::valid(gain(std::to_string(i % 3 + 1) + ".5"));
        all.push_back(program);
        return program;
    };
    const auto living = [&] {
        return std::count_if(all.begin(), all.end(), [](const auto& p) { return !p.expired(); });
    };
    const auto p = player(make(0));
    // Without any block, a burst only keeps its end.
    for (int i = 1; i <= 100; ++i)
        CHECK(p->publish(make(i), 1 + static_cast<std::uint64_t>(i)) == Status::accepted);
    CHECK_EQUAL(p->collect(), 2u);
    CHECK_EQUAL(living(), 2);
    // Halfway through a fade, two of them play. The third one waits for its end.
    (void)play(*p, 24);
    CHECK_EQUAL(p->playingRevision(), 101u);
    CHECK(p->publish(make(101), 102) == Status::accepted);
    (void)play(*p, 12);
    CHECK_EQUAL(p->playingRevision(), 101u);
    CHECK_EQUAL(p->collect(), 3u);
    (void)play(*p, 12);
    CHECK_EQUAL(living(), 3); // The audio thread frees nothing.
    CHECK_EQUAL(p->collect(), 2u);
    CHECK_EQUAL(living(), 3); // The first program stays for goBack, without its instance.
    (void)play(*p, 64);
    CHECK_EQUAL(p->playingRevision(), 102u);
    CHECK_EQUAL(p->collect(), 1u);
    CHECK_EQUAL(living(), 2);
}
TEST(Player, resetEndsAFade) {
    const auto p = player(test::valid(mono("n += x; y = n;", counter)));
    (void)play(*p, 64);
    CHECK(p->publish(test::valid(mono("n += x * 2.0; y = n;", counter)), 2) == Status::accepted);
    (void)play(*p, 8);
    p->reset();
    CHECK_EQUAL(play(*p, 4)[3], 8.f);
    CHECK_EQUAL(p->collect(), 1u);
}
TEST(Player, withoutAFade) {
    const auto p = player(test::valid(gain("0.5")), "E", {{48000, 64, 4}, 0, 8});
    CHECK(p->publish(test::valid(gain("1.0")), 2) == Status::accepted);
    CHECK(flat(play(*p, 64), 1.f));
    CHECK_EQUAL(p->collect(), 1u);
}
TEST(Player, editedByAnotherThread) {
    // Two programs that add 1 at each frame, by different means: whatever the moments of the
    // changes, the count goes on and a fade between equal signals is not heard.
    std::vector<std::shared_ptr<const Executable>> programs;
    for (const auto* step : {"1.0", "0.5 + 0.5", "2.0 - 1.0"})
        for (const auto& engine :
             test::engines(mono("n += " + std::string(step) + "; y = n;", counter)))
            programs.push_back(engine.executable);
    const auto p = player(programs[0]);
    std::atomic<bool> ending{false};
    std::uint32_t wrong = 0;
    std::atomic<std::uint32_t> changes{0};
    std::thread audio([&] {
        Signal samples(16, 0.f);
        const float* in = samples.data();
        float* out = samples.data();
        std::uint64_t revision = 0;
        float expected = 0;
        while (!ending) {
            const auto result = p->process({&in, 1}, {&out, 1}, 16, {}, revision % 16);
            for (const auto sample : samples)
                wrong += sample != ++expected;
            wrong += result.status != ProcessStatus::ok;
            changes += p->playingRevision() != revision;
            revision = p->playingRevision();
            if (expected > 8e6f) { // Beyond, a float would not count any more.
                p->reset();
                expected = 0;
            }
        }
    });
    // Longer on a busy machine, where the two threads rarely run together.
    const auto start = std::chrono::steady_clock::now();
    const auto goesOn = [&] {
        const auto time = std::chrono::steady_clock::now() - start;
        return time < std::chrono::milliseconds(700) ||
               (changes <= 100 && time < std::chrono::seconds(60));
    };
    std::uint64_t revision = 1;
    std::size_t most = 0, returns = 0;
    for (std::size_t i = 0; goesOn(); ++i) {
        CHECK(p->publish(programs[i * 7 % programs.size()], ++revision,
                         i % 5 ? Start::nextBlock : Start::nextMark) == Status::accepted);
        if (i % 11 == 0)
            p->startNow();
        if (i % 13 == 0)
            returns += p->goBack();
        most = std::max(most, p->collect());
        if (i % 3 == 0)
            std::this_thread::yield();
        revision += i % 13 == 0;
    }
    ending = true;
    audio.join();
    CHECK_EQUAL(wrong, 0u);
    CHECK(changes > 100);
    CHECK(returns > 10);
    CHECK(most <= 4);
}
