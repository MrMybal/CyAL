#pragma once
#include "cyal/Program.h"
#include <filesystem>
#include <map>
#include <string>
#include <vector>
namespace cyal {
// The modules of a few folders: their files with the extension .cyal, each one under the name that
// its line `module name;` gives. The name of the file does not matter. Folders inside are left out.
class Library {
  public:
    Library() = default;
    explicit Library(std::vector<std::filesystem::path> folders);
    // Reads the folders again.
    void refresh();
    // Two files that give the same module are a problem, reported when it is imported.
    [[nodiscard]] FoundModule find(std::string_view module) const;
    [[nodiscard]] std::vector<std::string> modules() const; // Sorted.
    // Keeps its own copy of what is known now.
    [[nodiscard]] Finder finder() const;

  private:
    std::vector<std::filesystem::path> folders_;
    std::map<std::string, std::vector<std::shared_ptr<const SourceFile>>, std::less<>> files_;
};
} // namespace cyal
