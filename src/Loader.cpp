#include "Loader.h"
#include "Report.h"
#include <algorithm>
#include <map>
namespace cyal {
namespace {
// Offset of the first byte that is not valid UTF-8, or the size.
std::uint32_t firstInvalidByte(std::string_view text) noexcept {
    const auto size = static_cast<std::uint32_t>(text.size());
    std::uint32_t i = 0;
    while (i < size) {
        const auto byte = static_cast<unsigned char>(text[i]);
        const std::uint32_t length = byte < 0x80         ? 1
                                     : byte >> 5 == 0x06 ? 2
                                     : byte >> 4 == 0x0E ? 3
                                     : byte >> 3 == 0x1E ? 4
                                                         : 0;
        if (length == 0 || size - i < length)
            return i;
        std::uint32_t code = length == 1 ? byte : byte & (0x7Fu >> length);
        for (std::uint32_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if (next >> 6 != 0x02)
                return i;
            code = code << 6 | (next & 0x3Fu);
        }
        constexpr std::uint32_t smallest[] = {0, 0, 0x80, 0x800, 0x10000};
        if (code < smallest[length] || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF))
            return i;
        i += length;
    }
    return size;
}
std::uint32_t size32(const auto& items) {
    return static_cast<std::uint32_t>(items.size());
}
std::string quote(std::string_view text) {
    return "'" + std::string(text) + "'";
}
class Loader {
  public:
    Loader(const Finder& find, LoadedFiles& result, std::vector<Diagnostic>& diagnostics)
        : find_(find), result_(result), diagnostics_(diagnostics) {}
    const syntax::File& read(const SourceFile& source, std::uint32_t number) {
        const auto before = diagnostics_.size();
        auto& file = result_.files.emplace_back(parse(source));
        for (auto i = before; i < diagnostics_.size(); ++i)
            diagnostics_[i].file = number;
        const auto name = number ? result_.modules[number - 1] : file.module.text;
        states_[name] = true;
        path_.push_back(name);
        for (const auto& import : file.imports)
            if (!import.library.text.empty() && !import.library.text.starts_with("cy."))
                follow(import, number);
        path_.pop_back();
        states_[name] = false;
        result_.units.push_back({&file, number});
        return file;
    }

  private:
    // Empty when it is not a text.
    syntax::File parse(const SourceFile& source) {
        const auto refuse = [&](Span span, std::string message) {
            report(
                diagnostics_,
                {DiagnosticCode::invalidSource, Severity::error, span, std::move(message), {}, {}});
            return syntax::File{};
        };
        if (source.text().size() > SourceFile::maximumSize)
            return refuse({}, "a source file has at most " +
                                  std::to_string(SourceFile::maximumSize) + " bytes");
        if (const auto at = firstInvalidByte(source.text()); at < source.text().size())
            return refuse({at, at + 1}, "the file is not valid UTF-8 text");
        return syntax::parse(source, diagnostics_);
    }
    void follow(const syntax::Import& import, std::uint32_t number) {
        const auto& name = import.library.text;
        const auto error = [&](DiagnosticCode code, std::string message) {
            report(diagnostics_, {code,
                                  Severity::error,
                                  import.library.span,
                                  std::move(message),
                                  {},
                                  {},
                                  {},
                                  number});
        };
        if (const auto known = states_.find(name); known != states_.end()) {
            if (!known->second)
                return;
            std::string chain;
            for (auto i = std::find(path_.begin(), path_.end(), name); i != path_.end(); ++i)
                chain += *i + " -> ";
            return error(DiagnosticCode::circularImport,
                         "files cannot import each other: " + chain + name);
        }
        const auto found = find_ ? find_(name) : FoundModule{};
        if (!found.file)
            return error(DiagnosticCode::unknownName,
                         found.problem.empty() ? "no file gives the module " + quote(name)
                                               : found.problem);
        if (path_.size() >= maximumNesting || result_.imported.size() >= maximumFiles)
            return error(DiagnosticCode::programTooLarge,
                         "a program imports at most " + std::to_string(maximumFiles) +
                             " files, on " + std::to_string(maximumNesting) + " levels");
        result_.imported.push_back(found.file);
        result_.modules.push_back(name);
        const auto& file = read(*found.file, size32(result_.imported));
        if (!file.module.text.empty() && file.module.text != name)
            error(DiagnosticCode::unknownName, quote(found.file->name()) + " gives the module " +
                                                   quote(file.module.text) + ", not " +
                                                   quote(name));
    }
    static constexpr std::size_t maximumNesting = 64, maximumFiles = 256;
    const Finder& find_;
    LoadedFiles& result_;
    std::vector<Diagnostic>& diagnostics_;
    std::map<std::string, bool, std::less<>> states_; // By module: whether it is being read.
    std::vector<std::string> path_;
};
} // namespace
void load(const SourceFile& source, const Finder& find, LoadedFiles& result,
          std::vector<Diagnostic>& diagnostics) {
    Loader(find, result, diagnostics).read(source, 0);
}
void blameImports(const LoadedFiles& loaded, std::vector<Diagnostic>& diagnostics) {
    // The first error of each imported file that has one.
    std::map<std::string, DiagnosticNote, std::less<>> wrong;
    for (const auto& unit : loaded.units) {
        const auto keep = [&](const DiagnosticNote& note) {
            if (unit.number)
                wrong.try_emplace(loaded.modules[unit.number - 1], note);
        };
        for (const auto& d : diagnostics)
            if (d.file == unit.number && d.severity == Severity::error) {
                keep({d.span, d.message, d.file});
                break;
            }
        for (const auto& import : unit.file->imports)
            if (const auto found = wrong.find(import.library.text); found != wrong.end()) {
                const auto note = found->second;
                report(diagnostics, {DiagnosticCode::damagedImport,
                                     Severity::error,
                                     import.library.span,
                                     quote(import.library.text) + " has errors",
                                     {note},
                                     {},
                                     {},
                                     unit.number});
                keep(note);
            }
    }
}
} // namespace cyal
