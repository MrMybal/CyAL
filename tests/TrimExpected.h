#pragma once
// Inputs, events and outputs of the first milestone, written before the language existed.
// Nothing here depends on the parser, the plan or the evaluator.
#include <array>
#include <cstdint>
namespace test::trim {
inline constexpr std::uint32_t frames = 4;
using Stereo = std::array<std::array<float, frames>, 2>;
inline constexpr Stereo input{{{1.f, 1.f, 1.f, 1.f}, {-0.5f, -0.5f, -0.5f, -0.5f}}};
// Gain at its initial value, 0.5.
inline constexpr Stereo initial{{{0.5f, 0.5f, 0.5f, 0.5f}, {-0.25f, -0.25f, -0.25f, -0.25f}}};
// The gain becomes 1 at frame 2, without a ramp.
inline constexpr std::uint32_t eventFrame = 2;
inline constexpr double eventValue = 1.0;
inline constexpr Stereo changed{{{0.5f, 0.5f, 1.f, 1.f}, {-0.25f, -0.25f, -0.5f, -0.5f}}};
// A second gain of 0.5 inserted from the graph, before the output.
inline constexpr Stereo twice{{{0.25f, 0.25f, 0.25f, 0.25f}, {-0.125f, -0.125f, -0.125f, -0.125f}}};
// The same event on the first gain: the second one is not affected.
inline constexpr Stereo twiceChanged{
    {{0.25f, 0.25f, 0.5f, 0.5f}, {-0.125f, -0.125f, -0.25f, -0.25f}}};
} // namespace test::trim
