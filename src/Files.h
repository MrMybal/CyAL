#pragma once
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
namespace cyal {
// An antivirus or an indexer may hold a new file for a moment: tries again for a while.
template <class F> bool insist(int attempts, F action) {
    for (int i = 0; !action(); ++i) {
        if (i == attempts)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}
inline std::optional<std::string> readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(file), {}};
    return file ? std::optional(std::move(text)) : std::nullopt;
}
// A folder of ours, removed with its files whatever happens.
struct WorkFolder {
    std::filesystem::path path;
    std::error_code failure;
    explicit WorkFolder(std::filesystem::path p) : path(std::move(p)) {
        if (!std::filesystem::create_directory(path, failure) && !failure)
            failure = std::make_error_code(std::errc::file_exists);
    }
    ~WorkFolder() {
        if (!failure)
            insist(200, [this] {
                std::error_code refused;
                std::filesystem::remove_all(path, refused);
                return !refused;
            });
    }
    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;
};
} // namespace cyal
