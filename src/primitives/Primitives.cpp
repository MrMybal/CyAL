#include "primitives/Primitives.h"
#include <algorithm>
#ifdef CYAL_NATIVE
// Those of support/Players.h, for each player.
#define PLAYER(name)                                                                               \
    void cyal_sound_##name##_release(void*, const void*, double);                                  \
    void cyal_sound_##name##_stop(void*, const void*, double);                                     \
    float cyal_sound_##name##_next(void*, const void*, double, double);                            \
    std::int32_t cyal_sound_##name##_active(const void*, const void*);                             \
    std::int32_t cyal_sound_##name##_current(const void*, const void*);
extern "C" {
extern const cyal::runtime::ObjectType cyal_type_prepared_biquad, cyal_type_biquad_cell,
    cyal_type_prepared_envelope, cyal_type_envelope, cyal_type_sample_player, cyal_type_zone_player;
double cyal_wrapped_saw(double, double);
std::int32_t cyal_low_pass(void*, double, double, double);
float cyal_biquad_next(void*, const void*, float);
void cyal_biquad_reset(void*);
std::int32_t cyal_time_constants(void*, double, double, double, double, double, double);
double cyal_envelope_next(void*, const void*);
void cyal_envelope_note_on(void*);
void cyal_envelope_note_off(void*);
std::int32_t cyal_envelope_active(void*);
double cyal_envelope_value(void*);
void cyal_envelope_reset(void*);
double cyal_floor(double);
double cyal_abs(double);
double cyal_min(double, double);
double cyal_max(double, double);
double cyal_clamp(double, double, double);
double cyal_sqrt(double);
float cyal_noise(std::int32_t, std::int32_t);
double cyal_math_exp(double);
double cyal_math_log(double);
double cyal_math_pow(double, double);
double cyal_math_sin(double);
double cyal_math_cos(double);
double cyal_math_tan(double);
double cyal_math_atan(double);
double cyal_math_tanh(double);
double cyal_math_gain(double);
double cyal_math_decibels(double);
double cyal_note_frequency(double);
PLAYER(sample)
PLAYER(zone)
void cyal_sound_sample_start(void*, const void*, double, double);
void cyal_sound_zone_start(void*, const void*, double, double, std::int32_t, double);
std::int32_t cyal_sound_zone_group(const void*, const void*);
std::int32_t cyal_sound_zone_muted(const void*, const void*);
float cyal_sound_read(const void*, double, double);
float cyal_sound_wave(const void*, double, double, double, double);
float cyal_sound_number(const void*, std::int32_t, std::int32_t);
std::int32_t cyal_sound_about_loaded(const void*);
std::int32_t cyal_sound_about_frames(const void*);
std::int32_t cyal_sound_about_channels(const void*);
double cyal_sound_about_sampleRate(const void*);
double cyal_sound_about_key(const void*);
std::int32_t cyal_sound_about_loopStart(const void*);
std::int32_t cyal_sound_about_loopEnd(const void*);
std::int32_t cyal_sound_about_waves(const void*);
std::int32_t cyal_sound_about_zones(const void*);
}
#define TYPE(name) &name
#define RUN(expression)                                                                            \
    [](void* const* o, const double* n) -> double {                                                \
        static_cast<void>(o), static_cast<void>(n);                                                \
        expression;                                                                                \
    }
#define ANYWHERE(symbol, function) symbol
#define SOUND(name, lanes) &cyal_type_##name##_player
#undef PLAYER
#else
#include "../support/Elementary.h"
#define SHORT static
#define LONG static
#include "../support/Players.h"
// Without LLVM, there is no signal processing, and the compiler at hand builds the mathematics.
#define TYPE(name) nullptr
#define RUN(expression) nullptr
#define ANYWHERE(symbol, function) function
#define SOUND(name, lanes) &cyal::sounds::playerType<cyal::sounds::lanes>
#endif
// Of a resource: its C function, in both cases.
#define HEAR(expression)                                                                           \
    [](void* const* o, const double* n) -> double {                                                \
        static_cast<void>(n);                                                                      \
        expression;                                                                                \
    }
// C function, and the one behind it.
#define MATH1(symbol, function)                                                                    \
    #symbol,                                                                                       \
        [](void* const*, const double* n) -> double { return ANYWHERE(symbol, function)(n[0]); }
#define MATH2(symbol, function)                                                                    \
    #symbol, [](void* const*, const double* n) -> double {                                         \
        return ANYWHERE(symbol, function)(n[0], n[1]);                                             \
    }
