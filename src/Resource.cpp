#include "cyal/Resource.h"
#include "../support/Elementary.h"
#include "runtime/Runtime.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <complex>
namespace cyal {
namespace {
using Channels = std::vector<std::vector<float>>;
constexpr double pi = 3.14159265358979323846;
// --- Half of the frames, without what would fold back ---
// A windowed sine that keeps 0.45 of the new rate. Symmetric: the sound stays in place.
constexpr std::int32_t reach = 24;
std::array<double, reach + 1> halfFilter() {
    std::array<double, reach + 1> result{};
    constexpr double cut = 0.225; // Of the rate before.
    double sum = 0;
    for (std::int32_t i = 0; i <= reach; ++i) {
        const double x = 2 * pi * cut * i, turn = pi * i / (reach + 1);
        // Blackman's window.
        const double window = 0.42 + 0.5 * math::cos(turn) + 0.08 * math::cos(2 * turn);
        result[static_cast<std::size_t>(i)] = window * (i ? 2 * cut * math::sin(x) / x : 2 * cut);
        sum += (i ? 2 : 1) * result[static_cast<std::size_t>(i)];
    }
    for (auto& x : result) // A constant stays as it is.
        x /= sum;
    return result;
}
std::vector<float> half(const std::vector<float>& from) {
    static const auto filter = halfFilter();
    const auto size = static_cast<std::int64_t>(from.size());
    std::vector<float> to(from.size() / 2 + from.size() % 2);
    for (std::size_t i = 0; i < to.size(); ++i) {
        const auto at = static_cast<std::int64_t>(2 * i);
        const auto tap = [&](std::int64_t k) {
            return k >= 0 && k < size ? static_cast<double>(from[static_cast<std::size_t>(k)]) : 0;
        };
        double sum = filter[0] * tap(at);
        for (std::int32_t k = 1; k <= reach; ++k)
            sum += filter[static_cast<std::size_t>(k)] * (tap(at - k) + tap(at + k));
        to[i] = static_cast<float>(sum);
    }
    return to;
}
// --- Waves with fewer harmonics ---
using Number = std::complex<double>;
// Of one wave, in both directions. Fast when its length is a power of two.
class Spectrum {
  public:
    explicit Spectrum(std::uint32_t size) : turns_(size) {
        for (std::uint32_t i = 0; i < size; ++i) {
            const double angle = 2 * pi * i / size;
            turns_[i] = {math::cos(angle), math::sin(angle)};
        }
    }
    void run(std::vector<Number>& all, bool back) const {
        const auto n = turns_.size();
        const auto turn = [&](std::size_t i) { return back ? turns_[i] : std::conj(turns_[i]); };
        if (!std::has_single_bit(n)) {
            std::vector<Number> result(n);
            for (std::size_t k = 0; k < n; ++k)
                for (std::size_t i = 0; i < n; ++i)
                    result[k] += all[i] * turn(k * i % n);
            all = std::move(result);
            return;
        }
        for (std::size_t i = 1, j = 0; i < n; ++i) { // In the order of the bits read backwards.
            auto bit = n >> 1;
            for (; j & bit; bit >>= 1)
                j ^= bit;
            j ^= bit;
            if (i < j)
                std::swap(all[i], all[j]);
        }
        for (std::size_t length = 2; length <= n; length *= 2)
            for (std::size_t start = 0; start < n; start += length)
                for (std::size_t i = 0; i < length / 2; ++i) {
                    const auto a = all[start + i],
                               b = all[start + i + length / 2] * turn(i * (n / length));
                    all[start + i] = a + b;
                    all[start + i + length / 2] = a - b;
                }
    }

