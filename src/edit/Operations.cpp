#include "edit/Operations.h"
#include "edit/TextEdits.h"
#include "semantics/Identity.h"
#include "syntax/Parser.h"
#include <algorithm>
#include <cmath>
namespace cyal::edit {
namespace {
// Anything a processor declares and a graph can designate.
struct Element {
    enum class Kind : std::uint8_t { port, parameter, resource, publication, node } kind;
    std::string name, id;
    std::uint32_t index; // Among those of its kind.
};
std::vector<Element> elements(const syntax::Processor& p) {
    std::vector<Element> all;
    const auto add = [&all](Element::Kind kind, const auto& items) {
        for (std::uint32_t i = 0; i < items.size(); ++i)
            all.push_back({kind, items[i].name.text,
                           items[i].id ? items[i].id->text : items[i].name.text, i});
    };
    add(Element::Kind::port, p.ports);
    add(Element::Kind::parameter, p.parameters);
    add(Element::Kind::resource, p.resources);
    add(Element::Kind::publication, p.publications);
    add(Element::Kind::node, p.nodes);
    return all;
}
const syntax::Processor* find(const syntax::File& file, std::string_view name) {
    for (const auto& p : file.processors)
        if (p.name.text == name)
            return &p;
    return nullptr;
}
bool isGraph(const syntax::Processor& p) {
    return p.graphs.size() == 1 && p.samples.empty();
}
bool isName(const std::string& text) {
    std::vector<Diagnostic> ignored;
    const SourceFile source({}, text);
    const auto tokens = syntax::tokenize(source, ignored);
    return tokens.size() == 2 && tokens[0].kind == syntax::TokenKind::name;
}
std::string quote(const std::string& text) {
    return "'" + text + "'";
}
std::string code(const syntax::Endpoint& e) {
    return e.node ? e.node->text + '.' + e.port.text : e.port.text;
}
// The processors that a text can use: its own and those that it imports.
class Types {
  public:
    struct Found {
        const syntax::Processor* processor = nullptr;
        std::string module; // Empty for one of the text itself.
    };
    Types(const syntax::File& file, const Finder& find) : file_(file), find_(find) {}
    // As the text names it.
    Found named(std::string_view name) {
        if (const auto* own = find(file_, name))
            return {own, {}};
        for (const auto& import : file_.imports)
            for (const auto& symbol : import.symbols)
                if (symbol.text == name)
                    return {inside(import.library.text, name), import.library.text};
        return {};
    }
    // The public ones only.
    const syntax::Processor* inside(const std::string& module, std::string_view name) {
        const auto* file = fileOf(module);
        const auto* processor = file ? find(*file, name) : nullptr;
        return processor && processor->isPublic ? processor : nullptr;
    }
    // Whether this name of a type is a resource, its own or the one of a node inside.
    bool isResource(Found type, std::string_view name) {
        for (int level = 0; type.processor && level < 64; ++level) {
            for (const auto& resource : type.processor->resources)
                if (resource.name.text == name)
                    return true;
            const syntax::Publication* published = nullptr;
            for (const auto& p : type.processor->publications)
                if (p.name.text == name)
                    published = &p;
            if (!published)
                return false;
            const syntax::Node* owner = nullptr;
            for (const auto& node : type.processor->nodes)
                if (node.name.text == published->node.text)
                    owner = &node;
            if (!owner)
                return false;
            name = published->parameter.text;
            type = named(type, owner->type.text);
        }
        return false;
    }

