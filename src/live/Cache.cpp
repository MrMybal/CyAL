#include "live/Cache.h"
#include "Files.h"
#include <algorithm>
#include <atomic>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
namespace cyal {
namespace fs = std::filesystem;
namespace {
constexpr std::string_view mark = "CyAL cache 1\n"; // Then the fingerprint, in hexadecimal.
constexpr std::size_t sourceDigits = 32, compilerDigits = 16, sealSize = mark.size() + 64;
constexpr std::string_view workPrefix = "work-";
std::optional<std::string> read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(file), {}};
    return file ? std::optional(std::move(bytes)) : std::nullopt;
}
// Covers the whole identity: a file under a wrong name is refused as well.
std::string seal(const std::string& name, const std::string& source, std::string_view module) {
    return std::string(mark) +
           toHex(fingerprint(name + '\n' + source + '\n' + toHex(fingerprint(module))));
}
bool isHex(std::string_view text) noexcept {
    return std::all_of(text.begin(), text.end(),
                       [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}
// The files of this cache. Nothing else is ever touched in the folder.
bool isModule(const std::string& name) noexcept {
    const std::string_view text = name;
    return text.size() == sourceDigits + 1 + compilerDigits + 4 && text[sourceDigits] == '-' &&
           text.ends_with(".dll") && isHex(text.substr(0, sourceDigits)) &&
           isHex(text.substr(sourceDigits + 1, compilerDigits));
}
std::string nameOf(const fs::path& path) {
    std::string name;
    for (const auto c : path.filename().u8string())
        name += static_cast<char>(c);
    return name;
}
bool move(const fs::path& from, const fs::path& to) noexcept {
#ifdef _WIN32
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    std::error_code failure;
    fs::rename(from, to, failure);
    return !failure;
#endif
}
struct File {
    fs::path path;
    fs::file_time_type time;
    std::uint64_t bytes = 0;
};
std::vector<File> modules(const fs::path& folder) {
    std::vector<File> files;
    std::error_code failure, ignored;
    for (fs::directory_iterator i(folder, failure), end; !failure && i != end; i.increment(failure))
        if (isModule(nameOf(i->path())))
            files.push_back({i->path(), i->last_write_time(ignored), i->file_size(ignored)});
    std::sort(files.begin(), files.end(),
              [](const File& a, const File& b) { return a.time > b.time; }); // Latest first.
    return files;
}
} // namespace
Cache::Cache(fs::path folder, std::uint64_t maximumBytes)
    : folder_(std::move(folder)), maximumBytes_(maximumBytes) {
    std::error_code failure;
    fs::create_directories(folder_, failure);
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(24);
    std::vector<fs::path> left;
    for (fs::directory_iterator i(folder_, failure), end; !failure && i != end;
         i.increment(failure)) {
        std::error_code ignored;
        if (nameOf(i->path()).starts_with(workPrefix) && i->is_directory(ignored) &&
            i->last_write_time(ignored) < old)
            left.push_back(i->path());
    }
    for (const auto& path : left)
        fs::remove_all(path, failure);
    clean();
}
fs::path Cache::newFolder() const {
    static std::atomic<std::uint32_t> count{0};
    static const auto own = std::random_device{}(); // Several applications may share the folder.
    return folder_ /
           (std::string(workPrefix) + std::to_string(own) + '-' + std::to_string(++count));
}
std::uint64_t Cache::refused() const {
    const std::lock_guard lock(mutex_);
    return refused_;
}
std::shared_ptr<const Executable> Cache::open(const fs::path& path, const std::string& source,
                                              std::string& error, bool& damaged) {
    if (auto known = loaded_[path].lock())
        return known;
    loaded_.erase(path);
    const auto bytes = read(path);
    const auto name = nameOf(path);
    if (!bytes) { // Held by another program for a moment, perhaps: it is not our decision.
        error = "the file cannot be read";
        return nullptr;
    }
    damaged = true;
    if (bytes->size() < sealSize ||
        std::string_view(*bytes).substr(bytes->size() - sealSize) !=
            seal(name, source, std::string_view(*bytes).substr(0, bytes->size() - sealSize))) {
        error = "the file is damaged";
        return nullptr;
    }
    auto module = loadModule(path, error);
    if (module && module->table().source != source) {
        error = "the compiler and this application are not the same version of CyAL";
        return nullptr;
    }
    if (module) {
        loaded_[path] = module;
        damaged = false;
        error.clear();
    }
    return module;
}
std::shared_ptr<const Executable> Cache::find(const std::string& source,
                                              const Fingerprint* compiler) {
    const std::lock_guard lock(mutex_);
    std::vector<fs::path> candidates;
    const auto start = source.substr(0, sourceDigits) + '-';
    if (compiler)
        candidates.push_back(folder_ /
                             (start + toHex(*compiler).substr(0, compilerDigits) + ".dll"));
    else
        for (const auto& file : modules(folder_))
            if (nameOf(file.path).starts_with(start))
                candidates.push_back(file.path);
    for (const auto& path : candidates) {
        std::error_code ignored;
        if (!fs::exists(path, ignored))
            continue;
        std::string error;
        bool damaged = false;
        if (auto module = open(path, source, error, damaged)) {
            fs::last_write_time(path, fs::file_time_type::clock::now(), ignored); // Just used.
            return module;
        }
        if (damaged) {
            ++refused_;
            fs::remove(path, ignored);
        }
    }
    return nullptr;
}
std::shared_ptr<const Executable> Cache::add(const fs::path& made, const std::string& source,
                                             const Fingerprint& compiler, std::string& error) {
    const auto name =
        source.substr(0, sourceDigits) + '-' + toHex(compiler).substr(0, compilerDigits) + ".dll";
    const auto bytes = read(made);
    if (!bytes) {
        error = "the compiler made no module";
        return nullptr;
    }
    // Another file: an antivirus may still be reading the first one.
    auto sealed = made;
    sealed += ".sealed";
    std::ofstream file(sealed, std::ios::binary);
    file << *bytes << seal(name, source, *bytes);
    file.close();
    const auto path = folder_ / name;
    // Another application may have made the same module, and be using it.
    std::shared_ptr<const Executable> same;
    if (!file || !insist(20, [&] {
            return move(sealed, path) || (same = find(source, &compiler)) != nullptr;
        })) {
        error = "the module cannot be written in the cache";
        return nullptr;
    }
    if (same)
        return same;
    const std::lock_guard lock(mutex_);
    bool damaged = false;
    std::shared_ptr<const Executable> module;
    insist(20, [&] {
        module = open(path, source, error, damaged);
        return module || damaged;
    });
    if (!module) {
        std::error_code ignored;
        fs::remove(path, ignored);
    }
    clean();
    return module;
}
void Cache::clean() {
    std::uint64_t total = 0;
    bool first = true;
    for (const auto& file : modules(folder_)) {
        total += file.bytes;
        std::error_code inUse; // Then it stays until next time.
        if (total > maximumBytes_ && !first)
            fs::remove(file.path, inUse);
        first = false;
    }
}
} // namespace cyal