  private:
    std::vector<Number> turns_;
};
// The levels after the first one, each with half of the harmonics of the one before.
std::vector<std::vector<float>> withFewerHarmonics(const std::vector<float>& waves,
                                                   std::uint32_t cycle, const Spectrum& spectrum) {
    std::vector<std::vector<float>> levels;
    for (auto most = cycle / 4; most; most /= 2)
        levels.emplace_back(waves.size());
    std::vector<Number> whole(cycle), part;
    for (std::size_t start = 0; start < waves.size(); start += cycle) {
        for (std::uint32_t i = 0; i < cycle; ++i)
            whole[i] = static_cast<double>(waves[start + i]);
        spectrum.run(whole, false);
        auto most = cycle / 4;
        for (auto& level : levels) {
            part = whole;
            for (auto k = most + 1; k < cycle - most; ++k)
                part[k] = 0;
            spectrum.run(part, true);
            for (std::uint32_t i = 0; i < cycle; ++i)
                level[start + i] = static_cast<float>(part[i].real() / cycle);
            most /= 2;
        }
    }
    return levels;
}
bool alike(const Channels& channels) {
    return !channels.empty() && std::all_of(channels.begin(), channels.end(), [&](const auto& c) {
        return !c.empty() && c.size() == channels[0].size() &&
               c.size() <= static_cast<std::size_t>(runtime::maximumFrames);
    });
}
std::uint32_t countOf(const auto& items) {
    return static_cast<std::uint32_t>(items.size());
}
// From here on, so that a number chosen by a host is never taken.
std::atomic<std::uint64_t> nextRevision{(std::uint64_t{1} << 52) + 1};
} // namespace
struct Resource::Data {
    CyalContent content{};
    std::vector<std::vector<std::vector<float>>> samples; // By sound: by level, then by channel.
    std::vector<std::vector<const float*>> addresses;     // The same order.
    std::vector<CyalSound> sounds;
    std::vector<CyalZone> zones;
    std::string format;
    std::shared_ptr<const void> owner;
    // Adds a sound that has its first level.
    CyalSound& add(Channels channels) {
        auto& sound = sounds.emplace_back();
        sound.channels = countOf(channels);
        sound.frames = countOf(channels[0]);
        sound.levels = 1;
        samples.push_back(std::move(channels));
        return sound;
    }
    void add(Resource::Sound from) {
        auto& sound = add(std::move(from.channels));
        sound.sampleRate = from.sampleRate;
        sound.key = from.key;
        sound.loopStart = from.loopStart;
        sound.loopEnd = from.loopEnd;
        sound.loopFade = from.loopFade;
        sound.flags = from.loopUntilRelease ? CYAL_LOOP_UNTIL_RELEASE : 0;
        auto& all = samples.back();
        // Seven octaves above its own key, or until there is hardly anything left.
        for (auto frames = sound.frames; frames > 64 && sound.levels < 8; ++sound.levels) {
            for (std::uint32_t c = 0; c < sound.channels; ++c)
                all.push_back(half(all[(sound.levels - 1) * sound.channels + c]));
            frames = countOf(all.back());
        }
    }
};
Resource::Resource(std::unique_ptr<Data> data) noexcept : data_(std::move(data)) {}
Resource::~Resource() = default;
const CyalContent& Resource::content() const noexcept {
    return data_->content;
}
bool Resource::suits(const CyalResource& wanted) const noexcept {
    return runtime::suits(wanted, data_->content);
}
std::shared_ptr<const Resource> Resource::make(std::unique_ptr<Data> data, ResourceKind kind,
                                               double revision) {
    auto& d = *data;
    for (std::size_t i = 0; i < d.sounds.size(); ++i) {
        auto& addresses = d.addresses.emplace_back();
        for (const auto& samples : d.samples[i])
            addresses.push_back(samples.data());
        d.sounds[i].samples = addresses.data();
    }
    // The addresses of the lists do not move: only their owner did.
    d.content = {sizeof(CyalContent),
                 static_cast<std::uint32_t>(kind),
                 revision != 0 ? revision : static_cast<double>(nextRevision++),
                 d.sounds.data(),
                 d.zones.empty() ? nullptr : d.zones.data(),
                 countOf(d.sounds),
                 sizeof(CyalSound),
                 countOf(d.zones),
                 sizeof(CyalZone),
                 d.format.empty() ? nullptr : d.format.c_str()};
    return runtime::makesSense(d.content)
               ? std::shared_ptr<const Resource>(new Resource(std::move(data)))
               : nullptr;
}
std::shared_ptr<const Resource> Resource::sample(Sound sound, double revision) {
    if (!alike(sound.channels))
        return nullptr;
    auto data = std::make_unique<Data>();
    data->add(std::move(sound));
    return make(std::move(data), ResourceKind::sample, revision);
}
std::shared_ptr<const Resource> Resource::impulse(std::vector<std::vector<float>> channels,
                                                  double sampleRate, double revision) {
    if (!alike(channels))
        return nullptr;
    auto data = std::make_unique<Data>();
    data->add(std::move(channels)).sampleRate = sampleRate;
    return make(std::move(data), ResourceKind::impulse, revision);
}
std::shared_ptr<const Resource> Resource::multisample(std::vector<Sound> sounds,
                                                      std::vector<Zone> zones, double revision) {
    auto data = std::make_unique<Data>();
    data->sounds.reserve(sounds.size());
    for (auto& sound : sounds) {
        if (!alike(sound.channels))
            return nullptr;
        data->add(std::move(sound));
    }
    for (auto& zone : zones) {
        if (!zone.end && zone.sound < data->sounds.size())
            zone.end = data->sounds[zone.sound].frames;
        data->zones.push_back(zone);
    }
    return make(std::move(data), ResourceKind::multisample, revision);
}
std::shared_ptr<const Resource> Resource::wavetable(std::vector<std::vector<float>> channels,
                                                    std::uint32_t cycle, double revision) {
    if (!alike(channels) || cycle < 2 || cycle > 65536 || channels[0].size() % cycle)
        return nullptr;
    auto data = std::make_unique<Data>();
    auto& sound = data->add(std::move(channels));
    sound.sampleRate = 48000; // Without a meaning here.
    sound.cycle = cycle;
    auto& all = data->samples.back();
    const Spectrum spectrum(cycle);
    std::vector<std::vector<std::vector<float>>> levels;
    for (const auto& channel : all)
        levels.push_back(withFewerHarmonics(channel, cycle, spectrum));
    for (std::size_t level = 0; level < levels[0].size(); ++level, ++sound.levels)
        for (auto& channel : levels)
            all.push_back(std::move(channel[level]));
    return make(std::move(data), ResourceKind::wavetable, revision);
}
std::shared_ptr<const Resource> Resource::model(ResourceKind kind,
                                                std::vector<std::vector<float>> rows,
                                                std::string format, double revision) {
    if (!alike(rows) || (kind != ResourceKind::neural && kind != ResourceKind::soundModel))
        return nullptr;
    auto data = std::make_unique<Data>();
    data->add(std::move(rows));
    data->format = std::move(format);
    return make(std::move(data), kind, revision);
}
std::shared_ptr<const Resource> Resource::share(const CyalContent& content,
                                                std::shared_ptr<const void> owner) {
    if (content.size < sizeof(CyalContent) || !runtime::makesSense(content))
        return nullptr;
    auto data = std::make_unique<Data>();
    data->content = content;
    data->owner = std::move(owner);
    return std::shared_ptr<const Resource>(new Resource(std::move(data)));
}
} // namespace cyal
