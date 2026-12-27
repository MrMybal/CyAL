#pragma once
#include "cyal/Program.h"
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>
namespace cyal {
// --- Edits made from a graph ---
// Elements are designated by identifier, relative to the edited processor, as in the paths of the
// inspection: "main-level" for a node, "main-level/x" for one of its ports or settings, "source"
// for a port or a setting of the processor itself.
// A type is named as in the text, Drive, or with its module, studio.color.Drive: the import is then
// written when it is missing. Nothing plays without its resources: those of a new node are
// published, for the host to give them, until a cable does.
struct AddNode {
    std::string type;
    std::string name; // Chosen from the type when empty.
    std::string id;   // Not written when empty: the name is the identifier.
};
struct CopyNode {
    std::string node;
    std::string name; // Chosen from the original when empty.
};
// Cuts the cable between two ends and puts a new node there.
struct InsertNode {
    std::string type;
    std::string name; // Chosen from the type when empty.
    std::string from, to;
    std::string input, output; // Ports of the type; when empty, the only ones that fit the cable.
};
// Keeps the identifier, and writes it when the declaration had none.
struct RenameNode {
    std::string node, name;
};
// Also removes its cables, the settings it publishes and its position.
struct RemoveNode {
    std::string node;
};
// Replaces the cable that already feeds this end, if any; for a resource, what published it too.
struct Connect {
    std::string from, to;
};
// A resource is published again.
struct Disconnect {
    std::string from, to;
};
struct MoveCard {
    std::string card;
    double x = 0, y = 0;
};
using Operation = std::variant<AddNode, CopyNode, InsertNode, RenameNode, RemoveNode, Connect,
                               Disconnect, MoveCard>;
enum class EditStatus : std::uint8_t {
    applied,        // The draft changed. It may be wrong: see Document::isValid.
    unchanged,      // Everything was already so.
    conflict,       // Made for an older revision, and no longer possible on the present one.
    unreadable,     // This part of the text has syntax errors.
    notAGraph,      // The processor is written as samples.
    unknownElement, // Nothing has this identifier.
    ambiguous,      // Several elements have this identifier.
    nameTaken,
    invalidValue
};
struct EditResult {
    EditStatus status = EditStatus::applied;
    std::string message;              // Cause of a refusal.
    std::vector<std::string> created; // Identifiers of the new nodes, in order.
    bool rebased = false;             // Made for an older revision, applied to the present one.
};
// --- Positions of the cards, stored beside the source ---
struct CardPosition {
    double x = 0, y = 0;
    friend bool operator==(const CardPosition&, const CardPosition&) = default;
};
using Layout = std::map<std::string, CardPosition, std::less<>>; // By identity path.
[[nodiscard]] std::string toText(const Layout&);
[[nodiscard]] std::optional<Layout> parseLayout(std::string_view); // Empty when damaged.
// --- What a graph shows, valid or not ---
enum class CardKind : std::uint8_t { input, output, parameter, node, resource };
struct GraphCard {
    CardKind kind = CardKind::node;
    std::string id, name, path;
    std::string type;   // Nodes only, as the text names it.
    std::string module; // Of this type, when it is imported.
    std::optional<CardPosition> position;
    Span span; // Its statement: a diagnostic inside belongs to this card.
};
struct GraphCable {
    std::string from, to; // As expected by the operations.
    Span span;
};
struct GraphDescription {
    std::string path;
    bool editable = false; // Written as a graph, without syntax errors.
    std::vector<GraphCard> cards;
    std::vector<GraphCable> cables;
};
// --- The document ---
// One text edited by hand and from its graph. The draft may be wrong at any time; the last valid
// program stays available beside it.
class Document {
  public:
    // The last one finds the files that the text imports.
    explicit Document(std::string name = {}, std::string text = {}, Layout layout = {},
                      Finder = {});
    // Changes with the text only, and never goes back, even after an undo.
    [[nodiscard]] std::uint64_t revision() const noexcept {
        return revision_;
    }
    [[nodiscard]] const SourceFile& source() const noexcept {
        return source_;
    }
    [[nodiscard]] const std::vector<Diagnostic>& diagnostics() const noexcept {
        return diagnostics_;
    }
    // Files of the diagnostics, as in Compilation.
    [[nodiscard]] const std::vector<std::shared_ptr<const SourceFile>>& imported() const noexcept {
        return imported_;
    }
    // Compiles again after a change of the imported files, or of the way to find them. The
    // revision stays the same.
    void refresh();
    void refresh(Finder);
    // Positions of absent elements are kept: they may only be missing from the draft.
    [[nodiscard]] const Layout& layout() const noexcept {
        return layout_;
    }
    // True when the program comes from the present text.
    [[nodiscard]] bool isValid() const noexcept {
        return valid_;
    }
    // Last valid program, null until there is one. The same object is kept while only spaces,
    // comments or positions change, so that a host has nothing to replace.
    [[nodiscard]] const std::shared_ptr<const Program>& program() const noexcept {
        return program_;
    }
    [[nodiscard]] const SourceFile& validSource() const noexcept {
        return validSource_;
    }
    // Empty when the draft has no such processor.
    [[nodiscard]] std::optional<GraphDescription> graph(std::string_view processor) const;
    // Every edit names the revision it was made for. Each one is a single step of undo.
    EditResult setText(std::uint64_t base, std::string text);
    // All the operations, or none of them.
    EditResult edit(std::uint64_t base, const std::string& processor,
                    const std::vector<Operation>& operations);
    bool undo();
    bool redo();

  private:
    static constexpr std::size_t maximumSteps = 1000;
    // Smallest single replacement between two texts, and the layouts around it.
    struct Step {
        std::size_t at = 0;
        std::string removed, inserted;
        Layout before, after;
    };
    void commit(std::string text, Layout layout);
    void show(std::string text, Layout layout);
    void compileDraft();
    Finder find_;
    std::string name_;
    SourceFile source_, validSource_;
    Layout layout_;
    std::vector<Diagnostic> diagnostics_;
    std::vector<std::shared_ptr<const SourceFile>> imported_;
    std::shared_ptr<const Program> program_;
    std::uint64_t revision_ = 1;
    bool valid_ = false;
    std::deque<Step> past_, future_;
};
} // namespace cyal
