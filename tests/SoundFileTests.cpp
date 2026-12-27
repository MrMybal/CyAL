#include "Contents.h"
#include "SoundFiles.h"
#include <bit>
#include <random>
// The files that cyalc reads for the resources of a program.
using namespace cyal;
using test::shown;
using test::Signal;
namespace {
template <class T> std::string bytes(T value) {
    std::string text(sizeof(T), '\0');
    std::uint64_t bits = 0;
    if constexpr (sizeof(T) == 8)
        bits = std::bit_cast<std::uint64_t>(value);
    else if constexpr (sizeof(T) == 4)
        bits = std::bit_cast<std::uint32_t>(value);
    else
        bits = static_cast<std::uint16_t>(value);
    for (auto& c : text) {
        c = static_cast<char>(bits & 0xFF);
        bits >>= 8;
    }
    return text;
}
std::string chunk(const std::string& name, const std::string& inside) {
    return name + bytes(static_cast<std::uint32_t>(inside.size())) + inside +
           (inside.size() % 2 ? std::string(1, '\0') : "");
}
std::string wave(int tag, int channels, int bits, const std::string& data,
                 const std::string& more = {}) {
    const auto format = bytes<std::uint16_t>(static_cast<std::uint16_t>(tag)) +
                        bytes<std::uint16_t>(static_cast<std::uint16_t>(channels)) +
                        bytes<std::uint32_t>(44100) + bytes<std::uint32_t>(0) +
                        bytes<std::uint16_t>(0) +
                        bytes<std::uint16_t>(static_cast<std::uint16_t>(bits));
    const auto all = "WAVE" + chunk("fmt ", format) + more + chunk("data", data);
    return "RIFF" + bytes(static_cast<std::uint32_t>(all.size())) + all;
}
std::string first(const std::string& file) {
    std::string error;
    const auto sound = files::readWave(file, error);
    return sound ? shown(sound->channels[0]) : error;
}
std::filesystem::path sounds() {
    return std::filesystem::path(CYAL_EXAMPLES) / "sounds";
}
} // namespace
TEST(SoundFiles, wavesOfEachFormat) {
    // 0.5, then -1.
    CHECK_EQUAL(first(wave(1, 1, 8, std::string("\xC0\x00", 2))), "0.5 -1");
    CHECK_EQUAL(first(wave(1, 1, 16, std::string("\x00\x40\x00\x80", 4))), "0.5 -1");
    CHECK_EQUAL(first(wave(1, 1, 24, std::string("\x00\x00\x40\x00\x00\x80", 6))), "0.5 -1");
    CHECK_EQUAL(first(wave(1, 1, 32, bytes(0x40000000u) + bytes(0x80000000u))), "0.5 -1");
    CHECK_EQUAL(first(wave(3, 1, 32, bytes(0.5f) + bytes(-1.f))), "0.5 -1");
    CHECK_EQUAL(first(wave(3, 1, 64, bytes(0.5) + bytes(-1.0))), "0.5 -1");
    // Two channels, the key and the loop, whose end is the last frame that is played.
    const auto sampler =
        chunk("smpl", std::string(12, '\0') + bytes(57u) + bytes(0x80000000u) +
                          std::string(8, '\0') + bytes(1u) + bytes(0u) + std::string(8, '\0') +
                          bytes(1u) + bytes(2u) + std::string(8, '\0'));
    std::string error;
    const auto both = files::readWave(
        wave(3, 2, 32, bytes(1.f) + bytes(2.f) + bytes(3.f) + bytes(4.f) + bytes(5.f) + bytes(6.f),
             sampler),
        error);
    CHECK(both.has_value());
    CHECK_EQUAL(shown(both->channels.at(1)), "2 4 6");
    CHECK_EQUAL(both->key, 57.5);
    CHECK_EQUAL(both->loopStart, 1u);
    CHECK_EQUAL(both->loopEnd, 3u);
    CHECK_EQUAL(both->sampleRate, 44100.0);
    CHECK_EQUAL(first("RIFF"), "this is not a WAV file");
    CHECK_EQUAL(first(wave(1, 1, 16, "")), "this WAV file has no sound");
    CHECK_EQUAL(first(wave(2, 1, 4, "abcd")),
                "this WAV file is compressed; only whole numbers and floats are read");
}
TEST(SoundFiles, anInstrument) {
    std::string error, warning;
    CyalResource wanted{};
    wanted.kind = CYAL_MULTISAMPLE;
    wanted.format = "";
    const auto bell = files::load(wanted, sounds() / "Bell.sfz", error, warning);
    CHECK_EQUAL(error + warning, "");
    CHECK(bell != nullptr);
    const auto& c = bell->content();
    CHECK_EQUAL(c.soundCount, 5u);
    CHECK_EQUAL(c.zoneCount, 7u);
    CHECK(c.zones[0].highKey == 59 && c.zones[2].lowKey == 60);
    CHECK(c.zones[0].key == c.sounds[0].key && c.zones[0].key > 48 && c.zones[0].key < 48.02);
    CHECK(c.zones[0].loopEnd == 9000 && c.zones[0].loopFade == 441);
    CHECK(std::abs(c.zones[0].velocityFadeOut - 40.0 / 127) < 1e-12);
    CHECK(c.zones[1].velocityFadeIn == c.zones[0].velocityFadeOut);
    CHECK(c.zones[4].trigger == CYAL_ON_RELEASE && c.zones[4].releaseDecay == 6);
    CHECK(c.zones[5].turns == 2 && c.zones[5].turn == 1 && c.zones[5].key == 62);
    // What a header gives, the names of the keys, and what is not read.
    const auto read = files::readSfz(
        "<control> default_path=./ // everything below\n<global> volume=-6\n<group> key=c#3 "
        "cutoff=500\n<region> sample=Damper.wav tune=-50 end=99 lovel=64\n<region> "
        "sample=Damper.wav hikey=e3 volume=0 loop_mode=loop_sustain loop_start=10 loop_end=19\n"
        "<region> trigger=first sample=Damper.wav\n<group>\n<region> sample=Damper.wav\n",
        sounds(), error);
    CHECK_EQUAL(error, "");
    CHECK(read && read->zones.size() == 3 && read->sounds.size() == 1);
    const auto& zones = read->zones;
    CHECK(zones[0].lowKey == 49 && zones[0].highKey == 49 && zones[0].key == 49.5);
    CHECK(zones[0].end == 100 && std::abs(zones[0].lowVelocity - 0.5) < 1e-12);
    CHECK(std::abs(zones[0].gain - std::pow(10, -0.3)) < 1e-12 && zones[1].gain == 1);
    CHECK(zones[1].highKey == 52 && zones[1].loopStart == 10 && zones[1].loopEnd == 20);
    CHECK(zones[1].flags == CYAL_LOOP_UNTIL_RELEASE);
    CHECK(zones[2].highKey == 127 && zones[2].key == 60);
    CHECK(read->ignored == (std::vector<std::string>{"cutoff", "trigger=first"}));
    // A loop that is not one, numbers without a sense for this file, a sound that ignores the key.
    const auto odd = files::readSfz("<region> sample=Damper.wav loop_mode=loop_continuous "
                                    "loop_start=50 loop_end=20 end=4294967295\n<region> "
                                    "sample=Damper.wav loop_mode=one_shot loop_end=4294967295",
                                    sounds(), error);
    CHECK(odd && odd->zones.size() == 2 && odd->zones[0].loopEnd == 0 &&
          odd->zones[0].end == odd->sounds[0].channels[0].size() && !odd->zones[1].loopEnd);
    CHECK(odd && odd->ignored == (std::vector<std::string>{"loop_mode=one_shot"}));
    CHECK(odd && Resource::multisample(odd->sounds, odd->zones) != nullptr);
    // Refusals.
    CHECK(!files::readSfz("<region> sample=None.wav", sounds(), error));
    CHECK(error.find("cannot read") != std::string::npos);
    error.clear();
    CHECK(!files::readSfz("<region> sample=Damper.wav lokey=high", sounds(), error));
    CHECK_EQUAL(error, "lokey=high is not a number");
    error.clear();
    CHECK(!files::readSfz("<group> volume=3", sounds(), error));
    CHECK_EQUAL(error, "this SFZ file has no region to play");
}
TEST(SoundFiles, damagedOnesAreOnlyRefused) {
    const auto sound = test::readFile(sounds() / "HighLoud.wav").substr(0, 600);
    const auto map = test::readFile(sounds() / "Bell.sfz");
    std::mt19937 random(3);
    int read = 0;
    for (int i = 0; i < 4000; ++i) {
        auto damaged = i % 8 ? sound : map;
        for (std::uint32_t n = 1 + random() % 4; n--;)
            damaged[random() % (i % 2 ? damaged.size() : 110)] = static_cast<char>(random());
        if (random() % 4 == 0)
            damaged.resize(random() % damaged.size());
        std::string error;
        if (i % 8) {
            auto one = files::readWave(damaged, error);
            CHECK(one.has_value() || !error.empty());
            if (one && one->channels.size() < 64)
                read += Resource::sample(std::move(*one)) != nullptr;
        } else if (auto all = files::readSfz(damaged, sounds(), error)) {
            read += Resource::multisample(std::move(all->sounds), std::move(all->zones)) != nullptr;
        }
    }
    CHECK(read > 500);
}
