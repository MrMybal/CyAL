#include "live/Process.h"
#ifdef _WIN32
#include <algorithm>
#include <vector>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
namespace cyal {
#ifdef _WIN32
namespace {
struct Handle {
    HANDLE value = nullptr;
    explicit Handle(HANDLE h) noexcept : value(h == INVALID_HANDLE_VALUE ? nullptr : h) {}
    ~Handle() {
        if (value)
            CloseHandle(value);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};
// Holds the program and all those it starts: closing it ends them.
bool limit(HANDLE job, std::uint64_t bytes) noexcept {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
                                              JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION |
                                              JOB_OBJECT_LIMIT_JOB_MEMORY;
    limits.JobMemoryLimit = static_cast<SIZE_T>(bytes);
    return SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits,
                                   sizeof limits) != 0;
}
void waitForAll(HANDLE job) noexcept {
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION state{};
    for (int i = 0; i < 200; ++i) {
        if (!QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &state,
                                       sizeof state, nullptr) ||
            state.ActiveProcesses == 0)
            return;
        Sleep(5);
    }
}
} // namespace
StopSignal::StopSignal() : handle_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
StopSignal::~StopSignal() {
    if (handle_)
        CloseHandle(handle_);
}
void StopSignal::set() noexcept {
    if (handle_)
        SetEvent(handle_);
}
ProcessEnd run(const ProcessRequest& request, const StopSignal& stop, std::uint32_t& code) {
    SECURITY_ATTRIBUTES inherited{sizeof inherited, nullptr, TRUE};
    const Handle output(CreateFileW(request.output.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                    &inherited, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    const Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!output.value || !job.value || !stop.handle() || !limit(job.value, request.bytes))
        return ProcessEnd::notStarted;
    // This file only: the host may have other handles that must not leave it.
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> memory(size);
    const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size))
        return ProcessEnd::notStarted;
    HANDLE shared = output.value;
    STARTUPINFOEXW start{};
    start.StartupInfo.cb = sizeof start;
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdOutput = start.StartupInfo.hStdError = shared;
    start.lpAttributeList = list;
    PROCESS_INFORMATION process{};
    auto command = L'"' + request.program.wstring() + L"\" " + request.arguments;
    // Suspended until it is in the job: nothing escapes.
    const bool started =
        UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &shared,
                                  sizeof shared, nullptr, nullptr) &&
        CreateProcessW(request.program.c_str(), command.data(), nullptr, nullptr, TRUE,
                       CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT |
                           BELOW_NORMAL_PRIORITY_CLASS,
                       nullptr, request.folder.c_str(), &start.StartupInfo, &process);
    DeleteProcThreadAttributeList(list);
    if (!started)
        return ProcessEnd::notStarted;
    const Handle own(process.hProcess), thread(process.hThread);
    if (!AssignProcessToJobObject(job.value, own.value)) {
        TerminateProcess(own.value, 1);
        WaitForSingleObject(own.value, INFINITE);
        return ProcessEnd::notStarted;
    }
    ResumeThread(thread.value);
    const HANDLE awaited[] = {own.value, stop.handle()};
    const auto wait = static_cast<DWORD>(
        std::clamp<std::int64_t>(request.timeout.count(), 0, INFINITE - std::int64_t{1}));
    const auto first = WaitForMultipleObjects(2, awaited, FALSE, wait);
    auto end = ProcessEnd::exited;
    if (first != WAIT_OBJECT_0)
        end = first == WAIT_OBJECT_0 + 1 ? ProcessEnd::stopped : ProcessEnd::timeout;
    DWORD status = 1;
    if (end == ProcessEnd::exited)
        GetExitCodeProcess(own.value, &status);
    code = status;
    TerminateJobObject(job.value, 1);
    waitForAll(job.value); // Their files can be removed from now on.
    return end;
}
#else
StopSignal::StopSignal() : handle_(nullptr) {}
StopSignal::~StopSignal() = default;
void StopSignal::set() noexcept {}
ProcessEnd run(const ProcessRequest&, const StopSignal&, std::uint32_t&) {
    return ProcessEnd::notStarted; // Machine code exists for Windows only.
}
#endif
} // namespace cyal
