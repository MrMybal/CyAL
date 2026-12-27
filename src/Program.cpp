#include "cyal/Program.h"
#include "Fingerprint.h"
#include "Loader.h"
#include "plan/CompiledEntry.h"
#include "plan/Lowering.h"
#include <algorithm>
#include <utility>
namespace cyal {
struct Program::Data {
    std::string module, code, fingerprint;
    std::vector<std::string> imported;
    std::vector<EntryDescription> entries;
    std::vector<std::unique_ptr<const CompiledEntry>> compiled; // Same order.
    std::vector<const CyalEntry*> shown;
    CyalModule table{};
};
Program::Program(std::unique_ptr<const Data> data) noexcept : data_(std::move(data)) {}
Program::~Program() = default;
const std::string& Program::module() const noexcept {
    return data_->module;
}
const std::vector<EntryDescription>& Program::entries() const noexcept {
    return data_->entries;
}
const EntryDescription* Program::find(std::string_view entry) const noexcept {
    for (const auto& e : data_->entries)
        if (e.name == entry)
            return &e;
    return nullptr;
}
const CyalModule& Program::table() const noexcept {
    return data_->table;
}
const CompiledEntry* Program::compiled(std::string_view entry) const noexcept {
    const auto* found = find(entry);
    return found ? data_->compiled[static_cast<std::size_t>(found - data_->entries.data())].get()
                 : nullptr;
}
const std::string& Program::code() const noexcept {
    return data_->code;
}
const std::vector<std::string>& Program::importedCode() const noexcept {
    return data_->imported;
}
const char* version() noexcept {
    return CYAL_VERSION;
}
namespace {
std::string codeOf(const SourceFile& source, const syntax::File& file) {
    std::string code;
    for (const auto& token : file.tokens)
        if (!syntax::isTrivia(token.kind))
            code.append(source.slice(token.span)) += '\n';
    return code;
}
std::shared_ptr<const Program> build(const SourceFile& source,
                                     const std::shared_ptr<const Program>& previous,
                                     const LoadedFiles& loaded,
                                     std::vector<Diagnostic>& diagnostics) {
    if (hasErrors(diagnostics))
        return nullptr;
    const auto module = analyze(loaded.units, diagnostics);
    if (hasErrors(diagnostics))
        return nullptr;
    auto code = codeOf(source, loaded.files[0]);
    std::vector<std::string> imported(loaded.imported.size());
    for (const auto& unit : loaded.units)
        if (unit.number)
            imported[unit.number - 1] = codeOf(*loaded.imported[unit.number - 1], *unit.file);
    if (previous && previous->code() == code && previous->importedCode() == imported)
        return previous;
    auto data = std::make_unique<Program::Data>();
    data->module = module.name;
    data->code = std::move(code);
    data->imported = std::move(imported);
    auto everything = "CyAL " CYAL_VERSION "\n" + data->code;
    for (const auto& file : data->imported)
        everything += "\n" + file; // No file has an empty line.
    data->fingerprint = toHex(fingerprint(everything));
    // The analysis sorts processors by dependency; the author expects the order of the text.
    std::vector<const model::Processor*> entries;
    for (const auto& processor : module.processors)
        // A voice, or a part of one, is played by a graph.
        if (processor.isPublic && processor.file == 0 && processor.role != Role::voice &&
            std::none_of(processor.ports.begin(), processor.ports.end(),
                         [](const auto& port) { return port.kind == PortKind::note; }))
            entries.push_back(&processor);
    std::sort(entries.begin(), entries.end(),
              [](const auto* a, const auto* b) { return a->span.begin < b->span.begin; });
    std::uint32_t size = 0;
    for (const auto* entry : entries) {
        auto lowered = lower(module, *entry, size, diagnostics);
        if (!lowered)
            return nullptr;
        data->entries.push_back(lowered->description);
        data->compiled.push_back(
            makeEntry(std::move(lowered->description), std::move(lowered->plan)));
        data->shown.push_back(&data->compiled.back()->entry.shown);
    }
    data->table = {sizeof(CyalModule),
                   CYAL_MODULE_ABI,
                   data->module.c_str(),
                   "CyAL " CYAL_VERSION ", evaluator",
                   data->shown.data(),
                   static_cast<std::uint32_t>(data->shown.size()),
                   0,
                   data->fingerprint.c_str()};
    return std::make_shared<const Program>(std::move(data));
}
} // namespace
Compilation compile(const SourceFile& source, const std::shared_ptr<const Program>& previous,
                    const Finder& find) {
    Compilation result;
    LoadedFiles loaded;
    load(source, find, loaded, result.diagnostics);
    result.program = build(source, previous, loaded, result.diagnostics);
    if (!result.program)
        blameImports(loaded, result.diagnostics);
    result.imported = std::move(loaded.imported);
    std::stable_sort(result.diagnostics.begin(), result.diagnostics.end(),
                     [](const auto& a, const auto& b) {
                         return std::pair(a.file, a.span.begin) < std::pair(b.file, b.span.begin);
                     });
    return result;
}
} // namespace cyal
