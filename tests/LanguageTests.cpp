#include "Engines.h"
#include <cmath>
#include <limits>
// Memory, branches, events and imported functions, on every engine.
using namespace cyal;
using Code = DiagnosticCode;
namespace {
using Signals = std::vector<std::vector<float>>;
constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();
std::string effect(const std::string& declarations, const std::string& sample) {
    return "module t;\nimport cy.dsp.{BiquadCell, ExponentialAdsr, PreparedBiquad,"
           " PreparedExponentialAdsr, wrappedSaw};\npub effect E {\n in audio<1> x;\n"
           " out audio<1> y;\n" +
           declarations + "\n sample { " + sample + " }\n}\n";
}
// The output of the evaluator, which the other engines and other block sizes must give as well.
std::vector<float> play(const std::string& text, const std::vector<float>& x,
                        std::span<const ParameterEvent> events = {}, double rate = 48000) {
    std::vector<float> expected;
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("E");
        for (const std::uint32_t block : {64u, 1u, 3u}) {
            const auto result =
                render(*instance, {x}, static_cast<std::uint32_t>(x.size()), events, block, rate);
            CHECK(result.result.status == ProcessStatus::ok);
            if (expected.empty())
                expected = result.outputs.at(0);
            CHECK(test::same(result, {result.result, {expected}, {}}));
        }
    }
    return expected;
}
using Out = std::vector<float>;
const std::string shape = "const PreparedExponentialAdsr s = PreparedExponentialAdsr"
                          ".timeConstants(sampleRate, 1.0, 0.0, 0.0, 0.5, 0.0);";
} // namespace
TEST(Language, memoryLastsFromOneFrameToTheNext) {
    // Every rendering of play starts from the initial values again.
    CHECK(play(effect("state float n = 2.0;", "y = n; n += x;"), {1, 1, 0.5f, 1}) ==
          (Out{2, 3, 4, 4.5f}));
    CHECK(play(effect("state bool on = true; state double sum = 0.0;",
                      "if (on) { sum += x; } on = !on; y = float(sum);"),
               {1, 2, 3, 4}) == (Out{1, 1, 4, 4}));
}
TEST(Language, aNameHasItsValueOfTheMoment) {
    // A copy keeps the former value, whatever happens to the memory later.
    CHECK(play(effect("state float a = 1.0; state float b = 2.0;",
                      "float t = a; a = b; b = t; y = a * 10.0 + b;"),
               {0, 0, 0}) == (Out{21, 12, 21}));
    CHECK(play(effect("state float a = 0.0;", "float before = a; a = x; float now = a;"
                                              " a += 1.0; y = before * 100.0 + now * 10.0 + a;"),
               {1, 2, 3}) == (Out{12, 223, 334}));
    CHECK(play(effect("", "float a = x; float b = a; if (x > 1.0) { a = 7.0; b += a; }"
                          " float c = a; a = 0.0; y = b * 10.0 + c + a;"),
               {1, 2}) == (Out{11, 97}));
}
TEST(Language, branches) {
    const auto choice = effect("", "if (x < 0.0) { y = -1.0; } else if (x == 0.0) { y = 0.0; }"
                                   " else { float k = 2.0; if (x >= k) { k = 3.0; } y = k; }");
    CHECK(play(choice, {-5, 0, 1, 2, 9, notANumber}) == (Out{-1, 0, 2, 3, 3, 2}));
    // A name of a block ends with it, and can be used again afterwards.
    CHECK(play(effect("", "if (x > 0.0) { float a = 1.0; y = a; } else { double a = 2.0;"
                          " y = float(a); } bool a = x > 0.0; if (a) { y += 10.0; }"),
               {1, -1}) == (Out{11, 2}));
    CHECK(play(effect("", "y = 1.0; if (true) { } else { y = 2.0; } if (false) { y = 3.0; }"),
               {0}) == Out{1});
}
TEST(Language, comparisonsAndConditions) {
    const auto bits = [](const std::string& condition) {
        return play(effect("", "if (" + condition + ") { y = 1.0; } else { y = 0.0; }"),
                    {-1, 0, 1, notANumber});
    };
    CHECK(bits("x < 0.0") == (Out{1, 0, 0, 0}));
    CHECK(bits("x <= 0.0") == (Out{1, 1, 0, 0}));
    CHECK(bits("x > 0.0") == (Out{0, 0, 1, 0}));
    CHECK(bits("x >= 0.0") == (Out{0, 1, 1, 0}));
    CHECK(bits("x == 0.0") == (Out{0, 1, 0, 0}));
    CHECK(bits("x != 0.0") == (Out{1, 0, 1, 1}));
    CHECK(bits("!(x < 0.0)") == (Out{0, 1, 1, 1}));
    CHECK(bits("x < 0.0 || x > 0.0 && false") == (Out{1, 0, 0, 0})); // && first.
    CHECK(bits("(x < 0.0 || x > 0.0) && x != 1.0") == (Out{1, 0, 0, 0}));
    CHECK(bits("x < 0.0 == true") == (Out{1, 0, 0, 0}));
    // A float is compared to a double without any rounding: 0.1 is not the same in both.
    CHECK(play(effect("", "double d = 0.1; y = 0.0; if (x == d) { y = 1.0; }"
                          " if (x == 0.1) { y += 2.0; }"),
               {0.1f, 0.5f}) == (Out{2, 0}));
}
TEST(Language, theRightSideRunsOnlyWhenItDecides) {
    // Each step of the envelope can be heard: the attack, then the sustain.
    const auto steps = [](const std::string& condition) {
        return play(
            effect(shape + "state ExponentialAdsr e; event g { e.noteOn(); }"
                           " param float g = 0.0 id(\"g\");",
                   "bool c = " + condition + "; y = float(e.value()); if (c) { y += 10.0; }"),
            {0, 1, 1}, std::vector<ParameterEvent>{{0, 0, 1}});
    };
    CHECK(steps("x > 0.0 && e.next(s) >= 1.0") == (Out{0, 11, 0.5f}));
    CHECK(steps("x > 0.0 || e.next(s) >= 1.0") == (Out{11, 11, 11}));
}
TEST(Language, events) {
    const auto text = effect("param float g = 1.0 range(0.0, 10.0) id(\"g\");"
                             " param double h = 0.0 id(\"h\");"
                             " state float count = 0.0; state float last = 0.5;"
                             " event g { if (g > last) { count += 1.0; } last = g; }"
                             " event h { count = count * 2.0 + float(h); }",
                             "y = count * 100.0 + last;");
    // Same frame: each event in turn, with the value limited to the range.
    const ParameterEvent events[] = {{1, 0, 99}, {2, 0, 3}, {2, 0, 4}, {2, 1, 0.5}, {3, 0, 4}};
    CHECK(play(text, {0, 0, 0, 0}, events) == (Out{0.5f, 110, 454, 454}));
    CHECK(play(text, {0, 0}) == (Out{0.5f, 0.5f})); // The initial value is not an event.
}
TEST(Language, constantsFollowTheSampleRate) {
    const auto text =
        effect("const double step = 1.0 / sampleRate; const double twice = step * 2.0;"
               " const bool fast = sampleRate > 50000.0;"
               " const float k = float(sampleRate / 1000.0);",
               "y = k; if (fast) { y = float(twice * 96000.0); }");
    CHECK(play(text, {0}, {}, 48000) == Out{48});
    CHECK(play(text, {0}, {}, 96000) == Out{2});
    CHECK(play(effect("", "y = float(sampleRate);"), {0}, {}, 44100) == Out{44100});
}
TEST(Language, aRefusedConstantStopsThePreparation) {
    // The filter needs a frequency below half the rate.
    const auto text = effect("const PreparedBiquad p = PreparedBiquad.lowPass(sampleRate, 5000.0,"
                             " 0.7); state BiquadCell f; param float g = 1.0 id(\"g\");",
                             "y = f.next(p, x * g);");
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("E");
        CHECK(instance->prepare({48000, 8, 1}));
        CHECK(!instance->prepare({8000, 8, 1}));
        const float x = 1;
        const float* in = &x;
        float y = 7;
        float* out = &y;
        CHECK(instance->process({&in, 1}, {&out, 1}, 1, {}).status == ProcessStatus::notPrepared);
        CHECK(!instance->restoreState(instance->saveState()));
        CHECK_EQUAL(y, 7.f);
        CHECK(instance->prepare({48000, 8, 1}));
        CHECK(instance->process({&in, 1}, {&out, 1}, 1, {}).status == ProcessStatus::ok);
        CHECK(y > 0 && y < 1);
    }
}
TEST(Language, everyNodeHasItsOwnMemory) {
    const std::string text =
        "module t;\n"
        "processor Sum { in audio<1> x; out audio<1> y; param float start = 0.0 id(\"start\");\n"
        " state float total = 0.0; event start { total = start; } sample { total += x; y = total; }"
        " }\n"
        "pub effect E { in audio<1> x; out audio<1> y; param float both = 0.0 id(\"both\");\n"
        " node a = Sum() id(\"a\"); node b = Sum() id(\"b\"); node c = Sum() id(\"c\");\n"
        " publish c.start as only id(\"only\");\n"
        " graph { both -> a.start; both -> b.start; x -> a.x; a.y -> b.x; b.y -> c.x; c.y -> y; }"
        " }\n";
    CHECK(play(text, {1, 1, 1}) == (Out{1, 4, 10}));
    const ParameterEvent events[] = {{1, 0, 10}, {2, 1, 100}};
    CHECK(play(text, {1, 1, 1}, events) == (Out{1, 22, 133}));
}
TEST(Language, resetStartsAgainAndKeepsTheParameters) {
    const auto text = effect("param float g = 1.0 id(\"g\"); state float n = 5.0;"
                             " state BiquadCell f; const PreparedBiquad p ="
                             " PreparedBiquad.lowPass(sampleRate, 1000.0, 1.0);",
                             "n += g; y = n + f.next(p, x);");
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("E");
        CHECK(instance->prepare({48000, 4, 1}));
        const std::vector<float> x(4, 1.f);
        const auto process = [&](std::span<const ParameterEvent> events) {
            Out y(4);
            const float* in = x.data();
            float* out = y.data();
            CHECK(instance->process({&in, 1}, {&out, 1}, 4, events).status == ProcessStatus::ok);
            return y;
        };
        const ParameterEvent two[] = {{0, 0, 2}};
        const auto first = process(two);
        CHECK(process({}) != first);
        CHECK_EQUAL(instance->parameter(0), 2.0);
        instance->reset();
        CHECK_EQUAL(instance->parameter(0), 2.0);
        CHECK(process({}) == first);
    }
}
TEST(Language, names) {
    REFUSED("module t; import cy.fft.Plan; processor P { sample { } }", Code::unknownName,
            "cy.fft");
    REFUSED("module t; import cy.dsp.Reverb; processor P { sample { } }", Code::unknownName,
            "Reverb");
    REFUSED("module t; import cy.dsp.{BiquadCell, BiquadCell}; processor P { sample { } }",
            Code::duplicateName, "BiquadCell");
    REFUSED("module t; import cy.dsp.BiquadCell; processor BiquadCell { sample { } }",
            Code::duplicateName, "BiquadCell");
    REFUSED(effect("state float wrappedSaw = 0.0;", "y = x;"), Code::duplicateName, "wrappedSaw");
    REFUSED(effect("state float a = 0.0;", "float a = x; y = a;"), Code::duplicateName, "a");
    REFUSED(effect("", "if (x > 0.0) { float a = x; } y = a;"), Code::unknownName, "a");
    REFUSED(effect("state Biquad f;", "y = x;"), Code::unknownName, "Biquad");
    REFUSED(effect("state BiquadCell f;", "f.clear(); y = x;"), Code::unknownName, "clear");
    REFUSED(effect("", "f.reset(); y = x;"), Code::unknownName, "f");
    REFUSED(effect("", "y = sin(x);"), Code::unknownName, "sin");
    REFUSED(effect("event g { }", "y = x;"), Code::unknownName, "g");
    REFUSED(effect("const double a = b; const double b = 1.0;", "y = x;"), Code::unknownName, "b");
}
TEST(Language, typesOfValues) {
    REFUSED(effect("", "if (x) { } y = x;"), Code::invalidType, "x");
    REFUSED(effect("", "bool b = 1.0; y = x;"), Code::invalidType, "1.0");
    REFUSED(effect("", "y = true;"), Code::invalidType, "true");
    REFUSED(effect("", "bool b = x > 0.0; y = b * 2.0;"), Code::invalidType, "b * 2.0");
    REFUSED(effect("", "y = x; if (x > 0.0 < true) { }"), Code::invalidType, "x > 0.0");
    REFUSED(effect("state BiquadCell f;", "y = f;"), Code::invalidType, "f");
    REFUSED(effect("state BiquadCell f;", "f = x; y = x;"), Code::invalidTarget, "f");
    REFUSED(effect("state BiquadCell f;", "y = f.reset();"), Code::invalidType, "f.reset()");
    REFUSED(effect("state PreparedBiquad p;", "y = x;"), Code::invalidType, "PreparedBiquad");
    REFUSED(effect("const BiquadCell f = 1.0;", "y = x;"), Code::invalidType, "BiquadCell");
    REFUSED(effect("const PreparedBiquad p = 1.0;", "y = x;"), Code::invalidType, "1.0");
    REFUSED(effect("const double k = 1.0;", "k = 2.0; y = x;"), Code::invalidTarget, "k");
    REFUSED(effect("state float s;", "y = x;"), Code::expected, "s");
    REFUSED(effect("state float s = 0.0;", "s = 1.0 + wrappedSaw(0.0, 0.1); y = x;"),
            Code::precisionLoss, "1.0 + wrappedSaw(0.0, 0.1)");
    REFUSED(test::stereo("if (x > 0.0) { } y = x;"), Code::channelMismatch, "x > 0.0");
}
TEST(Language, argumentsAndMoments) {
    const std::string filter = "state BiquadCell f; const PreparedBiquad p ="
                               " PreparedBiquad.lowPass(sampleRate, 1000.0, 1.0);";
    REFUSED(effect(filter, "y = f.next(x);"), Code::invalidArguments, "f.next(x)");
    REFUSED(effect(filter, "y = f.next(x, p);"), Code::invalidArguments, "x");
    REFUSED(effect(filter + shape, "y = f.next(s, x);"), Code::invalidArguments, "s");
    REFUSED(effect(filter, "double d = x; y = f.next(p, d);"), Code::precisionLoss, "d");
    REFUSED(effect("param float g = 1.0 id(\"g\"); const float k = g;", "y = x;"), Code::wrongRate,
            "g");
    REFUSED(effect("state float n = 0.0; const float k = n;", "y = x;"), Code::wrongRate, "n");
    REFUSED(effect("param float g = 1.0 id(\"g\"); event g { y = 0.0; }", "y = x;"),
            Code::wrongRate, "y");
    REFUSED(
        effect("param float g = 1.0 id(\"g\"); state float n = 0.0; event g { n = x; }", "y = x;"),
        Code::wrongRate, "x");
    REFUSED(effect("", "PreparedBiquad.lowPass(1.0, 1.0, 1.0); y = x;"), Code::wrongRate,
            "PreparedBiquad.lowPass(1.0, 1.0, 1.0)");
    REFUSED(effect("param float g = 1.0 id(\"g\"); event g { } event g { }", "y = x;"),
            Code::invalidBody, "g");
}
TEST(Language, everyPathWritesTheOutput) {
    REFUSED(effect("", "if (x > 0.0) { y = x; }"), Code::outputNotWritten, "y");
    REFUSED(effect("", "if (x > 0.0) { y = x; } else if (x < 0.0) { y = x; }"),
            Code::outputNotWritten, "y");
    REFUSED(effect("", "if (x > 0.0) { y = x; } y += 1.0; y = x;"), Code::outputNotWritten, "y");
    CHECK(play(effect("", "if (x > 0.0) { y = x; } else if (x < 0.0) { y = -x; } else { y = 9.0;"
                          " } y += 1.0;"),
               {1, -2, 0}) == (Out{2, 3, 10}));
}
TEST(Language, onlyASampleBodyHasMemory) {
    const auto graph = [](const std::string& declaration) {
        return "module t;\npub effect E { in audio<1> x; out audio<1> y; param float g = 1.0"
               " id(\"g\"); " +
               declaration + " graph { x -> y; } }\n";
    };
    CHECK(test::valid(graph("")) != nullptr);
    REFUSED(graph("state float n = 0.0;"), Code::invalidBody, "n");
    REFUSED(graph("const float n = 0.0;"), Code::invalidBody, "n");
    REFUSED(graph("event g { }"), Code::invalidBody, "g");
}
TEST(Language, theStateHasStableNames) {
    const auto text = effect("state float a = 0.0 id(\"first-value\"); state bool b = false;"
                             " state double c = 0.0;",
                             "a = x; b = !b; y = float(c);");
    const auto instance = Instance::create(test::valid(text), "E");
    std::string paths;
    for (const auto& value : instance->saveState().values)
        paths += value.path + ' ' + value.format + '\n';
    CHECK_EQUAL(paths, "t/E/first-value float32\nt/E/b bool\nt/E/c float64\n");
}
