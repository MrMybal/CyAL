#include "cyal/Document.h"
#include "edit/Operations.h"
#include <algorithm>
namespace cyal {
Document::Document(std::string name, std::string text, Layout layout, Finder find)
    : find_(std::move(find)), name_(std::move(name)), source_(name_, std::move(text)),
      layout_(std::move(layout)) {
    compileDraft();
}
void Document::compileDraft() {
    auto result = compile(source_, program_, find_);
    diagnostics_ = std::move(result.diagnostics);
    imported_ = std::move(result.imported);
    valid_ = result.program != nullptr;
    if (!valid_)
        return;
    program_ = std::move(result.program);
    validSource_ = source_;
}
void Document::refresh() {
    compileDraft();
}
void Document::refresh(Finder find) {
    find_ = std::move(find);
    compileDraft();
}
void Document::show(std::string text, Layout layout) {
    layout_ = std::move(layout);
    if (text == source_.text())
        return; // Moving a card compiles nothing.
    source_ = SourceFile(name_, std::move(text));
    ++revision_;
    compileDraft();
}
void Document::commit(std::string text, Layout layout) {
    const auto& old = source_.text();
    const auto shortest = std::min(old.size(), text.size());
    std::size_t start = 0, end = 0;
    while (start < shortest && old[start] == text[start])
        ++start;
    while (end < shortest - start && old[old.size() - 1 - end] == text[text.size() - 1 - end])
        ++end;
    past_.push_back({start, old.substr(start, old.size() - end - start),
                     text.substr(start, text.size() - end - start), layout_, layout});
    if (past_.size() > maximumSteps)
        past_.pop_front();
    future_.clear();
    show(std::move(text), std::move(layout));
}
bool Document::undo() {
    if (past_.empty())
        return false;
    auto step = std::move(past_.back());
    past_.pop_back();
    auto text = source_.text();
    text.replace(step.at, step.inserted.size(), step.removed);
    show(std::move(text), step.before);
    future_.push_back(std::move(step));
    return true;
}
bool Document::redo() {
    if (future_.empty())
        return false;
    auto step = std::move(future_.back());
    future_.pop_back();
    auto text = source_.text();
    text.replace(step.at, step.removed.size(), step.inserted);
    show(std::move(text), step.after);
    past_.push_back(std::move(step));
    return true;
}
EditResult Document::setText(std::uint64_t base, std::string text) {
    if (base != revision_)
        return {EditStatus::conflict, "the text has changed since this edit started", {}, false};
    if (text == source_.text())
        return {EditStatus::unchanged, {}, {}, false};
    commit(std::move(text), layout_);
    return {};
}
EditResult Document::edit(std::uint64_t base, const std::string& processor,
                          const std::vector<Operation>& operations) {
    if (base > revision_)
        return {EditStatus::conflict, "this revision does not exist", {}, false};
    if (source_.text().size() > SourceFile::maximumSize)
        return {EditStatus::unreadable, "the source file is too large", {}, false};
    const bool stale = base != revision_;
    edit::Draft draft{name_, source_.text(), layout_};
    EditResult result;
    for (const auto& operation : operations) {
        auto one = edit::apply(draft, processor, operation, stale, find_);
        if (one.status != EditStatus::applied) {
            if (stale && one.status != EditStatus::invalidValue)
                one.status = EditStatus::conflict;
            return one;
        }
        result.created.insert(result.created.end(), one.created.begin(), one.created.end());
    }
    if (draft.text == source_.text() && draft.layout == layout_) {
        result.status = EditStatus::unchanged;
        return result;
    }
    result.rebased = stale;
    commit(std::move(draft.text), std::move(draft.layout));
    return result;
}
std::optional<GraphDescription> Document::graph(std::string_view processor) const {
    return edit::describe(source_, layout_, processor, find_);
}
} // namespace cyal
