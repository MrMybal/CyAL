#pragma once
#include "cyal/Resource.h"
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
// Files that cyalc gives to the resources of a program: a host, never the library, opens them. A
// real one has its own readers, of more formats, and reads the long recordings little by little.
namespace cyal::files {
// WAV: whole numbers of 8 to 32 bits, or floats. With the key and the first loop of its sampler
// chunk, when it has one. Nothing, and the cause, otherwise.
[[nodiscard]] std::optional<Resource::Sound> readWave(std::string_view bytes, std::string& error);
// The usual part of SFZ: <control>, <global>, <master>, <group> and <region>, the keys, the
// velocities and their crossfades, the loops, the turns, the groups and the releases. ignored:
// the opcodes that change something else.
struct Instrument {
    std::vector<Resource::Sound> sounds;
    std::vector<Resource::Zone> zones;
    std::vector<std::string> ignored;
};
[[nodiscard]] std::optional<Instrument>
readSfz(std::string_view text, const std::filesystem::path& folder, std::string& error);
// By the kind that the program declares: a WAV for a sample, an impulse or a wavetable, with waves
// of 2048 frames or a single one; a WAV or an SFZ for a multisample; lines of numbers for the
// models. warning: what was left out.
[[nodiscard]] std::shared_ptr<const Resource> load(const CyalResource& wanted,
                                                   const std::filesystem::path&, std::string& error,
                                                   std::string& warning);
} // namespace cyal::files
