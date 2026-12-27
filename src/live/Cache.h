#pragma once
#include "Fingerprint.h"
#include "cyal/Executable.h"
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
namespace cyal {
// Compiled modules kept in a folder. Each file is a module followed by its fingerprint, and is
// put in place in one step: it is whole, or it is not there. Its name gives the program and the
// compiler, so that a file is never replaced by another meaning. Several threads may use it.
class Cache {
  public:
    // Also removes what an interrupted application left there long ago.
    Cache(std::filesystem::path folder, std::uint64_t maximumBytes);
    // The module of this program made by this compiler, or by any one when it is null. A damaged
    // file is refused, counted and removed. Null when there is none.
    [[nodiscard]] std::shared_ptr<const Executable> find(const std::string& source,
                                                         const Fingerprint* compiler);
    // Moves a new module into the folder and loads it. Null with a reason.
    [[nodiscard]] std::shared_ptr<const Executable> add(const std::filesystem::path& made,
                                                        const std::string& source,
                                                        const Fingerprint& compiler,
                                                        std::string& error);
    // A name for a new folder, inside this one so that files move in one step.
    [[nodiscard]] std::filesystem::path newFolder() const;
    [[nodiscard]] std::uint64_t refused() const;

  private:
    [[nodiscard]] std::shared_ptr<const Executable> open(const std::filesystem::path&,
                                                         const std::string& source,
                                                         std::string& error, bool& damaged);
    void clean();
    std::filesystem::path folder_;
    std::uint64_t maximumBytes_;
    mutable std::mutex mutex_;
    std::map<std::filesystem::path, std::weak_ptr<const Executable>> loaded_;
    std::uint64_t refused_ = 0;
};
} // namespace cyal
