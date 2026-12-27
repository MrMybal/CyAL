#include "native/Llvm.h"
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
namespace cyal::native::llvm {
std::filesystem::path programFolder() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return std::filesystem::path(path).parent_path();
}
std::string message(const Api& api, Error error) {
    if (!error)
        return {};
    auto* text = api.GetErrorMessage(error);
    std::string result = text;
    api.DisposeErrorMessage(text);
    return result.empty() ? "unknown error of LLVM" : result;
}
namespace {
struct Loaded {
    Api api;
    std::string error;
    Loaded() {
        HMODULE library = nullptr;
        for (const auto& folder : {programFolder(), std::filesystem::path(CYAL_LLVM_FOLDER)})
            if (const auto path = folder / "LLVM-C.dll"; !library && std::filesystem::exists(path))
                library =
                    LoadLibraryExW(path.c_str(), nullptr,
                                   LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!library) {
            error = "LLVM-C.dll " CYAL_LLVM_VERSION " is missing beside the program";
            return;
        }
        const auto find = [&](const char* name) {
            const auto found = reinterpret_cast<void*>(GetProcAddress(library, name));
            if (!found && error.empty())
                error = "LLVM-C.dll has no function " + std::string(name);
            return found;
        };
#define FIND(result, name, parameters)                                                             \
    api.name = reinterpret_cast<result(*) parameters>(find("LLVM" #name));
        CYAL_LLVM_FUNCTIONS(FIND)
#undef FIND
        if (!error.empty())
            return;
        unsigned major = 0, minor = 0, patch = 0;
        api.GetVersion(&major, &minor, &patch);
        const auto version =
            std::to_string(major) + '.' + std::to_string(minor) + '.' + std::to_string(patch);
        if (version != CYAL_LLVM_VERSION) {
            error = "LLVM-C.dll has version " + version + ", CyAL needs " CYAL_LLVM_VERSION;
            return;
        }
        api.InitializeX86TargetInfo();
        api.InitializeX86Target();
        api.InitializeX86TargetMC();
        api.InitializeX86AsmPrinter();
        api.InitializeX86AsmParser();
    }
};
} // namespace
const Api* load(std::string& error) {
    static const Loaded loaded;
    error = loaded.error;
    return error.empty() ? &loaded.api : nullptr;
}
} // namespace cyal::native::llvm