  private:
    const syntax::File* fileOf(const std::string& module) {
        const auto [known, added] = files_.try_emplace(module);
        if (const auto found = added && find_ ? find_(module) : FoundModule{};
            found.file && found.file->text().size() <= SourceFile::maximumSize) {
            std::vector<Diagnostic> ignored;
            known->second = syntax::parse(*found.file, ignored);
        }
        return known->second ? &*known->second : nullptr;
    }
    // As the text of another type names it.
    Found named(const Found& from, std::string_view name) {
        const auto* file = from.module.empty() ? &file_ : fileOf(from.module);
        if (!file)
            return {};
        if (const auto* own = find(*file, name))
            return {own, from.module};
        for (const auto& import : file->imports)
            for (const auto& symbol : import.symbols)
                if (symbol.text == name)
                    return {inside(import.library.text, name), import.library.text};
        return {};
    }
    const syntax::File& file_;
    const Finder& find_;
    std::map<std::string, std::optional<syntax::File>> files_;
};
class Applier {
  public:
    Applier(const Draft& draft, const std::string& processor, bool stale, const Finder& finder)
        : source_(draft.name, draft.text), file_(syntax::parse(source_, ignored_)),
          types_(file_, finder), edits_(source_, file_.tokens), processor_(find(file_, processor)),
          name_(processor), stale_(stale), layout_(draft.layout) {}
    EditResult run(const Operation& operation, Draft& draft) {
        if (processor_)
            own_ = elements(*processor_);
        if (!processor_)
            refuse(EditStatus::unknownElement, "no processor is named " + quote(name_));
        else
            std::visit([this](const auto& o) { apply(o); }, operation);
        if (result_.status == EditStatus::applied) {
            draft.text = edits_.apply();
            draft.layout = std::move(layout_);
        }
        return std::move(result_);
    }

