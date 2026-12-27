#pragma once
#include "cyal/Program.h"
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
namespace cyal {
struct BuilderOptions {
    std::filesystem::path compiler; // The cyalc program. Without it, only the cache answers.
    // Folder of the compiled modules, created when it is missing. Several applications may share
    // it. It can be deleted at any time: everything is compiled again from the sources.
    std::filesystem::path cache;
    std::uint64_t cacheBytes = 64ull << 20; // The modules used least recently are removed first.
    unsigned workers = 2;                   // Compilations at the same time.
    // Groups the edits of one document: waits until none came for this long.
    std::chrono::milliseconds quiet{50};
    std::chrono::milliseconds timeout{30000}; // The compiler is stopped after this time.
    std::uint64_t compilerBytes = 2ull << 30; // Memory that a compilation may use.
};
// Machine code for one revision of one document.
struct Build {
    std::uint64_t document = 0, revision = 0;
    std::shared_ptr<const Executable> executable; // Null when it failed.
    std::string error;                            // Reason of the failure.
    bool fromCache = false;
    std::chrono::microseconds time{0}; // From the request, the grouping of the edits included.
};
// Compiles programs to machine code in other processes: a crash, a blockage or an excess of
// memory of the compiler only loses the answer. Meanwhile, a host plays the program itself,
// which gives the same samples. Any thread but the audio thread may call it.
class Builder {
  public:
    struct Counters {
        std::uint64_t compiled = 0; // Finished by a compiler.
        std::uint64_t fromCache = 0, failed = 0;
        std::uint64_t stopped = 0; // Compilers interrupted because a newer revision came.
        std::uint64_t refused = 0; // Damaged files of the cache.
    };
    explicit Builder(BuilderOptions);
    ~Builder(); // Stops what is in progress.
    Builder(const Builder&) = delete;
    Builder& operator=(const Builder&) = delete;
    // Replaces what was asked before for the same document, even when it is being compiled.
    // Documents have any number that the host chooses.
    void request(std::uint64_t document, std::uint64_t revision, std::shared_ptr<const Program>);
    // Nothing more comes for this document.
    void forget(std::uint64_t document);
    // The next answer, in the order they are ready, waiting at most this long. Each one is for
    // the latest revision asked for its document at this moment.
    [[nodiscard]] std::optional<Build> next(std::chrono::milliseconds wait = {});
    [[nodiscard]] Counters counters() const;

  private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace cyal
