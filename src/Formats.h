#pragma once
#include <cstdint>
#include <string_view>
namespace cyal {
// Formats of an audio signal, by the names that CyDSP and CyAudioCore use as well. The order of
// the channels is in Module.h.
struct Format {
    std::string_view name;
    std::uint32_t channels;
};
inline constexpr Format formats[] = {{"mono", 1}, {"stereo", 2}, {"lcr", 3}, {"quad", 4},
                                     {"5.0", 5},  {"5.1", 6},    {"7.0", 7}, {"7.1", 8}};
// Units of a parameter, by CYAL_UNIT_NONE and the following ones.
inline constexpr std::string_view units[] = {"none",     "hertz",   "seconds",   "milliseconds",
                                             "decibels", "gain",    "semitones", "metres",
                                             "degrees",  "percent", "beats"};
} // namespace cyal
