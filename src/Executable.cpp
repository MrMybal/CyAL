#include "cyal/Executable.h"
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
namespace cyal {
#ifdef _WIN32
namespace {
class LoadedModule final : public Executable {
  public:
    explicit LoadedModule(HMODULE handle) noexcept : handle_(handle) {}
    ~LoadedModule() override {
        FreeLibrary(handle_);
    }
    LoadedModule(const LoadedModule&) = delete;
    LoadedModule& operator=(const LoadedModule&) = delete;
    bool open() noexcept {
        const auto function = reinterpret_cast<CyalModuleFunction>(
            reinterpret_cast<void*>(GetProcAddress(handle_, CYAL_MODULE_FUNCTION)));
        table_ = function ? function(CYAL_MODULE_ABI) : nullptr;
        return table_ && table_->abi == CYAL_MODULE_ABI && table_->size >= sizeof(CyalModule) &&
               table_->source;
    }
    const CyalModule& table() const noexcept override {
        return *table_;
    }

  private:
    HMODULE handle_;
    const CyalModule* table_ = nullptr;
};
} // namespace
std::shared_ptr<const Executable> loadModule(const std::filesystem::path& path,
                                             std::string& error) {
    std::error_code ignored;
    const auto absolute = std::filesystem::absolute(path, ignored);
    // A module imports nothing: no other folder is searched.
    const auto handle = LoadLibraryExW(absolute.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR);
    if (!handle) {
        error = "it cannot be loaded (Windows error " + std::to_string(GetLastError()) + ")";
        return nullptr;
    }
    auto module = std::make_shared<LoadedModule>(handle);
    if (module->open())
        return module;
    error = "it is not a CyAL module, or it was made for another version of the module interface";
    return nullptr;
}
#else
std::shared_ptr<const Executable> loadModule(const std::filesystem::path&, std::string& error) {
    error = "this version loads modules on Windows only";
    return nullptr;
}
#endif
} // namespace cyal
