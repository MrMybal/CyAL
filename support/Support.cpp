// Built by Clang only, twice: as bitcode for the generator and as an object for the evaluator.
// Both therefore run the same primitives. Nothing here uses a library at run time.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <immintrin.h>
#include <limits>
#include <memory>
#include <new>
#include <numbers>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>
// A private copy of the CyDSP functions in use: an application may link CyDSP as well.
#pragma clang attribute push(__attribute__((internal_linkage)), apply_to = any(function))
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wundefined-internal"
#include "cydsp/processors/Biquad.h"
#include "cydsp/processors/Generators.h"
#include "cydsp/processors/PhaseWaveforms.h"
#pragma clang diagnostic pop
#pragma clang attribute pop
#include "Elementary.h"
#include "runtime/Sounds.h"
#include "runtime/Voices.h"
using namespace cydsp;
using cyal::runtime::ObjectType;
#define PRIMITIVE extern "C" __attribute__((always_inline))

extern "C" {
double cyal_sin(double x) {
    return cyal::math::circular(x, 0);
}
double cyal_cos(double x) {
    return cyal::math::circular(x, 1);
}
double cyal_exp(double x) {
    return cyal::math::exp(x);
}
}

// --- Primitives, declared to the language in src/primitives/Primitives.cpp ---
PRIMITIVE double cyal_wrapped_saw(double phase, double increment) {
    return wrappedSaw(phase, increment);
}
using Coefficients = PreparedBiquad<float>;
using Cell = BiquadCell<float>;
extern "C" std::int32_t cyal_low_pass(void* result, double sampleRate, double frequency, double q) {
    BiquadCoefficients design;
    Coefficients next;
    if (designBiquad(BiquadType::lowPass, sampleRate, frequency, q, design) != Status::ok ||
        next.setCoefficients(design) != Status::ok)
        return 0;
    new (result) Coefficients(next);
    return 1;
}
PRIMITIVE float cyal_biquad_next(void* cell, const void* coefficients, float input) {
    return static_cast<Cell*>(cell)->next(*static_cast<const Coefficients*>(coefficients), input);
}
PRIMITIVE void cyal_biquad_reset(void* cell) {
    new (cell) Cell;
}
extern "C" std::int32_t cyal_time_constants(void* result, double sampleRate, double stepFrames,
                                            double attack, double decay, double sustain,
                                            double release) {
    if (!(stepFrames >= 1 && stepFrames <= 1e9) ||
        static_cast<double>(static_cast<std::size_t>(stepFrames)) != stepFrames)
        return 0;
    ExponentialAdsrParameters shape;
    shape.attackTimeConstant = attack;
    shape.decayTimeConstant = decay;
    shape.sustain = sustain;
    shape.releaseTimeConstant = release;
    PreparedExponentialAdsr next;
    if (next.prepare(sampleRate, static_cast<std::size_t>(stepFrames)) != Status::ok ||
        next.setParameters(shape) != Status::ok)
        return 0;
    new (result) PreparedExponentialAdsr(next);
    return 1;
}
PRIMITIVE double cyal_envelope_next(void* envelope, const void* shape) {
    return static_cast<ExponentialAdsr*>(envelope)->next(
        *static_cast<const PreparedExponentialAdsr*>(shape));
}
PRIMITIVE void cyal_envelope_note_on(void* envelope) {
    static_cast<ExponentialAdsr*>(envelope)->noteOn();
}
PRIMITIVE void cyal_envelope_note_off(void* envelope) {
    static_cast<ExponentialAdsr*>(envelope)->noteOff();
}
PRIMITIVE std::int32_t cyal_envelope_active(void* envelope) {
    return static_cast<ExponentialAdsr*>(envelope)->active();
}
PRIMITIVE double cyal_envelope_value(void* envelope) {
    return static_cast<ExponentialAdsr*>(envelope)->value();
}
PRIMITIVE void cyal_envelope_reset(void* envelope) {
    new (envelope) ExponentialAdsr;
}

