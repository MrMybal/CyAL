#include "Files.h"
#include "cyal/Native.h"
#include "native/Llvm.h"
#include "native/Support.h"
#include <fstream>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
namespace cyal::native {
namespace {
namespace fs = std::filesystem;
// Runs a program without a window. Gives what it wrote, or nothing when it cannot start.
bool execute(const fs::path& program, const std::wstring& arguments, DWORD& code,
             std::string& output) {
    SECURITY_ATTRIBUTES inherited{sizeof inherited, nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &inherited, 0))
        return false;
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW start{};
    start.cb = sizeof start;
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdOutput = start.hStdError = write;
    PROCESS_INFORMATION process{};
    auto command = L'"' + program.wstring() + L'"' + arguments;
    const bool started = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &start, &process) != 0;
    CloseHandle(write);
    if (started) {
        char part[4096];
        for (DWORD size = 0; ReadFile(read, part, sizeof part, &size, nullptr) && size;)
            output.append(part, size);
        WaitForSingleObject(process.hProcess, INFINITE);
        GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    CloseHandle(read);
    return started;
}
} // namespace
bool link(const ObjectCode& code, const fs::path& module, std::string& error) {
    fs::path linker;
    for (const auto& folder : {llvm::programFolder(), fs::path(CYAL_LLVM_FOLDER)})
        if (linker.empty() && fs::exists(folder / "lld-link.exe"))
            linker = folder / "lld-link.exe";
    if (linker.empty()) {
        error = "lld-link.exe is missing beside the program";
        return false;
    }
    std::error_code failure;
    const auto target = fs::absolute(module, failure);
    // Beside the module, so that the last step is a mere renaming. The file already has its final
    // name there: a module contains it.
    static long counter = 0;
    const WorkFolder folder(target.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) +
                            L"." + std::to_wstring(InterlockedIncrement(&counter)));
    const auto object = folder.path / "module.obj", made = folder.path / target.filename();
    if (!folder.failure) {
        std::ofstream file(object, std::ios::binary);
        file.write(code.bytes.data(), static_cast<std::streamsize>(code.bytes.size()));
        file.flush();
        if (!file)
            failure = std::make_error_code(std::errc::io_error);
    }
    if (folder.failure || failure) {
        error = "the folder of the module cannot be written";
        return false;
    }
    // No library at all: a missing function is an error here. Same input, same file.
    const auto arguments = L" /nologo /dll /noentry /nodefaultlib /noimplib /machine:x64 /Brepro"
                           L" /opt:ref /opt:icf /export:cyal_module \"/out:" +
                           made.wstring() + L"\" \"" + object.wstring() + L'"';
    DWORD status = 0;
    std::string output;
    if (!execute(linker, arguments, status, output)) {
        error = "lld-link.exe cannot be started";
        return false;
    }
    if (status != 0) {
        error = output.empty() ? "lld-link.exe failed" : output;
        return false;
    }
    if (!insist(20, [&] {
            return MoveFileExW(made.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
        })) {
        error = "the module cannot be written; a program may be using it (Windows error " +
                std::to_string(GetLastError()) + ")";
        return false;
    }
    return true;
}
std::string manifest(const Program& program, const fs::path& module) {
    const auto name = module.filename().u8string();
    std::string file;
    for (const auto c : name) // A file name has no quotation mark and no backslash.
        file += static_cast<char>(c);
    const auto field = [](const char* key, const std::string& value) {
        return std::string("  \"") + key + "\": \"" + value + "\",\n";
    };
    const auto description = toJson(program); // An object, whose members follow those of the file.
    return "{\n" + field("library", file) + field("function", CYAL_MODULE_FUNCTION) +
           "  \"abi\": " + std::to_string(CYAL_MODULE_ABI) + ",\n" +
           field("target", "x86_64-pc-windows-msvc") + field("processor", "x86-64") +
           field("compiler", std::string("CyAL ") + version() + ", LLVM " CYAL_LLVM_VERSION) +
           field("source", program.table().source) +
           field("primitives", "CyDSP " CYAL_CYDSP_VERSION) + field("support", supportFingerprint) +
           description.substr(description.find('\n') + 1);
}
} // namespace cyal::native
