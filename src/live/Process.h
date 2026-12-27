#pragma once
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
namespace cyal {
// Interrupts a process from another thread. It stays set.
class StopSignal {
  public:
    StopSignal();
    ~StopSignal();
    StopSignal(const StopSignal&) = delete;
    StopSignal& operator=(const StopSignal&) = delete;
    void set() noexcept;
    [[nodiscard]] void* handle() const noexcept {
        return handle_;
    }

  private:
    void* handle_;
};
struct ProcessRequest {
    std::filesystem::path program;
    std::wstring arguments;
    std::filesystem::path folder; // Where it works.
    std::filesystem::path output; // File that receives what it writes.
    std::chrono::milliseconds timeout{0};
    std::uint64_t bytes = 0; // Of memory, for it and the programs it starts.
};
enum class ProcessEnd : std::uint8_t { exited, notStarted, timeout, stopped };
// Runs a program without a window, below the normal priority, and waits for its end. Whatever
// happens, this application included, neither it nor the programs it started stay behind.
[[nodiscard]] ProcessEnd run(const ProcessRequest&, const StopSignal&, std::uint32_t& code);
} // namespace cyal