PRIMITIVE double cyal_floor(double x) {
    return cyal::runtime::whole(x);
}
PRIMITIVE double cyal_abs(double x) {
    return cyal::math::absolute(x);
}
PRIMITIVE double cyal_min(double a, double b) {
    return cyal::math::lesser(a, b);
}
PRIMITIVE double cyal_max(double a, double b) {
    return cyal::math::greater(a, b);
}
PRIMITIVE double cyal_clamp(double x, double low, double high) {
    return cyal::math::clamped(x, low, high);
}
PRIMITIVE double cyal_sqrt(double x) {
    return cyal::math::squareRoot(x);
}
PRIMITIVE float cyal_noise(std::int32_t seed, std::int32_t position) {
    return cyal::math::noise(seed, position);
}
// Longer ones: LLVM decides whether to put them in place. Their name says that they are bounded.
extern "C" {
double cyal_math_exp(double x) {
    return cyal::math::exp(x);
}
double cyal_math_log(double x) {
    return cyal::math::log(x);
}
double cyal_math_pow(double x, double y) {
    return cyal::math::pow(x, y);
}
double cyal_math_sin(double x) {
    return cyal::math::sin(x);
}
double cyal_math_cos(double x) {
    return cyal::math::cos(x);
}
double cyal_math_tan(double x) {
    return cyal::math::tan(x);
}
double cyal_math_atan(double x) {
    return cyal::math::atan(x);
}
double cyal_math_tanh(double x) {
    return cyal::math::tanh(x);
}
double cyal_math_gain(double decibels) {
    return cyal::math::decibelsToGain(decibels);
}
double cyal_math_decibels(double gain) {
    return cyal::math::gainToDecibels(gain);
}
}
PRIMITIVE double cyal_note_frequency(double key) {
    return cyal::math::noteFrequency(key);
}

#define SHORT PRIMITIVE
#define LONG extern "C"
#include "Players.h"

