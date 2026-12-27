#pragma once
#include <atomic>
#include <chrono>
#include <filesystem>
#include <random>
#include <string>
#include <thread>
namespace test {
// A file name of this process, in a folder removed at its end: a module cannot be deleted while
// it is loaded.
inline std::filesystem::path newFile(const std::string& extension) {
    struct Folder {
        std::filesystem::path path;
        Folder() {
            std::random_device random;
            path = std::filesystem::temp_directory_path() /
                   ("cyal-tests-" + std::to_string(random()) + '-' + std::to_string(random()));
            std::filesystem::create_directories(path);
        }
        ~Folder() {
            // An antivirus may hold a new file for a moment.
            std::error_code refused;
            for (int i = 0; i < 100 && (!i || refused); ++i) {
                if (i)
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                std::filesystem::remove_all(path, refused);
            }
        }
    };
    static const Folder folder;
    static std::atomic<int> next{0};
    return folder.path / ("file" + std::to_string(++next) + extension);
}
} // namespace test
