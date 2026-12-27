#pragma once
#include "Host.h"
#include <cmath>
#include <limits>
// A host that loads sounds, and replaces them while a program plays.
namespace test {
using Signal = std::vector<float>;
using Given = std::shared_ptr<const cyal::Resource>;
inline Given sound(std::vector<Signal> channels, double key = 60, double rate = 48000) {
    cyal::Resource::Sound s;
    s.channels = std::move(channels);
    s.key = key;
    s.sampleRate = rate;
    auto result = cyal::Resource::sample(std::move(s));
    CHECK(result != nullptr);
    return result;
}
// first, first + step, and so on.
inline Signal ramp(std::size_t count, float first = 1, float step = 1) {
    Signal all;
    for (std::size_t i = 0; i < count; ++i)
        all.push_back(first + step * static_cast<float>(i));
    return all;
}
// The same content. Once nobody reads it, every sample becomes NaN instead of leaving the memory:
// whoever still reads one is heard.
inline Given fragile(const Given& from) {
    struct Copy {
        CyalContent content;
        std::vector<Signal> samples;
        std::vector<std::vector<const float*>> addresses;
        std::vector<CyalSound> sounds;
        std::vector<CyalZone> zones;
    };
    static std::vector<std::unique_ptr<Copy>> forgotten;
    auto copy = std::make_unique<Copy>();
    auto& c = *copy;
    c.content = from->content();
    c.sounds.assign(c.content.sounds, c.content.sounds + c.content.soundCount);
    if (c.content.zones)
        c.zones.assign(c.content.zones, c.content.zones + c.content.zoneCount);
    for (auto& s : c.sounds) {
        auto& all = c.addresses.emplace_back();
        for (std::uint32_t level = 0; level < s.levels; ++level)
            for (std::uint32_t k = 0; k < s.channels; ++k) {
                const auto count =
                    s.cycle ? s.frames : (s.frames + (std::size_t{1} << level) - 1) >> level;
                const auto* first = s.samples[level * s.channels + k];
                c.samples.emplace_back(first, first + count);
                all.push_back(c.samples.back().data());
            }
    }
    for (std::size_t i = 0; i < c.sounds.size(); ++i)
        c.sounds[i].samples = c.addresses[i].data();
    c.content.sounds = c.sounds.data();
    c.content.zones = c.zones.data();
    static double revision = 0;
    c.content.revision = ++revision;
    const std::shared_ptr<const void> owner(copy.release(), [](Copy* old) {
        for (auto& samples : old->samples)
            std::fill(samples.begin(), samples.end(), std::numeric_limits<float>::quiet_NaN());
        forgotten.emplace_back(old);
    });
    auto result = cyal::Resource::share(c.content, owner);
    CHECK(result != nullptr);
    return result;
}
struct Gift {
    std::uint32_t frame = 0;
    std::string id;
    Given content;
};
struct Listening {
    std::vector<Signal> outputs;
    std::vector<cyal::Action> actions;
    // Between two frames, once the contents given before the last one are free: frame by frame.
    std::vector<std::uint32_t> freed;
    [[nodiscard]] const Signal& y() const {
        return outputs[0];
    }
};
// Everything in frame order, by blocks that stop where a content changes.
inline Listening listen(cyal::Instance& instance, std::uint32_t begin, std::uint32_t end,
                        std::uint32_t most, const std::vector<cyal::MidiEvent>& notes,
                        const std::vector<Gift>& gifts, const std::vector<Signal>& inputs = {},
                        const std::vector<cyal::ParameterEvent>& settings = {}) {
    Listening result;
    result.outputs.assign(instance.outputChannels(), Signal(end - begin));
    std::vector<cyal::Action> room(1024);
    std::size_t kept = 0;
    for (auto at = begin; at < end;) {
        auto next = std::min(end, at + most);
        for (const auto& gift : gifts) {
            if (gift.frame == at) {
                const auto index = instance.findResource(gift.id);
                CHECK(index.has_value());
                CHECK_EQUAL(static_cast<int>(instance.give(index.value_or(0), gift.content)), 0);
                kept = instance.collectResources();
            }
            if (gift.frame > at)
                next = std::min(next, gift.frame);
        }
        const auto part = [&](const auto& all) {
            auto own = all;
            std::erase_if(own, [&](const auto& e) { return e.frame < at || e.frame >= next; });
            for (auto& e : own)
                e.frame -= at;
            return own;
        };
        const auto midi = part(notes);
        const auto changes = part(settings);
        std::vector<const float*> in;
        std::vector<float*> out;
        for (const auto& channel : inputs)
            in.push_back(channel.data() + at);
        for (auto& channel : result.outputs)
            out.push_back(channel.data() + (at - begin));
        cyal::ActionList actions{room};
        const auto status = instance.process(in, out, next - at, {changes, midi}, actions);
        CHECK_EQUAL(static_cast<int>(status.status), 0);
        CHECK(!status.nonFiniteOutput);
        for (auto action : actions.all()) {
            action.frame += at;
            action.handled = action.index = 0; // In its block only.
            result.actions.push_back(action);
        }
        at = next;
        if (const auto still = instance.collectResources(); still < kept) {
            result.freed.push_back(at);
            kept = still;
        }
    }
    return result;
}
// The same in every engine and with every size of blocks: the answer of the evaluator, frame by
// frame.
inline Listening listen(const std::string& text, std::uint32_t frames,
                        const std::vector<cyal::MidiEvent>& notes, const std::vector<Gift>& gifts,
                        const std::vector<Signal>& inputs = {},
                        const std::vector<cyal::ParameterEvent>& settings = {}) {
    Listening expected;
    static std::string last; // Compiled once for several contents.
    static std::vector<Engine> compiled;
    if (last != text) {
        compiled = engines(text);
        last = text;
    }
    for (const auto& engine : compiled)
        for (const std::uint32_t block : {1u, 7u, 64u, frames}) {
            const auto instance = engine.instance("E");
            if (!instance)
                continue;
            CHECK(instance->prepare({48000, block, 256}));
            auto result = listen(*instance, 0, frames, block, notes, gifts, inputs, settings);
            if (expected.outputs.empty())
                expected = result;
            CHECK(result.outputs == expected.outputs);
            CHECK(same(result.actions, expected.actions));
        }
    if (expected.outputs.empty())
        expected.outputs.assign(16, Signal(frames));
    return expected;
}
inline std::string shown(const Signal& signal, std::size_t from = 0, std::size_t count = 12) {
    std::string text;
    for (auto i = from; i < std::min(from + count, signal.size()); ++i)
        text += (text.empty() ? "" : " ") + number(signal[i]);
    return text;
}
} // namespace test
