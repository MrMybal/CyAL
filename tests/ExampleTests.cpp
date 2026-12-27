#include "Engines.h"
#include <cmath>
#include <random>
#include <tuple>
// The programs of the examples do what they say, on every engine.
using namespace cyal;
namespace {
using Out = std::vector<float>;
using Signals = std::vector<Out>;
std::string example(const char* name) {
    return test::readFile(std::filesystem::path(CYAL_EXAMPLES) / name);
}
Signals noise(std::size_t channels, std::uint32_t frames, float level) {
    std::mt19937 random(7);
    std::uniform_real_distribution<float> any(-level, level);
    Signals x(channels, Out(frames));
    for (auto& channel : x)
        for (auto& v : channel)
            v = any(random);
    return x;
}
std::uint32_t number(const Instance& i, std::string_view id) {
    const auto found = i.findParameter(id);
    CHECK(found.has_value());
    return found.value_or(0);
}
float peak(const Out& x, std::size_t from = 0) {
    float result = 0;
    for (std::size_t i = from; i < x.size(); ++i)
        result = std::max(result, std::abs(x[i]));
    return result;
}
Rendering play(Instance& instance, const Signals& x, const std::vector<ParameterEvent>& events,
               RenderOptions options = {}) {
    auto result =
        renderEvents(instance, x, static_cast<std::uint32_t>(x[0].size()), {events}, options);
    CHECK_EQUAL(static_cast<int>(result.result.status), 0);
    return result;
}
} // namespace