  private:
    using Kind = Element::Kind;
    bool refuse(EditStatus status, std::string message) {
        result_ = {status, std::move(message), {}, false};
        return false;
    }
    // Only a graph without syntax errors can be changed safely.
    bool open() {
        if (processor_->damaged)
            return refuse(EditStatus::unreadable, quote(name_) + " has syntax errors");
        if (!isGraph(*processor_))
            return refuse(EditStatus::notAGraph, quote(name_) + " has no graph body");
        return true;
    }
    std::string path(const std::string& id) const {
        return file_.module.text + '/' + name_ + '/' + id;
    }
    // --- Designation ---
    template <class Accept>
    std::optional<Element> element(const syntax::Processor& p, const std::string& id,
                                   const Accept& accept) {
        std::optional<Element> found;
        for (const auto& e : elements(p))
            if (e.id == id && accept(e.kind)) {
                if (found) {
                    refuse(EditStatus::ambiguous, "several elements of " + quote(p.name.text) +
                                                      " are identified by " + quote(id));
                    return std::nullopt;
                }
                found = e;
            }
        if (!found)
            refuse(EditStatus::unknownElement,
                   "nothing suitable is identified by " + quote(id) + " in " + quote(p.name.text));
        return found;
    }
    const syntax::Node* node(const std::string& id) {
        const auto found = element(*processor_, id, [](Kind kind) { return kind == Kind::node; });
        return found ? &processor_->nodes[found->index] : nullptr;
    }
    const syntax::Processor* type(const std::string& name) {
        const auto* found = types_.named(name).processor;
        if (!found)
            refuse(EditStatus::unknownElement, "no processor is named " + quote(name));
        return found;
    }
    // Asked for with or without its module. The text names it without.
    const syntax::Processor* wanted(const std::string& name) {
        const auto dot = name.rfind('.');
        typeName_ = name.substr(dot + 1); // Everything when there is no dot.
        import_.clear();
        if (dot == std::string::npos || name.substr(0, dot) == file_.module.text) {
            type_ = types_.named(typeName_);
            return type(typeName_);
        }
        const auto module = name.substr(0, dot);
        type_ = {types_.inside(module, typeName_), module};
        const auto* found = types_.inside(module, typeName_);
        if (!found) {
            refuse(EditStatus::unknownElement,
                   quote(module) + " has no public processor named " + quote(typeName_));
            return nullptr;
        }
        for (const auto& import : file_.imports)
            for (const auto& symbol : import.symbols)
                if (symbol.text == typeName_ && import.library.text == module)
                    return found;
        const auto taken = [&](const auto& items) {
            return std::any_of(items.begin(), items.end(),
                               [&](const auto& item) { return item.name.text == typeName_; });
        };
        const bool imported =
            std::any_of(file_.imports.begin(), file_.imports.end(), [&](const auto& import) {
                return std::any_of(import.symbols.begin(), import.symbols.end(),
                                   [&](const auto& symbol) { return symbol.text == typeName_; });
            });
        if (imported || taken(file_.processors) || taken(file_.functions) ||
            taken(file_.constants)) {
            refuse(EditStatus::nameTaken,
                   quote(typeName_) + " already names something else in this file");
            return nullptr;
        }
        import_ = "import " + name + ';';
        return found;
    }
    // From an address, "main-level/x", to what the text says, "level.x".
    std::optional<std::string> end(const std::string& address) {
        const auto outside = [](Kind kind) { return kind != Kind::node; };
        const auto slash = address.find('/');
        if (slash == std::string::npos) {
            const auto own = element(*processor_, address, outside);
            if (own) {
                carried_ = carried(*processor_, *own);
                resource_ = own->kind == Kind::resource;
            }
            return own ? std::optional(own->name) : std::nullopt;
        }
        const auto* owner = node(address.substr(0, slash));
        const auto* inside = owner ? type(owner->type.text) : nullptr;
        if (!inside)
            return std::nullopt;
        const auto port = element(*inside, address.substr(slash + 1), outside);
        if (port) {
            carried_ = carried(*inside, *port);
            resource_ = types_.isResource(types_.named(owner->type.text), port->name);
        }
        return port ? std::optional(owner->name.text + '.' + port->name) : std::nullopt;
    }
    static syntax::TypeKind carried(const syntax::Processor& p, const Element& e) {
        return e.kind == Kind::port ? p.ports[e.index].type.kind : syntax::TypeKind::audio;
    }
    // --- Names ---
    bool nameUsed(const std::string& name) const {
        return std::any_of(own_.begin(), own_.end(), [&](const auto& e) { return e.name == name; });
    }
    bool idUsed(const std::string& id) const {
        return std::any_of(own_.begin(), own_.end(), [&](const auto& e) { return e.id == id; });
    }
    std::string freeName(const std::string& base, std::uint32_t first) const {
        for (auto i = first;; ++i) {
            const auto name = i < 2 ? base : base + std::to_string(i);
            if (isName(name) && !nameUsed(name) && !idUsed(name))
                return name;
        }
    }
    std::string nameFor(const std::string& type) const {
        auto name = type;
        if (name[0] >= 'A' && name[0] <= 'Z')
            name[0] = static_cast<char>(name[0] - 'A' + 'a');
        return freeName(name, 1);
    }
    bool accepts(const std::string& name) {
        if (!isName(name))
            return refuse(EditStatus::invalidValue, quote(name) + " is not a valid name");
        if (nameUsed(name))
            return refuse(EditStatus::nameTaken, quote(name) + " is already declared");
        return true;
    }
    // --- Text ---
    // After the other nodes, or after the ports and the settings.
    void place(const std::string& text) {
        Span last;
        const auto after = [&last](const auto& items) {
            for (const auto& item : items)
                if (item.statement.end > last.end)
                    last = item.statement;
        };
        after(processor_->nodes);
        if (last.end == 0) {
            after(processor_->ports);
            after(processor_->parameters);
            after(processor_->resources);
        }
        if (last.end == 0)
            edits_.insertInside(processor_->open, text);
        else
            edits_.insertAfter(last, text);
    }
    // The host gives this resource of a node.
    void publish(const std::string& node, const std::string& resource) {
        const auto name = freeName(resource, 1);
        place("publish " + node + '.' + resource + " as " + name + " id(\"" + name + "\");");
        own_.push_back({Kind::publication, name, name, 0});
    }
    // words: of a voice, how the notes share its copies.
    bool declare(const std::string& name, const std::string& type, const std::string& id,
                 const std::string& words) {
        if (!accepts(name))
            return false;
        if (!id.empty() && !validIdentifier(id))
            return refuse(EditStatus::invalidValue, quote(id) + " is not a valid identifier");
        const auto& identity = id.empty() ? name : id;
        if (idUsed(identity))
            return refuse(EditStatus::nameTaken, quote(identity) + " is already an identifier");
        place("node " + name + " = " + type + "()" + words +
              (id.empty() ? std::string() : " id(\"" + id + "\")") + ';');
        own_.push_back({Kind::node, name, identity, 0});
        // Nothing else gives them yet.
        for (const auto& resource : type_.processor->resources)
            publish(name, resource.name.text);
        for (const auto& publication : type_.processor->publications)
            if (types_.isResource(type_, publication.name.text))
                publish(name, publication.name.text);
        if (!import_.empty())
            edits_.insertAfter(
                file_.imports.empty() ? file_.statement : file_.imports.back().statement, import_);
        result_.created.push_back(identity);
        return true;
    }
    const std::vector<syntax::Connection>& cables() const {
        return processor_->graphs[0].items;
    }
    std::string copies() const {
        return type_.processor->role == Role::voice ? " voices(16)" : "";
    }
    // --- Operations ---
    void apply(const AddNode& o) {
        if (open() && wanted(o.type))
            declare(o.name.empty() ? nameFor(typeName_) : o.name, typeName_, o.id, copies());
    }
    void apply(const CopyNode& o) {
        const auto* original = open() ? node(o.node) : nullptr;
        if (!original)
            return;
        auto name = o.name;
        if (name.empty()) {
            auto base = original->name.text;
            while (base.back() >= '0' && base.back() <= '9')
                base.pop_back();
            name = freeName(base, 2);
        }
        if (!wanted(original->type.text))
            return;
        std::string words;
        for (const auto& attribute : original->attributes)
            words += ' ' + std::string(source_.slice(attribute.span));
        declare(name, original->type.text,
                original->id ? freeIdentifier(name, original->id->text,
                                              [this](const auto& id) { return idUsed(id); })
                             : std::string(),
                words);
    }
    // The port asked for, or the only one of this kind in this direction.
    std::optional<std::string> port(const syntax::Processor& type, const std::string& id,
                                    bool output, syntax::TypeKind kind) {
        if (!id.empty()) {
            const auto found = element(type, id, [](Kind kind) { return kind != Kind::node; });
            return found ? std::optional(found->name) : std::nullopt;
        }
        const std::string what = kind == syntax::TypeKind::midi        ? "midi "
                                 : kind == syntax::TypeKind::transport ? "transport "
                                 : kind == syntax::TypeKind::control   ? "control "
                                                                       : "audio ";
        std::optional<std::string> only;
        for (const auto& p : type.ports)
            if (p.output == output && p.type.kind == kind) {
                if (only) {
                    refuse(EditStatus::ambiguous, quote(type.name.text) + " has several " + what +
                                                      (output ? "outputs" : "inputs") +
                                                      "; choose one");
                    return std::nullopt;
                }
                only = p.name.text;
            }
        if (!only)
            refuse(EditStatus::unknownElement,
                   quote(type.name.text) + " has no " + what + (output ? "output" : "input"));
        return only;
    }
    void apply(const InsertNode& o) {
        if (!open())
            return;
        const auto from = end(o.from);
        const auto kind = carried_;
        if (from && resource_) {
            refuse(EditStatus::invalidValue, "nothing can be inserted between a resource and what "
                                             "reads it");
            return;
        }
        const auto to = from ? end(o.to) : std::nullopt;
        const auto* inside = to ? wanted(o.type) : nullptr;
        if (!inside)
            return;
        const auto input = port(*inside, o.input, false, kind);
        const auto output = input ? port(*inside, o.output, true, kind) : std::nullopt;
        if (!output)
            return;
        for (const auto& cable : cables())
            if (code(cable.from) == *from && code(cable.to) == *to) {
                const auto name = o.name.empty() ? nameFor(typeName_) : o.name;
                if (declare(name, typeName_, {}, copies())) {
                    edits_.replace(cable.to.span, name + '.' + *input);
                    edits_.insertAfter(cable.statement, name + '.' + *output + " -> " + *to + ';');
                }
                return;
            }
        noCable(o.from, o.to);
    }
    void noCable(const std::string& from, const std::string& to) {
        refuse(EditStatus::unknownElement,
               "no cable goes from " + quote(from) + " to " + quote(to));
    }
    void apply(const RenameNode& o) {
        const auto* renamed = open() ? node(o.node) : nullptr;
        if (!renamed || renamed->name.text == o.name || !accepts(o.name))
            return;
        const auto old = renamed->name.text;
        edits_.replace(renamed->name.span, o.name);
        if (!renamed->id)
            edits_.insertBeforeSemicolon(renamed->statement, "id(\"" + old + "\")");
        const auto refer = [&](const syntax::Name& name) {
            if (name.text == old)
                edits_.replace(name.span, o.name);
        };
        for (const auto& publication : processor_->publications)
            refer(publication.node);
        for (const auto& cable : cables())
            for (const auto* e : {&cable.from, &cable.to})
                if (e->node)
                    refer(*e->node);
    }
    void apply(const RemoveNode& o) {
        const auto* removed = open() ? node(o.node) : nullptr;
        if (!removed)
            return;
        std::vector<Span> statements{removed->statement};
        for (const auto& publication : processor_->publications)
            if (publication.node.text == removed->name.text)
                statements.push_back(publication.statement);
        for (const auto& cable : cables())
            for (const auto* e : {&cable.from, &cable.to})
                if (e->node && e->node->text == removed->name.text) {
                    statements.push_back(cable.statement);
                    break;
                }
        edits_.remove(std::move(statements));
        layout_.erase(path(o.node));
    }
    void apply(const Connect& o) {
        if (!open())
            return;
        const auto from = end(o.from), to = from ? end(o.to) : std::nullopt;
        if (!to)
            return;
        // A wrong draft may feed this end twice: a single cable remains.
        const syntax::Connection* kept = nullptr;
        std::vector<Span> others;
        for (const auto& cable : cables())
            if (code(cable.to) == *to) {
                if (kept)
                    others.push_back(cable.statement);
                else
                    kept = &cable;
            }
        // A resource has one source: the cable takes the place of what the host gave.
        if (resource_)
            for (const auto& publication : processor_->publications)
                if (publication.node.text + '.' + publication.parameter.text == *to)
                    others.push_back(publication.statement);
        if (!kept) {
            if (!others.empty())
                edits_.remove(std::move(others));
            const auto text = *from + " -> " + *to + ';';
            if (cables().empty())
                edits_.insertInside(processor_->graphs[0].open, text);
            else
                edits_.insertAfter(cables().back().statement, text);
            return;
        }
        if (code(kept->from) != *from) {
            if (stale_) {
                refuse(EditStatus::conflict, quote(o.to) + " has received another cable meanwhile");
                return;
            }
            edits_.replace(kept->from.span, *from);
        }
        if (!others.empty())
            edits_.remove(std::move(others));
    }
    void apply(const Disconnect& o) {
        if (!open())
            return;
        const auto from = end(o.from), to = from ? end(o.to) : std::nullopt;
        if (!to)
            return;
        std::vector<Span> statements;
        for (const auto& cable : cables())
            if (code(cable.from) == *from && code(cable.to) == *to)
                statements.push_back(cable.statement);
        if (statements.empty())
            return noCable(o.from, o.to);
        edits_.remove(std::move(statements));
        const auto dot = to->find('.');
        const bool published =
            std::any_of(processor_->publications.begin(), processor_->publications.end(),
                        [&](const auto& p) { return p.node.text + '.' + p.parameter.text == *to; });
        if (resource_ && dot != std::string::npos && !published)
            publish(to->substr(0, dot), to->substr(dot + 1));
    }
    // Works on any processor: the text is not involved.
    void apply(const MoveCard& o) {
        if (!element(*processor_, o.card, [](Kind kind) { return kind != Kind::publication; }))
            return;
        if (!std::isfinite(o.x) || !std::isfinite(o.y)) {
            refuse(EditStatus::invalidValue, "a position is a pair of finite numbers");
            return;
        }
        layout_.insert_or_assign(path(o.card), CardPosition{o.x, o.y});
    }
    std::vector<Diagnostic> ignored_;
    SourceFile source_;
    syntax::File file_;
    Types types_;
    TextEdits edits_;
    const syntax::Processor* processor_;
    std::vector<Element> own_; // Of the edited processor.
    std::string name_;
    std::string typeName_, import_; // Of the last type asked for; the import when it is missing.
    Types::Found type_;             // The same type.
    bool stale_;
    syntax::TypeKind carried_ = syntax::TypeKind::audio; // By the last end designated.
    bool resource_ = false;                              // The same end is one.
    Layout layout_;
    EditResult result_;
};
} // namespace
EditResult apply(Draft& draft, const std::string& processor, const Operation& operation, bool stale,
                 const Finder& finder) {
    return Applier(draft, processor, stale, finder).run(operation, draft);
}
std::optional<GraphDescription> describe(const SourceFile& source, const Layout& layout,
                                         std::string_view processor, const Finder& finder) {
    std::vector<Diagnostic> ignored;
    const auto file = syntax::parse(source, ignored);
    Types types(file, finder);
    const auto* p = find(file, processor);
    if (!p)
        return std::nullopt;
    GraphDescription graph;
    graph.path = file.module.text + '/' + p->name.text;
    graph.editable = !p->damaged && isGraph(*p);
    const auto card = [&](CardKind kind, const auto& item, const std::string& type) {
        const auto& id = item.id ? item.id->text : item.name.text;
        const auto path = graph.path + '/' + id;
        const auto position = layout.find(path);
        graph.cards.push_back(
            {kind, id, item.name.text, path, type, types.named(type).module,
             position == layout.end() ? std::nullopt : std::optional(position->second),
             item.statement});
    };
    for (const auto& port : p->ports)
        card(port.output ? CardKind::output : CardKind::input, port, {});
    for (const auto& parameter : p->parameters)
        card(CardKind::parameter, parameter, {});
    for (const auto& resource : p->resources)
        card(CardKind::resource, resource, {});
    for (const auto& node : p->nodes)
        card(CardKind::node, node, node.type.text);
    // From names to identifiers. What does not exist keeps the name written by the author.
    std::map<const syntax::Processor*, std::vector<Element>> known;
    const auto id = [&known](const syntax::Processor* owner, const std::string& name, bool node) {
        if (!owner)
            return name;
        const auto [all, added] = known.try_emplace(owner);
        if (added)
            all->second = elements(*owner);
        for (const auto& e : all->second)
            if (e.name == name && (e.kind == Element::Kind::node) == node)
                return e.id;
        return name;
    };
    const auto address = [&](const syntax::Endpoint& e) {
        if (!e.node)
            return id(p, e.port.text, false);
        const syntax::Processor* type = nullptr;
        for (const auto& node : p->nodes)
            if (node.name.text == e.node->text)
                type = types.named(node.type.text).processor;
        return id(p, e.node->text, true) + '/' + id(type, e.port.text, false);
    };
    if (graph.editable)
        for (const auto& cable : p->graphs[0].items)
            graph.cables.push_back({address(cable.from), address(cable.to), cable.statement});
    return graph;
}
} // namespace cyal::edit
