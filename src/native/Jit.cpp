#include "cyal/Native.h"
#include "native/Llvm.h"
#include <algorithm>
#include <iterator>
#include <span>
#include <vector>
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
namespace cyal::native {
namespace {
using namespace llvm;
constexpr std::size_t page = 4096;
// All the sections of a module in one range of addresses: its parts refer to each other with
// 32-bit distances, and Windows needs a common base to walk the stack through them. A page is
// never both writable and executable. Sections of the same kind share their pages: LLVM makes one
// for each constant, and constants at the start of separate pages would all want the same place
// in the cache of the processor.
class ModuleMemory {
  public:
    explicit ModuleMemory(std::size_t size)
        : size_(size), base_(static_cast<std::uint8_t*>(
                           VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_READWRITE))) {}
    ~ModuleMemory() {
        if (!functions_.empty())
            RtlDeleteFunctionTable(functions_.data());
        if (base_)
            VirtualFree(base_, 0, MEM_RELEASE);
    }
    ModuleMemory(const ModuleMemory&) = delete;
    ModuleMemory& operator=(const ModuleMemory&) = delete;
    std::uint8_t* allocate(std::size_t size, unsigned alignment, std::string_view name,
                           DWORD protection) {
        if (!base_ || alignment > page)
            return nullptr;
        const auto step = std::max<std::size_t>(alignment, 1);
        auto area = std::find_if(areas_.rbegin(), areas_.rend(),
                                 [&](const Area& a) { return a.protection == protection; });
        auto at = area == areas_.rend() ? 0 : (area->used + step - 1) / step * step;
        if (area == areas_.rend() || area->size < at || area->size - at < size) {
            const auto pages = (std::max<std::size_t>(size, 1) + page - 1) / page * page;
            if (size_ - used_ < pages ||
                !VirtualAlloc(base_ + used_, pages, MEM_COMMIT, PAGE_READWRITE))
                return nullptr;
            areas_.push_back({base_ + used_, pages, 0, protection});
            used_ += pages;
            area = areas_.rbegin();
            at = 0;
        }
        auto* start = area->start + at;
        area->used = at + size;
        if (name == ".pdata")
            unwinding_.push_back({reinterpret_cast<const RUNTIME_FUNCTION*>(start),
                                  size / sizeof(RUNTIME_FUNCTION)});
        return start;
    }
    bool finish() {
        for (const auto& a : areas_) {
            DWORD before = 0;
            if (!VirtualProtect(a.start, a.size, a.protection, &before))
                return false;
            if (a.protection == PAGE_EXECUTE_READ)
                FlushInstructionCache(GetCurrentProcess(), a.start, a.size);
        }
        // For debuggers and crash reports: one sorted list, gathered from the lists of each group
        // of functions. LLVM leaves empty places at their ends.
        for (const auto& list : unwinding_)
            std::copy_if(list.begin(), list.end(), std::back_inserter(functions_),
                         [](const RUNTIME_FUNCTION& f) { return f.EndAddress != 0; });
        unwinding_.clear();
        std::sort(functions_.begin(), functions_.end(),
                  [](const auto& a, const auto& b) { return a.BeginAddress < b.BeginAddress; });
        if (!functions_.empty() &&
            !RtlAddFunctionTable(functions_.data(), static_cast<DWORD>(functions_.size()),
                                 reinterpret_cast<DWORD64>(base_)))
            functions_.clear();
        return true;
    }

