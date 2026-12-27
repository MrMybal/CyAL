#include "Contents.h"
#include "SoundFiles.h"
#include <array>
#include <cmath>
#include <map>
// The instruments of the examples: the two programs that the lot 3 of the host has to play.
using namespace cyal;
using test::Gift;
using test::Given;
using test::listen;
using test::off;
using test::on;
using test::Signal;
namespace {
std::string example(const char* name) {
    return test::readFile(std::filesystem::path(CYAL_EXAMPLES) / name);
}
// One entry of a text, under the name that the helpers play.
std::string only(const std::string& text, const std::string& entry) {
    return test::replaced(text, "pub instrument " + entry + " ", "pub instrument E ");
}
MidiEvent with(MidiEvent event, std::uint32_t note) {
    event.note = note;
    return event;
}
// How much of a frequency there is in a part of a signal, around 1 for a sine of level 1.
double amount(const Signal& x, std::size_t from, std::size_t count, double hertz) {
    double re = 0, im = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const double angle = 6.28318530717958647692 * hertz * static_cast<double>(i) / 48000,
                     window = 0.5 - 0.5 * std::cos(6.28318530717958647692 * static_cast<double>(i) /
                                                   static_cast<double>(count));
        re += window * x[from + i] * std::cos(angle);
        im += window * x[from + i] * std::sin(angle);
    }
    return 4 * std::sqrt(re * re + im * im) / static_cast<double>(count);
}
double hertz(double pitch) {
    return 440 * std::pow(2, (pitch - 69) / 12);
}
std::string ends(const std::vector<Action>& actions) {
    std::string text;
    for (const auto& a : actions)
        if (a.kind == CYAL_NOTE_ENDED)
            text += (text.empty() ? "" : ", ") + test::number(a.number) +
                    (a.note == CYAL_NO_NOTE ? "" : "@" + std::to_string(a.note));
    return text;
}
Given bell() {
    CyalResource wanted{};
    wanted.kind = CYAL_MULTISAMPLE;
    wanted.format = "";
    std::string error, warning;
    auto result = files::load(wanted, std::filesystem::path(CYAL_EXAMPLES) / "sounds" / "Bell.sfz",
                              error, warning);
    CHECK_EQUAL(error, "");
    return result;
}
} // namespace
#ifdef CYAL_NATIVE
TEST(Instrument, eachNoteOfASynthesizerHasItsPitch) {
    const auto text = only(example("Synth.cyal"), "Synth");
    // Two notes of the same key, then one of them slides up by three semitones, alone.
    std::vector<MidiEvent> notes{with(on(0, 60), 1), with(on(0, 60), 2), with(on(0, 67), 3)};
    auto bend = with(test::midi(9000, CYAL_NOTE_BEND, 60, 3), 2);
    bend.ramp = 500;
    notes.push_back(bend);
    notes.push_back(with(off(20000, 60), 1));
    const auto result = listen(text, 66000, notes, {});
    const auto at = [&](std::size_t from, double pitch) {
        return amount(result.y(), from, 8000, hertz(pitch));
    };
    CHECK(at(1000, 60) > 0.05 && at(1000, 67) > 0.03 && at(1000, 63) < 0.01);
    CHECK(at(11000, 60) > 0.03 && at(11000, 63) > 0.03 && at(11000, 67) > 0.03);
    // The key of the first one goes up: the two others go on, and each end is said once.
    CHECK(at(58000, 60) < 0.001 && at(58000, 63) > 0.03 && at(58000, 67) > 0.03);
    CHECK_EQUAL(ends(result.actions), "60@1");
    const auto all =
        listen(text, 70000,
               {on(0, 60), on(0, 64), on(10, 67), off(100, 64), off(200, 60), off(300, 67)}, {});
    CHECK_EQUAL(ends(all.actions), "64, 60, 67");
    CHECK_EQUAL(all.y().back(), 0.f);
}
TEST(Instrument, aUnisonIsOneNote) {
    const auto text = only(example("Synth.cyal"), "Synth");
    const auto program = test::valid(text);
    const auto index = Instance::create(program, "E")->findParameter("unison");
    const auto result = listen(text, 60000, {on(1, 69), off(3000, 69)}, {}, {}, {{0, *index, 3}});
    CHECK_EQUAL(ends(result.actions), "69");
    // Its parts are on both sides.
    CHECK(result.outputs[0] != result.outputs[1]);
    const auto single = listen(text, 60000, {on(1, 69), off(3000, 69)}, {});
    CHECK(single.outputs[0] == single.outputs[1]);
}
TEST(Instrument, aLeadTiesItsNotes) {
    const auto text = only(example("Synth.cyal"), "Lead");
    const auto result =
        listen(text, 90000, {on(0, 60), on(20000, 72), off(20100, 60), off(45000, 72)}, {});
    CHECK(amount(result.y(), 8000, 8000, hertz(60)) > 0.02);
    CHECK(amount(result.y(), 32000, 8000, hertz(72)) > 0.02);
    CHECK(amount(result.y(), 32000, 8000, hertz(60)) < 0.002);
    CHECK_EQUAL(ends(result.actions), "60, 72");
}
TEST(Instrument, aSamplerChangesItsSoundsUnderAHeldNote) {
    const auto text = only(example("Sampler.cyal"), "Sampler");
    const auto first = bell();
    // Another instrument, much louder: a click would be heard.
    std::vector<Resource::Sound> sounds(1);
    sounds[0].channels = {Signal(30000, 0.8f)};
    const auto second = Resource::multisample(sounds, {Resource::Zone{}});
    const std::vector<MidiEvent> held{on(100, 57, 0.6), on(300, 72, 0.9), off(9000, 57)};
    auto more = held;
    more.push_back(on(12000, 64, 1));
    const auto alone = listen(text, 60000, held, {{0, "sounds", first}});
    const auto both =
        listen(text, 60000, more, {{0, "sounds", test::fragile(first)}, {5000, "sounds", second}});
    // Not a sample of the held notes changes, up to the first note of the new instrument.
    CHECK(std::equal(alone.y().begin(), alone.y().begin() + 12000, both.y().begin()));
    CHECK_EQUAL(ends(alone.actions), "57");
    CHECK_EQUAL(ends(both.actions), "64, 57");
    CHECK(both.y()[12200] - alone.y()[12200] > 0.5f);
    // Freed with the last note that played it, and not before. The key 72 is still held.
    CHECK(both.freed.empty());
    auto released = more;
    released.push_back(off(20000, 72));
    const auto freed = listen(text, 90000, released,
                              {{0, "sounds", test::fragile(first)}, {5000, "sounds", second}});
    CHECK_EQUAL(ends(freed.actions), "64, 57, 72");
    CHECK_EQUAL(freed.freed.size(), 1u);
    if (!freed.freed.empty())
        CHECK_EQUAL(freed.freed[0], freed.actions.back().frame + 1);
}
TEST(Instrument, theZonesOfASampler) {
    const auto text = only(example("Sampler.cyal"), "Sampler");
    const auto sounds = bell();
    const auto play = [&](double key, double velocity) {
        return listen(text, 12000, {on(0, key, velocity)}, {{0, "sounds", sounds}});
    };
    // Each key has its pitch, from the two recorded notes.
    for (const double key : {41.0, 48.0, 59.0, 60.0, 76.0}) {
        const auto result = play(key, 0.8);
        CHECK(amount(result.y(), 3000, 8000, hertz(key)) > 0.05);
        CHECK(amount(result.y(), 3000, 8000, hertz(key + 5)) < 0.005);
    }
    // A strong note is brighter than a soft one, not only louder.
    const auto soft = play(48, 0.2), loud = play(48, 1);
    const auto bright = [](const test::Listening& l) {
        return amount(l.y(), 0, 2000, hertz(48) * 5) / amount(l.y(), 0, 2000, hertz(48));
    };
    CHECK(bright(loud) > 2 * bright(soft));
}
#endif
