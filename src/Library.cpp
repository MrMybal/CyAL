#include "cyal/Library.h"
#include "Files.h"
#include "syntax/Parser.h"
#include <algorithm>
#include <set>
namespace cyal {
namespace fs = std::filesystem;
Library::Library(std::vector<fs::path> folders) : folders_(std::move(folders)) {
    refresh();
}
void Library::refresh() {
    files_.clear();
    std::set<fs::path> seen;
    for (const auto& folder : folders_) {
        std::error_code failure;
        const auto real = fs::canonical(folder.empty() ? fs::path(".") : folder, failure);
        if (failure || !seen.insert(real).second)
            continue; // Missing, or given twice.
        std::vector<fs::path> names;
        for (fs::directory_iterator i(real, failure), end; !failure && i != end;
             i.increment(failure))
            if (i->path().extension() == ".cyal" && i->is_regular_file(failure))
                names.push_back(i->path().filename());
        std::sort(names.begin(), names.end()); // The system gives them in any order.
        for (const auto& name : names) {
            const auto path = folder / name;
            const auto size = fs::file_size(path, failure);
            auto text = failure || size > SourceFile::maximumSize ? std::nullopt : readFile(path);
            if (!text)
                continue;
            const auto shown = path.generic_u8string();
            auto file = std::make_shared<const SourceFile>(std::string(shown.begin(), shown.end()),
                                                           std::move(*text));
            if (auto module = syntax::moduleOf(*file); !module.empty())
                files_[std::move(module)].push_back(std::move(file));
        }
    }
}
FoundModule Library::find(std::string_view module) const {
    const auto found = files_.find(module);
    if (found == files_.end())
        return {};
    if (found->second.size() == 1)
        return {found->second[0], {}};
    std::string names;
    for (const auto& file : found->second)
        names += (names.empty() ? "" : ", ") + file->name();
    return {nullptr, "several files give the module '" + std::string(module) + "': " + names};
}
std::vector<std::string> Library::modules() const {
    std::vector<std::string> result;
    for (const auto& [name, files] : files_)
        result.push_back(name);
    return result;
}
Finder Library::finder() const {
    return [copy = *this](std::string_view module) { return copy.find(module); };
}
} // namespace cyal
