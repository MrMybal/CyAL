#pragma once
#include "../../support/Elementary.h"
#include "runtime/Runtime.h"
#include <bit>
#include <cstdint>
#include <limits>
#include <type_traits>
// What a program reads of its resources, and the players of cy.sample. The contents belong to the
// host: nothing is written there, and nothing is read outside of them, whatever the position asked.
namespace cyal::sounds {
using runtime::Resource;
using runtime::whole;
inline const Resource& resourceAt(const void* resource) noexcept {
    return *static_cast<const Resource*>(resource);
}
inline const CyalContent* contentAt(const Resource& r, std::uint32_t place) noexcept {
    return place ? r.contents[place - 1] : nullptr;
}
// The channel to read for one that the program hears.
inline std::uint32_t heard(double channel, std::uint32_t channels) noexcept {
    const auto asked = static_cast<std::uint32_t>(channel);
    return asked < channels ? asked : channels - 1;
}
// Through four samples, between b (t = 0) and c (t = 1): the curve of Catmull and Rom, as in CyDSP.
inline double curve(double a, double b, double c, double d, double t) noexcept {
    return b + 0.5 * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
}
// --- Direct reading ---
// On the way from one content to the other. work: gives the value of a content.
template <class F> double changing(const Resource& r, F work) noexcept {
    const auto* now = contentAt(r, r.present);
    const double value = now ? work(*now) : 0;
    if (!r.length)
        return value;
    const auto* before = contentAt(r, r.before);
    const double part = static_cast<double>(r.elapsed) / r.length;
    return (before ? work(*before) : 0) * (1 - part) + value * part;
}
// Silence around the sound.
inline float read(const void* resource, double position, double channel) noexcept {
    return static_cast<float>(changing(resourceAt(resource), [&](const CyalContent& content) {
        const auto& sound = *content.sounds;
        if (!(position > -2 && position < static_cast<double>(sound.frames) + 1))
            return 0.0;
        const auto* samples = sound.samples[heard(channel, sound.channels)];
        const double before = whole(position);
        const auto first = static_cast<std::int32_t>(before);
        const auto tap = [&](std::int32_t i) {
            return i >= 0 && static_cast<std::uint32_t>(i) < sound.frames
                       ? static_cast<double>(samples[i])
                       : 0.0;
        };
        return curve(tap(first - 1), tap(first), tap(first + 1), tap(first + 2), position - before);
    }));
}
// phase: in turns. wave: between two waves, both are mixed. step: turns in one frame, whatever its
// sign, for which no harmonic folds back.
inline float wave(const void* resource, double phase, double wave, double step,
                  double channel) noexcept {
    return static_cast<float>(changing(resourceAt(resource), [&](const CyalContent& content) {
        const auto& sound = *content.sounds;
        if (!runtime::isFinite(phase))
            return 0.0;
        double turn = phase - whole(phase);
        if (turn >= 1) // Just below zero, rounded.
            turn = 0;
        const std::uint32_t cycle = sound.cycle, last = sound.frames / cycle - 1;
        const double place = !(wave > 0) ? 0 : wave < last ? wave : last;
        const auto first = static_cast<std::uint32_t>(place);
        // Below half of a level, only the next ones are pure at this step: the mix is complete
        // when the step doubles.
        const double ratio = math::absolute(step) * cycle / 0.9;
        std::uint32_t level = 0;
        double fade = 0;
        if (ratio > 0.5) {
            const auto bits = std::bit_cast<std::uint64_t>(ratio);
            level = static_cast<std::uint32_t>((bits >> 52 & 0x7FF) - 1022);
            fade = std::bit_cast<double>((bits & 0xFFFFFFFFFFFFFu) | 0x3FF0000000000000u) - 1;
            if (level >= sound.levels - 1) {
                level = sound.levels - 1;
                fade = 0;
            }
        }
        const double at = turn * cycle;
        const auto i = static_cast<std::uint32_t>(at);
        const auto next = i + 1 < cycle ? i + 1 : 0;
        const auto one = [&](std::uint32_t of, std::uint32_t number) {
            const auto* samples =
                sound.samples[of * sound.channels + heard(channel, sound.channels)] +
                std::uint64_t{number} * cycle;
            const double a = static_cast<double>(samples[i]);
            return a + (static_cast<double>(samples[next]) - a) * (at - i);
        };
        const auto both = [&](std::uint32_t of) {
            const double a = one(of, first);
            return place > first ? a + (one(of, first + 1) - a) * (place - first) : a;
        };
        const double value = both(level);
        return fade > 0 ? value + (both(level + 1) - value) * fade : value;
    }));
}
// A number of a model, inside of its rows.
inline float number(const void* resource, std::int32_t row, std::int32_t place) noexcept {
    const auto& r = resourceAt(resource);
    const auto* content = contentAt(r, r.present);
    if (!content)
        return 0;
    const auto& s = *content->sounds;
    return s.samples[runtime::placeOf(row, s.channels)][runtime::placeOf(place, s.frames)];
}
// --- Values ---
enum class About : std::uint32_t {
    loaded,
    frames, // Of a wave, for a wavetable.
    channels,
    sampleRate,
    key,
    loopStart,
    loopEnd,
    waves,
    zones
};
// Of the present content. Without one, numbers that a program can divide by.
inline double about(const void* resource, About what) noexcept {
    const auto& r = resourceAt(resource);
    const auto* content = contentAt(r, r.present);
    if (!content)
        return what == About::sampleRate ? r.rate : what == About::key ? 60 : 0;
    const auto& sound = *content->sounds;
    switch (what) {
    case About::loaded:
        return 1;
    case About::frames:
        return sound.cycle ? sound.cycle : sound.frames;
    case About::channels:
        return sound.channels;
    case About::sampleRate:
        return sound.sampleRate;
    case About::key:
        return sound.key;
    case About::loopStart:
        return sound.loopStart;
    case About::loopEnd:
        return sound.loopEnd;
    case About::waves:
        return sound.cycle ? sound.frames / sound.cycle : 0;
    case About::zones:
        return content->zoneCount;
    }
    return 0;
}
// --- Players ---
// How a lane plays its sound: found in the content once, then read from here.
struct Region {
    const float* const* samples; // Of its channel; the next level is `channels` further.
    double key, rate;
    std::uint32_t channels, levels, frames, end, endFade, loopStart, loopEnd, loopFade, flags;
};
struct Lane {
    // Saved, by name of the content and not by address.
    double revision, position, gain;
    std::uint32_t zone;    // From 1; the only one of a sample. 0: silent.
    std::uint32_t left;    // Frames of a lane that fades out, or 0.
    std::uint32_t looping; // 1: goes back at the end of the loop. 2: did it already.
    // Found again when they are needed.
    std::uint32_t content; // Place of the content in the resource, from 1.
    std::uint32_t level;
    double pitch, step; // Frames of the sound for one frame, at this pitch.
    Region region;
};
// Sounds of a player at once, with those that fade out.
inline constexpr std::uint32_t sampleLanes = 2, zoneLanes = 8;
template <std::uint32_t N> struct Player {
    static constexpr std::uint32_t lanes = N;
    double revision; // Of the content of the last start.
    double key, velocity;
    double held; // Frames since then.
    std::uint32_t group, mutedBy, turn;
    std::uint32_t pressed; // Not released yet.
    Lane lane[N];
};
inline constexpr double fadeSeconds = 0.005; // Of a sound that stops, or that starts again.
inline std::uint32_t fadeFrames(const Resource& r) noexcept {
    return static_cast<std::uint32_t>(
        runtime::limit(whole(fadeSeconds * r.rate + 0.5), 1, runtime::maximumFrames));
}
// Finds the content of a lane, and its zone. False when there is nothing to play any more: the
// content of a restored state that the host did not give is replaced by the present one.
inline bool find(Lane& l, const Resource& r, double channel) noexcept {
    if (l.content && r.contents[l.content - 1] && r.contents[l.content - 1]->revision == l.revision)
        return true;
    l.content = runtime::placeOf(r, l.revision);
    if (!l.content)
        l.content = r.present;
    const auto* content = contentAt(r, l.content);
    if (!content || l.zone > (content->zoneCount ? content->zoneCount : 1))
        return false;
    l.revision = content->revision;
    l.pitch = std::numeric_limits<double>::quiet_NaN();
    auto& g = l.region;
    const auto from = [&](const CyalSound& s) {
        g.samples = s.samples + heard(channel, s.channels);
        g.rate = s.sampleRate;
        g.channels = s.channels;
        g.levels = s.levels;
        g.frames = s.frames;
    };
    const auto loop = [&](const auto& of) {
        g.key = of.key;
        g.loopStart = of.loopStart;
        g.loopEnd = of.loopEnd;
        g.loopFade = of.loopFade;
        g.flags = of.flags;
    };
    if (content->kind == CYAL_MULTISAMPLE) {
        const auto& zone = runtime::zoneOf(*content, l.zone - 1);
        from(runtime::soundOf(*content, zone.sound));
        loop(zone);
        g.end = zone.end;
        g.endFade = zone.endFade;
    } else {
        from(*content->sounds);
        loop(*content->sounds);
        g.end = g.frames;
        g.endFade = 0;
    }
    if (!g.loopEnd)
        l.looping = 0;
    return true;
}
// Above this ratio, the next level is read: the last half octave of the sound may then fold back,
// above what most recordings contain, and the low notes keep their treble.
inline constexpr double levelRatio = 1.5;
inline void tune(Lane& l, const Resource& r, double pitch) noexcept {
    l.pitch = pitch;
    const auto& g = l.region;
    const double step =
        math::exp((pitch - g.key) * 0.057762265046662105) * g.rate / r.rate; // ln 2 / 12
    l.step = !(step > 0) ? 0 : step < 4096 ? step : 4096;
    l.level = 0;
    for (double scale = levelRatio; l.step > scale && l.level + 1 < g.levels; scale *= 2)
        ++l.level;
}
// One level of the sound at a position. looping: as in a lane, what comes after the end of the loop
// is its start, then what comes before its start is its end.
inline double sample(const Region& g, std::uint32_t level, double position,
                     std::uint32_t looping) noexcept {
    const auto* samples = g.samples[level * g.channels];
    const auto scale = static_cast<double>(1u << level);
    const double at = position / scale; // Exact: a power of two.
    const double before = whole(at);
    const auto first = static_cast<std::int32_t>(before);
    const auto frames =
        static_cast<std::uint32_t>((g.frames + (std::uint64_t{1} << level) - 1) >> level);
    const auto known = [&](std::int32_t i) {
        return i >= 0 && static_cast<std::uint32_t>(i) < frames ? static_cast<double>(samples[i])
                                                                : 0.0;
    };
    const double t = at - before;
    // With a crossfade, the end of the loop is already what comes before its start.
    const double from = looping == 2 && !g.loopFade ? g.loopStart : g.loopStart ? -4096.0 : 0.0;
    if (!looping || ((before - 1) * scale >= from && (before + 2) * scale < g.loopEnd))
        return curve(known(first - 1), known(first), known(first + 1), known(first + 2), t);
    const double length = g.loopEnd - g.loopStart;
    const auto around = [&](std::int32_t i) {
        double where = i * scale;
        if (where < g.loopEnd && where >= from)
            return known(i);
        where = (where - length * whole((where - g.loopStart) / length)) / scale;
        const double floor = whole(where);
        const auto place = static_cast<std::int32_t>(floor);
        const double value = known(place);
        return where > floor ? value + (known(place + 1) - value) * (where - floor) : value;
    };
    return curve(around(first - 1), around(first), around(first + 1), around(first + 2), t);
}
inline double next(Lane& l, const Resource& r, double pitch, double channel) noexcept {
    if (!find(l, r, channel)) {
        l.zone = 0;
        return 0;
    }
    if (!(l.pitch == pitch))
        tune(l, r, pitch);
    const auto& g = l.region;
    double value = sample(g, l.level, l.position, l.looping);
    if (l.looping && g.loopFade && l.position >= g.loopEnd - g.loopFade) {
        const double part = (l.position - (g.loopEnd - g.loopFade)) / g.loopFade;
        value = value * (1 - part) +
                sample(g, l.level, l.position - (g.loopEnd - g.loopStart), 0) * part;
    }
    if (!l.looping && g.endFade && g.end - l.position < g.endFade)
        value *= l.position < g.end ? (g.end - l.position) / g.endFade : 0;
    value *= l.gain;
    if (l.left) {
        const auto most = fadeFrames(r);
        if (l.left > most) // Of a state that says anything.
            l.left = most;
        value *= static_cast<double>(l.left) / most;
        if (!--l.left)
            l.zone = 0;
    }
    l.position += l.step;
    if (l.looping) {
        if (l.position >= g.loopEnd) {
            const double length = g.loopEnd - g.loopStart;
            l.position -= length * whole((l.position - g.loopStart) / length);
            l.looping = 2;
            if (!(l.position >= g.loopStart && l.position < g.loopEnd)) // Rounded.
                l.position = g.loopStart;
        }
    } else if (l.position >= g.end) {
        l.zone = 0;
    }
    return value;
}
template <std::uint32_t N>
float next(void* player, const void* resource, double pitch, double channel) noexcept {
    auto& p = *static_cast<Player<N>*>(player);
    double sum = 0;
    bool played = false;
    for (auto& l : p.lane)
        if (l.zone) {
            sum += next(l, resourceAt(resource), pitch, channel);
            played = true;
        }
    if (played && p.held < runtime::maximumFrames)
        p.held += 1;
    return static_cast<float>(sum);
}
template <std::uint32_t N> void leave(Player<N>& p, const Resource& r) noexcept {
    for (auto& l : p.lane)
        if (l.zone && !l.left)
            l.left = fadeFrames(r);
}
template <std::uint32_t N> void stop(void* player, const void* resource) noexcept {
    auto& p = *static_cast<Player<N>*>(player);
    leave(p, resourceAt(resource));
    p.pressed = 0;
}
// A silent lane, or the one that was going to end first. Null when they all play.
template <std::uint32_t N> Lane* vacancy(Player<N>& p) noexcept {
    Lane* result = nullptr;
    for (auto& l : p.lane) {
        if (!l.zone)
            return &l;
        if (l.left && (!result || l.left < result->left))
            result = &l;
    }
    return result;
}
template <std::uint32_t N>
void begin(Player<N>& p, const Resource& r, const CyalContent& content, std::uint32_t zone,
           double position, double gain, double channel) noexcept {
    auto* l = vacancy(p);
    if (!l)
        return;
    *l = {};
    l->revision = content.revision;
    l->position = position;
    l->gain = gain;
    l->zone = zone;
    l->looping = 1;
    if (!find(*l, r, channel) || position >= l->region.end)
        *l = {}; // Nothing remains of a position that may be infinite: a state is saved.
    else if (position >= l->region.loopEnd) // Already past it.
        l->looping = 0;
}
// Restarts the memory of the player for another note, while the last one fades out.
template <std::uint32_t N> const CyalContent* restart(Player<N>& p, const Resource& r) noexcept {
    const auto* content = contentAt(r, r.present);
    leave(p, r);
    p.revision = content ? content->revision : 0;
    p.held = 0;
    p.group = p.mutedBy = p.turn = 0;
    p.pressed = content != nullptr;
    return content;
}
// A sample, from this frame.
template <std::uint32_t N>
void start(void* player, const void* resource, double position, double channel) noexcept {
    auto& p = *static_cast<Player<N>*>(player);
    const auto& r = resourceAt(resource);
    if (const auto* content = restart(p, r))
        begin(p, r, *content, 1, position > 0 ? position : 0, 1, channel);
}
// The zones of a multisample that answer to a note.
template <std::uint32_t N>
void choose(Player<N>& p, const Resource& r, const CyalContent& content, std::uint32_t trigger,
            double channel) noexcept {
    const double key = whole(p.key + 0.5), v = p.velocity;
    bool first = trigger == CYAL_ON_PRESS;
    for (std::uint32_t i = 0; i < content.zoneCount; ++i) {
        const auto& z = runtime::zoneOf(content, i);
        if (z.trigger != trigger || !(key >= z.lowKey && key <= z.highKey) ||
            !(v >= z.lowVelocity && (v < z.highVelocity || z.highVelocity >= 1)) ||
            (z.turns > 1 && p.turn % z.turns != z.turn))
            continue;
        double gain = z.gain;
        if (z.velocityFadeIn > 0 && v - z.lowVelocity < z.velocityFadeIn)
            gain *= math::squareRoot((v - z.lowVelocity) / z.velocityFadeIn);
        if (z.velocityFadeOut > 0 && z.highVelocity - v < z.velocityFadeOut)
            gain *= math::squareRoot((z.highVelocity - v) / z.velocityFadeOut);
        if (r.channels == 2) // The side that it leaves is lower, the other one stays.
            gain *= 1 - runtime::limit(channel > 0 ? -z.pan : z.pan, 0, 1);
        if (trigger == CYAL_ON_RELEASE)
            gain *= math::decibelsToGain(-z.releaseDecay * p.held / r.rate);
        if (first) {
            p.group = z.group;
            p.mutedBy = z.mutedBy;
            first = false;
        }
        begin(p, r, content, i + 1, z.start, gain, channel);
    }
}
template <std::uint32_t N>
void start(void* player, const void* resource, double key, double velocity, std::int32_t turn,
           double channel) noexcept {
    auto& p = *static_cast<Player<N>*>(player);
    const auto& r = resourceAt(resource);
    const auto* content = restart(p, r);
    if (!content)
        return;
    // A number that makes no sense is below every zone.
    p.key = runtime::isFinite(key) ? key : -1;
    p.velocity = velocity > 0 ? runtime::limit(velocity, 0, 1) : 0;
    p.turn = static_cast<std::uint32_t>(turn);
    choose(p, r, *content, CYAL_ON_PRESS, channel);
}
// The end of a note: the loops that wait for it end, and the zones of the release start.
template <std::uint32_t N>
void release(void* player, const void* resource, double channel) noexcept {
    auto& p = *static_cast<Player<N>*>(player);
    const auto& r = resourceAt(resource);
    for (auto& l : p.lane)
        if (l.zone && find(l, r, channel) && l.region.flags & CYAL_LOOP_UNTIL_RELEASE)
            l.looping = 0;
    if (!p.pressed)
        return;
    p.pressed = 0;
    const auto place = runtime::placeOf(r, p.revision);
    if (const auto* content = contentAt(r, place ? place : r.present))
        choose(p, r, *content, CYAL_ON_RELEASE, channel);
}
template <std::uint32_t N> bool active(const void* player) noexcept {
    bool found = false;
    for (const auto& l : static_cast<const Player<N>*>(player)->lane)
        found = found || l.zone;
    return found;
}
// Of the last note, in its content. Any number of a file, so a wrong one is only another group.
inline std::int32_t groupOf(const void* player) noexcept {
    return static_cast<std::int32_t>(static_cast<const Player<zoneLanes>*>(player)->group);
}
inline std::int32_t mutedBy(const void* player) noexcept {
    return static_cast<std::int32_t>(static_cast<const Player<zoneLanes>*>(player)->mutedBy);
}
// Whether it plays the present content, and nothing else that lasts.
template <std::uint32_t N> bool current(const void* player, const void* resource) noexcept {
    const auto& r = resourceAt(resource);
    const auto* content = contentAt(r, r.present);
    bool found = false;
    for (const auto& l : static_cast<const Player<N>*>(player)->lane)
        if (l.zone && !l.left) {
            if (!content || l.revision != content->revision)
                return false;
            found = true;
        }
    return found;
}
// --- Life of a player ---
template <std::uint32_t N> void reset(void* player) noexcept {
    *static_cast<Player<N>*>(player) = {};
}
template <std::uint32_t N> inline constexpr std::uint32_t fieldCount = 8 + 6 * N;
// Calls work(value, highest) for each saved value.
template <class P, class F> void eachField(P& p, F work) noexcept {
    constexpr double most = 4294967295.0, exact = 9007199254740992.0;
    work(p.revision, exact);
    work(p.key, 0.0); // 0: any finite number.
    work(p.velocity, 1.0);
    work(p.held, runtime::maximumFrames);
    work(p.group, most);
    work(p.mutedBy, most);
    work(p.turn, most);
    work(p.pressed, 1.0);
    for (auto& l : p.lane) {
        work(l.revision, exact);
        work(l.position, runtime::maximumFrames + 4096);
        work(l.gain, 0.0);
        work(l.zone, most);
        work(l.left, most);
        work(l.looping, 2.0);
    }
}
template <std::uint32_t N> void save(const void* player, double* fields) noexcept {
    eachField(*static_cast<const Player<N>*>(player),
              [&](const auto& x, double) { *fields++ = static_cast<double>(x); });
}
template <std::uint32_t N> std::int32_t restore(void* player, const double* fields) noexcept {
    Player<N> read{};
    bool accepted = true;
    eachField(read, [&](auto& x, double most) {
        const double value = *fields++;
        const bool number = sizeof x == sizeof(double);
        accepted = accepted && runtime::isFinite(value) &&
                   (most == 0 || (value >= 0 && value <= most)) &&
                   (number || whole(value) == value);
        if (accepted)
            x = static_cast<std::remove_reference_t<decltype(x)>>(value);
    });
    if (accepted && player)
        *static_cast<Player<N>*>(player) = read;
    return accepted;
}
// A held note also keeps the zones of its release.
template <std::uint32_t N> std::int32_t reads(const void* player, double revision) noexcept {
    const auto& p = *static_cast<const Player<N>*>(player);
    bool found = N == zoneLanes && p.pressed && p.revision == revision;
    for (const auto& l : p.lane)
        found = found || (l.zone && l.revision == revision);
    return found;
}
template <std::uint32_t N>
inline constexpr runtime::ObjectType playerType{
    sizeof(Player<N>), alignof(Player<N>), fieldCount<N>, 0, reset<N>,
    save<N>,           restore<N>,         reads<N>};
} // namespace cyal::sounds
