#include "Engines.h"
#include <cmath>
#include <limits>
// Channels, arrays, delays, formats, latency and silence, on every engine.
using namespace cyal;
using Code = DiagnosticCode;
namespace {
using Out = std::vector<float>;
using Signals = std::vector<Out>;
constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();
std::string effect(const std::string& declarations, const std::string& sample) {
    return "module t;\npub processor E {\n in audio<1> x;\n out audio<1> y;\n" + declarations +
           "\n sample { " + sample + " }\n}\n";
}
Out play(const std::string& text, const Out& x, const BlockEvents& events = {}) {
    return test::everywhere(text, {x}, static_cast<std::uint32_t>(x.size()), events).outputs.at(0);
}
Out ramp(std::uint32_t count) { // 1, 2, 3...
    Out x(count);
    for (std::uint32_t i = 0; i < count; ++i)
        x[i] = static_cast<float>(i + 1);
    return x;
}
std::unique_ptr<Instance> prepared(const std::string& text, double rate = 48000,
                                   std::string_view entry = "E") {
    auto instance = Instance::create(test::valid(text), entry);
    CHECK(instance && instance->prepare({rate, 64, 16}));
    return instance;
}
} // namespace

TEST(Signal, channelsAreReadAndWrittenOneByOne) {
    CHECK(test::everywhere(test::stereo("y[1] = x[0]; y[0] = x[1] * 2.0;"), {{1, 2}, {5, 7}}, 2)
              .outputs == (Signals{{10, 14}, {1, 2}}));
    // A copy, a part of it, and an output read back.
    CHECK(test::everywhere(test::stereo("audio<2> z = x; z[0] += 1.0; y = z; y[1] = y[0] * z[1];"),
                           {{1, 2}, {5, 7}}, 2)
              .outputs == (Signals{{2, 3}, {10, 21}}));
    CHECK(test::everywhere(
              test::stereo("s[0] += x[0]; s[1] -= x[1]; y = s;", "state audio<2> s = 0.5;"),
              {{1, 2}, {5, 7}}, 2)
              .outputs == (Signals{{1.5f, 3.5f}, {-4.5f, -11.5f}}));
    // One channel for all of them, once written as a number.
    const std::string wide = "module t;\npub processor E { in audio<1> x; in audio<2> z;"
                             " out audio<2> y; sample { y = z * float(x); } }\n";
    CHECK(test::everywhere(wide, {{2, 3}, {5, 7}, {1, -1}}, 2).outputs ==
          (Signals{{10, 21}, {2, -3}}));
    REFUSED(test::replaced(wide, "float(x)", "x"), Code::channelMismatch, "z * x");
    REFUSED(test::stereo("y[0] = x[0];"), Code::outputNotWritten, "y");
    REFUSED(test::stereo("y[0] = x[0]; if (x[0] > 0.0) { y[1] = 1.0; }"), Code::outputNotWritten,
            "y");
    REFUSED(test::stereo("y = x; y[2] = 0.0;"), Code::outOfRange, "2");
    REFUSED(test::stereo("float a = x[7]; y = a;"), Code::outOfRange, "7");
    REFUSED(test::stereo("float n = 1.0; float a = x[n]; y = a;"), Code::invalidType, "n");
    REFUSED(test::stereo("float a = x[0][0]; y = a;"), Code::expected, "");
    REFUSED(test::stereo("y[0] = x; y[1] = 0.0;"), Code::channelMismatch, "x");
}
TEST(Signal, anObjectFollowsEveryChannel) {
#ifdef CYAL_NATIVE
    const std::string filter = "import cy.dsp.{BiquadCell, PreparedBiquad};\n";
    const std::string state = "const PreparedBiquad p = PreparedBiquad.lowPass(sampleRate, 900.0,"
                              " 0.7); state BiquadCell f;";
    const auto with = [&](const std::string& body) {
        auto text = test::stereo(body, state);
        return text.insert(text.find('\n') + 1, filter);
    };
    const Signals x{{1, 0, 0, 0.5f, -1}, {0, 2, 0, 0, 0}};
    const auto both = test::everywhere(with("y = f.next(p, x);"), x, 5).outputs;
    for (std::size_t c = 0; c < 2; ++c) {
        const auto channel = "[" + std::to_string(c) + "]";
        const auto one =
            test::everywhere(with("float m = f.next(p, x" + channel + "); y = m;"), x, 5);
        CHECK(one.outputs[0] == both[c]);
    }
    std::string paths;
    const auto program = test::valid(with("y = f.next(p, x);"));
    for (const auto& f : program->entries()[0].fields)
        paths += f.path + ' ';
    CHECK_EQUAL(paths, "test/E/f/0/z1 test/E/f/0/z2 test/E/f/1/z1 test/E/f/1/z2 ");
    // One memory cannot follow one channel, then two.
    REFUSED(with("y = f.next(p, x); y[0] = f.next(p, x[0]);"), Code::channelMismatch,
            "f.next(p, x[0])");
#endif
}
TEST(Signal, arrays) {
    const std::string table = "state float t[3] = 1.0 id(\"t\"); state double n = 0.0;"
                              " const float w[3] = {0.5, -2.0, 4.0};";
    CHECK(play(effect(table, "t[n] += x; y = t[n] * w[n]; n += 1.0; if (n > 2.5) { n = 0.0; }"),
               {1, 2, 3, 4, 5, 6}) == (Out{1, -6, 16, 3, -16, 40}));
    // A place is the whole part of a number, always inside the array.
    const auto place = effect("const double w[4] = {10.0, 11.0, 12.0, 13.0};", "y = float(w[x]);");
    CHECK(play(place, {0, 0.99f, 1, 2.5f, 3, 4, 1e30f, -0.5f, -9, notANumber,
                       std::numeric_limits<float>::infinity()}) ==
          (Out{10, 10, 11, 12, 13, 13, 13, 10, 10, 10, 13}));
    CHECK(play(effect("const float w[2] = {1.0, 2.0}; state float s[2] = 5.0;",
                      "s[1000.0] = 6.0; y = w[1000.0] + w[0.9] * 10.0 + s[1] * 100.0;"),
               {0}) == Out{612});
    CHECK(play(effect("state float s[3] = 1.0;", "s[3.0] = 2.0; y = s[2] + s[3.0] * 10.0;"), {0}) ==
          Out{22});
    // Bools, constants written from others, and a whole number of values known in advance.
    CHECK(play(effect("state bool b[2] = false; const double a = 3.0; const double v[2] = {a * 2.0,"
                      " a + 1.0}; const double c = v[1];",
                      "b[x] = !b[x]; y = 0.0; if (b[0]) { y += float(v[0]); }"
                      " if (b[1]) { y += float(c); }"),
               {0, 1, 0, 1}) == (Out{6, 10, 4, 0}));
    REFUSED(effect("state float t[0] = 0.0;", "y = x;"), Code::outOfRange, "0");
    REFUSED(effect("state float t[4.0] = 0.0;", "y = x;"), Code::integerMix, "4.0");
    REFUSED(effect("const float w[2] = {1.0};", "y = x;"), Code::invalidArguments, "w");
    REFUSED(effect("state float t[2] = 0.0;", "y = t;"), Code::invalidType, "t");
    REFUSED(effect("state float t[2] = 0.0;", "t = x; y = x;"), Code::invalidTarget, "t");
    REFUSED(effect("const float w[1] = {1.0};", "w[0] = x; y = x;"), Code::invalidTarget, "w");
    REFUSED(effect("state float s = 0.0;", "y = s[0];"), Code::channelMismatch, "s");
}
TEST(Signal, aDelayGivesTheValueOfAnyAge) {
    const auto reading = [](const std::string& body) {
        return effect("state delay<1> d(4.0) id(\"d\");", body);
    };
    CHECK(play(reading("d.write(x); y = d.read(2.0);"), ramp(6)) == (Out{0, 0, 1, 2, 3, 4}));
    // Before the write, the latest value is the one of the previous frame.
    CHECK(play(reading("y = d.read(0.0); d.write(x);"), ramp(4)) == (Out{0, 1, 2, 3}));
    CHECK(play(reading("d.write(x); y = d.read(0.0);"), ramp(4)) == (Out{1, 2, 3, 4}));
    // Between two frames, on a straight line; never older than the longest.
    CHECK(play(reading("d.write(x); y = d.read(1.25);"), ramp(4)) == (Out{0, 0.75f, 1.75f, 2.75f}));
    CHECK(play(reading("d.write(x); y = d.read(99.0);"), ramp(7)) == (Out{0, 0, 0, 0, 1, 2, 3}));
    CHECK(play(reading("d.write(x); y = d.read(-3.0);"), ramp(3)) == (Out{1, 2, 3}));
    const auto odd =
        play(reading("double none = 0.0; d.write(x); y = d.read(none / none);"), ramp(3));
    CHECK(std::all_of(odd.begin(), odd.end(), [](float v) { return std::isfinite(v); }));
    CHECK(play(reading("double none = 0.0; y = d.read(none / none); d.write(x);"), ramp(4)) ==
          (Out{0, 1, 2, 3})); // As the smallest age.
    CHECK(play(effect("state delay<1> d(2.5);", "d.write(x); y = d.read(2.5);"), ramp(5)) ==
          (Out{0, 0, 0.5f, 1.5f, 2.5f}));
    // The rate decides of the length, and two channels stay apart.
    const auto stereo = test::stereo("d.write(x); y = d.read(0.001 * sampleRate);",
                                     "state delay<2> d(0.001 * sampleRate) id(\"d\");");
    RenderOptions fast;
    fast.sampleRate = 3000;
    CHECK(test::everywhere(stereo, {ramp(5), {9, 8, 7, 6, 5}}, 5, {}, fast).outputs ==
          (Signals{{0, 0, 0, 1, 2}, {0, 0, 0, 9, 8}}));
    // A comb with a loop, and a memory that a setting empties.
    const auto comb = effect("param bool on = true id(\"on\"); state delay<1> d(3.0) id(\"d\");"
                             " event on { d.clear(); }",
                             "y = x + d.read(3.0) * 0.5; d.write(y);");
    const ParameterEvent off(5, 0, 0);
    CHECK(play(comb, {8, 0, 0, 0, 0, 0, 0}) == (Out{8, 0, 0, 4, 0, 0, 2}));
    CHECK(play(comb, {8, 0, 0, 0, 0, 0, 0}, {{&off, 1}}) == (Out{8, 0, 0, 4, 0, 0, 0}));
}
TEST(Signal, aDelayReceivesOneValueForEachFrame) {
    const auto writing = [](const std::string& body, const std::string& more = {}) {
        return effect("state delay<1> d(4.0) id(\"d\"); " + more, "y = x; " + body);
    };
    REFUSED(writing(""), Code::outputNotWritten, "d");
    REFUSED(writing("if (x > 0.0) { d.write(x); }"), Code::outputNotWritten, "d");
    REFUSED(writing("d.write(x); d.write(y);"), Code::invalidTarget, "d.write(y)");
    REFUSED(writing("if (x > 0.0) { d.write(x); } d.write(y);"), Code::invalidTarget, "d.write(y)");
    CHECK(play(effect("state delay<1> d(4.0) id(\"d\");",
                      "if (x > 2.0) { d.write(0.0); } else { d.write(x); } y = d.read(1.0);"),
               ramp(4)) == (Out{0, 1, 2, 0}));
    REFUSED(writing("d.write(x);", "param float g = 1.0 id(\"g\"); event g { d.write(g); }"),
            Code::wrongRate, "d.write(g)");
    REFUSED(writing("d.write(x); y = d.read();"), Code::invalidArguments, "d.read()");
    REFUSED(writing("d.write(x); d = 0.0;"), Code::invalidTarget, "d");
    REFUSED(writing("d.write(x); y = d.last();"), Code::unknownName, "last");
    REFUSED(effect("state delay<1> d id(\"d\");", "d.write(x); y = x;"), Code::expected, "d");
    REFUSED(effect("state delay<2> d(4.0);", "d.write(x); y = x;"), Code::channelMismatch, "x");
    // A length that makes no sense, or that no memory can hold, stops the preparation.
    for (const auto* length : {"-1.0", "0.0 / 0.0", "1.0 / 0.0", "1.0e15"}) {
        const auto program = test::valid(
            effect("state delay<1> d(" + std::string(length) + ");", "d.write(x); y = x;"));
        CHECK(!Instance::create(program, "E")->prepare({48000, 64, 0}));
    }
}
TEST(Signal, formats) {
    const auto entry = [](const std::string& ports) { // A copy.
        return test::valid("module t;\npub processor E { " + ports + " sample { y = 0.0; } }")
            ->entries()[0];
    };
    const auto described = [&](const std::string& type) {
        const auto e = entry("out audio<" + type + "> y;");
        return e.ports.at(0).format + ' ' + std::to_string(e.ports[0].channels);
    };
    CHECK_EQUAL(described("1"), "mono 1");
    CHECK_EQUAL(described("2"), "stereo 2");
    CHECK_EQUAL(described("stereo"), "stereo 2");
    CHECK_EQUAL(described("2, discrete"), "discrete 2");
    CHECK_EQUAL(described("3"), "discrete 3");
    CHECK_EQUAL(described("lcr"), "lcr 3");
    CHECK_EQUAL(described("5.1"), "5.1 6");
    CHECK_EQUAL(described("7.1"), "7.1 8");
    CHECK_EQUAL(described("16"), "discrete 16");
    REFUSED("module t;\npub processor E { out audio<5.2> y; sample { y = 0.0; } }",
            Code::invalidChannelCount, "5.2");
    REFUSED("module t;\npub processor E { out audio<surround> y; sample { y = 0.0; } }",
            Code::invalidChannelCount, "surround");
}
TEST(Signal, anInputMayHaveNoCable) {
    const std::string text =
        "module t;\npub processor E { in audio<1> x; in optional audio<2> side;"
        " out audio<1> y; sample { y = x; if (side.connected) { y = side[0] +"
        " side[1] * 10.0; } } }\n";
    RenderOptions without;
    without.inputStates = {0, CYAL_UNCONNECTED};
    CHECK(test::everywhere(text, {{1, 2}, {}, {}}, 2, {}, without).outputs == (Signals{{1, 2}}));
    CHECK(test::everywhere(text, {{1, 2}, {3, 4}, {5, 6}}, 2).outputs == (Signals{{53, 64}}));
    // Silence is not the absence of a cable.
    without.inputStates = {0, CYAL_SILENT};
    CHECK(test::everywhere(text, {{1, 2}, {}, {}}, 2, {}, without).outputs == (Signals{{0, 0}}));
    // In a graph, the program sees which cables there are.
    const auto graph = [&](const std::string& ports, const std::string& cable) {
        return test::replaced(text, "pub processor E", "processor P") + "pub processor E { in " +
               "audio<1> x; " + ports + " out audio<1> y; node p = P(); graph { x -> p.x; " +
               cable + " p.y -> y; } }";
    };
    CHECK(test::everywhere(graph("", ""), {{1, 2}}, 2).outputs == (Signals{{1, 2}}));
    const auto passed = graph("in optional audio<2> extra;", "extra -> p.side;");
    CHECK(test::everywhere(passed, {{1, 2}, {3, 4}, {5, 6}}, 2).outputs == (Signals{{53, 64}}));
    without.inputStates = {0, CYAL_UNCONNECTED};
    CHECK(test::everywhere(passed, {{1, 2}, {}, {}}, 2, {}, without).outputs == (Signals{{1, 2}}));
    // Without a cable, nothing to report: the author said that it may happen.
    const SourceFile source("test.cyal", graph("", ""));
    CHECK(compile(source).diagnostics.empty());
    REFUSED(test::stereo("if (x.connected) { y = x; } else { y = 0.0; }"), Code::invalidType,
            "connected");
    REFUSED("module t;\npub processor E { out optional audio<1> y; sample { y = 0.0; } }",
            Code::invalidType, "audio<1>");
}
TEST(Signal, aControlIsLimitedAndHasNoChannels) {
    const std::string text = "module t;\npub processor E { in audio<1> x; out control level;"
                             " out control<bipolar> way; sample { level = x; way = x; } }\n";
    CHECK(test::everywhere(text, {{0.5f, 3, -3, -0.25f}}, 4).outputs ==
          (Signals{{0.5f, 1, 0, 0}, {0.5f, 1, -1, -0.25f}}));
    // Never hidden, as in any other signal.
    const auto odd = test::everywhere(text, {{notANumber}}, 1);
    CHECK(odd.result.nonFiniteOutput && std::isnan(odd.outputs[0][0]));
    const auto program = test::valid(text);
    const auto& ports = program->entries()[0].ports;
    CHECK(ports[1].kind == PortKind::control && !ports[1].bipolar && ports[2].bipolar);
    const auto graph = [&](const std::string& type) {
        return test::replaced(text, "pub processor E", "processor P") + "pub processor E { in " +
               "audio<1> x; out " + type + " a; node p = P(); graph { x -> p.x; p.way -> a; } }";
    };
    CHECK(test::everywhere(graph("control<bipolar>"), {{-3}}, 1).outputs == (Signals{{-1}}));
    REFUSED(graph("control"), Code::incompatibleConnection, "a");
    REFUSED(graph("audio<1>"), Code::incompatibleConnection, "a");
    REFUSED("module t;\npub processor E { in control c; sample { } }", Code::notSupported,
            "control");
}
TEST(Signal, silenceIsToldAndNeverRead) {
    for (const auto& engine : test::engines(test::stereo("y = x;"))) {
        const auto instance = engine.instance("E");
        CHECK(instance->prepare({48000, 8, 0}));
        const float* none[] = {nullptr, nullptr};
        Out left(8, 7.f), right(8, 7.f);
        float* out[] = {left.data(), right.data()};
        const auto silent = [&](std::uint32_t state, const float* const* in) {
            std::uint32_t told = 99;
            ActionList actions;
            const auto result = instance->process({in, 2}, out, 8, BlockEvents{}, actions,
                                                  {{&state, 1}, {&told, 1}});
            CHECK(result == ProcessResult{});
            return told;
        };
        CHECK_EQUAL(silent(CYAL_SILENT, none), std::uint32_t{CYAL_SILENT});
        CHECK(left == Out(8) && right == Out(8));
        const Out low(8), last{0, 0, 0, 0, 0, 0, 0, 1e-30f};
        const float* some[] = {low.data(), last.data()};
        CHECK_EQUAL(silent(0, some), 0u);
        CHECK(left == low && right == last);
        some[1] = low.data();
        CHECK_EQUAL(silent(0, some), std::uint32_t{CYAL_SILENT}); // Whoever computed the zeros.
        // A missing address is only accepted with its state. Another bit says nothing.
        some[1] = last.data();
        CHECK_EQUAL(silent(4, some), 0u);
        CHECK(right == last);
        ActionList actions;
        CHECK(instance->process({none, 2}, out, 8, BlockEvents{}, actions, {}).status ==
              ProcessStatus::wrongChannels);
    }
}
TEST(Signal, latencyAndTail) {
    const std::string nodes =
        "module t;\n"
        "processor Late { in audio<1> x; out audio<1> y; latency = 3.0; tail = 5.0;"
        " state delay<1> d(3.0); sample { d.write(x); y = d.read(3.0); } }\n"
        "processor Later { in audio<1> x; out audio<1> y; latency = 0.001 * sampleRate;"
        " tail = 0.0;"
        " state delay<1> d(sampleRate); sample { d.write(x); y = d.read(0.001 * sampleRate); } }\n"
        "processor Room { in audio<1> x; out audio<1> y; tail = endless; sample { y = x; } }\n"
        "processor Sum { in audio<1> a; in audio<1> b; out audio<1> y; sample { y = a - b; } }\n";
    const auto graph = [&](const std::string& body) {
        return nodes + "pub processor E { in audio<1> x; out audio<1> y; " + body + " }\n";
    };
    // One after the other, the delays add up. Side by side, the short one waits for the long one.
    const auto chain = graph("node a = Late(); node b = Later(); node s = Sum();"
                             " graph { x -> a.x; a.y -> b.x; b.y -> s.a; x -> s.b; s.y -> y; }");
    const auto late = prepared(chain, 4000);
    CHECK_EQUAL(late->latency(), 7u);
    CHECK_EQUAL(late->tail().value_or(0), 5u);
    RenderOptions slow;
    slow.sampleRate = 4000;
    CHECK(test::everywhere(chain, {ramp(20)}, 20, {}, slow).outputs == Signals{Out(20)});
    for (const auto* order : {"a.y -> s.a; b.y -> s.b;", "b.y -> s.a; a.y -> s.b;"}) {
        const auto sides = graph("node a = Late(); node b = Later(); node s = Sum(); graph {"
                                 " x -> a.x; x -> b.x; " +
                                 std::string(order) + " s.y -> y; }");
        const auto both = prepared(sides);
        CHECK_EQUAL(both->latency(), 48u);
        CHECK_EQUAL(both->tail().value_or(0), 5u);
        CHECK(test::everywhere(sides, {ramp(60)}, 60).outputs == Signals{Out(60)});
    }
    CHECK_EQUAL(prepared(effect("tail = 2.5;", "y = x;"))->tail().value_or(0), 3u);
    // Two outputs leave together, whatever is in front of them.
    const auto two = nodes + "pub processor E { in audio<1> x; out audio<1> y; out audio<1> z;"
                             " node a = Late(); graph { x -> a.x; a.y -> y; x -> z; } }\n";
    CHECK(test::everywhere(two, {ramp(5)}, 5).outputs ==
          (Signals{{0, 0, 0, 1, 2}, {0, 0, 0, 1, 2}}));
    CHECK(!prepared(graph("node r = Room(); node a = Late(); graph { x -> r.x; r.y -> a.x;"
                          " a.y -> y; }"))
               ->tail());
    // The longest way, not the sum of all.
    CHECK_EQUAL(prepared(graph("node a = Late(); node b = Late(); node s = Sum(); graph { x -> a.x;"
                               " x -> b.x; a.y -> s.a; b.y -> s.b; s.y -> y; }"))
                    ->tail()
                    .value_or(0),
                5u);
    CHECK_EQUAL(prepared(graph("node a = Late(); node b = Late(); graph { x -> a.x; a.y -> b.x;"
                               " b.y -> y; }"))
                    ->tail()
                    .value_or(0),
                10u);
    // What waits is a memory like any other, with a name that does not move.
    std::string buffers;
    const auto program = test::valid(chain);
    for (const auto& b : program->entries()[0].buffers)
        buffers += b.path + ' ';
    CHECK(buffers.find("t/E/a/d") != std::string::npos);
    CHECK(buffers.find("alignment") != std::string::npos);
    for (const auto* wrong : {"-1.0", "0.5 / 0.0", "1.0e12"})
        CHECK(!Instance::create(
                   test::valid(effect("latency = " + std::string(wrong) + ";", "y = x;")), "E")
                   ->prepare({48000, 64, 0}));
    // Each one is possible, and not their sum.
    const std::string far = "module t; processor Far { in audio<1> x; out audio<1> y;"
                            " latency = 2.0e8; sample { y = x; } }"
                            " pub processor E { in audio<1> x; out audio<1> y; node a = Far(); ";
    CHECK(prepared(far + "graph { x -> a.x; a.y -> y; } }")->latency() == 200000000);
    CHECK(
        !Instance::create(
             test::valid(far + "node b = Far(); graph { x -> a.x; a.y -> b.x; b.y -> y; } }"), "E")
             ->prepare({48000, 64, 0}));
    REFUSED(effect("latency = 1.0; latency = 2.0;", "y = x;"), Code::duplicateName, "latency");
    REFUSED(effect("latency = endless;", "y = x;"), Code::unknownName, "endless");
}
TEST(Signal, qualityAndChance) {
    const auto text =
        effect("unrepeatable;", "y = 1.0; if (quality == quality.offline) { y = 3.0; }"
                                " if (quality == quality.economy) { y = 0.0; }");
    for (const auto& [quality, value] :
         {std::pair{Quality::economy, 0.f}, {Quality::direct, 1.f}, {Quality::offline, 3.f}}) {
        RenderOptions options;
        options.quality = quality;
        CHECK(test::everywhere(text, {{5, 5}}, 2, {}, options).outputs ==
              (Signals{{value, value}}));
    }
    CHECK(test::valid(text)->entries()[0].unrepeatable);
    CHECK(!test::valid(effect("", "y = x;"))->entries()[0].unrepeatable);
    const auto inside = "processor P { out audio<1> y; unrepeatable; sample { y = 0.0; } }\n";
    CHECK(test::valid("module t;\n" + std::string(inside) +
                      "pub processor E { out audio<1> y; node p = P(); graph { p.y -> y; } }")
              ->entries()[0]
              .unrepeatable);
    REFUSED(effect("", "y = 0.0; if (quality == quality.best) { y = x; }"), Code::unknownName,
            "best");
}
TEST(Signal, theStorageBelongsToTheHost) {
    const auto text = effect("state delay<1> d(4.0);", "d.write(x); y = d.read(4.0);");
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("E");
        const auto& e = instance->entry();
        const std::align_val_t alignment{std::max<std::size_t>(e.memoryAlignment, 64)};
        void* memory = ::operator new(e.memorySize, alignment);
        e.initialize(&e, memory);
        CHECK_EQUAL(e.start(&e, memory, nullptr), std::uint32_t{CYAL_NOT_PREPARED});
        CyalPreparation asked{};
        asked.size = sizeof(asked);
        asked.maximumFrames = 64;
        asked.sampleRate = 48000;
        CyalPrepared answer{};
        answer.size = sizeof(answer);
        CHECK_EQUAL(e.prepare(&e, memory, &asked, &answer), std::uint32_t{CYAL_OK});
        CHECK(answer.storageSize > 0);
        CHECK_EQUAL(e.start(&e, memory, nullptr), std::uint32_t{CYAL_NOT_PREPARED});
        ::operator delete(memory, alignment);
        // A place outside of a delay is refused.
        CHECK(instance->prepare({48000, 64, 0}));
        const auto length = instance->view(0).length;
        CHECK(instance->place(0, length - 1, length));
        CHECK(!instance->place(0, length, 0) && !instance->place(0, 0, length + 1));
        CHECK_EQUAL(instance->view(0).filled, length);
    }
}
TEST(Signal, longMemoriesGoOnElsewhere) {
    const auto text = effect("state delay<1> d(100.0) id(\"d\"); state double t[3] = 0.25;"
                             " state double n = 0.0;",
                             "y = x + d.read(37.5) * 0.75 + float(t[n]); d.write(y); t[n] = y;"
                             " n += 1.0; if (n > 2.0) { n = 0.0; }");
    const auto engines = test::engines(text);
    const auto x = ramp(700);
    const auto whole = render(*engines[0].instance("E"), {x}, 700, {}, 64).outputs[0];
    for (const auto& first : engines)
        for (const auto& second : engines)
            for (const std::uint32_t at : {1u, 90u, 333u}) {
                const auto a = first.instance("E"), b = second.instance("E"),
                           c = second.instance("E");
                CHECK(a->prepare({48000, 700, 0}) && b->prepare({48000, 700, 0}) &&
                      c->prepare({48000, 999, 0}));
                Out y(700);
                const float* in = x.data();
                float* out = y.data();
                CHECK(a->process({&in, 1}, {&out, 1}, at, {}).status == ProcessStatus::ok);
                CHECK(c->restoreState(a->saveState()));
                CHECK(test::same(c->saveState(), a->saveState()));
                // By their values, or by a plain exchange when the program is the same.
                std::vector<CyalSetting> settings(a->entry().parameterCount);
                std::vector<double> values(a->entry().fieldCount);
                a->save(settings, values);
                CHECK(b->restore(settings, values) && b->exchangeBuffers(*a));
                in += at;
                for (const auto* next : {b.get(), c.get()}) {
                    Out rest(700 - at);
                    float* to = rest.data();
                    CHECK(const_cast<Instance*>(next)
                              ->process({&in, 1}, {&to, 1}, 700 - at, {})
                              .status == ProcessStatus::ok);
                    CHECK(std::equal(rest.begin(), rest.end(), whole.begin() + at));
                }
            }
    // Another length of the delay keeps the last values; another array is refused.
    const auto longer = prepared(test::replaced(text, "d(100.0)", "d(500.0)"));
    const auto shorter = prepared(test::replaced(text, "d(100.0)", "d(40.0)"));
    const auto other = prepared(test::replaced(text, "t[3]", "t[4]"));
    const auto from = prepared(text);
    std::vector<float> y(64);
    const float* in = x.data();
    float* out = y.data();
    for (int i = 0; i < 3; ++i)
        CHECK(from->process({&in, 1}, {&out, 1}, 64, {}).status == ProcessStatus::ok);
    const auto state = from->saveState();
    CHECK(longer->restoreState(state) && shorter->restoreState(state));
    const auto kept = shorter->saveState().buffers.at(0).values, all = state.buffers.at(0).values;
    CHECK(kept.size() >= 40 && kept.size() < all.size() &&
          std::equal(kept.rbegin(), kept.rend(), all.rbegin()));
    CHECK(test::same(longer->saveState(), state));
    const auto before = other->saveState();
    CHECK(!other->restoreState(state) && test::same(other->saveState(), before));
}
