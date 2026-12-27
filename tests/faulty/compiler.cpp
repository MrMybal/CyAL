// Takes the place of the compiler, and fails in the way that CYAL_TEST_FAULT tells.
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
namespace {
std::string variable(const char* name) {
    char text[1024]{};
    const auto size = GetEnvironmentVariableA(name, text, sizeof text);
    return {text, size < sizeof text ? size : 0};
}
// Leaves its number, so that a test can tell whether it still runs.
void sign() {
    std::ofstream(variable("CYAL_TEST_SIGN"), std::ios::app) << GetCurrentProcessId() << '\n';
}
} // namespace
int main(int count, char** values) {
    const auto fault = variable("CYAL_TEST_FAULT");
    if (count > 1 && !std::strcmp(values[1], "child")) {
        sign();
        Sleep(INFINITE);
    }
    if (fault == "hang") { // With a program of its own that hangs as well.
        STARTUPINFOA start{};
        start.cb = sizeof start;
        PROCESS_INFORMATION child{};
        auto command = '"' + std::string(values[0]) + "\" child";
        CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &start,
                       &child);
        sign();
        Sleep(INFINITE);
    }
    if (fault == "crash")
        *reinterpret_cast<volatile int*>(8) = 1;
    if (fault == "abort")
        std::abort();
    if (fault == "memory") {
        constexpr std::size_t part = 64 << 20;
        for (std::size_t total = 0; total < 64ull << 30; total += part)
            if (!VirtualAlloc(nullptr, part, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)) {
                std::cerr << "no memory after " << (total >> 20) << " MB\n";
                return 3;
            }
    }
    if (fault == "message") {
        std::cerr << "something is wrong\n";
        return 2;
    }
    if (fault == "garbage")
        std::ofstream("program.dll", std::ios::binary) << "MZ but nothing that can be loaded";
    if (fault == "another") // A good module, of another program.
        CopyFileA(variable("CYAL_TEST_MODULE").c_str(), "program.dll", FALSE);
    return 0; // Without any module when the fault is "nothing".
}