  private:
    struct Area {
        std::uint8_t* start;
        std::size_t size, used;
        DWORD protection;
    };
    std::size_t size_, used_ = 0;
    std::uint8_t* base_;
    std::vector<Area> areas_;
    std::vector<std::span<const RUNTIME_FUNCTION>> unwinding_;
    std::vector<RUNTIME_FUNCTION> functions_;
};
class JitModule final : public Executable {
  public:
    explicit JitModule(const Api& api) : api_(api) {}
    ~JitModule() override {
        if (jit_)
            (void)message(api_, api_.OrcDisposeLLJIT(jit_));
    }
    JitModule(const JitModule&) = delete;
    JitModule& operator=(const JitModule&) = delete;
    const CyalModule& table() const noexcept override {
        return *table_;
    }
    bool open(const ObjectCode& code, std::string& error) {
        // More than every section on its own pages.
        size_ = 2 * code.bytes.size() + 256 * page;
        auto* builder = api_.OrcCreateLLJITBuilder();
        api_.OrcLLJITBuilderSetObjectLinkingLayerCreator(
            builder,
            [](void* self, Session session, const char*) {
                return static_cast<JitModule*>(self)->objectLayer(session);
            },
            this);
        if (error = message(api_, api_.OrcCreateLLJIT(&jit_, builder)); !error.empty()) {
            jit_ = nullptr;
            return false;
        }
        // The first message says more than the one of the search below.
        std::string details;
        struct Reports {
            const Api& api;
            std::string& text;
        } reports{api_, details};
        auto* session = api_.OrcLLJITGetExecutionSession(jit_);
        api_.OrcExecutionSessionSetErrorReporter(
            session,
            [](void* to, Error e) {
                auto& all = *static_cast<Reports*>(to);
                const auto text = message(all.api, e);
                if (all.text.empty())
                    all.text = text;
            },
            &reports);
        auto* copy = api_.CreateMemoryBufferWithMemoryRangeCopy(code.bytes.data(),
                                                                code.bytes.size(), "module");
        error = message(api_,
                        api_.OrcLLJITAddObjectFile(jit_, api_.OrcLLJITGetMainJITDylib(jit_), copy));
        std::uint64_t address = 0;
        if (error.empty())
            error = message(api_, api_.OrcLLJITLookup(jit_, &address, CYAL_MODULE_FUNCTION));
        api_.OrcExecutionSessionSetErrorReporter(
            session, [](void* api, Error e) { (void)message(*static_cast<const Api*>(api), e); },
            const_cast<Api*>(&api_));
        if (!error.empty()) {
            error = details.empty() ? error : details;
            return false;
        }
        table_ = reinterpret_cast<CyalModuleFunction>(address)(CYAL_MODULE_ABI);
        return table_ != nullptr;
    }

  private:
    ObjectLayer objectLayer(Session session) {
        return api_.OrcCreateRTDyldObjectLinkingLayerWithMCJITMemoryManagerLikeCallbacks(
            session, this,
            [](void* self) -> void* {
                return new ModuleMemory(static_cast<JitModule*>(self)->size_);
            },
            [](void*) {},
            [](void* memory, std::uintptr_t size, unsigned alignment, unsigned, const char* name) {
                return static_cast<ModuleMemory*>(memory)->allocate(size, alignment, name,
                                                                    PAGE_EXECUTE_READ);
            },
            [](void* memory, std::uintptr_t size, unsigned alignment, unsigned, const char* name,
               Bool readOnly) {
                return static_cast<ModuleMemory*>(memory)->allocate(
                    size, alignment, name, readOnly ? PAGE_READONLY : PAGE_READWRITE);
            },
            [](void* memory, char**) -> Bool {
                return !static_cast<ModuleMemory*>(memory)->finish();
            },
            [](void* memory) { delete static_cast<ModuleMemory*>(memory); });
    }
    const Api& api_;
    std::size_t size_ = 0;
    Jit jit_ = nullptr;
    const CyalModule* table_ = nullptr;
};
} // namespace
std::shared_ptr<const Executable> load(const ObjectCode& code, std::string& error) {
    const auto* api = llvm::load(error);
    if (!api)
        return nullptr;
    auto module = std::make_shared<JitModule>(*api);
    if (module->open(code, error))
        return module;
    if (error.empty())
        error = "the code cannot be loaded";
    return nullptr;
}
} // namespace cyal::native
