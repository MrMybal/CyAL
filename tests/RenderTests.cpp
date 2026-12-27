#include "Programs.h"
#include "TrimExpected.h"
#include <cmath>
#include <limits>
using namespace cyal;
namespace trim = test::trim;
namespace {
std::vector<std::vector<float>> channels(const trim::Stereo& signal) {
    return {{signal[0].begin(), signal[0].end()}, {signal[1].begin(), signal[1].end()}};
}
const ParameterEvent toOne[] = {{trim::eventFrame, 0, trim::eventValue}};
// The same operations written in C++, with the same rules.
template <class F>
std::vector<std::vector<float>> witness(const std::vector<std::vector<float>>& in, F formula) {
    auto out = in;
    for (auto& channel : out)
        for (auto& sample : channel)
            sample = formula(sample);
    return out;
}
std::vector<std::vector<float>> ramp() {
    std::vector<std::vector<float>> signal(2);
    for (int i = 0; i < 257; ++i) {
        signal[0].push_back(static_cast<float>(i - 128) / 97.f);
        signal[1].push_back(1.f / static_cast<float>(i + 3));
    }
    return signal;
}
} // namespace
TEST(Render, trimInitialGain) {
    const auto result = test::run(test::trimText(), channels(trim::input), {}, 4, "Trim");
    CHECK(result.outputs == channels(trim::initial));
}
TEST(Render, trimGainEvent) {
    const auto result = test::run(test::trimText(), channels(trim::input), toOne, 4, "Trim");
    CHECK(result.outputs == channels(trim::changed));
}
TEST(Render, blockSizeChangesNothing) {
    // With blocks of two, the event is exactly at the start of the second one.
    for (const std::uint32_t block : {1u, 2u, 3u, 4u, 512u}) {
        const auto result =
            test::run(test::trimText(), channels(trim::input), toOne, block, "Trim");
        CHECK(result.outputs == channels(trim::changed));
    }
}
TEST(Render, formulaAndConstantComeFromTheText) {
    auto text = test::replaced(test::trimText(), "x * gain", "x - x * gain * gain + 0.25");
    text = test::replaced(text, "gain = 0.5", "gain = 1.5");
    const auto result = test::run(text, channels(trim::input), {}, 4, "Trim");
    CHECK(result.outputs ==
          witness(channels(trim::input), [](float x) { return x - x * 1.5f * 1.5f + 0.25f; }));
    CHECK_EQUAL(result.outputs[0][0], -1.f);
}
TEST(Render, floatArithmeticIsStrict) {
    const auto in = ramp();
    CHECK(test::run(test::stereo("y = (x + 0.1) * 3.3 - x / 7.0;"), in).outputs ==
          witness(in, [](float x) { return (x + 0.1f) * 3.3f - x / 7.f; }));
    // Written order: no reassociation, no fused operation.
    CHECK(test::run(test::stereo("y = x + 1.0e8 - 1.0e8;"), in).outputs ==
          witness(in, [](float x) { return x + 1.0e8f - 1.0e8f; }));
    CHECK(test::run(test::stereo("y = x * x - 0.3;"), in).outputs == witness(in, [](float x) {
              volatile float square = x * x;
              return square - 0.3f;
          }));
}
TEST(Render, doubleArithmeticIsRoundedOnce) {
    const auto in = ramp();
    CHECK(test::run(test::stereo("double k = 0.1; y = float(x * k + 0.7);"), in).outputs ==
          witness(in, [](float x) { return static_cast<float>(x * 0.1 + 0.7); }));
    // A literal follows the operand next to it, before the declaration: g * 0.1 is a float.
    const auto mixed = test::run(
        test::stereo("double k = g * 0.1; y = float(x * k);", "param float g = 0.7 id(\"g\");"),
        in);
    const double k = 0.7f * 0.1f;
    CHECK(k != 0.7f * 0.1);
    CHECK(mixed.outputs == witness(in, [k](float x) { return static_cast<float>(x * k); }));
}
TEST(Render, localsAndCompoundAssignments) {
    const auto in = ramp();
    CHECK(test::run(test::stereo(
                        "audio<2> a = x * 2.0; float k = 3.0; a += k; a /= 4.0; y = -a; y -= x;"),
                    in)
              .outputs == witness(in, [](float x) { return -((x * 2.f + 3.f) / 4.f) - x; }));
    const auto constant = test::run(test::stereo("y = 0.5;"), in);
    CHECK(constant.outputs == witness(in, [](float) { return 0.5f; }));
}
TEST(Render, channelsStaySeparate) {
    const auto result = test::run("module t; pub effect E { in audio<1> a; in audio<2> b;"
                                  " out audio<2> x; out audio<1> y;"
                                  " sample { float m = a; x = b * m; y = a - 1.0; } }",
                                  {{2.f}, {3.f}, {5.f}});
    CHECK(result.outputs == (std::vector<std::vector<float>>{{6.f}, {10.f}, {1.f}}));
}
TEST(Render, sharedAndPrivateSettings) {
    const std::string text =
        "module t; processor G { in audio<1> x; out audio<1> y; param float g = 0.5 id(\"g\");"
        " sample { y = x * g; } }\n"
        "pub effect E { in audio<1> x; out audio<1> a; out audio<1> b; out audio<1> none;\n"
        " param float both = 3.0 id(\"both\"); node c = G(); node d = G(); node e = G(); node f = "
        "G();\n"
        " publish f.g as f id(\"public\");\n"
        " graph { both -> c.g; both -> d.g; x -> c.x; c.y -> d.x; d.y -> a;"
        " x -> e.x; e.y -> f.x; f.y -> b; } }\n";
    // The published name repeats a node name.
    CHECK(compile(SourceFile("test.cyal", text)).program == nullptr);
    const auto fixed = test::replaced(text, "as f id", "as last id");
    const ParameterEvent events[] = {{1, 0, 2.0}, {1, 1, 4.0}, {2, 1, 8.0}, {2, 1, 1.0}};
    const auto result = test::run(fixed, {{1.f, 1.f, 1.f}}, events);
    CHECK(result.outputs ==
          (std::vector<std::vector<float>>{{9.f, 4.f, 4.f}, {0.25f, 2.f, 0.5f}, {0.f, 0.f, 0.f}}));
}
TEST(Render, valuesAreLimitedToTheRange) {
    const ParameterEvent events[] = {{0, 0, 99.0}, {1, 0, -99.0}, {2, 0, 1.25}};
    const auto result = test::run(test::trimText(), channels(trim::input), events, 4, "Trim");
    CHECK(result.outputs[0] == (std::vector<float>{2.f, 0.f, 1.25f, 1.25f}));
    // Without a range, a float setting still stays a float.
    const ParameterEvent huge[] = {{0, 0, 1.0e300}};
    const auto limited = test::run(test::stereo("y = x * g;", "param float g = 1.0 id(\"g\");"),
                                   {{1.f}, {0.f}}, huge);
    CHECK_EQUAL(limited.outputs[0][0], std::numeric_limits<float>::max());
}
TEST(Render, nonFiniteSamplesAreReported) {
    constexpr auto nan = std::numeric_limits<float>::quiet_NaN();
    const auto bad = test::run(test::trimText(), {{1.f, nan}, {0.f, 0.f}}, {}, 1, "Trim");
    CHECK(bad.result.nonFiniteInput && bad.result.nonFiniteOutput);
    CHECK(std::isnan(bad.outputs[0][1]));
    CHECK_EQUAL(bad.outputs[0][0], 0.5f);
    const auto divided = test::run(test::stereo("y = 1.0 / x;"), {{0.f}, {2.f}});
    CHECK(!divided.result.nonFiniteInput && divided.result.nonFiniteOutput);
    CHECK_EQUAL(divided.outputs[0][0], std::numeric_limits<float>::infinity());
}
TEST(Render, refusedCallsAreExplained) {
    const auto instance = Instance::create(test::valid(test::trimText()), "Trim");
    const auto in = channels(trim::input);
    const auto status = [&](std::span<const ParameterEvent> events, std::uint32_t block = 4) {
        return render(*instance, in, 4, events, block).result.status;
    };
    const ParameterEvent late[] = {{4, 0, 1.0}}, unsorted[] = {{2, 0, 1.0}, {1, 0, 1.0}},
                         unknown[] = {{0, 1, 1.0}}, nan[] = {{0, 0, std::nan("")}};
    CHECK(status(late) == ProcessStatus::eventOutsideBlock);
    CHECK(status(unsorted) == ProcessStatus::unsortedEvents);
    CHECK(status(unknown) == ProcessStatus::unknownParameter);
    CHECK(status(nan) == ProcessStatus::nonFiniteValue);
    CHECK(status({}, 0) == ProcessStatus::notPrepared);
    CHECK(status({}) == ProcessStatus::ok);
    CHECK(Instance::create(test::valid(test::trimText()), "Nothing") == nullptr);
    CHECK(Instance::create(nullptr, "Trim") == nullptr);
}
