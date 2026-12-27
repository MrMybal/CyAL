#pragma once
#include "cyal/Program.h"
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
// Machine code for the entries of a program, with LLVM. Available on Windows x64 when CyAL was
// built with it (library CyALNative). Never on the audio thread: this takes a fraction of a
// second and allocates.
namespace cyal::native {
// One module as an object file, the same bytes whatever is done with it. It needs no other file.
struct ObjectCode {
    std::vector<char> bytes;
    // Functions that a frame still calls. Empty when everything was put in place.
    std::vector<std::string> calls;
    std::string text; // What LLVM received to emit, when asked for.
};
struct GenerateOptions {
    bool keepText = false;
};
// Each function gives an empty result and a reason when it fails.
[[nodiscard]] std::shared_ptr<const ObjectCode> generate(const Program&, std::string& error,
                                                         const GenerateOptions& = {});
// Runs the code in this process, at once.
[[nodiscard]] std::shared_ptr<const Executable> load(const ObjectCode&, std::string& error);
// Writes a module that a host loads with loadModule, or without CyAL at all. lld-link is searched
// beside the program, then where the build found LLVM. An existing file is replaced at the end.
[[nodiscard]] bool link(const ObjectCode&, const std::filesystem::path& module, std::string& error);
// Describes a module file to a host that has not loaded it: file, versions, and its entries.
[[nodiscard]] std::string manifest(const Program&, const std::filesystem::path& module);
} // namespace cyal::native