#ifdef CYAL_NATIVE
TEST(Example, aStereoFilterIsTwoMonoFilters) {
    const auto text = example("StereoFilter.cyal");
    const auto x = noise(2, 4000, 1);
    // Modulated by the host, with ramps of both kinds.
    const std::vector<ParameterEvent> events{{0, 0, 400},
                                             {100, 0, 3000, 1200},
                                             {700, 0, 5000, 900, EventKind::modulation},
                                             {900, 1, 4, 64},
                                             {2100, 0, -2500, 1, EventKind::modulation},
                                             {2500, 0, 100},
                                             {2600, 0, 0, 1000, EventKind::modulation}};
    Signals expected;
    for (const auto& engine : test::engines(text)) {
        for (const std::uint32_t block : {1u, 3u, 64u, 441u, 3000u}) {
            const auto stereo = engine.instance("StereoFilter");
            const auto result = play(*stereo, x, events, {block});
            if (expected.empty())
                expected = result.outputs;
            CHECK(result.outputs == expected);
        }
        for (std::size_t c = 0; c < 2; ++c)
            CHECK(play(*engine.instance("MonoFilter"), {x[c]}, events).outputs.at(0) ==
                  expected[c]);
        // The preset taken in the middle of all this.
        const auto stereo = engine.instance("StereoFilter");
        CHECK(number(*stereo, "cutoff") == 0 && number(*stereo, "q") == 1);
        CHECK(stereo->prepare({48000, 4000, 16}));
        const float* in[] = {x[0].data(), x[1].data()};
        Out left(4000), right(4000);
        float* out[] = {left.data(), right.data()};
        CHECK(stereo->process(in, out, 1000, {events.data(), 4}).status == ProcessStatus::ok);
        CHECK_EQUAL(stereo->parameter(0), 3000.0);
        CHECK_EQUAL(stereo->parameter(1), 4.0);
    }
    CHECK(peak(expected[0]) > 0.1f && peak(expected[0]) < 10 && expected[0] != expected[1]);
}
#endif
TEST(Example, aCompressorListensToItselfOrToTheSide) {
    const auto text = example("Compressor.cyal");
    constexpr std::uint32_t frames = 4800;
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("Compressor");
        CHECK(instance->prepare({48000, frames, 8}));
        CHECK_EQUAL(instance->entry().inputPorts, 2u);
        const Out x(frames, 0.5f), loud(frames, 1.f);
        Out left(frames), right(frames), reduction(frames);
        float* out[] = {left.data(), right.data(), reduction.data()};
        const auto run = [&](std::uint32_t state, const float* first, const float* second) {
            const float* in[] = {x.data(), x.data(), first, second};
            const std::uint32_t states[] = {0, state};
            ActionList actions;
            CHECK(instance->process(in, out, frames, BlockEvents{}, actions, {states, {}}) ==
                  ProcessResult{});
        };
        const auto near = [](float a, double b) { return std::abs(a - b) < 1e-3; };
        // Its own level is twice the threshold: 1 - 0.75 * (1 - 0.25 / 0.5).
        run(CYAL_UNCONNECTED, nullptr, nullptr);
        CHECK_EQUAL(reduction[0] > 0, false);
        CHECK(near(left.back(), 0.5 * 0.625) && near(reduction.back(), 0.375));
        // The same instance, once the side has a cable: 1 - 0.75 * (1 - 0.25 / 1).
        run(0, loud.data(), loud.data());
        CHECK(near(left.back(), 0.5 * 0.4375) && near(right.back(), 0.5 * 0.4375));
        // The cable is there and nothing comes: the reduction goes away.
        for (int i = 0; i < 8; ++i)
            run(CYAL_SILENT, nullptr, nullptr);
        CHECK(left.back() == 0.5f && reduction.back() == 0);
    }
}
TEST(Example, twoSecondsOfEchoAtAnyRate) {
    for (const double rate : {44100.0, 192000.0}) {
        const auto two = static_cast<std::uint32_t>(2 * rate);
        Signals x(2, Out(2 * two + 1));
        x[0][0] = 1;
        for (const auto& engine : test::engines(example("Echo.cyal"))) {
            const auto instance = engine.instance("Echo");
            RenderOptions options;
            options.sampleRate = rate;
            const auto y = play(*instance, x, {{0, number(*instance, "time"), 2}}, options).outputs;
            CHECK(y[0][0] == 0.5f && y[0][two] == 0.5f && y[0][2 * two] == 0.25f);
            Out rest = y[0];
            rest[0] = rest[two] = rest[2 * two] = 0;
            CHECK(peak(rest) == 0 && peak(y[1]) == 0);
            CHECK(!instance->tail() && instance->latency() == 0);
            std::uint64_t kept = 0;
            for (const auto& b : instance->saveState().buffers)
                kept += b.values.size();
            CHECK(kept >= 2 * std::uint64_t{two}); // Two channels.
        }
    }
    // The time moves while the sound goes on: the same samples with any blocks.
    const std::vector<ParameterEvent> moves{
        {0, 0, 0.001}, {500, 0, 0.0101}, {900, 0, 0.0005, 700}, {1000, 1, 0.9}, {1200, 3, 1, 300}};
    test::everywhere(example("Echo.cyal"), noise(2, 4000, 1), 4000, {moves}, {}, "Echo");
}
TEST(Example, aLimiterSeesThePeakComing) {
    const auto text = example("Limiter.cyal");
    for (const auto& engine : test::engines(text)) {
        const auto limiter = engine.instance("Limiter"), removed = engine.instance("Removed");
        CHECK(limiter->prepare({48000, 64, 0}) && removed->prepare({48000, 64, 0}));
        CHECK_EQUAL(limiter->latency(), 64u);
        CHECK_EQUAL(removed->latency(), 64u);
        CHECK(limiter->tail() == 0u && removed->tail() == 0u);
        // As long as it does nothing, it only delays, and the graph delays the other branch.
        const auto quiet = noise(2, 5000, 0.89f);
        const auto same = play(*limiter, quiet, {}).outputs;
        for (std::size_t c = 0; c < 2; ++c)
            CHECK(peak({same[c].begin(), same[c].begin() + 64}) == 0 &&
                  std::equal(same[c].begin() + 64, same[c].end(), quiet[c].begin()));
        const auto nothing = play(*removed, quiet, {}).outputs;
        CHECK(peak(nothing[0]) == 0 && peak(nothing[1]) == 0);
        // Nothing goes over the ceiling, whatever comes in, and quiet parts come back.
        auto hard = noise(2, 20000, 8);
        for (std::size_t i = 9000; i < 20000; ++i)
            hard[0][i] = hard[1][i] = i == 9500 ? 50.f : 0.1f;
        const auto held = play(*limiter, hard, {{4000, 0, 0.5}}).outputs;
        CHECK(peak({held[0].begin(), held[0].begin() + 4000}) <= 0.9f * 1.000001f);
        CHECK(peak(held[0], 4200) <= 0.5f * 1.000001f && peak(held[1], 4200) <= 0.5f * 1.000001f);
        CHECK(peak(held[0]) > 0.6f && std::abs(held[0].back() - 0.1f) < 0.002f);
        CHECK(peak(play(*removed, hard, {}).outputs[0]) > 1);
    }
}
TEST(Example, aDriveFromALibrary) {
    const auto x = noise(2, 3000, 2);
    const auto text = example("Studio.cyal");
    const auto result = test::everywhere(text, x, 3000, {}, {}, "SmoothDrive").outputs;
    for (std::size_t c = 0; c < 2; ++c)
        for (std::size_t i = 0; i < 3000; ++i)
            CHECK(std::abs(result[c][i] - std::tanh(x[c][i])) < 1e-6f);
    // 12 dB, a fifth of a second later.
    const std::vector<ParameterEvent> events{{0, 0, 12}, {0, 1, -6}};
    const auto instance = test::engines(text).back().instance("SmoothDrive");
    const auto loud = play(*instance, noise(2, 9600, 0.5f), events).outputs;
    const auto dry = noise(2, 9600, 0.5f);
    for (std::size_t i = 9000; i < 9600; ++i)
        CHECK(std::abs(loud[1][i] - std::tanh(dry[1][i] * 3.9810717f) * 0.5011872f) < 1e-6f);
}
TEST(Example, aChorusReadsOneDelaySeveralTimes) {
    const auto text = example("Chorus.cyal");
    const auto x = noise(2, 4000, 1);
    // Without any movement, all the voices are the same one: an echo of 12 ms, 576 frames.
    const std::vector<ParameterEvent> still{{0, 2, 0}, {0, 0, 4}};
    std::vector<Out> before;
    for (const auto& engine : test::engines(text)) {
        const auto instance = engine.instance("Chorus");
        const Signals silence(2, Out(9600));
        play(*instance, silence, still);
        const auto y = play(*instance, x, {}).outputs;
        for (std::size_t c = 0; c < 2; ++c)
            for (std::size_t i = 0; i < 4000; ++i)
                CHECK(std::abs(y[c][i] - 0.5f * (x[c][i] + (i < 576 ? 0 : x[c][i - 576]))) < 1e-5f);
    }
    // One moving voice, against the same calculation in double.
    const std::uint32_t frames = 24000;
    Signals sine(2, Out(frames));
    for (std::uint32_t i = 0; i < frames; ++i)
        sine[0][i] = static_cast<float>(std::sin(0.05 * i));
    const std::vector<ParameterEvent> events{{0, 0, 1}, {0, 1, 5}, {0, 3, 1}};
    const auto y = test::everywhere(text, sine, frames, {events, {}, {}, {}}, {}, "Chorus").outputs;
    constexpr double turn = 6.283185307179586;
    for (std::uint32_t i = 5000; i < frames; ++i) {
        const double age =
            (0.012 + 0.004 * (0.5 + 0.5 * std::sin(turn * 5.0 * i / 48000.0))) * 48000.0;
        CHECK(std::abs(y[0][i] - std::sin(0.05 * (i - age))) < 1e-3); // Straight interpolation.
        CHECK(y[1][i] == 0);
    }
}
TEST(Example, aReverbLosesSixtyDecibelsInItsTime) {
    const auto text = example("Reverb.cyal");
    for (const double rate : {44100.0, 96000.0}) {
        // A short noise, then silence. Half a second of decay, without damping, wet only.
        const auto frames = static_cast<std::uint32_t>(rate * 0.8);
        auto x = noise(2, frames, 1);
        const auto stop = static_cast<std::uint32_t>(rate * 0.1);
        for (auto& channel : x)
            std::fill(channel.begin() + stop, channel.end(), 0.f);
        const std::vector<ParameterEvent> events{{0, 0, 0.5}, {0, 1, 0}, {0, 2, 1}};
        RenderOptions options;
        options.sampleRate = rate;
        const auto y =
            test::everywhere(text, x, frames, {events, {}, {}, {}}, options, "Reverb").outputs;
        const auto level = [&](double from) {
            double sum = 0;
            const auto start = static_cast<std::size_t>(from * rate);
            for (std::size_t i = start; i < start + static_cast<std::size_t>(rate * 0.1); ++i)
                sum += y[0][i] * y[0][i] + y[1][i] * y[1][i];
            return 10 * std::log10(sum);
        };
        const auto lost = level(0.15) - level(0.65); // Half a second apart.
        CHECK(lost > 57 && lost < 63);
    }
}
TEST(Example, aSequencerFollowsTheSong) {
    const auto text = example("Sequencer.cyal");
    // 120 beats per minute: a step lasts 6000 frames at 48 kHz.
    const std::vector<SongPosition> whole{{100, CYAL_PLAYING, 0, 0, 4, 120, 0},
                                          {20000, 0, 0, 0, 4, 120, 0}};
    const std::vector<MidiEvent> keys{{50, 0, CYAL_NOTE_ON, 1, 0, CYAL_NO_NOTE, 36, 1}};
    const auto told = [&](const std::vector<ParameterEvent>& events, std::uint32_t frames) {
        std::vector<std::tuple<std::uint32_t, std::uint32_t, double>> all;
        const std::span<const SongPosition> song(whole.data(), frames > 20000 ? 2u : 1u);
        for (const auto& a :
             test::everywhere(text, {}, frames, {events, keys, {}, song}, {}, "Sequencer").actions)
            if (a.kind != CYAL_END_NOTES) // Told by the instance when the song stops.
                all.emplace_back(a.frame, a.kind, a.number);
        return all;
    };
    using Notes = std::vector<std::tuple<std::uint32_t, std::uint32_t, double>>;
    constexpr std::uint32_t on = CYAL_NOTE_ON, off = CYAL_NOTE_OFF;
    CHECK(told({}, 30000) == (Notes{{100, on, 36},
                                    {3100, off, 36},
                                    {6100, on, 36},
                                    {9100, off, 36},
                                    {12100, on, 48},
                                    {15100, off, 48},
                                    {18100, on, 36},
                                    {20000, off, 36}})); // The song stops.
    // Two steps only, twice as long as they can be.
    CHECK(
        told({{0, 0, 2}, {0, 3, 1}}, 14000) ==
        (Notes{{100, on, 36}, {6100, off, 36}, {6100, on, 36}, {12100, off, 36}, {12100, on, 36}}));
    // The same seed gives the same silences.
    const std::vector<ParameterEvent> some{{0, 1, 7}, {0, 2, 0.5}};
    const auto first = told(some, 20000);
    CHECK(first == told(some, 20000));
    CHECK(told({{0, 2, 0}}, 20000).empty());
}