// --- Memories: size, start, and the fields that continue a signal elsewhere ---
namespace {
template <class T> constexpr ObjectType prepared{sizeof(T), alignof(T)};
void saveBiquad(const void* cell, double* fields) {
    const auto state = static_cast<const Cell*>(cell)->saveState();
    fields[0] = state.z1;
    fields[1] = state.z2;
}
std::int32_t restoreBiquad(void* cell, const double* fields) {
    Cell next;
    if (next.restoreState({Cell::stateFormat, fields[0], fields[1]}) != Status::ok)
        return 0;
    if (cell)
        new (cell) Cell(next);
    return 1;
}
void saveEnvelope(const void* envelope, double* fields) {
    const auto state = static_cast<const ExponentialAdsr*>(envelope)->saveState();
    fields[0] = static_cast<std::uint32_t>(state.stage);
    fields[1] = state.level;
}
std::int32_t restoreEnvelope(void* envelope, const double* fields) {
    if (!(fields[0] >= 0 && fields[0] <= 4) ||
        static_cast<double>(static_cast<std::uint32_t>(fields[0])) != fields[0])
        return 0;
    ExponentialAdsr next;
    const auto stage = static_cast<EnvelopeStage>(static_cast<std::uint32_t>(fields[0]));
    if (next.restoreState({ExponentialAdsr::stateFormat, stage, fields[1]}) != Status::ok)
        return 0;
    if (envelope)
        new (envelope) ExponentialAdsr(next);
    return 1;
}
} // namespace
extern "C" {
extern const ObjectType cyal_type_prepared_biquad = prepared<Coefficients>;
extern const ObjectType cyal_type_biquad_cell{sizeof(Cell), alignof(Cell), 2, 0, cyal_biquad_reset,
                                              saveBiquad,   restoreBiquad};
extern const ObjectType cyal_type_prepared_envelope = prepared<PreparedExponentialAdsr>;
extern const ObjectType cyal_type_envelope{
    sizeof(ExponentialAdsr), alignof(ExponentialAdsr), 2, 0, cyal_envelope_reset, saveEnvelope,
    restoreEnvelope};
extern const ObjectType cyal_type_sample_player =
    cyal::sounds::playerType<cyal::sounds::sampleLanes>;
extern const ObjectType cyal_type_zone_player = cyal::sounds::playerType<cyal::sounds::zoneLanes>;

#ifdef CYAL_BITCODE
// --- Runtime of a module ---
using namespace cyal;
constexpr runtime::Entry functions() {
    runtime::Entry result{};
    auto& shown = result.shown;
    shown.initialize = runtime::initialize;
    shown.prepare = runtime::prepare;
    shown.start = runtime::start;
    shown.reset = runtime::reset;
    shown.process = runtime::process;
    shown.save = runtime::save;
    shown.restore = runtime::restore;
    shown.view = runtime::view;
    shown.place = runtime::place;
    shown.exchange = runtime::exchange;
    shown.sounding = runtime::sounding;
    shown.examine = runtime::examine;
    shown.give = runtime::give;
    shown.takeBack = runtime::takeBack;
    return result;
}
extern constexpr runtime::Entry cyal_runtime = functions();
extern constexpr runtime::VoiceWork cyal_voice_work = runtime::voiceWork;

// --- Integers ---
PRIMITIVE std::int32_t cyal_integer(double x) {
    return runtime::integer(x);
}
PRIMITIVE std::int32_t cyal_quotient(std::int32_t a, std::int32_t b) {
    return runtime::quotient(a, b);
}
PRIMITIVE std::int32_t cyal_remainder(std::int32_t a, std::int32_t b) {
    return runtime::remainder(a, b);
}

// --- Delays and arrays ---
PRIMITIVE double cyal_element(const void* values, std::uint32_t type, std::uint32_t length,
                              double place) {
    return runtime::element(values, type, length, place);
}
PRIMITIVE double cyal_fetch(const void* buffer, std::uint32_t type, std::uint32_t length,
                            double place) {
    return runtime::element(static_cast<const runtime::Buffer*>(buffer)->data, type, length, place);
}
PRIMITIVE void cyal_put(const void* buffer, std::uint32_t type, std::uint32_t length, double place,
                        double value) {
    runtime::setElement(static_cast<const runtime::Buffer*>(buffer)->data, type, length, place,
                        value);
}
PRIMITIVE float cyal_recall(const void* buffer, double age, std::uint32_t before) {
    return runtime::recall(*static_cast<const runtime::Buffer*>(buffer), age, before != 0);
}
PRIMITIVE void cyal_record(void* buffer, float value) {
    runtime::record(*static_cast<runtime::Buffer*>(buffer), value);
}
PRIMITIVE void cyal_clear(void* buffer) {
    static_cast<runtime::Buffer*>(buffer)->filled = 0;
}
extern "C" void cyal_emit(void* memory, std::uint32_t kind, std::uint32_t port, double number,
                          double value, double channel) {
    runtime::emit(memory, kind, port, number, value, channel);
}
PRIMITIVE void cyal_voice_end(void* voice) {
    static_cast<runtime::Voice*>(voice)->ended = 1;
}
extern "C" void cyal_ask(void* memory, void* voice, std::uint32_t kind, double number) {
    runtime::ask(memory, voice, kind, number);
}
// Symbols that the code generator may ask for, and that a module cannot import.
#define USED __attribute__((used))
extern const int _fltused;
USED const int _fltused = 0;
USED void* memcpy(void* to, const void* from, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i)
        static_cast<unsigned char*>(to)[i] = static_cast<const unsigned char*>(from)[i];
    return to;
}
USED void* memset(void* to, int value, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i)
        static_cast<unsigned char*>(to)[i] = static_cast<unsigned char>(value);
    return to;
}
// Touches each new page of a large stack frame in order. Receives the size in rax; changes no
// register.
USED __attribute__((naked)) void __chkstk() {
    __asm__("pushq %rcx\n"
            "pushq %rax\n"
            "leaq 24(%rsp), %rcx\n"
            "1: cmpq $0x1000, %rax\n"
            "jb 2f\n"
            "subq $0x1000, %rcx\n"
            "testl %ecx, (%rcx)\n"
            "subq $0x1000, %rax\n"
            "jmp 1b\n"
            "2: subq %rax, %rcx\n"
            "testl %ecx, (%rcx)\n"
            "popq %rax\n"
            "popq %rcx\n"
            "retq");
}
#endif
}
