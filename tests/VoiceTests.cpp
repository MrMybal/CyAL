#include "Engines.h"
#include "ReferenceVoice.h"
#include <cmath>
#include <limits>
// The reference voice written in CyAL, compared with the one that CyDSP writes in C++. The
// witness is built by the compiler of the host, with its mathematical functions.
using namespace cyal;
namespace {
using Id = cydsp::examples::VoiceParameter;
using Witness = cydsp::examples::ReferenceVoice<float>;
using Patch = cydsp::examples::VoicePatch<float>;
using Signal = std::vector<float>;
struct Event {
    std::uint32_t frame;
    Id id;
    double value;
};
using Notes = std::vector<Event>;
const Notes reference{
    {5, Id::frequency, 220}, {5, Id::gate, 1}, {37, Id::frequency, 330}, {101, Id::gate, 0}};
std::string voiceText() {
    return test::readFile(std::filesystem::path(CYAL_EXAMPLES) / "ReferenceVoice.cyal");
}
const std::vector<test::Engine>& voices() {
    static const auto all = test::engines(voiceText());
    return all;
}
Patch patch(double sampleRate, std::size_t step = 1) {
    cydsp::BiquadCoefficients coefficients;
    CHECK(cydsp::designBiquad(cydsp::BiquadType::lowPass, sampleRate, 2400, 0.9, coefficients) ==
          cydsp::Status::ok);
    Patch result;
    CHECK(result.prepare(sampleRate, {}, coefficients, step) == cydsp::Status::ok);
    return result;
}
template <class F>
void inBlocks(std::uint32_t frames, const std::vector<std::uint32_t>& cuts, F render) {
    std::uint32_t begin = 0;
    for (const auto cut : cuts)
        if (cut > begin && cut < frames) {
            render(begin, cut);
            begin = cut;
        }
    render(begin, frames);
}
std::vector<std::uint32_t> every(std::uint32_t block, std::uint32_t frames) {
    std::vector<std::uint32_t> cuts;
    for (auto at = block; at < frames; at += block)
        cuts.push_back(at);
    return cuts;
}
// Continues a voice for some frames; notes count from the first one.
Signal play(Witness& voice, const Patch& patch, const Notes& notes, std::uint32_t frames,
            const std::vector<std::uint32_t>& cuts = {}) {
    Signal output(frames);
    inBlocks(frames, cuts, [&](std::uint32_t begin, std::uint32_t end) {
        std::vector<cydsp::ParameterEvent> events;
        for (const auto& note : notes)
            if (note.frame >= begin && note.frame < end)
                events.push_back(
                    {static_cast<std::uint32_t>(note.id), note.frame - begin, note.value});
        CHECK(voice.render(patch, events, std::span(output).subspan(begin, end - begin)) ==
              cydsp::Status::ok);
    });
    return output;
}
Signal play(Instance& voice, const Notes& notes, std::uint32_t frames,
            const std::vector<std::uint32_t>& cuts = {}) {
    Signal output(frames);
    const auto frequency = *voice.findParameter("frequency"), gate = *voice.findParameter("gate");
    inBlocks(frames, cuts, [&](std::uint32_t begin, std::uint32_t end) {
        std::vector<ParameterEvent> events;
        for (const auto& note : notes)
            if (note.frame >= begin && note.frame < end)
                events.push_back(
                    {note.frame - begin, note.id == Id::gate ? gate : frequency, note.value});
        float* channel = output.data() + begin;
        CHECK(voice.process({}, {&channel, 1}, end - begin, events) == ProcessResult{});
    });
    return output;
}
std::unique_ptr<Instance> prepared(const test::Engine& engine, double sampleRate = 48000,
                                   std::string_view entry = "ReferenceVoice") {
    auto result = engine.instance(entry);
    CHECK(result->prepare({sampleRate, 1u << 20, 64}));
    return result;
}
double furthest(const Signal& a, const Signal& b) {
    double most = a.size() == b.size() ? 0 : std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        const auto distance = std::abs(static_cast<double>(a[i]) - b[i]);
        most = distance <= most ? most : distance; // Also for NaN.
    }
    return most;
}
bool isHeard(const Signal& signal) {
    return std::any_of(signal.begin(), signal.end(), [](float x) { return std::abs(x) > 0.01f; });
}
// SteppedVoice written in C++ with the primitives of CyDSP: the same steps of 16 frames, which
// neither an event nor the end of a block cuts.
Signal playSteps(const Patch& patch, const Notes& notes, std::uint32_t frames) {
    cydsp::BiquadCell<float> filter;
    cydsp::ExponentialAdsr envelope;
    double phase = 0, frequency = 440, start = 0, slope = 0;
    int elapsed = 0;
    Signal output(frames);
    auto note = notes.begin();
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        for (; note != notes.end() && note->frame == frame; ++note) {
            if (note->id == Id::frequency) {
                frequency = note->value;
            } else if (note->value > 0) {
                if (!envelope.active()) {
                    filter.reset();
                    phase = elapsed = 0;
                }
                envelope.noteOn();
            } else {
                envelope.noteOff();
            }
        }
        if (!envelope.active() && !elapsed)
            continue;
        if (!elapsed) {
            start = envelope.value();
            slope = (envelope.next(patch.envelope) - start) / 16;
        }
        const double level = start + slope * ++elapsed, increment = frequency / patch.sampleRate;
        elapsed %= 16;
        const auto wave = static_cast<float>(cydsp::wrappedSaw(phase, increment));
        phase += increment;
        if (phase >= 1)
            phase -= 1;
        output[frame] = static_cast<float>(0.25 * level * filter.next(patch.filter, wave));
    }
    return output;
}
// Notes that overlap, are played again, and end in silence.
const Notes phrase{{0, Id::frequency, 110},   {0, Id::gate, 1},      {3200, Id::gate, 0},
                   {4000, Id::gate, 1},       {4000, Id::gate, 0.5}, {4801, Id::frequency, 987.7},
                   {9000, Id::gate, 0},       {33000, Id::gate, 1},  {33001, Id::gate, 0},
                   {33001, Id::frequency, 55}};