#define MATH3(symbol, function)                                                                    \
    #symbol, [](void* const*, const double* n) -> double {                                         \
        return ANYWHERE(symbol, function)(n[0], n[1], n[2]);                                       \
    }
namespace cyal::primitives {
namespace {
enum : std::uint32_t {
    preparedBiquad,
    biquadCell,
    preparedEnvelope,
    envelope,
    samplePlayer,
    zonePlayer,
    resource
};
static_assert(resource == resourceType);
constexpr std::string_view dsp = "cy.dsp", math = "cy.math", midi = "cy.midi", sound = "cy.sample";
// One bit for each kind of resource.
constexpr std::uint32_t bit(ResourceKind kind) {
    return 1u << static_cast<std::uint32_t>(kind);
}
constexpr runtime::ObjectType place{sizeof(runtime::Resource), alignof(runtime::Resource)};
Argument object(std::uint32_t type) {
    return {type, {}};
}
constexpr Argument number{std::nullopt, NumberType::float64};
constexpr Argument sample{std::nullopt, NumberType::float32};
constexpr Argument whole{std::nullopt, NumberType::int32};
using Run = double (*)(void* const*, const double*);
// As sounds::eachField.
std::vector<std::string_view> playerFields(std::size_t lanes) {
    static const auto names = [] {
        std::vector<std::string> all;
        for (int i = 0; i < 8; ++i)
            for (const auto* name : {"content", "position", "gain", "zone", "left", "looping"})
                all.push_back(std::to_string(i) + '/' + name);
        return all;
    }();
    std::vector<std::string_view> all{"content", "key",     "velocity", "held",
                                      "group",   "mutedBy", "turn",     "pressed"};
    all.insert(all.end(), names.begin(), names.begin() + static_cast<std::ptrdiff_t>(6 * lanes));
    return all;
}
} // namespace
// The names of CyDSP, so that its documentation applies.
const std::vector<Type>& types() {
    static const std::vector<Type> all{
        {dsp,
         "PreparedBiquad",
         true,
         {},
         {},
         "cyal_type_prepared_biquad",
         TYPE(cyal_type_prepared_biquad)},
        {dsp,
         "BiquadCell",
         false,
         "cydsp.biquad.float32.1",
         {"z1", "z2"},
         "cyal_type_biquad_cell",
         TYPE(cyal_type_biquad_cell)},
        {dsp,
         "PreparedExponentialAdsr",
         true,
         {},
         {},
         "cyal_type_prepared_envelope",
         TYPE(cyal_type_prepared_envelope)},
        {dsp,
         "ExponentialAdsr",
         false,
         "cydsp.exponential-adsr.float64.1",
         {"stage", "level"},
         "cyal_type_envelope",
         TYPE(cyal_type_envelope)},
        {sound, "SamplePlayer", false, "cyal.player.float64.1", playerFields(2),
         "cyal_type_sample_player", SOUND(sample, sampleLanes), ResourceKind::sample, true},
        {sound, "ZonePlayer", false, "cyal.player.float64.1", playerFields(8),
         "cyal_type_zone_player", SOUND(zone, zoneLanes), ResourceKind::multisample, true},
        {{}, {}, false, {}, {}, nullptr, &place, std::nullopt, true},
    };
    return all;
}
const std::vector<Function>& functions() {
    using Kind = Function::Kind;
    using Follows = Function::Follows;
    using Arguments = std::vector<Argument>;
    using Text = std::string_view;
    constexpr auto float32 = NumberType::float32;
    constexpr auto float64 = NumberType::float64;
    constexpr auto boolean = NumberType::boolean;
    const auto method = [](std::uint32_t owner, Text name, Arguments arguments,
                           std::optional<NumberType> result, const char* symbol, Run run,
                           Text names, Text about) {
        return Function{Kind::method,         dsp,    owner,  name,
                        std::move(arguments), result, symbol, run,
                        Follows::nothing,     names,  about};
    };
    const auto maker = [](std::uint32_t owner, Text name, Arguments arguments, const char* symbol,
                          Run run, Text names, Text about) {
        return Function{Kind::maker,      dsp,   owner, name, std::move(arguments), {}, symbol, run,
                        Follows::nothing, names, about};
    };
    const auto plain = [](Text library, Text name, Arguments arguments, NumberType result,
                          Text names, Text about, const char* symbol, Run run) {
        return Function{Kind::function,       library, 0,      name,
                        std::move(arguments), result,  symbol, run,
                        Follows::nothing,     names,   about};
    };
    const auto follows = [&](Follows what, Text name, Text names, Text about, const char* symbol,
                             Run run) {
        const auto count =
            static_cast<std::size_t>(std::count(names.begin(), names.end(), ' ')) + 1;
        auto result =
            plain(math, name, Arguments(count, number), float64, names, about, symbol, run);
        result.follows = what;
        return result;
    };
    const auto reals = [&](Text name, Text names, Text about, const char* symbol, Run run) {
        return follows(Follows::reals, name, names, about, symbol, run);
    };
    const auto numbers = [&](Text name, Text names, Text about, const char* symbol, Run run) {
        return follows(Follows::numbers, name, names, about, symbol, run);
    };
    // Of a player: called for each channel, except what it tells of itself.
    const auto plays = [](std::uint32_t owner, Text name, Arguments arguments,
                          std::optional<NumberType> result, const char* symbol, Run run, Text names,
                          Text about) {
        const bool once = arguments.empty() && result;
        return Function{Kind::method,
                        sound,
                        owner,
                        name,
                        std::move(arguments),
                        result,
                        symbol,
                        run,
                        Follows::nothing,
                        names,
                        about,
                        0,
                        !once};
    };
    const auto reading = [](std::uint32_t kinds, Text name, Arguments arguments, bool channel,
                            const char* symbol, Run run, Text names, Text about) {
        return Function{Kind::reading,
                        {},
                        0,
                        name,
                        std::move(arguments),
                        NumberType::float32,
                        symbol,
                        run,
                        Follows::nothing,
                        names,
                        about,
                        kinds,
                        channel};
    };
    const auto value = [](std::uint32_t kinds, Text name, NumberType result, const char* symbol,
                          Run run, Text about) {
        return Function{Kind::value,      {}, 0,     name,  {},   result, symbol, run,
                        Follows::nothing, {}, about, kinds, false};
    };
    constexpr auto int32 = NumberType::int32;
    constexpr auto samples = bit(ResourceKind::sample), impulses = bit(ResourceKind::impulse),
                   zones = bit(ResourceKind::multisample), waves = bit(ResourceKind::wavetable),
                   models = bit(ResourceKind::neural) | bit(ResourceKind::soundModel);
#define ABOUT(name) "cyal_sound_about_" #name, HEAR(return cyal_sound_about_##name(o[0]))
    static const std::vector<Function> all {
        plain(dsp, "wrappedSaw", {number, number}, float64, "phase increment",
              "A saw from -1 to 1 without its audible folding, for a phase from 0 to 1.",
              "cyal_wrapped_saw", RUN(return cyal_wrapped_saw(n[0], n[1]))),
            maker(preparedBiquad, "lowPass", {number, number, number}, "cyal_low_pass",
                  RUN(return cyal_low_pass(o[0], n[0], n[1], n[2])), "sampleRate frequency q",
                  "The settings of a low-pass filter. Refused from half the sample rate on."),
            method(biquadCell, "next", {object(preparedBiquad), sample}, float32,
                   "cyal_biquad_next",
                   RUN(return cyal_biquad_next(o[0], o[1], static_cast<float>(n[0]))),
                   "settings input", "Filters the next sample."),
            method(biquadCell, "reset", {}, {}, "cyal_biquad_reset",
                   RUN(cyal_biquad_reset(o[0]); return 0), "", "Forgets the past samples."),
            maker(preparedEnvelope, "timeConstants",
                  {number, number, number, number, number, number}, "cyal_time_constants",
                  RUN(return cyal_time_constants(o[0], n[0], n[1], n[2], n[3], n[4], n[5])),
                  "sampleRate stepFrames attack decay sustain release",
                  "The settings of an envelope: time constants in seconds, and the level kept."),
            method(envelope, "next", {object(preparedEnvelope)}, float64, "cyal_envelope_next",
                   RUN(return cyal_envelope_next(o[0], o[1])), "settings",
                   "The level of the next step, from 0 to 1."),
            method(envelope, "noteOn", {}, {}, "cyal_envelope_note_on",
                   RUN(cyal_envelope_note_on(o[0]); return 0), "", "Starts the attack."),
            method(envelope, "noteOff", {}, {}, "cyal_envelope_note_off",
                   RUN(cyal_envelope_note_off(o[0]); return 0), "", "Starts the release."),
            method(envelope, "active", {}, boolean, "cyal_envelope_active",
                   RUN(return cyal_envelope_active(o[0]) != 0), "",
                   "Whether the envelope has not come back to silence."),
            method(envelope, "value", {}, float64, "cyal_envelope_value",
                   RUN(return cyal_envelope_value(o[0])), "", "The present level."),
            method(envelope, "reset", {}, {}, "cyal_envelope_reset",
                   RUN(cyal_envelope_reset(o[0]); return 0), "", "Goes back to silence at once."),
            numbers("abs", "x", "The distance to 0.", MATH1(cyal_abs, cyal::math::absolute)),
            numbers("min", "a b", "The smaller of both; b when one is not a number.",
                    MATH2(cyal_min, cyal::math::lesser)),
            numbers("max", "a b", "The larger of both; b when one is not a number.",
                    MATH2(cyal_max, cyal::math::greater)),
            numbers("clamp", "x low high", "x, or the limit that it goes beyond.",
                    MATH3(cyal_clamp, cyal::math::clamped)),
            reals("floor", "x", "The whole number just below.",
                  MATH1(cyal_floor, cyal::runtime::whole)),
            reals("sqrt", "x", "The square root.", MATH1(cyal_sqrt, cyal::math::squareRoot)),
            reals("exp", "x", "e to the power x.", MATH1(cyal_math_exp, cyal::math::exp)),
            reals("log", "x", "The natural logarithm.", MATH1(cyal_math_log, cyal::math::log)),
            reals("pow", "x y", "x to the power y.", MATH2(cyal_math_pow, cyal::math::pow)),
            reals("sin", "x", "The sine of an angle in radians.",
                  MATH1(cyal_math_sin, cyal::math::sin)),
            reals("cos", "x", "The cosine of an angle in radians.",
                  MATH1(cyal_math_cos, cyal::math::cos)),
            reals("tan", "x", "The tangent of an angle in radians.",
                  MATH1(cyal_math_tan, cyal::math::tan)),
            reals("atan", "x", "The angle in radians that has this tangent.",
                  MATH1(cyal_math_atan, cyal::math::atan)),
            reals("tanh", "x", "The hyperbolic tangent, from -1 to 1: a soft limit.",
                  MATH1(cyal_math_tanh, cyal::math::tanh)),
            reals("decibelsToGain", "decibels", "1 for 0 dB. Exactly 0 from -160 dB down.",
                  MATH1(cyal_math_gain, cyal::math::decibelsToGain)),
            reals("gainToDecibels", "gain", "0 dB for 1. At least -160 dB, given for silence.",
                  MATH1(cyal_math_decibels, cyal::math::gainToDecibels)),
            plain(math, "noise", {whole, whole}, float32, "seed position",
                  "Noise from -1 to 1, always the same for the same seed and position.",
                  "cyal_noise",
                  [](void* const*, const double* n) -> double {
                      return ANYWHERE(cyal_noise, cyal::math::noise)(
                          static_cast<std::int32_t>(n[0]), static_cast<std::int32_t>(n[1]));
                  }),
            plain(midi, "noteFrequency", {number}, float64, "key",
                  "The frequency in hertz of a key, 440 for the key 69.",
                  MATH1(cyal_note_frequency, cyal::math::noteFrequency)),
            plays(samplePlayer, "start", {number}, {}, "cyal_sound_sample_start",
                  HEAR(cyal_sound_sample_start(o[0], o[1], n[0], n[1]); return 0), "position",
                  "Plays the present content from this frame of it. A sound that was there fades "
                  "out in 5 ms."),
            plays(samplePlayer, "next", {number}, float32, "cyal_sound_sample_next",
                  HEAR(return cyal_sound_sample_next(o[0], o[1], n[0], n[1])), "pitch",
                  "The next frame, at this pitch counted in keys."),
            plays(samplePlayer, "release", {}, {}, "cyal_sound_sample_release",
                  HEAR(cyal_sound_sample_release(o[0], o[1], n[0]); return 0), "",
                  "The end of the note: leaves a loop that waits for it."),
            plays(samplePlayer, "stop", {}, {}, "cyal_sound_sample_stop",
                  HEAR(cyal_sound_sample_stop(o[0], o[1], n[0]); return 0), "",
                  "Fades out in 5 ms."),
            plays(samplePlayer, "active", {}, boolean, "cyal_sound_sample_active",
                  HEAR(return cyal_sound_sample_active(o[0], o[1])), "",
                  "Whether a sound still plays."),
            plays(samplePlayer, "current", {}, boolean, "cyal_sound_sample_current",
                  HEAR(return cyal_sound_sample_current(o[0], o[1])), "",
                  "Whether what plays is the present content of the resource."),
            plays(zonePlayer, "start", {number, number, whole}, {}, "cyal_sound_zone_start",
                  HEAR(cyal_sound_zone_start(o[0], o[1], n[0], n[1],
                                             static_cast<std::int32_t>(n[2]), n[3]);
                       return 0),
                  "key velocity turn",
                  "Plays the zones of the present content for this note. turn: the number of the "
                  "note, for the zones that take turns."),
            plays(zonePlayer, "next", {number}, float32, "cyal_sound_zone_next",
                  HEAR(return cyal_sound_zone_next(o[0], o[1], n[0], n[1])), "pitch",
                  "The next frame, at this pitch counted in keys."),
            plays(zonePlayer, "release", {}, {}, "cyal_sound_zone_release",
                  HEAR(cyal_sound_zone_release(o[0], o[1], n[0]); return 0), "",
                  "The end of the note: leaves the loops that wait for it, and plays the zones of "
                  "the release."),
            plays(zonePlayer, "stop", {}, {}, "cyal_sound_zone_stop",
                  HEAR(cyal_sound_zone_stop(o[0], o[1], n[0]); return 0), "", "Fades out in 5 ms."),
            plays(zonePlayer, "active", {}, boolean, "cyal_sound_zone_active",
                  HEAR(return cyal_sound_zone_active(o[0], o[1])), "",
                  "Whether a sound still plays."),
            plays(zonePlayer, "current", {}, boolean, "cyal_sound_zone_current",
                  HEAR(return cyal_sound_zone_current(o[0], o[1])), "",
                  "Whether what plays is the present content of the resource."),
            plays(zonePlayer, "group", {}, int32, "cyal_sound_zone_group",
                  HEAR(return cyal_sound_zone_group(o[0], o[1])), "",
                  "The group of the last note, for note.group; 0 when it has none."),
            plays(zonePlayer, "mutedBy", {}, int32, "cyal_sound_zone_muted",
                  HEAR(return cyal_sound_zone_muted(o[0], o[1])), "",
                  "The group whose notes silence the last one; 0 when there is none."),
            reading(samples | impulses, "read", {number}, true, "cyal_sound_read",
                    HEAR(return cyal_sound_read(o[0], n[0], n[1])), "position",
                    "The sound at a position in frames, also between two of them. Silence around "
                    "it."),
            reading(waves, "read", {number, number, number}, true, "cyal_sound_wave",
                    HEAR(return cyal_sound_wave(o[0], n[0], n[1], n[2], n[3])), "phase wave step",
                    "A wave at a phase in turns, also between two waves. step: turns in a frame, "
                    "for which no harmonic folds back."),
            reading(models, "at", {whole, whole}, false, "cyal_sound_number",
                    HEAR(return cyal_sound_number(o[0], static_cast<std::int32_t>(n[0]),
                                                  static_cast<std::int32_t>(n[1]))),
                    "row place", "A number of the model. Outside of it, the closest one."),
            value(63, "loaded", boolean, ABOUT(loaded), "Whether the host has given a content."),
            value(samples | impulses | waves, "frames", int32, ABOUT(frames),
                  "Of the sound, or of one wave."),
            value(samples | impulses, "channels", int32, ABOUT(channels), "Of the content."),
            value(samples | impulses, "sampleRate", float64, ABOUT(sampleRate),
                  "Of the recording. Without a content, the one of the program."),
            value(samples, "key", float64, ABOUT(key), "Where it is heard as recorded."),
            value(samples, "loopStart", int32, ABOUT(loopStart), "First frame of the loop."),
            value(samples, "loopEnd", int32, ABOUT(loopEnd),
                  "The frame after the loop, 0 without a loop."),
            value(waves, "waves", int32, ABOUT(waves), "How many."),
            value(zones, "zones", int32, ABOUT(zones), "How many."),
            value(models, "rows", int32, ABOUT(channels), "How many."),
            value(models, "values", int32, ABOUT(frames), "How many in each row."),
    };
#undef ABOUT
    return all;
}
} // namespace cyal::primitives
