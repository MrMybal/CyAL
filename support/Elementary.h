#pragma once
#include "runtime/Runtime.h"
#include <bit>
#include <cstdint>
#include <immintrin.h>
#include <initializer_list>
// Written for CyAL: argument reduction, then a series with exact coefficients on a short interval.
// Everything is basic arithmetic in the written order, so the same bits come out on every machine
// and with every compiler. The Math suite checks the errors given here, in units in the last place.
namespace cyal::math {
inline double scaled(double value, int exponent) noexcept { // -1022 <= exponent <= 1023
    return value * std::bit_cast<double>(static_cast<std::uint64_t>(exponent + 1023) << 52);
}
// Any argument, with an error below 1. tail: what x lost when it was rounded.
inline double exp(double x, double tail = 0) noexcept {
    if (x != x)
        return x;
    if (x > 709.782712893384)
        return std::bit_cast<double>(std::uint64_t{0x7FF} << 52);
    if (x < -745.1332191019412)
        return 0;
    // x = k ln 2 + r, with ln 2 in two parts: k times the first one is exact.
    const double turns = x * 1.4426950408889634;
    const int k = static_cast<int>(turns < 0 ? turns - 0.5 : turns + 0.5);
    const double high = x - k * 6.93147180369123816490e-01,
                 low = k * 1.90821492927058770002e-10 - tail;
    const double r = high - low, lost = (high - r) - low;
    double sum = 1.0 / 6227020800;
    for (const double factorial : {479001600.0, 39916800.0, 3628800.0, 362880.0, 40320.0, 5040.0,
                                   720.0, 120.0, 24.0, 6.0, 2.0})
        sum = sum * r + 1 / factorial;
    const double result = 1 + (r + (lost + r * r * sum));
    // In two steps near the ends of the range, where 2^k alone does not fit.
    if (k > 1023)
        return scaled(result, 1023) * 2;
    return k < -1021 ? scaled(scaled(result, k + 200), -200) : scaled(result, k);
}
// |x| <= pi / 4, plus a tail far smaller than x.
inline double shortSin(double x, double tail) noexcept {
    const double z = x * x;
    double sum = 1.0 / 355687428096000;
    for (const double factorial :
         {-1307674368000.0, 6227020800.0, -39916800.0, 362880.0, -5040.0, 120.0})
        sum = sum * z + 1 / factorial;
    return x + (tail + x * z * (z * sum - 1.0 / 6));
}
inline double shortCos(double x, double tail) noexcept {
    const double z = x * x, half = 0.5 * z, first = 1 - half;
    double sum = 1.0 / 20922789888000;
    for (const double factorial : {-87178291200.0, 479001600.0, -3628800.0, 40320.0, -720.0, 24.0})
        sum = sum * z + 1 / factorial;
    return first + (((1 - first) - half) + (z * z * sum - x * tail));
}
// An angle as a whole number of quarters of a turn, and the rest.
struct Angle {
    int quarter;
    double rest, tail;
};
inline Angle shortAngle(double x) noexcept { // |x| <= 1e5
    const double turns = x * 6.36619772367581382433e-01;
    const int k = static_cast<int>(turns < 0 ? turns - 0.5 : turns + 0.5);
    // pi / 2 in three parts: k times each of the first two is exact.
    const double a = x - k * 1.57079632673412561417e+00;
    const double b = k * 6.07710050630396597660e-11, c = k * 2.02226624879595063154e-21;
    const double first = a - b, r = first - c;
    return {k & 3, r, ((a - first) - b) + ((first - r) - c)};
}
inline double sine(const Angle& a, int quarter) noexcept {
    switch ((a.quarter + quarter) & 3) {
    case 0:
        return shortSin(a.rest, a.tail);
    case 1:
        return shortCos(a.rest, a.tail);
    case 2:
        return -shortSin(a.rest, a.tail);
    default:
        return -shortCos(a.rest, a.tail);
    }
}
// quarter 0 for the sine, 1 for the cosine. |x| <= 1e5: designs need no more than half a cycle.
inline double circular(double x, int quarter) noexcept {
    return sine(shortAngle(x), quarter);
}

// --- For the programs: any argument, NaN when there is no result ---
inline double absolute(double x) noexcept {
    return std::bit_cast<double>(std::bit_cast<std::uint64_t>(x) & ~(std::uint64_t{1} << 63));
}
inline double squareRoot(double x) noexcept { // The nearest double.
    const auto value = _mm_set_sd(x);
    return _mm_cvtsd_f64(_mm_sqrt_sd(value, value));
}
// A number in two parts: the second one is what the first one lost.
struct Pair {
    double high, low;
};
inline Pair sum(double a, double b) noexcept {
    const double high = a + b, back = high - a;
    return {high, (a - (high - back)) + (b - back)};
}
inline Pair product(double a, double b) noexcept { // Below 2^990.
    const double cutA = a * 134217729, cutB = b * 134217729;
    const double a1 = cutA - (cutA - a), a2 = a - a1, b1 = cutB - (cutB - b), b2 = b - b1;
    const double high = a * b;
    return {high, ((a1 * b1 - high) + a1 * b2 + a2 * b1) + a2 * b2};
}
inline Pair product(const Pair& a, const Pair& b) noexcept {
    const auto p = product(a.high, b.high);
    return sum(p.high, p.low + (a.high * b.low + a.low * b.high));
}
inline constexpr Pair halfPi{1.5707963267948966, 6.123233995736766e-17};
// From 1e5: the digits of 2 / pi that matter for this exponent, times the 53 bits of x.
inline Angle longAngle(double x) noexcept {
    static constexpr std::uint32_t digits[] = {
        0xA2F9836E, 0x4E441529, 0xFC2757D1, 0xF534DDC0, 0xDB629599, 0x3C439041, 0xFE5163AB,
        0xDEBBC561, 0xB7246E3A, 0x424DD2E0, 0x06492EEA, 0x09D1921C, 0xFE1DEB1C, 0xB129A73E,
        0xE88235F5, 0x2EBB4484, 0xE99C7026, 0xB45F7E41, 0x3991D639, 0x835339F4, 0x9C845F8B,
        0xBDF9283B, 0x1FF897FF, 0xDE05980F, 0xEF2F118B, 0x5A0A6D1F, 0x6D367ECF, 0x27CB09B7,
        0x4F463F66, 0x9E5FEA2D, 0x7527BAC7, 0xEBE5F17B, 0x3D0739F7, 0x8A5292EA, 0x6BFB5FB1,
        0x1F8D5D08, 0x56033046, 0xFC7B6BAB};
    constexpr int count = 7; // Digits of 32 bits in use: 2^-138 of a quarter is left out.
    const auto bits = std::bit_cast<std::uint64_t>(x);
    const int exponent = static_cast<int>(bits >> 52 & 0x7FF) - 1075; // x = whole * 2^exponent
    const auto whole = (bits & 0xFFFFFFFFFFFFF) | std::uint64_t{1} << 52;
    // What a dropped digit gives is a whole number of turns.
    const int dropped = exponent < 34 ? 0 : (exponent - 2) / 32;
    // The product, from its last digit, with 32 * count bits after the point.
    std::uint32_t result[count + 3] = {};
    for (int half = 0; half < 2; ++half) {
        const auto factor = static_cast<std::uint32_t>(whole >> 32 * half);
        std::uint64_t carry = 0;
        for (int i = 0; i < count; ++i) {
            carry += std::uint64_t{factor} * digits[dropped + count - 1 - i] + result[i + half];
            result[i + half] = static_cast<std::uint32_t>(carry);
            carry >>= 32;
        }
        result[count + half] = static_cast<std::uint32_t>(carry);
    }
    // 32 bits, of which the first one has this weight in the product.
    const auto from = [&](int weight) {
        const int last = 32 * count + weight - 31, digit = last >> 5, shift = last & 31;
        const auto two = std::uint64_t{result[digit + 1]} << 32 | result[digit];
        return static_cast<std::uint32_t>(two >> shift);
    };
    const int point = -(exponent - 32 * dropped); // Weight of a quarter of a turn.
    int quarter = static_cast<int>(from(point + 31) & 3);
    std::uint32_t part[4];
    const bool above = from(point - 1) >> 31; // More than half a quarter: to the next one.
    for (int i = 0; i < 4; ++i)
        part[i] = from(point - 1 - 32 * i) ^ (above ? ~0u : 0u);
    quarter += above;
    // 128 bits, first to last. The first ones may all be 0.
    const auto first = std::uint64_t{part[0]} << 21 | part[1] >> 11;
    const auto second =
        std::uint64_t{part[1] & 0x7FF} << 42 | std::uint64_t{part[2]} << 10 | part[3] >> 22;
    const auto third = part[3] & 0x3FFFFF;
    const double a = scaled(static_cast<double>(first), -53),
                 b = scaled(static_cast<double>(second), -106),
                 c = scaled(static_cast<double>(third), -128);
    const auto turns = sum(a, b);
    auto rest = product({turns.high, turns.low + c}, halfPi);
    if (above != (x < 0))
        rest = {-rest.high, -rest.low};
    return {(x < 0 ? -quarter : quarter) & 3, rest.high, rest.low};
}
inline Angle angle(double x) noexcept {
    return absolute(x) <= 1e5 ? shortAngle(x) : longAngle(x);
}
inline bool isFinite(double x) noexcept {
    return x - x == 0;
}
inline double sin(double x) noexcept { // Below 1.
    return isFinite(x) ? sine(angle(x), 0) : x - x;
}
inline double cos(double x) noexcept { // Below 1.
    return isFinite(x) ? sine(angle(x), 1) : x - x;
}
inline double tan(double x) noexcept { // Below 2.
    if (!isFinite(x))
        return x - x;
    const auto a = angle(x);
    const double s = shortSin(a.rest, a.tail), c = shortCos(a.rest, a.tail);
    return a.quarter & 1 ? -c / s : s / c;
}
inline double atan(double x) noexcept { // Below 2.
    if (x != x)
        return x;
    // The nearest of a few angles, or of their complements, plus a small one.
    static constexpr double places[] = {0, 0.375, 0.625, 0.875};
    static constexpr Pair angles[] = {{0, 0},
                                      {0.35877067027057225, -2.4623815582638635e-17},
                                      {0.5585993153435624, -5.4556305485916264e-18},
                                      {0.7188299996216245, -2.1478388444456983e-17}};
    static constexpr Pair complements[] = {halfPi,
                                           {1.2120256565243244, 3.034500430874847e-17},
                                           {1.0121970114513341, 6.668797050595929e-17},
                                           {0.8519663271732721, -2.831157406069101e-17}};
    const double size = absolute(x);
    const bool large = size > 1;
    if (size > 1e300)
        return x < 0 ? -halfPi.high : halfPi.high;
    const double shown = large ? 1 / size : size;
    const int i = shown < 0.25 ? 0 : shown < 0.5 ? 1 : shown < 0.75 ? 2 : 3;
    const double place = places[i];
    const double t =
        large ? (1 - place * size) / (size + place) : (size - place) / (1 + place * size);
    const double z = t * t;
    double sum = 1.0 / 27;
    for (const double odd :
         {-25.0, 23.0, -21.0, 19.0, -17.0, 15.0, -13.0, 11.0, -9.0, 7.0, -5.0, 3.0})
        sum = sum * z + 1 / odd;
    sum *= z;
    const auto& base = large ? complements[i] : angles[i];
    const double result =
        large ? base.high - ((t - t * sum) - base.low) : base.high + ((t - t * sum) + base.low);
    return x < 0 ? -result : result;
}
inline double tanh(double x) noexcept { // Below 2.
    const double size = absolute(x);
    if (size < 0.55) { // A convergent of the continued fraction of Lambert.
        const double z = x * x;
        const double above = (((z + 594) * z + 45045) * z + 675675) * z;
        const double below = (((z + 630) * z + 51975) * z + 945945) * z + 2027025;
        return x == 0 ? x : x - x * (above / below);
    }
    const double result = size > 22 ? 1 : 1 - 2 / (exp(2 * size) + 1);
    return x < 0 ? -result : result;
}
// x = whole * 2^exponent with whole between 0.7 and 1.42, for x > 0 and finite.
inline double split(double x, double& exponent) noexcept {
    int shift = 0;
    if (x < 2.2250738585072014e-308) {
        x *= 18014398509481984; // 2^54
        shift = -54;
    }
    constexpr std::uint64_t least = 0x3FE6A09E00000000; // About the square root of a half.
    const auto bits = std::bit_cast<std::uint64_t>(x) - least;
    const auto turns = static_cast<std::int64_t>(bits) >> 52;
    exponent = static_cast<double>(turns + shift);
    return std::bit_cast<double>((bits & 0xFFFFFFFFFFFFF) + least);
}
inline double log(double x) noexcept { // Below 1.
    if (!(x > 0))
        return x == 0 ? -1 / absolute(x) : std::bit_cast<double>(std::uint64_t{0x7FF8} << 48);
    if (!isFinite(x))
        return x;
    double k = 0;
    const double f = split(x, k) - 1, s = f / (2 + f), z = s * s, half = 0.5 * f * f;
    double sum = 2.0 / 23;
    for (const double odd : {21.0, 19.0, 17.0, 15.0, 13.0, 11.0, 9.0, 7.0, 5.0, 3.0})
        sum = sum * z + 2 / odd;
    // ln 2 in two parts, as above.
    return k * 6.93147180369123816490e-01 -
           ((half - (s * (half + z * sum) + k * 1.90821492927058770002e-10)) - f);
}
// The logarithm with about 68 bits, for x > 0 and finite.
inline Pair longLog(double x) noexcept {
    double k = 0;
    const double m = split(x, k), f = m - 1;
    const auto below = sum(m, 1);
    const double quotient = f / below.high;
    const auto back = product(quotient, below.high);
    const Pair s =
        sum(quotient, (((f - back.high) - back.low) - quotient * below.low) / below.high);
    const auto z = product(s, s);
    double rest = 2.0 / 25;
    for (const double odd : {23.0, 21.0, 19.0, 17.0, 15.0, 13.0, 11.0, 9.0, 7.0, 5.0})
        rest = rest * z.high + 2 / odd;
    auto factor = sum(0.6666666666666666, rest * z.high);
    factor.low += 3.700743415417188e-17;
    const auto small = product(product(s, z), factor);
    // k times the first part of ln 2 is exact.
    const auto large = sum(k * 0.6931471805598903, 2 * s.high);
    const auto both = sum(large.high, small.high);
    return sum(both.high,
               both.low + (large.low + (2 * s.low + small.low + k * 5.497923018708371e-14)));
}
inline double pow(double x, double y) noexcept { // Below 1. As in C.
    constexpr double infinity = std::bit_cast<double>(std::uint64_t{0x7FF} << 52);
    if (y == 0 || x == 1)
        return 1;
    if (x != x || y != y)
        return x + y;
    const double size = absolute(x);
    // Above 2^53, every double is even.
    const bool whole =
        absolute(y) >= 4503599627370496 || static_cast<double>(static_cast<std::int64_t>(y)) == y;
    const bool odd = whole && absolute(y) < 9007199254740992 && (static_cast<std::int64_t>(y) & 1);
    const double sign = odd && std::bit_cast<std::uint64_t>(x) >> 63 ? -1 : 1;
    if (size == 0 || size == infinity)
        return (size == 0) == (y < 0) ? sign * infinity : sign * 0;
    if (x < 0 && !whole && absolute(y) != infinity)
        return std::bit_cast<double>(std::uint64_t{0x7FF8} << 48);
    if (size == 1)
        return sign;
    if (absolute(y) >= 18446744073709551616.0) // Beyond any double, or nothing.
        return (size > 1) == (y > 0) ? sign * infinity : sign * 0;
    const auto e = product(longLog(size), {y, 0});
    return sign * exp(e.high, e.low);
}
inline double decibelsToGain(double decibels) noexcept { // Below 1. Silence from -160 dB down.
    if (decibels <= -160)
        return 0;
    if (!(decibels < 7000))
        return exp(decibels);
    const auto e = product({decibels, 0}, {0.11512925464970228, 5.7995642524661006e-18});
    return exp(e.high, e.low);
}
inline double gainToDecibels(double gain) noexcept { // Below 2. -160 for silence or less.
    if (!(gain > 1e-8))
        return gain != gain ? gain : -160;
    return log(gain) * 8.685889638065037;
}
inline double lesser(double a, double b) noexcept {
    return a < b ? a : b;
}
inline double greater(double a, double b) noexcept {
    return a > b ? a : b;
}
inline double clamped(double x, double low, double high) noexcept {
    return lesser(greater(x, low), high);
}
// A number of [-1, 1[ that only depends on both arguments, and shows no link between neighbours.
// The mixing steps of SplitMix64, that Sebastiano Vigna gave to the public domain.
inline float noise(std::int32_t seed, std::int32_t position) noexcept {
    auto mixed = (std::uint64_t{static_cast<std::uint32_t>(seed)} << 32 |
                  static_cast<std::uint32_t>(position)) +
                 0x9E3779B97F4A7C15;
    mixed = (mixed ^ mixed >> 30) * 0xBF58476D1CE4E5B9;
    mixed = (mixed ^ mixed >> 27) * 0x94D049BB133111EB;
    mixed ^= mixed >> 31;
    return static_cast<float>(mixed >> 40) * 0x1p-23f - 1;
}
// Equal temperament, 440 Hz for the key 69. Octaves are exact.
inline double noteFrequency(double key) noexcept {
    key = key < -1000 ? -1000 : key > 1000 ? 1000 : key;
    const double octave = runtime::whole((key - 69) / 12);
    const double frequency = 440 * exp((key - 69 - 12 * octave) * 0.05776226504666211);
    return scaled(frequency, octave == octave ? static_cast<int>(octave) : 0);
}
} // namespace cyal::math