constexpr std::uint32_t phraseFrames = 40000;
} // namespace
TEST(Voice, theReferenceNote) {
    Witness witness;
    const auto expected = play(witness, patch(48000), reference, 128);
    CHECK(isHeard(expected));
    for (const auto& engine : voices()) {
        // Eight voices mixed by the host: the first one plays, the others stay silent.
        Signal mix(128);
        for (int voice = 0; voice < 8; ++voice) {
            const auto instance = prepared(engine);
            const auto output = play(*instance, voice ? Notes{} : reference, 128);
            CHECK(voice == 0 || output == Signal(128));
            for (std::size_t i = 0; i < mix.size(); ++i)
                mix[i] += output[i];
        }
        CHECK(std::all_of(mix.begin(), mix.begin() + 5, [](float x) { return x == 0; }));
        CHECK_EQUAL(furthest(mix, expected), 0.0);
    }
}
TEST(Voice, phrasesAtSeveralRates) {
    for (const double rate : {44100.0, 48000.0, 96000.0}) {
        Witness witness;
        const auto expected = play(witness, patch(rate), phrase, phraseFrames);
        CHECK(isHeard(expected));
        CHECK(rate > 48000 || expected[32999] == 0); // The release really ends.
        for (const auto& engine : voices())
            CHECK_EQUAL(furthest(play(*prepared(engine, rate), phrase, phraseFrames), expected),
                        0.0);
    }
}
TEST(Voice, theSizeOfBlocksChangesNothing) {
    for (const auto& engine : voices())
        for (const auto* entry : {"ReferenceVoice", "SteppedVoice"}) {
            const auto whole = play(*prepared(engine, 48000, entry), phrase, phraseFrames);
            CHECK(whole == play(*prepared(voices()[0], 48000, entry), phrase, phraseFrames));
            for (const std::uint32_t block : {1u, 16u, 17u, 64u, 512u})
                CHECK(play(*prepared(engine, 48000, entry), phrase, phraseFrames,
                           every(block, phraseFrames)) == whole);
        }
}
TEST(Voice, anotherInstanceContinuesTheRelease) {
    // Notes go on after the change, so that every value of the state is heard.
    const Notes later{{700, Id::gate, 1}, {900, Id::gate, 0}};
    const std::vector<std::uint32_t> cuts{5, 37, 101};
    for (const auto* entry : {"ReferenceVoice", "SteppedVoice"}) {
        const auto whole = prepared(voices()[0], 48000, entry);
        const auto start = play(*whole, reference, 128);
        const auto rest = play(*whole, later, 24000);
        CHECK(isHeard(rest) && rest.back() == 0);
        // From any engine to any other one.
        for (const auto& from : voices())
            for (const auto& to : voices()) {
                const auto first = prepared(from, 48000, entry);
                CHECK(play(*first, reference, 128, cuts) == start);
                const auto state = first->saveState();
                const auto second = prepared(to, 48000, entry);
                CHECK(play(*second, {{0, Id::gate, 1}}, 10) != Signal(10)); // Replaced below.
                CHECK(second->restoreState(state));
                CHECK(second->saveState().values == state.values);
                CHECK(second->parameter(0) == first->parameter(0));
                CHECK(play(*second, later, 24000, {5, 37, 101, 700}) == rest);
            }
    }
}
TEST(Voice, aStateOnlyFitsTheSameVoice) {
    const auto instance = prepared(voices()[0]);
    play(*instance, reference, 128);
    const auto state = instance->saveState();
    std::string paths;
    for (const auto& value : state.values)
        paths += value.path + ' ' + value.format + '\n';
    CHECK_EQUAL(paths,
                "demo.voice/ReferenceVoice/phase float64\n"
                "demo.voice/ReferenceVoice/filter/z1 cydsp.biquad.float32.1\n"
                "demo.voice/ReferenceVoice/filter/z2 cydsp.biquad.float32.1\n"
                "demo.voice/ReferenceVoice/envelope/stage cydsp.exponential-adsr.float64.1\n"
                "demo.voice/ReferenceVoice/envelope/level cydsp.exponential-adsr.float64.1\n");
    CHECK(state.settings.size() == 2 && state.settings[0].id == "frequency" &&
          state.settings[1].id == "gate" && state.buffers.empty());
    CHECK(!prepared(voices()[0], 48000, "SteppedVoice")->restoreState(state));
    // Each refusal leaves the receiver as it was.
    const auto refused = [&](auto change) {
        for (const auto& engine : voices()) {
            const auto receiver = prepared(engine);
            play(*receiver, {{0, Id::gate, 1}}, 7);
            const auto before = receiver->saveState();
            auto wrong = state;
            change(wrong);
            CHECK(!receiver->restoreState(wrong));
            CHECK(receiver->saveState().values == before.values);
        }
    };
    refused([](auto& s) { s.values.pop_back(); });
    refused([](auto& s) { s.values[1].format = "cydsp.biquad.float32.2"; });
    refused([](auto& s) { s.values[0].path = "demo.voice/ReferenceVoice/other"; });
    refused([](auto& s) { s.settings.pop_back(); });
    refused([](auto& s) { s.settings[0].id = "pitch"; });
    refused([](auto& s) { s.settings[0].setting.base.to = 20001; }); // Out of its range.
    refused([](auto& s) { s.settings[0].setting.base.from = std::nan(""); });
    refused([](auto& s) { s.settings[0].setting.modulation.elapsed = 1; }); // Past its end.
    refused([](auto& s) { s.values[3].values = {7}; });                     // No such stage.
    refused([](auto& s) { s.values[3].values = {0.5}; });
    refused([](auto& s) { s.values[4].values = {std::nan("")}; });
}
TEST(Voice, severalVoicesPlayTogether) {
    for (const auto& engine : voices()) {
        const auto shared = patch(48000);
        for (std::uint32_t voice = 0; voice < 8; ++voice) {
            const Notes notes{{voice, Id::frequency, 110.0 * (voice + 1)},
                              {3 * voice, Id::gate, 1},
                              {300 + 11 * voice, Id::gate, 0}};
            Witness witness;
            const auto expected = play(witness, shared, notes, 600);
            CHECK(isHeard(expected));
            CHECK(play(*prepared(engine), notes, 600, every(64, 600)) == expected);
        }
    }
}
TEST(Voice, theEnvelopeInSteps) {
    // CyDSP cuts a step at an event. With events on the steps, both ways are the same.
    const Notes aligned{{16, Id::frequency, 220}, {16, Id::gate, 1},   {1600, Id::frequency, 330},
                        {4800, Id::gate, 0},      {5600, Id::gate, 1}, {5616, Id::gate, 0}};
    const auto shared = patch(48000, 16);
    Witness witness;
    const auto expected = play(witness, shared, aligned, 32000);
    CHECK(isHeard(expected) && expected.back() == 0);
    for (const auto& engine : voices())
        CHECK_EQUAL(
            furthest(play(*prepared(engine, 48000, "SteppedVoice"), aligned, 32000), expected),
            0.0);
}
TEST(Voice, aNoteInsideAStep) {
    for (const double rate : {44100.0, 48000.0, 96000.0}) {
        const auto shared = patch(rate, 16);
        const auto expected = playSteps(shared, phrase, phraseFrames);
        CHECK(isHeard(expected));
        for (const auto& engine : voices())
            CHECK(play(*prepared(engine, rate, "SteppedVoice"), phrase, phraseFrames) == expected);
        // The example of CyDSP cuts the step instead: close, and not the same. See
        // docs/Measurements.fr.md.
        Witness cutting;
        const auto distance = furthest(play(cutting, shared, phrase, phraseFrames), expected);
        CHECK(distance > 0 && distance < 0.02);
    }
}
