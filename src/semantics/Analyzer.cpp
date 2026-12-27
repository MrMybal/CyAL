#include "semantics/Analyzer.h"
#include "Apart.h"
#include "Formats.h"
#include "Report.h"
#include "Words.h"
#include "plan/Arithmetic.h"
#include "primitives/Primitives.h"
#include "runtime/Voices.h"
#include "semantics/Identity.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <tuple>
namespace cyal {
namespace {
using model::ValueType;
using Code = DiagnosticCode;
using syntax::Operator;
using Function = primitives::Function;
std::string quote(std::string_view text) {
    return "'" + std::string(text) + "'";
}
std::string describe(NumberType type) {
    return std::string(numberTypes[static_cast<std::size_t>(type)]);
}
std::string describe(PortKind kind, std::uint32_t channels) {
    return kind == PortKind::midi        ? "midi"
           : kind == PortKind::note      ? "note"
           : kind == PortKind::transport ? "transport"
           : kind == PortKind::control   ? "control"
                                         : "audio<" + std::to_string(channels) + ">";
}
std::string describe(ValueType type) {
    if (type.channels == 0)
        return describe(type.number);
    const auto channels =
        std::to_string(type.channels) + (type.channels == 1 ? " channel" : " channels");
    return describe(type.number) + " on " + channels;
}
const MidiWord* midiWord(std::string_view name) {
    const auto found = std::find_if(std::begin(midiWords), std::end(midiWords),
                                    [&](const MidiWord& w) { return w.name == name; });
    return found == std::end(midiWords) ? nullptr : found;
}
constexpr std::uint64_t allChannels(std::uint32_t count) noexcept {
    return count >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << count) - 1;
}
// Reads the digits directly in the target type: going through double would round twice.
template <class T> bool readNumber(const std::string& text, double& value) {
    T number{};
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, number);
    value = static_cast<double>(number);
    return result.ec == std::errc{} && result.ptr == end && std::isfinite(value);
}
// Something that a module declares, and that another one may import.
struct Element {
    enum class Kind : std::uint8_t { constant, function, processor };
    Kind kind = Kind::constant;
    // Among the constants below, or in the model. None when it is wrong, or not yet read.
    std::optional<std::uint32_t> index;
    bool isPublic = false;
};
struct Constant {
    NumberType type;
    double value;
};
// When a code runs, which decides what it can read.
enum class Rate : std::uint8_t { prepare, derived, event, sample };
// What the files already read give to the next ones.
struct Known {
    std::map<std::string, std::map<std::string, Element, std::less<>>, std::less<>> modules;
    std::vector<Constant> constants;
};
// One file.
class Analyzer {
  public:
    Analyzer(const Unit& unit, model::Module& module, Known& known,
             std::vector<Diagnostic>& diagnostics)
        : file_(*unit.file), number_(unit.number), module_(module), known_(known),
          diagnostics_(diagnostics) {}
    void run() {
        module_.name = file_.module.text; // The last file gives its name.
        for (const auto& import : file_.imports)
            declareImport(import);
        declareElements(Element::Kind::constant, file_.constants);
        declareElements(Element::Kind::function, file_.functions);
        declareElements(Element::Kind::processor, file_.processors);
        for (const auto& constant : file_.constants)
            share(constant);
        functions_.resize(file_.functions.size());
        for (std::size_t i = 0; i < file_.functions.size(); ++i)
            visitFunction(i);
        states_.resize(file_.processors.size());
        for (std::size_t i = 0; i < file_.processors.size(); ++i)
            visit(i);
        auto& offered = known_.modules[file_.module.text];
        for (const auto& [name, own] : declared_)
            offered.insert_or_assign(name, own.element);
    }

  private:
    template <class T> void declareElements(Element::Kind kind, const std::vector<T>& items) {
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& name = items[i].name;
            if (const auto import = imports_.find(name.text); import != imports_.end())
                error(Code::duplicateName, name.span, quote(name.text) + " is already imported",
                      {{import->second.span, "imported here"}});
            const auto [found, added] = declared_.try_emplace(
                name.text, Own{{kind, std::nullopt, items[i].isPublic}, i, name.span});
            if (!added)
                error(Code::duplicateName, name.span,
                      quote(name.text) + " is already declared in this module",
                      {{found->second.span, "first declared here"}});
        }
    }
    // Declared by this file.
    struct Own {
        Element element;
        std::size_t source; // Among those of its kind.
        Span span;
    };
    struct State {
        enum class Step : std::uint8_t { waiting, open, done } step = Step::waiting;
        std::optional<std::uint32_t> index; // In the module, once analyzed.
    };
    // A name and an identity visible in one processor.
    struct Declared {
        std::string name, id;
        Span nameSpan, idSpan;
    };
    // --- Reports ---
    void error(Code code, Span span, std::string message, std::vector<DiagnosticNote> notes = {},
               std::string suggestion = {}, std::vector<DiagnosticFix> fixes = {}) {
        for (auto& note : notes)
            note.file = number_;
        report(diagnostics_, {code, Severity::error, span, std::move(message), std::move(notes),
                              std::move(suggestion), std::move(fixes), number_});
    }
    static std::vector<DiagnosticFix> wrapped(Span value, NumberType type) {
        return {{{value.begin, value.begin}, describe(type) + '('}, {{value.end, value.end}, ")"}};
    }
    // Before the semicolon that ends a statement.
    static std::vector<DiagnosticFix> added(Span statement, const std::string& text) {
        return {{{statement.end - 1, statement.end - 1}, ' ' + text}};
    }
    // Something that a library gives, when the name means nothing here.
    void unknown(const syntax::Name& name, std::string message) {
        const auto inLibrary = [&](const auto& all) {
            for (const auto& item : all)
                if constexpr (requires { item.kind; }) {
                    if (item.kind == Function::Kind::function && item.name == name.text)
                        return item.library;
                } else if (item.name == name.text) {
                    return item.library;
                }
            return std::string_view{};
        };
        auto library = inLibrary(primitives::functions());
        if (library.empty())
            library = inLibrary(primitives::types());
        if (library.empty())
            return error(Code::unknownName, name.span, std::move(message));
        const auto import = "import " + std::string(library) + '.' + name.text + ';';
        const auto at =
            file_.imports.empty() ? file_.statement.end : file_.imports.back().statement.end;
        error(Code::unknownName, name.span, std::move(message), {}, import,
              {{{at, at}, '\n' + import}});
    }
    void warning(Code code, Span span, std::string message) {
        report(diagnostics_,
               {code, Severity::warning, span, std::move(message), {}, {}, {}, number_});
    }
    // --- Imports ---
    struct Import {
        std::string_view library;
        Span span;
        std::optional<Element> element; // Of another file, otherwise a primitive.
    };
    void addImport(const syntax::Name& name, Import import) {
        const auto [found, added] = imports_.try_emplace(name.text, std::move(import));
        if (!added)
            error(Code::duplicateName, name.span, quote(name.text) + " is already imported",
                  {{found->second.span, "first imported here"}});
    }
    // From another file.
    void importElements(const syntax::Import& syntax) {
        const auto module = known_.modules.find(syntax.library.text);
        if (module == known_.modules.end())
            return error(Code::unknownName, syntax.library.span,
                         "no file provides the module " + quote(syntax.library.text));
        for (const auto& name : syntax.symbols) {
            const auto found = module->second.find(name.text);
            if (found == module->second.end())
                error(Code::unknownName, name.span,
                      quote(syntax.library.text) + " has nothing named " + quote(name.text));
            else if (!found->second.isPublic)
                error(Code::unknownName, name.span,
                      quote(name.text) + " is private to " + quote(syntax.library.text) +
                          ": write pub before its declaration to share it");
            else
                addImport(name, {syntax.library.text, name.span, found->second});
        }
    }
    void declareImport(const syntax::Import& syntax) {
        if (!syntax.library.text.starts_with("cy."))
            return importElements(syntax);
        const auto inLibrary = [&](const auto& item) {
            return item.library == syntax.library.text;
        };
        const auto& types = primitives::types();
        const auto& functions = primitives::functions();
        const auto library = std::find_if(functions.begin(), functions.end(), inLibrary);
        if (library == functions.end())
            return error(Code::unknownName, syntax.library.span,
                         "no library is named " + quote(syntax.library.text) +
                             "; this version provides cy.dsp, cy.math, cy.midi and cy.sample");
        for (const auto& name : syntax.symbols) {
            const auto named = [&](const auto& item) {
                return inLibrary(item) && item.name == name.text;
            };
            const auto type = std::find_if(types.begin(), types.end(), named);
            const auto function =
                std::find_if(functions.begin(), functions.end(), [&](const Function& f) {
                    return f.kind == Function::Kind::function && named(f);
                });
            if (type == types.end() && function == functions.end())
                error(Code::unknownName, name.span,
                      quote(syntax.library.text) + " has nothing named " + quote(name.text));
            else if (type != types.end() ? !type->layout : !function->run)
                error(Code::notSupported, name.span,
                      quote(name.text) + " is missing from this build of CyAL");
            else
                addImport(name, {library->library, name.span, std::nullopt});
        }
    }
    // Something that a file declares, here or elsewhere. Null when the name means nothing.
    const Element* element(std::string_view name, Element::Kind kind) const {
        if (const auto own = declared_.find(name);
            own != declared_.end() && own->second.element.kind == kind)
            return &own->second.element;
        const auto import = imports_.find(name);
        return import != imports_.end() && import->second.element &&
                       import->second.element->kind == kind
                   ? &*import->second.element
                   : nullptr;
    }
    // --- Constants of the module ---
    const Constant* shared(std::string_view name) const {
        const auto* found = element(name, Element::Kind::constant);
        return found && found->index ? &known_.constants[*found->index] : nullptr;
    }
    void share(const syntax::Shared& syntax) {
        alone(Rate::prepare);
        const auto type = plain(syntax.type, "a const of the module");
        auto value = build(*syntax.value, type.value_or(NumberType::float64));
        if (value && type)
            value =
                adapt(std::move(value), {*type, 0}, syntax.value->span, quote(syntax.name.text));
        if (!value || !type)
            return;
        const auto result = fold(*value);
        if (!result)
            return error(Code::wrongRate, syntax.value->span,
                         "a const of the module is computed by the compiler: it uses numbers and "
                         "the earlier ones, without functions or sampleRate");
        auto& own = declared_.find(syntax.name.text)->second;
        if (own.span != syntax.name.span)
            return; // The second one of this name.
        own.element.index = size32(known_.constants);
        known_.constants.push_back({*type, *result});
    }
    // Nothing around but the module.
    void alone(Rate rate) {
        processor_ = &nothing_;
        rate_ = rate;
        scope_.clear();
        nodes_.clear();
        widths_.clear();
        written_.clear();
        recorded_.clear();
        sent_.clear();
        handled_.reset();
        locals_.clear();
        visible_.clear();
        writtenOut_ = 0;
    }
    std::optional<NumberType> plain(const syntax::TypeName& type, const std::string& what) {
        using Kind = syntax::TypeKind;
        if (type.kind == Kind::float32 || type.kind == Kind::float64 || type.kind == Kind::int32 ||
            type.kind == Kind::boolean)
            return numberOf(type.kind);
        error(Code::invalidType, type.span, what + " is a float, a double, an int or a bool");
        return std::nullopt;
    }
    // --- Functions, those that they call first ---
    static void findCalls(const syntax::Expression* e, std::vector<const syntax::Name*>& found) {
        if (!e)
            return;
        if (e->kind == syntax::Expression::Kind::call && !e->owner)
            found.push_back(&e->called);
        findCalls(e->left.get(), found);
        findCalls(e->right.get(), found);
        for (const auto& argument : e->arguments)
            findCalls(argument.get(), found);
    }
    static void findCalls(const std::vector<syntax::Statement>& statements,
                          std::vector<const syntax::Name*>& found) {
        for (const auto& statement : statements) {
            for (const auto* e : {statement.value.get(), statement.place.get(),
                                  statement.limit.get(), statement.step.get()})
                findCalls(e, found);
            findCalls(statement.body, found);
            findCalls(statement.otherwise, found);
        }
    }
    void visitFunction(std::size_t source) {
        auto& state = functions_[source];
        if (state != State::Step::waiting)
            return;
        state = State::Step::open;
        const auto& syntax = file_.functions[source];
        std::vector<const syntax::Name*> calls;
        findCalls(syntax.body.items, calls);
        path_.push_back(source);
        for (const auto* name : calls)
            if (const auto own = declared_.find(name->text);
                own != declared_.end() && own->second.element.kind == Element::Kind::function) {
                if (functions_[own->second.source] == State::Step::open)
                    recursive(*name, own->second.source);
                else if (path_.size() >= maximumNesting)
                    error(Code::programTooLarge, name->span,
                          "functions call each other on more than " +
                              std::to_string(maximumNesting) + " levels");
                else
                    visitFunction(own->second.source);
            }
        path_.pop_back();
        model::Function function;
        function.name = syntax.name.text;
        function_ = &function;
        read(syntax, function);
        function_ = nullptr;
        state = State::Step::done;
        auto& own = declared_.find(syntax.name.text)->second;
        if (own.source == source)
            own.element.index = size32(module_.functions);
        module_.functions.push_back(std::move(function));
    }
    void recursive(const syntax::Name& name, std::size_t source) {
        std::string chain;
        for (auto i = std::find(path_.begin(), path_.end(), source); i != path_.end(); ++i)
            chain += file_.functions[*i].name.text + " -> ";
        error(Code::recursiveType, name.span,
              "a function cannot call itself: " + chain + name.text);
    }
    void read(const syntax::Function& syntax, model::Function& function) {
        alone(Rate::event);
        const auto before = diagnostics_.size();
        function.result =
            plain(syntax.result, "the result of a function").value_or(NumberType::float32);
        for (const auto& argument : syntax.arguments) {
            const auto type =
                plain(argument.type, "an argument of a function").value_or(NumberType::float32);
            function.arguments.push_back(type);
            if (!taken(argument.name))
                visible_.push_back(size32(locals_));
            locals_.push_back({argument.name.text, {type, 0}, argument.name.span});
        }
        const bool gives = read(syntax.body.items, function.body.statements);
        function.body.locals = size32(locals_);
        visible_.clear(); // The next element may use these names.
        if (!gives && !hasErrorsSince(before))
            error(Code::outputNotWritten, syntax.name.span,
                  quote(syntax.name.text) +
                      " does not give a value in every case: end it with return");
    }
    // Index of an imported type.
    std::optional<std::uint32_t> importedType(std::string_view name) const {
        const auto import = imports_.find(name);
        const auto& types = primitives::types();
        for (std::uint32_t i = 0; import != imports_.end() && i < types.size(); ++i)
            if (types[i].library == import->second.library && types[i].name == name)
                return i;
        return std::nullopt;
    }
    // --- Processors, dependencies first ---
    std::optional<std::uint32_t> visit(std::size_t source) {
        auto& state = states_[source];
        if (state.step != State::Step::waiting)
            return state.index;
        state.step = State::Step::open;
        const auto& syntax = file_.processors[source];
        path_.push_back(source);
        std::vector<std::optional<std::uint32_t>> types;
        for (const auto& node : syntax.nodes)
            types.push_back(nodeType(node));
        path_.pop_back();
        model::Processor processor;
        processor.name = syntax.name.text;
        processor.isPublic = syntax.isPublic;
        processor.role = syntax.role;
        processor.file = number_;
        processor.span = syntax.name.span;
        analyze(syntax, types, processor);
        state.step = State::Step::done;
        state.index = static_cast<std::uint32_t>(module_.processors.size());
        module_.processors.push_back(std::move(processor));
        if (auto& own = declared_.find(syntax.name.text)->second; own.source == source)
            own.element.index = state.index;
        return state.index;
    }
    std::optional<std::uint32_t> nodeType(const syntax::Node& node) {
        const auto* known = element(node.type.text, Element::Kind::processor);
        if (!known) {
            error(Code::unknownName, node.type.span,
                  "no processor is named " + quote(node.type.text) + " in this module");
            return std::nullopt;
        }
        const auto found = declared_.find(node.type.text);
        const bool own = found != declared_.end();
        const auto role = own ? file_.processors[found->second.source].role
                              : module_.processors[*known->index].role;
        if (role == Role::controller) {
            error(Code::invalidType, node.type.span,
                  quote(node.type.text) + " is a controller: the host runs it, it is not a node");
            return std::nullopt;
        }
        if (!own)
            return known->index;
        const auto source = found->second.source;
        if (states_[source].step == State::Step::open) {
            std::string chain;
            auto start = std::find(path_.begin(), path_.end(), source);
            for (; start != path_.end(); ++start)
                chain += file_.processors[*start].name.text + " -> ";
            error(Code::recursiveType, node.type.span,
                  "a processor cannot contain itself: " + chain + node.type.text);
            return std::nullopt;
        }
        // The limit also bounds the recursion of this walk and of the later ones.
        if (path_.size() >= maximumNesting) {
            error(Code::programTooLarge, node.type.span,
                  "processors are nested on more than " + std::to_string(maximumNesting) +
                      " levels");
            return std::nullopt;
        }
        return visit(source);
    }
    void analyze(const syntax::Processor& syntax,
                 const std::vector<std::optional<std::uint32_t>>& types,
                 model::Processor& processor) {
        scope_.clear();
        nodes_.clear();
        announced_.clear();
        widths_.assign(syntax.states.size(), std::nullopt);
        processor_ = &processor;
        const auto size = syntax.ports.size() + syntax.parameters.size() + syntax.resources.size() +
                          syntax.nodes.size() + syntax.publications.size() + syntax.states.size() +
                          syntax.constants.size() + syntax.events.size() + syntax.controls.size() +
                          syntax.announcements.size();
        if (size > maximumDeclarations)
            return error(Code::programTooLarge, syntax.name.span,
                         quote(syntax.name.text) + " has more than " +
                             std::to_string(maximumDeclarations) + " declarations");
        for (const auto& port : syntax.ports)
            declarePort(port);
        for (const auto& parameter : syntax.parameters)
            declareParameter(parameter);
        for (const auto& control : syntax.controls)
            declareControl(control);
        for (const auto& resource : syntax.resources)
            declareResource(resource);
        for (std::size_t i = 0; i < syntax.nodes.size(); ++i)
            declareNode(syntax.nodes[i], types[i]);
        for (const auto& state : syntax.states)
            declareMemory(state);
        for (const auto& publication : syntax.publications)
            declarePublication(publication);
        // Hosts list the settings and the resources in the order of the text, whichever way they
        // are written. Nothing refers to them by index yet, except the players of a processor that
        // has no node, thus nothing published.
        const auto written = [](const auto& a, const auto& b) {
            return a.span.begin < b.span.begin;
        };
        std::stable_sort(processor.parameters.begin(), processor.parameters.end(), written);
        std::stable_sort(processor.resources.begin(), processor.resources.end(), written);
        for (std::uint32_t i = 0; i < syntax.nodes.size(); ++i)
            share(syntax.nodes[i], i);
        for (const auto& constant : syntax.constants)
            declarePrepared(constant);
        // Once the constants are known.
        for (std::size_t i = 0; i < syntax.states.size(); ++i) {
            auto& memory = processor.memories[i];
            if (syntax.states[i].size && memory.delay)
                memory.size = frames(*syntax.states[i].size, "the longest delay");
            if (memory.length)
                memory.length = length(*syntax.states[i].length, maximumLength);
        }
        for (const auto& announcement : syntax.announcements)
            announce(announcement);
        checkRole(syntax);
        const auto before = diagnostics_.size();
        const auto bodies = syntax.samples.size() + syntax.graphs.size();
        if (bodies > 1) {
            const auto second = bodies == syntax.samples.size()  ? syntax.samples[1].keyword
                                : bodies == syntax.graphs.size() ? syntax.graphs[1].keyword
                                                                 : syntax.graphs[0].keyword;
            error(Code::invalidBody, second,
                  quote(syntax.name.text) + " already has a body; keep one sample or one graph");
        } else if (bodies == 0 && !syntax.events.empty() && syntax.nodes.empty()) {
            samples({}); // Events are enough when nothing is computed for each frame.
            events(syntax);
        } else if (bodies == 0) {
            error(Code::invalidBody, syntax.name.span,
                  quote(syntax.name.text) + " needs a sample or a graph body");
        } else if (!syntax.samples.empty()) {
            if (!syntax.nodes.empty())
                error(Code::invalidBody, syntax.nodes[0].name.span,
                      "nodes are used by a graph body, not by a sample body");
            samples(syntax.samples[0]);
            events(syntax);
        } else {
            refuseInGraph(syntax);
            graph(syntax.graphs[0]);
        }
        if (syntax.role == Role::voice && !processor.ends && !syntax.damaged &&
            !hasErrorsSince(before))
            error(Code::invalidBody, syntax.name.span,
                  "nothing ends the voice " + quote(syntax.name.text) +
                      ": call the function end of its note once it is silent, as in note.end()");
    }
    // How the notes share the copies of a voice.
    void share(const syntax::Node& syntax, std::uint32_t node) {
        using Kind = syntax::Attribute::Value::Kind;
        const auto* type = typeOf(node);
        if (!type)
            return;
        if (processor_->role == Role::voice && (type->role == Role::voice || type->sounds))
            error(Code::invalidType, syntax.type.span,
                  "a voice cannot contain voices: " + quote(type->name) + " has some");
        processor_->sounds = processor_->sounds || type->role == Role::voice || type->sounds;
        processor_->ends = processor_->ends || (type->ends && type->role != Role::voice);
        if (type->role != Role::voice) {
            if (!syntax.attributes.empty())
                error(Code::invalidType, syntax.attributes[0].name.span,
                      quote(syntax.attributes[0].name.text) + " belongs to a node that is a voice");
            return;
        }
        auto& rules = processor_->nodes[node].voices;
        for (std::size_t i = 0; i < syntax.attributes.size(); ++i) {
            const auto& attribute = syntax.attributes[i];
            const auto& word = attribute.name.text;
            const auto& value = attribute.values[0];
            const auto wrong = [&](Code code, const std::string& expected) {
                error(code, value.kind == Kind::number ? value.number.span : value.name.span,
                      quote(word) + " expects " + expected);
            };
            const auto same = std::find_if(
                syntax.attributes.begin(), syntax.attributes.begin() + static_cast<long>(i),
                [&](const auto& other) { return other.name.text == word; });
            if (!indexOf(voiceWords, word)) {
                std::string known;
                for (const auto& one : voiceWords)
                    known += (known.empty() ? "" : ", ") + std::string(one.name);
                error(Code::unknownName, attribute.name.span,
                      quote(word) + " is unknown here; a voice has " + known);
            } else if (same != syntax.attributes.begin() + static_cast<long>(i)) {
                error(Code::duplicateName, attribute.name.span, quote(word) + " is already given",
                      {{same->name.span, "first given here"}});
            } else if (attribute.values.size() > 1) {
                error(Code::invalidArguments, attribute.name.span,
                      quote(word) + " takes one value");
            } else if (word == "mode" || word == "steal") {
                const auto found = value.kind != Kind::word ? std::nullopt
                                   : word == "mode"         ? indexOf(voiceModes, value.name.text)
                                                            : indexOf(stealing, value.name.text);
                if (!found)
                    wrong(Code::invalidArguments,
                          word == "mode" ? "poly, mono or legato" : "oldest or none");
                else if (word == "mode")
                    rules.mode = *found;
                else
                    rules.steals = *found != 0;
            } else if (word == "voices") {
                const auto count = value.kind == Kind::number
                                       ? constant(value.number, NumberType::int32)
                                       : std::nullopt;
                if (value.kind != Kind::number ||
                    (count && !(*count >= 1 && *count <= maximumVoices)))
                    wrong(Code::outOfRange, "a number from 1 to " + std::to_string(maximumVoices));
                rules.count = static_cast<std::uint32_t>(count.value_or(1));
            } else {
                const bool whole = word == "unison";
                auto& target = whole ? rules.unison : word == "glide" ? rules.glide : rules.bend;
                const auto most = whole ? 16.0 : word == "glide" ? 60.0 : 96.0;
                if (value.kind == Kind::word) {
                    const auto parameter = find(processor_->parameters, value.name.text);
                    const auto* own = parameter ? &processor_->parameters[*parameter] : nullptr;
                    if (!own || own->published || !own->choices.empty() ||
                        own->type == NumberType::boolean ||
                        (whole && own->type != NumberType::int32))
                        wrong(Code::unknownName,
                              std::string(whole ? "a number, or a param of type int"
                                                : "a number, or a param that is a number") +
                                  " declared by " + quote(processor_->name));
                    else
                        target.parameter = *parameter;
                    continue;
                }
                const auto number =
                    value.kind == Kind::number
                        ? constant(value.number, whole ? NumberType::int32 : NumberType::float64)
                        : std::nullopt;
                if (value.kind != Kind::number ||
                    (number && !(*number >= (whole ? 1 : 0) && *number <= most)))
                    wrong(Code::outOfRange, whole             ? "a number from 1 to 16"
                                            : word == "glide" ? "seconds, from 0.0 to 60.0"
                                                              : "semitones, from 0.0 to 96.0");
                target.value = number.value_or(target.value);
            }
        }
        if (!rules.count && std::none_of(syntax.attributes.begin(), syntax.attributes.end(),
                                         [](const auto& a) { return a.name.text == "voices"; }))
            error(Code::expected, syntax.type.span,
                  quote(syntax.name.text) + " needs the number of notes that sound at once", {},
                  "voices(16)", added(syntax.statement, "voices(16)"));
        rules.count = std::max(rules.count, 1u);
    }
    void checkRole(const syntax::Processor& syntax) {
        const auto has = [&](syntax::TypeKind kind, bool output) {
            return std::any_of(syntax.ports.begin(), syntax.ports.end(), [&](const auto& port) {
                return port.output == output && port.type.kind == kind;
            });
        };
        const auto both = [&](syntax::TypeKind kind) {
            return has(kind, false) && has(kind, true);
        };
        if (syntax.role == Role::effect && !both(syntax::TypeKind::audio))
            error(Code::invalidType, syntax.name.span,
                  "an effect needs an audio input and an audio output");
        if (syntax.role == Role::midiEffect && !both(syntax::TypeKind::midi))
            error(Code::invalidType, syntax.name.span,
                  "a midiEffect needs a MIDI input and a MIDI output");
        if (syntax.role == Role::instrument &&
            (!has(syntax::TypeKind::midi, false) || !has(syntax::TypeKind::audio, true)))
            error(Code::invalidType, syntax.name.span,
                  "an instrument needs a MIDI input and an audio output");
        if (syntax.role == Role::voice) {
            if (!has(syntax::TypeKind::note, false) || !has(syntax::TypeKind::audio, true))
                error(Code::invalidType, syntax.name.span,
                      "a voice needs a note input and an audio output, as in: in note note;");
            for (const auto& port : syntax.ports)
                if (port.type.kind == syntax::TypeKind::midi ||
                    port.type.kind == syntax::TypeKind::control)
                    error(Code::notSupported, port.type.span,
                          "a voice receives a note, audio signals and the transport, and gives "
                          "audio signals");
        }
        if (syntax.role == Role::controller && syntax.controls.empty() &&
            !has(syntax::TypeKind::midi, false))
            error(Code::invalidType, syntax.name.span,
                  "a controller needs a MIDI input or a control");
    }
    void refuseInGraph(const syntax::Processor& syntax) {
        const auto refuse = [&](Span span) {
            error(Code::invalidBody, span,
                  "state, const, event, control, latency, tail and unrepeatable belong to a "
                  "processor with a sample body");
        };
        for (const auto& state : syntax.states)
            refuse(state.name.span);
        for (const auto& constant : syntax.constants)
            refuse(constant.name.span);
        for (const auto& event : syntax.events)
            refuse(event.source.span);
        for (const auto& control : syntax.controls)
            refuse(control.name.span);
        for (const auto& announcement : syntax.announcements)
            refuse(announcement.name.span);
    }
    // --- Names and identities ---
    // address: the name of something in the application may look like a path.
    std::string declare(const syntax::Name& name, const syntax::Identifier& id, Span statement,
                        bool address = false) {
        Declared entry{name.text, id ? id->text : name.text, name.span, id ? id->span : name.span};
        auto plain = id ? id->text : std::string();
        if (address)
            std::replace(plain.begin(), plain.end(), '/', '.');
        if (id && !validIdentifier(plain)) {
            error(Code::invalidIdentifier, id->span,
                  std::string("an identifier has 1 to 64 letters, digits, '-', '_'") +
                      (address ? ", '.' or '/'" : " or '.'"));
            entry.id = name.text;
        }
        if (taken(name))
            return entry.id;
        for (const auto& other : scope_)
            if (!other.id.empty() && other.id == entry.id) {
                const auto better = suggestion(entry);
                error(Code::duplicateIdentifier, entry.idSpan,
                      "the identifier " + quote(entry.id) + " is already used by " +
                          quote(other.name),
                      {{other.idSpan, "first used here"}}, identifier(better),
                      id ? std::vector<DiagnosticFix>{{id->span, '"' + better + '"'}}
                         : added(statement, identifier(better)));
                break;
            }
        scope_.push_back(entry);
        return entry.id;
    }
    static std::string identifier(const std::string& text) {
        return "id(\"" + text + "\")";
    }
    std::string suggestion(const Declared& entry) const {
        return freeIdentifier(entry.name, entry.id, [this](const std::string& id) {
            return std::any_of(scope_.begin(), scope_.end(),
                               [&](const auto& other) { return other.id == id; });
        });
    }
    void requireIdentifier(const syntax::Name& name, const syntax::Identifier& id, Span statement) {
        if (!id)
            error(Code::missingIdentifier, name.span,
                  quote(name.text) + " needs an identifier: presets and automation refer to it", {},
                  identifier(name.text), added(statement, identifier(name.text)));
    }
    void declarePort(const syntax::Port& syntax) {
        model::Port port;
        port.name = syntax.name.text;
        port.id = declare(syntax.name, syntax.id, syntax.statement);
        port.output = syntax.output;
        port.span = syntax.name.span;
        port.optional = syntax.optional;
        port.bipolar = syntax.type.bipolar;
        port.kind = syntax.type.kind == syntax::TypeKind::midi        ? PortKind::midi
                    : syntax.type.kind == syntax::TypeKind::transport ? PortKind::transport
                    : syntax.type.kind == syntax::TypeKind::control   ? PortKind::control
                    : syntax.type.kind == syntax::TypeKind::note      ? PortKind::note
                                                                      : PortKind::audio;
        port.channels = port.kind == PortKind::control ? 1 : widthOf(syntax.type);
        if (port.kind == PortKind::audio)
            port.format = !syntax.type.text.empty()                       ? syntax.type.text
                          : !syntax.type.constant || syntax.type.discrete ? "discrete"
                          : port.channels == 1                            ? "mono"
                          : port.channels == 2                            ? "stereo"
                                                                          : "discrete";
        if (syntax.type.kind != syntax::TypeKind::audio && port.kind == PortKind::audio)
            error(Code::invalidType, syntax.type.span,
                  "a port carries audio<N>, midi, note, transport or control; use param for a "
                  "setting");
        if (port.optional && (port.output || port.kind != PortKind::audio))
            error(Code::invalidType, syntax.type.span, "only an audio input can be optional");
        if (port.kind == PortKind::control && !port.output)
            error(Code::notSupported, syntax.type.span,
                  "a control is an output: a modulation reaches a param");
        if (port.kind == PortKind::note) {
            if (port.output)
                error(Code::invalidType, syntax.type.span,
                      "a note goes into a voice; send MIDI events to an output of type midi");
            else if (processor_->role != Role::voice && processor_->role != Role::processor)
                error(Code::invalidType, syntax.type.span,
                      "a note belongs to a voice, or to a processor that a voice contains; an "
                      "input of type midi receives all the notes");
            for (const auto& other : processor_->ports)
                if (other.kind == PortKind::note && !port.output)
                    error(Code::invalidType, syntax.type.span,
                          "a voice plays one note: a single note input is enough",
                          {{other.span, "first one here"}});
        }
        if (port.kind == PortKind::transport) {
            if (port.output)
                error(
                    Code::invalidType, syntax.type.span,
                    "the position of the song comes from the host; a controller asks for a change "
                    "with a control");
            for (const auto& other : processor_->ports)
                if (other.kind == PortKind::transport)
                    error(Code::invalidType, syntax.type.span,
                          "there is one song: a single transport input is enough",
                          {{other.span, "first one here"}});
        }
        processor_->ports.push_back(std::move(port));
    }
    void declareControl(const syntax::Control& syntax) {
        if (processor_->role != Role::controller)
            error(Code::invalidType, syntax.name.span,
                  "a control belongs to a controller; use param for a setting");
        requireIdentifier(syntax.name, syntax.id, syntax.statement);
        processor_->controls.push_back({syntax.name.text,
                                        declare(syntax.name, syntax.id, syntax.statement, true),
                                        syntax.name.span});
    }
    static std::string quoteKind(ResourceKind kind) {
        return quote(std::string(resourceKinds[static_cast<std::size_t>(kind)].name));
    }
    void declareResource(const syntax::Resource& syntax) {
        using Kind = syntax::Attribute::Value::Kind;
        model::Resource resource;
        resource.name = syntax.name.text;
        resource.span = syntax.name.span;
        resource.id = declare(syntax.name, syntax.id, syntax.statement);
        requireIdentifier(syntax.name, syntax.id, syntax.statement);
        const auto kind = indexOf(resourceKinds, syntax.kind.text);
        if (!kind) {
            std::string known;
            for (const auto& one : resourceKinds)
                known += (known.empty() ? "" : ", ") + std::string(one.name);
            error(Code::unknownName, syntax.kind.span,
                  quote(syntax.kind.text) + " is not a kind of resource; there are " + known);
        }
        resource.kind = static_cast<ResourceKind>(kind.value_or(0));
        const bool model =
            resource.kind == ResourceKind::neural || resource.kind == ResourceKind::soundModel;
        resource.channels = model ? 0 : syntax.width ? widthOf(*syntax.width) : 1;
        if (model && syntax.width)
            error(Code::invalidType, syntax.kind.span, "a model has rows of numbers, not channels");
        for (std::size_t i = 0; i < syntax.attributes.size(); ++i) {
            const auto& attribute = syntax.attributes[i];
            const auto& word = attribute.name.text;
            const auto& value = attribute.values[0];
            if (word != "format")
                error(Code::unknownName, attribute.name.span,
                      quote(word) + " is unknown here; a resource has id and format");
            else if (i)
                error(Code::duplicateName, attribute.name.span, "'format' is already given",
                      {{syntax.attributes[0].name.span, "first given here"}});
            else if (!model)
                error(Code::invalidType, attribute.name.span,
                      "'format' belongs to a model: the host reads the sounds, whatever their "
                      "files");
            else if (attribute.values.size() > 1 || value.kind != Kind::text ||
                     value.name.text.empty())
                error(Code::invalidArguments, attribute.name.span,
                      "'format' expects a quoted text");
            else
                resource.format = value.name.text;
        }
        processor_->resources.push_back(std::move(resource));
    }
    // Number of channels of a type.
    std::uint32_t widthOf(const syntax::TypeName& type) {
        if (!type.constant)
            return type.channels;
        const auto& name = *type.constant;
        const auto* found = shared(name.text);
        if (found && found->type == NumberType::int32 && found->value >= 1 && found->value <= 64)
            return static_cast<std::uint32_t>(found->value);
        std::string formatNames;
        for (const auto& format : formats)
            formatNames += (formatNames.empty() ? "" : ", ") + std::string(format.name);
        error(Code::invalidChannelCount, name.span,
              found ? "an audio signal has 1 to 64 channels, given by a const int"
                    : quote(name.text) +
                          " is not a format, nor a const int of the module; write "
                          "a number of channels or one of " +
                          formatNames);
        return 1;
    }
    std::optional<double> constant(const syntax::Constant& syntax, NumberType type) {
        double value = 0;
        if (!literal(syntax.text, syntax.span, type, value, syntax.negative))
            return std::nullopt;
        return value;
    }
    // A number without a point is an int, and also any float or double that it gives exactly: the
    // type comes from what is around.
    bool literal(const std::string& text, Span span, NumberType type, double& value,
                 bool negative = false) {
        const auto signedValue = [&] { value = negative ? -value : value; };
        if (type == NumberType::boolean) {
            value = text == "true";
            if (value || text == "false")
                return true;
            error(Code::invalidType, span, "a bool is true or false");
            return false;
        }
        if (text == "true" || text == "false") {
            error(Code::invalidType, span, quote(text) + " is a bool, not a number");
            return false;
        }
        const bool whole = text.find('.') == std::string::npos;
        if (type == NumberType::int32) {
            const auto digits = text.substr(0, text.find('.'));
            const bool same = text.find_first_not_of("0.", digits.size()) == std::string::npos;
            if (!whole) {
                const auto point =
                    span.end - static_cast<std::uint32_t>(text.size() - digits.size());
                error(Code::integerMix, span, quote(text) + " has a point: an int has none", {},
                      same ? digits : "",
                      same ? std::vector<DiagnosticFix>{{{point, span.end}, {}}}
                           : std::vector<DiagnosticFix>{});
                return false;
            }
            if (readNumber<double>(text, value) && value <= 2147483647.0 + negative) {
                if (value != 0) // There is a single zero.
                    signedValue();
                return true;
            }
            error(Code::unrepresentableNumber, span,
                  quote(text) + " does not fit in an int, from -2147483648 to 2147483647");
            return false;
        }
        if (whole && type == NumberType::float32 && readNumber<double>(text, value) &&
            value <= runtime::largestFloat &&
            static_cast<double>(static_cast<float>(value)) != value) {
            error(Code::unrepresentableNumber, span,
                  "a float does not hold " + quote(text) + " exactly; write " + quote(text + ".0") +
                      " to accept the closest one",
                  {}, text + ".0", {{{span.end, span.end}, ".0"}});
            return false;
        }
        if (type == NumberType::float32 ? readNumber<float>(text, value)
                                        : readNumber<double>(text, value)) {
            signedValue();
            return true;
        }
        error(Code::unrepresentableNumber, span,
              quote(text) + " does not fit in a " + describe(type));
        return false;
    }
    // --- What the compiler can compute by itself ---
    // Not the calls: their result would have to be the one of every engine.
    std::optional<double> fold(const model::Expression& e) const {
        using Kind = model::Expression::Kind;
        using Operation = Plan::Operation;
        const auto operate = [&](Operation operation) -> std::optional<double> {
            const auto left = fold(*e.left), right = e.right ? fold(*e.right) : left;
            if (!left || !right)
                return std::nullopt;
            return calculate(operation, e.left->type.number, *left, *right);
        };
        switch (e.kind) {
        case Kind::constant:
            return e.constant;
        case Kind::prepared:
            return processor_->constants[e.index].known;
        case Kind::negate:
            return operate(Operation::negate);
        case Kind::add:
            return operate(Operation::add);
        case Kind::subtract:
            return operate(Operation::subtract);
        case Kind::multiply:
            return operate(Operation::multiply);
        case Kind::divide:
            return operate(Operation::divide);
        case Kind::remainder:
            return operate(Operation::remainder);
        case Kind::less:
            return operate(Operation::less);
        case Kind::lessEqual:
            return operate(Operation::lessEqual);
        case Kind::equal:
            return operate(Operation::equal);
        case Kind::invert: {
            const auto value = fold(*e.left);
            return value ? std::optional<double>(*value == 0) : std::nullopt;
        }
        case Kind::both:
        case Kind::either: {
            const auto left = fold(*e.left), right = fold(*e.right);
            if (!left || !right)
                return std::nullopt;
            return e.kind == Kind::both ? *left != 0 && *right != 0 : *left != 0 || *right != 0;
        }
        case Kind::convert: {
            const auto value = fold(*e.left);
            if (!value)
                return std::nullopt;
            return e.type.number == NumberType::float32 ? static_cast<float>(*value)
                   : e.type.number == NumberType::int32 ? runtime::integer(*value)
                                                        : *value;
        }
        default:
            return std::nullopt;
        }
    }
    // An int known in advance. Without a value, the reason is reported.
    std::optional<std::int32_t> fixed(const syntax::Expression& syntax, const std::string& what) {
        const auto value = build(syntax, NumberType::int32);
        if (!value)
            return std::nullopt;
        if (value->type != ValueType{NumberType::int32, 0}) {
            error(Code::invalidType, syntax.span,
                  what + " is an int, this is " + describe(value->type));
            return std::nullopt;
        }
        const auto result = fold(*value);
        if (!result) {
            error(Code::wrongRate, syntax.span,
                  what + " is known when the program is compiled: it uses whole numbers, and "
                         "const made of them");
            return std::nullopt;
        }
        return static_cast<std::int32_t>(*result);
    }
    void declareParameter(const syntax::Parameter& syntax) {
        using Kind = syntax::TypeKind;
        model::Parameter parameter;
        parameter.name = syntax.name.text;
        parameter.span = syntax.name.span;
        parameter.id = declare(syntax.name, syntax.id, syntax.statement);
        requireIdentifier(syntax.name, syntax.id, syntax.statement);
        const auto kind = syntax.type.kind;
        if (kind != Kind::float32 && kind != Kind::float64 && kind != Kind::int32 &&
            kind != Kind::boolean && kind != Kind::choice)
            error(Code::invalidType, syntax.type.span,
                  "a parameter is a float, a double, an int, a bool or a choice");
        const bool number = kind != Kind::boolean && kind != Kind::choice;
        parameter.type = kind == Kind::choice ? NumberType::float64 : numberOf(kind);
        parameter.modulatable = number;
        for (std::size_t i = 0; i < syntax.attributes.size(); ++i)
            qualify(syntax.attributes, i, number, kind == Kind::choice, parameter);
        if (kind == Kind::choice) {
            choose(syntax, parameter);
            processor_->parameters.push_back(std::move(parameter));
            return;
        }
        if (syntax.range && !number)
            error(Code::invalidType, syntax.range->span, "a bool has no range");
        const auto initial = constant(syntax.initial, parameter.type);
        parameter.initial = initial.value_or(0);
        if (syntax.range && number) {
            const auto low = constant(syntax.range->minimum, parameter.type);
            const auto high = constant(syntax.range->maximum, parameter.type);
            if (low && high) {
                parameter.range = ParameterRange{*low, *high};
                if (*low >= *high)
                    error(Code::invalidRange, syntax.range->span,
                          "the minimum of a range is below its maximum");
                else if (initial && (*initial < *low || *initial > *high))
                    error(Code::invalidRange, syntax.initial.span,
                          "the initial value of " + quote(parameter.name) + " is outside its range",
                          {{syntax.range->span, "range declared here"}});
            }
        }
        const auto word = [&](std::string_view name) {
            for (const auto& attribute : syntax.attributes)
                if (attribute.name.text == name)
                    return attribute.name.span;
            return syntax.name.span;
        };
        if (parameter.type == NumberType::int32) {
            if (parameter.smoothing > 0)
                error(Code::invalidType, word("smooth"),
                      quote(parameter.name) + " is an int: it goes from one value to the next");
            if (parameter.step != std::floor(parameter.step))
                error(Code::invalidRange, word("step"), "the step of an int is a whole number");
            if (parameter.step == 0 && parameter.range)
                parameter.step = 1;
        }
        if (parameter.step > 0 && !syntax.range)
            error(Code::invalidRange, word("step"),
                  quote(parameter.name) + " has steps, counted from the minimum of its range: "
                                          "write range(minimum, maximum)");
        if (parameter.logarithmic && !(parameter.range && parameter.range->minimum > 0))
            error(Code::invalidRange, word("scale"),
                  "a logarithmic scale needs a range that starts above 0.0");
        processor_->parameters.push_back(std::move(parameter));
    }
    // One of the words after a parameter.
    void qualify(const std::vector<syntax::Attribute>& all, std::size_t index, bool number,
                 bool chosen, model::Parameter& parameter) {
        using Kind = syntax::Attribute::Value::Kind;
        const auto& attribute = all[index];
        const auto& word = attribute.name.text;
        for (std::size_t i = 0; i < index; ++i)
            if (all[i].name.text == word)
                return error(Code::duplicateName, attribute.name.span,
                             quote(word) + " is already given",
                             {{all[i].name.span, "first given here"}});
        if (word == "choices") {
            if (!chosen)
                error(Code::invalidType, attribute.name.span,
                      "choices belong to a param of type choice");
            return; // Read with the initial value.
        }
        const auto& value = attribute.values[0];
        const auto wrong = [&](Code code, const std::string& expected) {
            error(code, value.kind == Kind::number ? value.number.span : value.name.span,
                  quote(word) + " expects " + expected);
        };
        if (attribute.values.size() > 1)
            return error(Code::invalidArguments, attribute.name.span,
                         quote(word) + " takes one value");
        if (word == "group") {
            if (value.kind != Kind::text || value.name.text.empty())
                return wrong(Code::invalidArguments, "a quoted text");
            parameter.group = value.name.text;
        } else if (word == "modulation") {
            if (value.kind != Kind::word || (value.name.text != "on" && value.name.text != "off"))
                return wrong(Code::invalidArguments, "on or off");
            parameter.modulatable = value.name.text == "on";
        } else if (!indexOf(settingWords, word)) {
            std::string known;
            for (const auto& setting : settingWords)
                known += (known.empty() ? "" : ", ") + std::string(setting.name);
            error(Code::unknownName, attribute.name.span,
                  quote(word) + " is unknown here; a param has " + known);
        } else if (!number) {
            error(Code::invalidType, attribute.name.span,
                  quote(word) + " belongs to a param that is a number");
        } else if (word == "unit" && value.kind == Kind::text && !value.name.text.empty()) {
            parameter.unit = CYAL_UNIT_TEXT;
            parameter.unitText = value.name.text;
        } else if (word == "unit") {
            const auto unit =
                value.kind == Kind::word ? indexOf(units, value.name.text) : std::nullopt;
            if (!unit) {
                std::string known;
                for (const auto name : units)
                    known += std::string(name) + ", ";
                return wrong(Code::unknownName, known + "or a quoted text");
            }
            parameter.unit = *unit;
        } else if (word == "scale") {
            if (value.kind != Kind::word ||
                (value.name.text != "linear" && value.name.text != "logarithmic"))
                return wrong(Code::invalidArguments, "linear or logarithmic");
            parameter.logarithmic = value.name.text == "logarithmic";
        } else {
            const auto amount = value.kind == Kind::number
                                    ? constant(value.number, NumberType::float64)
                                    : std::nullopt;
            const bool smooth = word == "smooth";
            if (value.kind != Kind::number || (amount && !(*amount > 0 && *amount <= 1e9)))
                return wrong(Code::invalidArguments,
                             smooth ? "a duration in seconds" : "a number above 0.0");
            (smooth ? parameter.smoothing : parameter.step) = amount.value_or(0);
        }
    }
    void choose(const syntax::Parameter& syntax, model::Parameter& parameter) {
        const auto found = std::find_if(syntax.attributes.begin(), syntax.attributes.end(),
                                        [](const auto& a) { return a.name.text == "choices"; });
        if (syntax.range)
            error(Code::invalidType, syntax.range->span, "a choice has choices, not a range");
        if (found == syntax.attributes.end())
            return error(Code::expected, syntax.name.span,
                         quote(parameter.name) + " needs its choices", {},
                         "choices(first id(\"first\"), second id(\"second\"))");
        for (const auto& value : found->values) {
            const auto& name = value.name;
            if (value.kind != syntax::Attribute::Value::Kind::word) {
                error(Code::invalidArguments, found->name.span,
                      "a choice is a name and its identifier, as in low id(\"low\")");
                continue;
            }
            // After the name: the place before a semicolon, one byte further.
            requireIdentifier(name, value.id, {name.span.begin, name.span.end + 1});
            const auto& id = value.id ? value.id->text : name.text;
            if (value.id && !validIdentifier(id))
                error(Code::invalidIdentifier, value.id->span,
                      "an identifier has 1 to 64 letters, digits, '-', '_' or '.'");
            for (const auto& other : parameter.choices)
                if (other.name == name.text || other.id == id)
                    error(other.name == name.text ? Code::duplicateName : Code::duplicateIdentifier,
                          name.span,
                          quote(name.text) + " is already one of the choices, or has "
                                             "the identifier of another one");
            parameter.choices.push_back({name.text, id});
        }
        const auto initial = find(parameter.choices, syntax.initial.text);
        if (!initial)
            error(Code::unknownName, syntax.initial.span,
                  quote(syntax.initial.text) + " is not one of the choices");
        parameter.initial = initial.value_or(0);
    }
    // Type of a memory or of a constant: a number, or an object of the right family.
    bool ownType(const syntax::TypeName& syntax, bool prepared,
                 std::optional<std::uint32_t>& object, NumberType& number) {
        using Kind = syntax::TypeKind;
        if (syntax.kind == Kind::named) {
            object = importedType(syntax.text);
            if (!object) {
                unknown({syntax.text, syntax.span},
                        "no imported type is named " + quote(syntax.text));
                return false;
            }
            if (primitives::types()[*object].prepared != prepared) {
                error(Code::invalidType, syntax.span,
                      quote(syntax.text) + (prepared ? " changes at every sample: write state"
                                                     : " holds shared settings: write const"));
                return false;
            }
            return true;
        }
        number = numberOf(syntax.kind);
        if (syntax.kind == Kind::audio || syntax.kind == Kind::midi ||
            syntax.kind == Kind::transport) {
            error(Code::invalidType, syntax.span, "expected a number, a bool or an imported type");
            return false;
        }
        return true;
    }
    // Number of values of an array. 1 when it is wrong.
    std::uint32_t length(const syntax::Expression& syntax, std::uint32_t most) {
        rate_ = Rate::prepare;
        locals_.clear();
        const auto result = fixed(syntax, "the length of an array");
        if (result && (*result < 1 || *result > static_cast<std::int64_t>(most)))
            error(Code::outOfRange, syntax.span,
                  "an array has 1 to " + std::to_string(most) + " values here");
        else if (result)
            return static_cast<std::uint32_t>(*result);
        return 1;
    }
    void declareMemory(const syntax::State& syntax) {
        model::Memory memory;
        memory.name = syntax.name.text;
        memory.span = syntax.name.span;
        memory.id = declare(syntax.name, syntax.id, syntax.statement);
        memory.delay = syntax.type.kind == syntax::TypeKind::delay;
        const bool signal = syntax.type.kind == syntax::TypeKind::audio;
        if (memory.delay || signal)
            memory.channels = widthOf(syntax.type);
        const auto named = syntax.type.kind == syntax::TypeKind::named
                               ? importedType(syntax.type.text)
                               : std::nullopt;
        if (named && primitives::types()[*named].plays)
            bind(syntax, *primitives::types()[*named].plays, memory);
        else if (syntax.size && !memory.delay)
            error(Code::invalidType, syntax.size->span,
                  "only a delay has a size in parentheses, and a player of cy.sample its resource");
        if (syntax.length) {
            if (memory.delay || signal || syntax.type.kind == syntax::TypeKind::named)
                error(Code::invalidType, syntax.length->span,
                      "an array holds float, double, int or bool");
            else
                memory.length = 1; // Until the constants are known.
        }
        if (memory.delay) {
            if (!syntax.size)
                error(Code::expected, syntax.name.span,
                      quote(syntax.name.text) + " needs its longest delay, in frames", {},
                      syntax.name.text + "(1.0 * sampleRate)");
            if (syntax.initial)
                error(Code::invalidType, syntax.initial->span, "a delay starts silent");
        } else if (signal) {
            if (!syntax.initial)
                error(Code::expected, syntax.name.span,
                      quote(syntax.name.text) + " needs an initial value");
            else
                memory.initial = constant(*syntax.initial, NumberType::float32).value_or(0);
        } else if (ownType(syntax.type, false, memory.object, memory.type)) {
            if (memory.object && syntax.initial)
                error(Code::invalidType, syntax.initial->span,
                      quote(syntax.type.text) + " starts empty, without a value");
            else if (!memory.object && !syntax.initial)
                error(Code::expected, syntax.name.span,
                      quote(syntax.name.text) + " needs an initial value");
            else if (!memory.object)
                memory.initial = constant(*syntax.initial, memory.type).value_or(0);
        }
        processor_->memories.push_back(std::move(memory));
    }
    // The resource between the parentheses of a player, with its channels.
    void bind(const syntax::State& syntax, ResourceKind kind, model::Memory& memory) {
        const auto& name = syntax.name.text;
        const auto found = syntax.size && syntax.size->kind == syntax::Expression::Kind::name
                               ? find(processor_->resources, syntax.size->text)
                               : std::nullopt;
        std::string known;
        for (const auto& resource : processor_->resources)
            if (known.empty() && resource.kind == kind)
                known = name + '(' + resource.name + ')';
        if (!syntax.size)
            return error(Code::expected, syntax.name.span,
                         quote(name) + " needs the resource that it plays, a " +
                             std::string(resourceKinds[static_cast<std::size_t>(kind)].name),
                         {}, known,
                         known.empty() ? std::vector<DiagnosticFix>{}
                                       : std::vector<DiagnosticFix>{{syntax.name.span, known}});
        if (!found || processor_->resources[*found].kind != kind)
            return error(Code::invalidArguments, syntax.size->span,
                         quote(syntax.type.text) + " plays a resource of this processor, of kind " +
                             quoteKind(kind),
                         {}, known);
        memory.resource = found;
        memory.channels = processor_->resources[*found].channels;
    }
    void declarePrepared(const syntax::Prepared& syntax) {
        model::Prepared result;
        result.name = syntax.name.text;
        result.span = syntax.name.span;
        result.derived = syntax.derived;
        rate_ = syntax.derived ? Rate::derived : Rate::prepare;
        locals_.clear();
        const auto before = diagnostics_.size();
        const auto count = syntax.length ? length(*syntax.length, maximumDeclarations) : 0u;
        rate_ = syntax.derived ? Rate::derived : Rate::prepare;
        if (ownType(syntax.type, true, result.object, result.type)) {
            if (syntax.length) {
                if (result.object)
                    error(Code::invalidType, syntax.length->span,
                          "an array holds float, double, int or bool");
                else if (hasErrorsSince(before))
                    return finish(syntax, std::move(result)); // The length is wrong.
                else if (count != syntax.values.size())
                    error(Code::invalidArguments, syntax.name.span,
                          quote(result.name) + " holds " + std::to_string(count) + " values, " +
                              std::to_string(syntax.values.size()) + " given");
                for (const auto& item : syntax.values)
                    if (auto value = build(*item, result.type))
                        result.values.push_back(adapt(std::move(value), {result.type, 0},
                                                      item->span, quote(result.name)));
            } else if (result.object) {
                result.value = make(*syntax.value, *result.object);
            } else if (auto value = build(*syntax.value, result.type)) {
                result.value = adapt(std::move(value), {result.type, 0}, syntax.value->span,
                                     quote(result.name));
                if (result.value && !result.derived)
                    result.known = fold(*result.value);
            }
        }
        finish(syntax, std::move(result));
    }
    void finish(const syntax::Prepared& syntax, model::Prepared result) {
        // Declared last: a constant only sees the earlier ones.
        if (!taken(syntax.name))
            scope_.push_back({result.name, {}, result.span, result.span});
        processor_->constants.push_back(std::move(result));
    }
    // A number of frames, computed when the host prepares.
    model::ExpressionPtr frames(const syntax::Expression& syntax, const std::string& name) {
        rate_ = Rate::prepare;
        locals_.clear();
        auto value = build(syntax, NumberType::float64);
        return value ? adapt(std::move(value), {NumberType::float64, 0}, syntax.span, name)
                     : nullptr;
    }
    void announce(const syntax::Announcement& syntax) {
        const auto& word = syntax.name.text;
        for (const auto& other : announced_)
            if (other.text == word)
                return error(Code::duplicateName, syntax.name.span,
                             quote(word) + " is already given", {{other.span, "first given here"}});
        announced_.push_back(syntax.name);
        if (word == "unrepeatable") {
            processor_->unrepeatable = true;
        } else if (word == "latency") {
            processor_->latency = frames(*syntax.value, "the latency");
        } else if (syntax.value->kind == syntax::Expression::Kind::name &&
                   syntax.value->text == "endless" && !find(processor_->constants, "endless")) {
            processor_->endless = true;
        } else {
            processor_->tail = frames(*syntax.value, "the tail");
        }
    }
    void declareNode(const syntax::Node& syntax, std::optional<std::uint32_t> type) {
        model::Node node;
        node.name = syntax.name.text;
        node.span = syntax.name.span;
        node.statement = syntax.statement;
        node.id = declare(syntax.name, syntax.id, syntax.statement);
        node.processor = type.value_or(0);
        nodes_.push_back(type);
        processor_->nodes.push_back(std::move(node));
    }
    // Null, without a report, when the type of the node is itself wrong.
    const model::Processor* typeOf(std::uint32_t node) const {
        return nodes_[node] ? &module_.processors[*nodes_[node]] : nullptr;
    }
    template <class T>
    static std::optional<std::uint32_t> find(const std::vector<T>& items, std::string_view name) {
        for (std::uint32_t i = 0; i < items.size(); ++i)
            if (items[i].name == name)
                return i;
        return std::nullopt;
    }
    void declarePublication(const syntax::Publication& syntax) {
        model::Parameter parameter;
        parameter.name = syntax.name.text;
        parameter.span = syntax.name.span;
        const auto own = declare(syntax.name, syntax.id, syntax.statement);
        parameter.id = own;
        parameter.published = true;
        requireIdentifier(syntax.name, syntax.id, syntax.statement);
        const auto node = find(processor_->nodes, syntax.node.text);
        if (!node)
            return error(Code::unknownName, syntax.node.span,
                         "no node is named " + quote(syntax.node.text));
        const auto* type = typeOf(*node);
        if (!type)
            return;
        const auto target = find(type->parameters, syntax.parameter.text);
        if (const auto resource = find(type->resources, syntax.parameter.text))
            return publish(syntax, *node, *resource, type->resources[*resource], own);
        if (!target)
            return error(Code::unknownName, syntax.parameter.span,
                         quote(type->name) + " has no parameter or resource named " +
                             quote(syntax.parameter.text));
        const auto& inner = type->parameters[*target];
        static_cast<ParameterDescription&>(parameter) = inner;
        parameter.name = syntax.name.text;
        parameter.id = own;
        parameter.node = *node;
        parameter.parameter = *target;
        for (std::size_t i = 0; i < syntax.attributes.size(); ++i)
            if (const auto& name = syntax.attributes[i].name; name.text != "group")
                error(Code::invalidType, name.span,
                      quote(name.text) + " belongs to the param itself; only a group is chosen "
                                         "again when it is published");
            else
                qualify(syntax.attributes, i, false, false, parameter);
        for (const auto& other : processor_->parameters)
            if (other.published && other.node == *node && other.parameter == *target)
                error(Code::parameterAlreadyDriven, syntax.name.span,
                      quote(syntax.node.text + '.' + inner.name) + " is already published",
                      {{other.span, "published here"}});
        processor_->parameters.push_back(std::move(parameter));
    }
    void publish(const syntax::Publication& syntax, std::uint32_t node, std::uint32_t index,
                 const model::Resource& inner, const std::string& id) {
        model::Resource resource;
        static_cast<ResourceDescription&>(resource) = inner;
        resource.name = syntax.name.text;
        resource.id = id;
        resource.published = true;
        resource.node = node;
        resource.resource = index;
        resource.span = syntax.name.span;
        for (const auto& attribute : syntax.attributes)
            error(Code::invalidType, attribute.name.span,
                  quote(attribute.name.text) + " belongs to the resource itself");
        for (const auto& other : processor_->resources)
            if (other.published && other.node == node && other.resource == index)
                error(Code::parameterAlreadyDriven, syntax.name.span,
                      quote(syntax.node.text + '.' + inner.name) + " is already published",
                      {{other.span, "published here"}});
        processor_->resources.push_back(std::move(resource));
    }
    // --- Sample bodies ---
    struct Local {
        std::string name;
        ValueType type;
        Span span;
        bool counts = false;                // The variable of a loop.
        std::optional<std::int32_t> turn{}; // Its value, in a loop written out turn by turn.
    };
    // The memories and the signals are out of reach.
    [[nodiscard]] bool early() const noexcept {
        return rate_ <= Rate::derived;
    }
    void samples(const syntax::Body<syntax::Statement>& body) {
        written_.assign(processor_->ports.size(), 0);
        recorded_.assign(processor_->memories.size(), {});
        sent_.assign(processor_->ports.size(), false);
        handled_.reset();
        rate_ = Rate::sample;
        const auto before = diagnostics_.size();
        read(body, processor_->sample);
        if (hasErrorsSince(before))
            return; // A wrong assignment would also count as a missing one.
        for (std::size_t i = 0; i < processor_->ports.size(); ++i) {
            const auto& port = processor_->ports[i];
            if (port.output && isSignal(port) && written_[i] != allChannels(port.channels))
                error(Code::outputNotWritten, port.span,
                      "the output " + quote(port.name) + " is not written in every case" +
                          (written_[i] ? ", on each channel" : ""));
        }
        for (std::size_t i = 0; i < processor_->memories.size(); ++i)
            if (const auto& memory = processor_->memories[i]; memory.delay && !recorded_[i].always)
                error(Code::outputNotWritten, memory.span,
                      "the delay " + quote(memory.name) + " is not written in every case: call " +
                          memory.name + ".write once for each frame");
    }
    static bool isSignal(const model::Port& port) {
        return port.kind == PortKind::audio || port.kind == PortKind::control;
    }
    void events(const syntax::Processor& syntax) {
        using Source = model::Event::Source;
        rate_ = Rate::event;
        std::map<std::tuple<Source, std::uint32_t, std::uint32_t>, Span> seen;
        for (const auto& event : syntax.events) {
            auto found = source(event);
            if (!found)
                continue;
            const auto place = event.kind ? Span{event.source.span.begin, event.kind->span.end}
                                          : event.source.span;
            const auto [first, added] =
                seen.try_emplace({found->source, found->index, found->kind}, place);
            if (!added)
                error(Code::invalidBody, place,
                      quote(event.source.text + (event.kind ? '.' + event.kind->text : "")) +
                          " already has an event body",
                      {{first->second, "first written here"}});
            handled_.reset();
            if (found->source == Source::midi)
                handled_ = found->index;
            read(event.body, found->body, event.arguments);
            processor_->events.push_back(std::move(*found));
        }
        for (std::size_t i = 0; i < processor_->ports.size(); ++i) {
            const auto& port = processor_->ports[i];
            if (port.output && port.kind == PortKind::midi && !sent_[i])
                warning(Code::unconnected, port.span,
                        "nothing is ever sent to the output " + quote(port.name));
        }
    }
    // What an event answers to, and its limits.
    std::optional<model::Event> source(const syntax::Event& syntax) {
        using Source = model::Event::Source;
        model::Event event;
        const auto& name = syntax.source;
        const auto refuse = [&](std::string message) {
            error(Code::unknownName, syntax.kind ? syntax.kind->span : name.span,
                  std::move(message));
            return std::nullopt;
        };
        std::uint32_t limit = 0;
        if (const auto parameter = find(processor_->parameters, name.text)) {
            if (syntax.kind)
                return refuse("a parameter has a single event: write event " + name.text + " { }");
            event.index = *parameter;
        } else if (const auto control = find(processor_->controls, name.text)) {
            if (!syntax.kind || syntax.kind->text != "changed")
                return refuse("a control has one event: write event " + name.text +
                              ".changed(value) { }");
            event.source = Source::change;
            event.index = *control;
            limit = 1;
        } else if (const auto port = find(processor_->ports, name.text)) {
            const auto& found = processor_->ports[*port];
            event.index = *port;
            if (found.kind == PortKind::transport) {
                const auto kind =
                    syntax.kind ? indexOf(songEvents, syntax.kind->text) : std::nullopt;
                if (!kind)
                    return refuse("the events of a song are " + name.text + ".start, " + name.text +
                                  ".stop and " + name.text + ".jump");
                event.source = Source::transport;
                event.kind = *kind;
            } else if (found.kind == PortKind::note) {
                const auto kind =
                    syntax.kind ? indexOf(noteEvents, syntax.kind->text) : std::nullopt;
                if (!kind)
                    return refuse("the events of a note are " + name.text + ".on and " + name.text +
                                  ".off(velocity)");
                event.source = Source::note;
                event.kind = *kind;
                limit = *kind;
            } else if (isSignal(found) || found.output) {
                return refuse(quote(name.text) + " has no events; a MIDI input has some");
            } else {
                event.source = Source::midi;
                event.kind = model::Event::every;
                if (syntax.kind) {
                    const auto* word = midiWord(syntax.kind->text);
                    if (!word)
                        return refuse("the events of a MIDI input are " + knownWords());
                    event.kind = word->kind;
                    limit = 1u + word->number + word->value;
                }
            }
        } else {
            error(Code::unknownName, name.span,
                  "no parameter, MIDI input or control is named " + quote(name.text));
            return std::nullopt;
        }
        event.arguments = static_cast<std::uint32_t>(syntax.arguments.size());
        if (event.arguments > limit) {
            error(Code::invalidArguments, syntax.arguments[limit].span,
                  quote(name.text + '.' + syntax.kind->text) + " gives " +
                      (limit ? std::to_string(limit) : "no") + (limit == 1 ? " value" : " values") +
                      (event.source == Source::midi ? ", the last one is the channel" : ""));
            return std::nullopt;
        }
        return event;
    }
    static std::string knownWords() {
        std::string text;
        for (const auto& word : midiWords)
            text += (text.empty() ? "" : ", ") + std::string(word.name);
        return text;
    }
    // Something that the program asks for. False when the call is not about a port or a control.
    bool emit(const syntax::Expression& e, std::vector<model::Statement>& statements) {
        const auto control = e.owner ? find(processor_->controls, e.owner->text) : std::nullopt;
        const auto port = e.owner ? find(processor_->ports, e.owner->text) : std::nullopt;
        if (!control && !port)
            return false;
        model::Statement result;
        result.kind = model::Statement::Kind::emit;
        result.index = control ? *control : *port;
        const auto& name = e.called.text;
        const auto unknown = [&](const std::string& known) {
            error(Code::unknownName, e.called.span,
                  quote(e.owner->text) + " has no function named " + quote(name) +
                      (known.empty() ? "" : "; it has " + known));
            return true;
        };
        const auto count = [&](std::size_t minimum, std::size_t maximum) {
            const auto given = e.arguments.size();
            if (given >= minimum && given <= maximum)
                return true;
            error(Code::invalidArguments, e.span,
                  quote(name) + " takes " + std::to_string(minimum) +
                      (maximum > minimum ? " to " + std::to_string(maximum) : "") +
                      (maximum == 1 ? " argument, " : " arguments, ") + std::to_string(given) +
                      " given");
            return false;
        };
        const auto number = [&](std::size_t argument, std::size_t place) {
            const auto& syntax = *e.arguments[argument];
            if (auto value = build(syntax, NumberType::float64))
                result.numbers[place] =
                    adapt(std::move(value), {NumberType::float64, 0}, syntax.span,
                          "argument " + std::to_string(argument + 1) + " of " + quote(name));
            return result.numbers[place] != nullptr;
        };
        if (control) {
            const bool sets = name == "set";
            result.action = sets ? CYAL_SET : name == "press" ? CYAL_PRESS : CYAL_RELEASE;
            if (!sets && name != "press" && name != "release")
                return unknown("set, press and release");
            if (!count(sets, sets) || (sets && !number(0, 1)))
                return true;
        } else if (processor_->ports[*port].kind == PortKind::note) {
            const bool ends = name == "end";
            result.action = ends              ? runtime::voiceEnd
                            : name == "group" ? runtime::voiceGroup
                                              : runtime::voiceMute;
            if (!ends && name != "group" && name != "mute")
                return unknown("end, group and mute");
            if (!count(!ends, !ends))
                return true;
            if (ends) {
                processor_->ends = true;
            } else if (rate_ != Rate::event) {
                error(Code::wrongRate, e.called.span,
                      quote(name) + " concerns the other voices: call it in an event, as " +
                          e.owner->text + ".on");
                return true;
            } else if (auto value = build(*e.arguments[0], NumberType::int32)) {
                value = adapt(std::move(value), {NumberType::int32, 0}, e.arguments[0]->span,
                              "the number of the group");
                if (value)
                    result.numbers[0] = convert(std::move(value), NumberType::float64);
            }
        } else if (processor_->ports[*port].kind != PortKind::midi) {
            return unknown({});
        } else if (!processor_->ports[*port].output) {
            if (name != "consume")
                return unknown("consume");
            result.action = CYAL_CONSUME;
            if (!count(0, 0) || !handling(e.called, *port))
                return true;
        } else if (name == "send") {
            if (!count(1, 1))
                return true;
            const auto& what = *e.arguments[0];
            const auto input = what.kind == syntax::Expression::Kind::name
                                   ? find(processor_->ports, what.text)
                                   : std::nullopt;
            if (!input || processor_->ports[*input].kind != PortKind::midi ||
                processor_->ports[*input].output) {
                error(Code::invalidArguments, what.span,
                      "send passes the event being handled on: name its MIDI input");
                return true;
            }
            result.action = CYAL_SEND;
            if (!handling({what.text, what.span}, *input))
                return true;
        } else {
            const auto* word = midiWord(name);
            if (!word || !word->sent)
                return unknown("noteOn, noteOff, control, pressure, pitchBend, program and send");
            const auto all = std::size_t{1} + word->number + word->value;
            const auto least = all - 1 - (word->kind == CYAL_NOTE_OFF);
            if (!count(least, all))
                return true;
            result.action = word->kind;
            std::size_t next = 0;
            for (std::size_t place = 0; place < 3; ++place) {
                const bool wanted = place == 0 ? word->number : place == 1 ? word->value : true;
                if (!wanted || next == e.arguments.size())
                    continue;
                if (!number(next++, place))
                    return true;
                if (place == 2)
                    result.action |= runtime::channelGiven;
            }
        }
        if (port)
            sent_[*port] = true;
        statements.push_back(std::move(result));
        return true;
    }
    bool handling(const syntax::Name& at, std::uint32_t port) {
        if (handled_ == port)
            return true;
        error(Code::wrongRate, at.span,
              "no event of " + quote(processor_->ports[port].name) + " is being handled here");
        return false;
    }
    void read(const syntax::Body<syntax::Statement>& syntax, model::Body& body,
              const std::vector<syntax::Name>& arguments = {}) {
        locals_.clear();
        visible_.clear();
        writtenOut_ = 0;
        for (const auto& name : arguments) {
            if (!taken(name))
                visible_.push_back(static_cast<std::uint32_t>(locals_.size()));
            locals_.push_back({name.text, {NumberType::float64, 0}, name.span});
        }
        read(syntax.items, body.statements);
        body.locals = static_cast<std::uint32_t>(locals_.size());
        visible_.clear(); // The next element may use these names.
    }
    CYAL_APART void useless(Span span) {
        error(Code::invalidBody, span, "nothing runs after a return: this statement is useless");
    }
    // Whether the statements always end with a return.
    bool read(const std::vector<syntax::Statement>& syntax,
              std::vector<model::Statement>& statements) {
        const auto start = visible_.size();
        bool gives = false;
        for (const auto& statement : syntax) {
            if (gives) {
                useless(statement.span);
                break;
            }
            switch (statement.kind) {
            case syntax::Statement::Kind::assign:
                assign(statement, statements);
                break;
            case syntax::Statement::Kind::call:
                callAlone(*statement.value, statements);
                break;
            case syntax::Statement::Kind::branch:
                gives = branch(statement, statements);
                break;
            case syntax::Statement::Kind::give:
                give(statement, statements);
                gives = true;
                break;
            case syntax::Statement::Kind::loop:
                loop(statement, statements);
                break;
            }
        }
        visible_.resize(start); // Variables end with their block.
        return gives;
    }
    CYAL_APART void give(const syntax::Statement& syntax,
                         std::vector<model::Statement>& statements) {
        if (!function_)
            return error(Code::invalidBody, syntax.span,
                         "return gives the value of a function; there is none here");
        model::Statement result;
        result.kind = model::Statement::Kind::give;
        result.type = {function_->result, 0};
        if (auto value = build(*syntax.value, function_->result))
            result.value = adapt(std::move(value), result.type, syntax.value->span,
                                 "the result of " + quote(function_->name));
        if (result.value)
            statements.push_back(std::move(result));
    }
    // --- Loops: the number of turns is known by the compiler ---
    struct Course {
        std::uint32_t variable = 0;
        std::int32_t first = 0;
        std::int64_t step = 0;
        std::uint32_t turns = 0;
        bool writtenOut = false;
    };
    void loop(const syntax::Statement& syntax, std::vector<model::Statement>& statements) {
        const auto course = this->course(syntax);
        if (!course)
            return;
        ++loops_;
        if (course->writtenOut)
            writeOut(syntax, *course, statements);
        else
            repeat(syntax, *course, statements);
        --loops_;
        visible_.pop_back();
    }
    // Declares the variable of the loop too. Without a value, the reason is reported.
    CYAL_APART std::optional<Course> course(const syntax::Statement& syntax) {
        const auto first = fixed(*syntax.value, "the start of a loop"),
                   limit = fixed(*syntax.limit, "the end of a loop"),
                   step = syntax.step ? fixed(*syntax.step, "the step of a loop") : 1;
        if (taken(syntax.target) || !first || !limit || !step)
            return std::nullopt;
        const auto turns = this->turns(syntax, *first, *limit, *step);
        if (!turns)
            return std::nullopt;
        const Course result{size32(locals_), *first,
                            std::int64_t{*step} * (syntax.compound == Operator::subtract ? -1 : 1),
                            *turns, picks(syntax.body, syntax.target.text)};
        visible_.push_back(result.variable);
        locals_.push_back(
            {syntax.target.text, {NumberType::int32, 0}, syntax.target.span, true, {}});
        return result;
    }
    std::optional<std::uint32_t> turns(const syntax::Statement& syntax, std::int64_t first,
                                       std::int64_t limit, std::int64_t step) {
        const bool up = syntax.test == Operator::less || syntax.test == Operator::lessEqual;
        if (syntax.compound == Operator::subtract)
            step = -step;
        if (step == 0 || (step > 0) != up) {
            error(Code::outOfRange, syntax.target.span,
                  "this loop never reaches its end: " + quote(syntax.target.text) +
                      (step == 0  ? " does not move"
                       : step > 0 ? " goes up"
                                  : " goes down"));
            return std::nullopt;
        }
        if (syntax.test == Operator::less)
            --limit;
        if (syntax.test == Operator::greater)
            ++limit;
        const auto turns = (up ? limit < first : limit > first) ? 0 : (limit - first) / step + 1;
        if (turns <= maximumTurns)
            return static_cast<std::uint32_t>(turns);
        error(Code::outOfRange, syntax.target.span,
              "a loop has at most " + std::to_string(maximumTurns) + " turns, this one has " +
                  std::to_string(turns));
        return std::nullopt;
    }
    void repeat(const syntax::Statement& syntax, const Course& course,
                std::vector<model::Statement>& statements) {
        const auto place = statements.size();
        auto& result = statements.emplace_back(); // Nothing else is added to this list meanwhile.
        result.kind = model::Statement::Kind::repeat;
        result.index = course.variable;
        result.type = {NumberType::int32, 0};
        result.first = course.first;
        result.step = static_cast<std::int32_t>(static_cast<std::uint32_t>(course.step));
        result.turns = course.turns;
        const auto before = written_;
        read(syntax.body, result.body);
        if (course.turns)
            return;
        written_ = before;
        statements.resize(place);
    }
    // Each channel of a signal has a name of its own in the code: a loop on the channels becomes
    // one copy of its body for each of them.
    void writeOut(const syntax::Statement& syntax, const Course& course,
                  std::vector<model::Statement>& statements) {
        const auto before = diagnostics_.size();
        for (std::uint32_t turn = 0; turn < course.turns && !hasErrorsSince(before); ++turn) {
            if (++writtenOut_ > maximumDeclarations)
                return tooLong(syntax.target.span);
            locals_[course.variable].turn =
                static_cast<std::int32_t>(course.first + turn * course.step);
            read(syntax.body, statements);
        }
    }
    CYAL_APART void tooLong(Span span) {
        error(Code::programTooLarge, span,
              "a loop on channels is written out turn by turn, for at most " +
                  std::to_string(maximumDeclarations) + " turns in a body");
    }
    // Whether the statements choose a channel, or the limits of another loop, by this variable.
    bool picks(const std::vector<syntax::Statement>& statements, const std::string& name) const {
        return std::any_of(statements.begin(), statements.end(), [&](const auto& s) {
            const bool loops = s.kind == syntax::Statement::Kind::loop;
            return (s.place && !isArray(s.target.text) && mentions(*s.place, name)) ||
                   (loops && (mentions(*s.value, name) || mentions(*s.limit, name) ||
                              (s.step && mentions(*s.step, name)))) ||
                   (s.value && picks(*s.value, name)) || picks(s.body, name) ||
                   picks(s.otherwise, name);
        });
    }
    bool picks(const syntax::Expression& e, const std::string& name) const {
        if (e.kind == syntax::Expression::Kind::element && !isArray(e.text) &&
            mentions(*e.left, name))
            return true;
        return (e.left && picks(*e.left, name)) || (e.right && picks(*e.right, name)) ||
               std::any_of(e.arguments.begin(), e.arguments.end(),
                           [&](const auto& argument) { return picks(*argument, name); });
    }
    static bool mentions(const syntax::Expression& e, const std::string& name) {
        return ((e.kind == syntax::Expression::Kind::name ||
                 e.kind == syntax::Expression::Kind::element) &&
                e.text == name) ||
               (e.left && mentions(*e.left, name)) || (e.right && mentions(*e.right, name)) ||
               std::any_of(e.arguments.begin(), e.arguments.end(),
                           [&](const auto& argument) { return mentions(*argument, name); });
    }
    // Number of values of an array of the processor; 0 for anything else.
    std::uint32_t lengthOf(std::string_view name) const {
        if (const auto constant = find(processor_->constants, name))
            return size32(processor_->constants[*constant].values);
        const auto memory = find(processor_->memories, name);
        return memory ? processor_->memories[*memory].length : 0;
    }
    bool isArray(std::string_view name) const {
        return lengthOf(name) > 0;
    }
    CYAL_APART void callAlone(const syntax::Expression& syntax,
                              std::vector<model::Statement>& statements) {
        if (emit(syntax, statements) || delay(syntax, statements))
            return;
        auto value = call(syntax, numberOf(syntax).value_or(NumberType::float64));
        if (!value)
            return;
        auto& result = statements.emplace_back();
        result.kind = model::Statement::Kind::call;
        result.value = std::move(value);
    }
    bool branch(const syntax::Statement& syntax, std::vector<model::Statement>& statements) {
        auto& result = statements.emplace_back(); // Nothing else is added to this list meanwhile.
        result.kind = model::Statement::Kind::branch;
        result.value = condition(*syntax.value);
        const auto before = written_;
        const auto recorded = recorded_;
        const bool gives = read(syntax.body, result.body);
        const auto first = std::exchange(written_, before);
        const auto firstRecorded = std::exchange(recorded_, recorded);
        const bool both = read(syntax.otherwise, result.otherwise) && gives;
        for (std::size_t i = 0; i < written_.size(); ++i)
            written_[i] &= first[i];
        for (std::size_t i = 0; i < recorded_.size(); ++i)
            recorded_[i] = {recorded_[i].always && firstRecorded[i].always,
                            recorded_[i].maybe || firstRecorded[i].maybe};
        if (!result.value)
            statements.pop_back();
        return both;
    }
    // A plain bool.
    CYAL_APART model::ExpressionPtr condition(const syntax::Expression& syntax) {
        auto value = build(syntax, NumberType::float64);
        if (!value)
            return nullptr;
        if (value->type.number == NumberType::boolean && value->type.channels == 0)
            return value;
        error(Code::invalidType, syntax.span,
              "expected a bool, this is " + describe(value->type) +
                  "; compare it, as in value > 0.0");
        return nullptr;
    }
    bool hasErrorsSince(std::size_t start) const {
        return std::any_of(diagnostics_.begin() + static_cast<std::ptrdiff_t>(start),
                           diagnostics_.end(),
                           [](const auto& d) { return d.severity == Severity::error; });
    }
    CYAL_APART void assign(const syntax::Statement& statement,
                           std::vector<model::Statement>& statements) {
        using Target = model::Statement::Target;
        model::Statement result;
        const auto& name = statement.target;
        const auto port = find(processor_->ports, name.text);
        const auto local = findLocal(name.text);
        const auto memory = find(processor_->memories, name.text);
        bool array = false;
        if (statement.declared) {
            if (locals_.size() == maximumDeclarations)
                return error(Code::programTooLarge, name.span,
                             "a body has at most " + std::to_string(maximumDeclarations) +
                                 " variables");
            if (taken(name))
                return;
            result.type = {numberOf(statement.declared->kind), widthOf(*statement.declared)};
        } else if (local) {
            if (locals_[*local].counts)
                return error(Code::invalidTarget, name.span,
                             quote(name.text) + " counts the turns of its loop: it cannot be "
                                                "changed there");
            result.index = *local;
            result.type = locals_[*local].type;
        } else if (memory) {
            const auto& found = processor_->memories[*memory];
            if (found.object || found.delay)
                return error(Code::invalidTarget, name.span,
                             quote(name.text) + " only changes through its functions");
            array = found.length > 0;
            result.target = array ? Target::element : Target::memory;
            result.index = *memory;
            result.type = {found.type, found.channels};
        } else if (port) {
            const auto& found = processor_->ports[*port];
            if (!found.output || !isSignal(found))
                return error(Code::invalidTarget, name.span,
                             found.output ? quote(name.text) + " is a MIDI output: call one of its "
                                                               "functions, such as noteOn"
                                          : "the input " + quote(name.text) + " is read only");
            if (rate_ != Rate::sample)
                return audioOutsideSamples(name);
            result.target = Target::port;
            result.index = *port;
            result.type.channels = channelsOf(found);
        } else if (find(processor_->parameters, name.text)) {
            return error(Code::invalidTarget, name.span,
                         "the parameter " + quote(name.text) +
                             " is set by the host, not by the code");
        } else if (find(processor_->constants, name.text)) {
            return error(Code::invalidTarget, name.span,
                         quote(name.text) + " is a const; write state for a value that changes");
        } else if (find(processor_->controls, name.text)) {
            return error(Code::invalidTarget, name.span,
                         quote(name.text) + " belongs to the host: write " + name.text +
                             ".set(value)");
        } else if (find(processor_->resources, name.text)) {
            return error(Code::invalidTarget, name.span,
                         "the resource " + quote(name.text) +
                             " is given by the host, and the code only reads it");
        } else {
            return error(Code::unknownName, name.span,
                         element(name.text, Element::Kind::constant)
                             ? quote(name.text) + " is a const of the module"
                             : "no output or variable is named " + quote(name.text));
        }
        const auto whole = result.type.channels;
        if (array) {
            const auto length = processor_->memories[*memory].length;
            if (!statement.place)
                return error(Code::invalidTarget, name.span,
                             quote(name.text) + " is an array: write one of its " +
                                 std::to_string(length) + " values, as in " + name.text + "[0]");
            result.place = placeIn(*statement.place, name, length);
            if (!result.place)
                return;
            // The place is computed once, even when the value is read before it is written.
            if (statement.compound != Operator::none &&
                result.place->kind != model::Expression::Kind::constant) {
                model::Statement kept;
                kept.index = static_cast<std::uint32_t>(locals_.size());
                kept.type = {NumberType::float64, 0};
                kept.value = std::exchange(result.place, model::ExpressionPtr{});
                result.place = make(model::Expression::Kind::local, kept.type);
                result.place->index = kept.index;
                locals_.push_back({{}, kept.type, name.span});
                statements.push_back(std::move(kept));
            }
        } else if (statement.place) {
            const auto channel = this->channel(*statement.place, name, whole);
            if (!channel)
                return;
            result.channel = *channel;
            result.type.channels = 0;
        }
        const auto shown = statement.declared ? "the variable " + quote(name.text)
                           : statement.place  ? "a value of " + quote(name.text)
                                              : quote(name.text);
        auto value = statement.compound != Operator::none
                         ? compound(statement, result)
                         : build(*statement.value, result.type.number);
        if (value)
            result.value = adapt(std::move(value), result.type, statement.value->span, shown);
        if (statement.declared) {
            result.index = static_cast<std::uint32_t>(locals_.size());
            visible_.push_back(result.index);
            locals_.push_back({name.text, result.type, name.span});
        }
        if (result.target == Target::port)
            written_[result.index] |= result.channel == model::Expression::every
                                          ? allChannels(processor_->ports[*port].channels)
                                          : std::uint64_t{1} << result.channel;
        if (result.value)
            statements.push_back(std::move(result));
    }
    // A control is a plain value.
    static std::uint32_t channelsOf(const model::Port& port) {
        return port.kind == PortKind::control ? 0 : port.channels;
    }
    // --- Channels, arrays and delays ---
    // A whole number written with digits alone, below the limit. Any other text is refused.
    std::optional<std::uint32_t> whole(const syntax::Expression& syntax, std::uint32_t limit,
                                       const std::string& message) {
        std::uint32_t result = 0;
        const auto& text = syntax.text;
        const auto read = std::from_chars(text.data(), text.data() + text.size(), result);
        if (read.ec == std::errc{} && read.ptr == text.data() + text.size() && result < limit)
            return result;
        error(Code::outOfRange, syntax.span, message);
        return std::nullopt;
    }
    static bool isWhole(const syntax::Expression& e) {
        return e.kind == syntax::Expression::Kind::literal &&
               e.text.find_first_not_of("0123456789") == std::string::npos;
    }
    std::optional<std::uint32_t> channel(const syntax::Expression& syntax,
                                         const syntax::Name& owner, std::uint32_t channels) {
        if (!channels) {
            error(Code::channelMismatch, owner.span,
                  quote(owner.text) + " is a single value: it has no channels and no places");
            return std::nullopt;
        }
        const auto message = quote(owner.text) + " has " + std::to_string(channels) +
                             (channels == 1 ? " channel" : " channels") + ", counted from 0";
        if (isWhole(syntax))
            return whole(syntax, channels, message);
        const auto found = fixed(syntax, "a channel");
        if (found && (*found < 0 || *found >= static_cast<std::int64_t>(channels)))
            error(Code::outOfRange, syntax.span, message);
        else if (found)
            return static_cast<std::uint32_t>(*found);
        return std::nullopt;
    }
    // Whether one of its numbers has a point, or the result of a function that never gives an int.
    bool hasPoint(const syntax::Expression& e) const {
        using Kind = syntax::Expression::Kind;
        if (e.kind == Kind::literal)
            return e.text.find('.') != std::string::npos;
        const auto* function = e.kind == Kind::call ? called(e) : nullptr;
        return (function && function->follows == Function::Follows::reals) ||
               (e.left && hasPoint(*e.left)) || (e.right && hasPoint(*e.right)) ||
               std::any_of(e.arguments.begin(), e.arguments.end(),
                           [this](const auto& argument) { return hasPoint(*argument); });
    }
    // Place of a value in an array, as a double.
    model::ExpressionPtr placeIn(const syntax::Expression& syntax, const syntax::Name& owner,
                                 std::uint32_t length) {
        constexpr ValueType type{NumberType::float64, 0};
        const auto message = quote(owner.text) + " has " + std::to_string(length) +
                             (length == 1 ? " value" : " values") + ", counted from 0";
        const auto known = [&](double place) {
            auto result = make(model::Expression::Kind::constant, type);
            result->constant = place;
            return result;
        };
        if (isWhole(syntax)) {
            const auto found = whole(syntax, length, message);
            return found ? known(*found) : nullptr;
        }
        auto value = build(syntax, hasPoint(syntax) ? NumberType::float64 : NumberType::int32);
        if (!value)
            return nullptr;
        const auto found = fold(*value);
        if (found && value->type.number == NumberType::int32 && !(*found >= 0 && *found < length)) {
            error(Code::outOfRange, syntax.span,
                  message + "; this place is " + std::to_string(static_cast<int>(*found)));
            return nullptr;
        }
        if (!found && early()) {
            error(Code::wrongRate, syntax.span,
                  "a constant reads a place known by the compiler, as in " + owner.text + "[0]");
            return nullptr;
        }
        value = adapt(std::move(value), type, syntax.span, "a place in " + quote(owner.text));
        return value && found ? known(*found) : std::move(value);
    }
    // name[index]
    model::ExpressionPtr element(const syntax::Expression& e) {
        using Kind = model::Expression::Kind;
        const syntax::Name owner{e.text, {e.span.begin, e.span.begin + size32(e.text)}};
        const auto array = [&](std::uint32_t index, NumberType type, std::uint32_t length,
                               bool prepared) -> model::ExpressionPtr {
            auto at = placeIn(*e.left, owner, length);
            if (!at)
                return nullptr;
            auto result = make(Kind::element, {type, 0});
            result->index = index;
            result->prepared = prepared;
            result->left = std::move(at);
            return result;
        };
        if (!findLocal(e.text)) {
            if (const auto constant = find(processor_->constants, e.text))
                if (const auto& c = processor_->constants[*constant]; !c.values.empty())
                    return c.derived && rate_ == Rate::prepare
                               ? notPrepared(owner)
                               : array(*constant, c.type, size32(c.values), true);
            if (const auto memory = find(processor_->memories, e.text))
                if (const auto& m = processor_->memories[*memory]; m.length) {
                    if (early())
                        return notPrepared(owner);
                    return array(*memory, m.type, m.length, false);
                }
        }
        element_ = e.left.get();
        auto result = read(owner);
        element_ = nullptr;
        return result;
    }
    template <class T> static std::uint32_t size32(const T& items) {
        return static_cast<std::uint32_t>(items.size());
    }
    // One channel of a signal that was just named, when brackets follow the name.
    model::ExpressionPtr picked(model::ExpressionPtr signal, const syntax::Name& name) {
        const auto* wanted = std::exchange(element_, nullptr);
        if (!wanted || !signal)
            return signal;
        const auto found = channel(*wanted, name, signal->type.channels);
        if (!found)
            return nullptr;
        signal->channel = *found;
        signal->type.channels = 0;
        return signal;
    }
    // Statements about a delay. False when the call is about something else.
    bool delay(const syntax::Expression& e, std::vector<model::Statement>& statements) {
        const auto memory = e.owner ? find(processor_->memories, e.owner->text) : std::nullopt;
        if (!memory || !processor_->memories[*memory].delay)
            return false;
        const auto& name = e.called.text;
        const bool write = name == "write";
        if (!write && name != "clear") {
            error(name == "read" ? Code::invalidType : Code::unknownName, e.called.span,
                  name == "read" ? "the value read from a delay is not used"
                                 : quote(e.owner->text) + " has the functions read, write and "
                                                          "clear");
            return true;
        }
        model::Statement result;
        result.kind = write ? model::Statement::Kind::record : model::Statement::Kind::clear;
        result.index = *memory;
        result.type = {NumberType::float32, processor_->memories[*memory].channels};
        if (e.arguments.size() != std::size_t{write}) {
            error(Code::invalidArguments, e.span,
                  quote(name) + (write ? " takes one value" : " takes no argument"));
            return true;
        }
        if (write && rate_ != Rate::sample) {
            error(Code::wrongRate, e.span,
                  "a delay receives one value for each frame: write it in the sample body");
            return true;
        }
        if (write && loops_) {
            error(Code::invalidTarget, e.span,
                  quote(e.owner->text) + " receives one value for each frame, not one for each "
                                         "turn of a loop: write it after the loop");
            return true;
        }
        if (write) {
            auto value = build(*e.arguments[0], NumberType::float32);
            if (value)
                value = adapt(std::move(value), result.type, e.arguments[0]->span,
                              quote(e.owner->text));
            if (recorded_[*memory].maybe)
                error(Code::invalidTarget, e.span,
                      quote(e.owner->text) + " already has its value for this frame");
            recorded_[*memory] = {true, true};
            if (!value)
                return true;
            result.value = std::move(value);
        }
        statements.push_back(std::move(result));
        return true;
    }
    model::ExpressionPtr history(const syntax::Expression& e, std::uint32_t memory) {
        if (early())
            return notPrepared(*e.owner);
        if (e.called.text != "read") {
            const bool known = e.called.text == "write" || e.called.text == "clear";
            error(known ? Code::invalidType : Code::unknownName, e.called.span,
                  known ? quote(e.called.text) + " gives no value"
                        : quote(e.owner->text) + " has the functions read, write and clear");
            return nullptr;
        }
        if (e.arguments.size() != 1) {
            error(Code::invalidArguments, e.span,
                  "'read' takes one argument, the age of the value in frames");
            return nullptr;
        }
        const ValueType age{NumberType::float64, processor_->memories[memory].channels};
        auto value = build(*e.arguments[0], NumberType::float64);
        if (value)
            value = adapt(std::move(value), age, e.arguments[0]->span, "the age");
        if (!value)
            return nullptr;
        auto result = make(model::Expression::Kind::history, {NumberType::float32, age.channels});
        result->index = memory;
        // The value of the present frame is there once it is written.
        result->prepared = rate_ != Rate::sample || !recorded_[memory].always;
        result->left = std::move(value);
        return result;
    }
    void audioOutsideSamples(const syntax::Name& name) {
        error(Code::wrongRate, name.span,
              quote(name.text) + " is audio: it exists in a sample body only");
    }
    std::optional<std::uint32_t> findLocal(std::string_view name) const {
        for (const auto index : visible_)
            if (locals_[index].name == name)
                return index;
        return std::nullopt;
    }
    // Reports a name that already means something here.
    bool taken(const syntax::Name& name) {
        const auto report = [&](Span span, const char* note) {
            error(Code::duplicateName, name.span, quote(name.text) + " is already declared here",
                  {{span, note}});
            return true;
        };
        for (const auto& other : scope_)
            if (other.name == name.text)
                return report(other.nameSpan, "first declared here");
        if (const auto local = findLocal(name.text))
            return report(locals_[*local].span, "first declared here");
        if (const auto import = imports_.find(name.text); import != imports_.end())
            return report(import->second.span, "imported here");
        if (const auto own = declared_.find(name.text);
            own != declared_.end() && own->second.element.kind != Element::Kind::processor)
            return report(own->second.span, "declared by the module here");
        return false;
    }
    // y += e means y = y + (e).
    model::ExpressionPtr compound(const syntax::Statement& statement,
                                  const model::Statement& result) {
        const auto target = result.type;
        model::ExpressionPtr left;
        if (result.place) {
            left = make(model::Expression::Kind::element, target);
            left->index = result.index;
            left->left = make(result.place->kind, result.place->type);
            left->left->index = result.place->index;
            left->left->constant = result.place->constant;
        } else {
            element_ = statement.place.get();
            left = read(statement.target);
            element_ = nullptr;
        }
        // Into an int, only the value can be converted.
        const auto number = target.number == NumberType::int32
                                ? target.number
                                : meet(target.number, numberOf(*statement.value)).value();
        auto right = build(*statement.value, number);
        if (!left || !right)
            return nullptr;
        const auto span = statement.value->span;
        return operation(statement.compound, std::move(left), std::move(right), number, span, span,
                         span);
    }
    // --- Expressions ---
    static bool compares(Operator symbol) {
        return symbol >= Operator::less;
    }
    // Type given by the names and conversions of an expression; none for literals alone.
    std::optional<NumberType> numberOf(const syntax::Expression& e) const {
        using Kind = syntax::Expression::Kind;
        switch (e.kind) {
        case Kind::literal:
            return e.text == "true" || e.text == "false" ? std::optional(NumberType::boolean)
                                                         : std::nullopt;
        case Kind::convert:
            return numberOf(e.type.kind);
        case Kind::negate:
            return numberOf(*e.left);
        case Kind::invert:
            return NumberType::boolean;
        case Kind::binary:
            if (e.symbol == Operator::remainder)
                return common(e).value_or(NumberType::int32);
            return compares(e.symbol) ? NumberType::boolean : common(e);
        case Kind::call: {
            if (const auto memory =
                    e.owner ? find(processor_->memories, e.owner->text) : std::nullopt;
                memory && processor_->memories[*memory].delay)
                return NumberType::float32;
            if (const auto* own =
                    e.owner ? nullptr : element(e.called.text, Element::Kind::function))
                return own->index ? std::optional(module_.functions[*own->index].result)
                                  : std::nullopt;
            const auto* function = called(e);
            if (!function)
                return std::nullopt;
            return function->follows == Function::Follows::nothing ? function->result
                                                                   : followed(e, *function);
        }
        case Kind::member:
            if (const auto* value = resourceValue(e))
                return value->result;
            if (e.called.text == "length" && isArray(e.owner->text))
                return NumberType::int32;
            if (const auto port = find(processor_->ports, e.owner->text);
                port && processor_->ports[*port].kind == PortKind::note)
                if (const auto value = indexOf(noteValues, e.called.text))
                    return noteValues[*value].type;
            return e.called.text == songValues[0] || e.called.text == "connected"
                       ? NumberType::boolean
                       : NumberType::float64;
        case Kind::element:
        case Kind::name:
            if (const auto local = findLocal(e.text))
                return locals_[*local].type.number;
            if (const auto parameter = find(processor_->parameters, e.text))
                return processor_->parameters[*parameter].type;
            if (const auto memory = find(processor_->memories, e.text))
                return processor_->memories[*memory].type;
            if (const auto constant = find(processor_->constants, e.text))
                return processor_->constants[*constant].type;
            if (const auto* constant = shared(e.text))
                return constant->type;
            return find(processor_->ports, e.text) || e.text != sampleRate ? NumberType::float32
                                                                           : NumberType::float64;
        }
        return std::nullopt;
    }
    static NumberType numberOf(syntax::TypeKind kind) {
        return kind == syntax::TypeKind::float64   ? NumberType::float64
               : kind == syntax::TypeKind::boolean ? NumberType::boolean
               : kind == syntax::TypeKind::int32   ? NumberType::int32
                                                   : NumberType::float32;
    }
    // Where two types meet: a double holds any float and any int. A float does not hold any int:
    // the operation refuses it.
    static std::optional<NumberType> meet(std::optional<NumberType> a,
                                          std::optional<NumberType> b) {
        if (!a || !b)
            return a ? a : b;
        for (const auto wide : {NumberType::float64, NumberType::float32})
            if (a == wide || b == wide)
                return wide;
        return a;
    }
    std::optional<NumberType> common(const syntax::Expression& e) const {
        return meet(numberOf(*e.left), numberOf(*e.right));
    }
    // Of a function that has the type of its arguments.
    std::optional<NumberType> followed(const syntax::Expression& e,
                                       const Function& function) const {
        std::optional<NumberType> result;
        for (const auto& argument : e.arguments)
            result = meet(result, numberOf(*argument));
        return result ? std::optional(admitted(*result, function)) : std::nullopt;
    }
    static NumberType admitted(NumberType number, const Function& function) {
        return number == NumberType::boolean || (number == NumberType::int32 &&
                                                 function.follows != Function::Follows::numbers)
                   ? NumberType::float64
                   : number;
    }
    // context: type of the operand or declaration around, used by literals only.
    model::ExpressionPtr build(const syntax::Expression& e, NumberType context) {
        using Kind = syntax::Expression::Kind;
        if (context == NumberType::boolean)
            context = NumberType::float64; // A number here is an error, reported around.
        const auto number = numberOf(e).value_or(context);
        switch (e.kind) {
        case Kind::literal:
        case Kind::name:
        case Kind::member:
        case Kind::element:
            return simple(e, number);
        case Kind::negate: {
            if (e.left->kind == Kind::literal && number == NumberType::int32)
                return simple(*e.left, number, true);
            auto inside = build(*e.left, number);
            if (!inside || !calculates(*inside, e.left->span))
                return nullptr;
            auto result = make(model::Expression::Kind::negate, inside->type);
            result->left = std::move(inside);
            return result;
        }
        case Kind::invert: {
            auto inside = condition(*e.left);
            if (!inside)
                return nullptr;
            auto result = make(model::Expression::Kind::invert, inside->type);
            result->left = std::move(inside);
            return result;
        }
        case Kind::convert: {
            auto inside =
                build(*e.left, number == NumberType::int32 ? NumberType::float64 : number);
            if (!inside || !calculates(*inside, e.left->span))
                return nullptr;
            auto result = convert(std::move(inside), number);
            if (result->type.channels == 1)
                result->type.channels = 0; // A plain value, for a signal of any width.
            return result;
        }
        case Kind::binary: {
            if (e.symbol == Operator::both || e.symbol == Operator::either) {
                auto left = condition(*e.left), right = condition(*e.right);
                if (!left || !right)
                    return nullptr;
                auto result = make(e.symbol == Operator::both ? model::Expression::Kind::both
                                                              : model::Expression::Kind::either,
                                   {NumberType::boolean, 0});
                result->left = std::move(left);
                result->right = std::move(right);
                return result;
            }
            if (isChoice(*e.left) || isChoice(*e.right))
                return choice(e);
            // Numbers alone, without a point, are compared as int.
            const bool whole =
                e.symbol == Operator::remainder || (compares(e.symbol) && !hasPoint(e));
            const auto shared = common(e).value_or(whole ? NumberType::int32 : context);
            auto left = build(*e.left, shared), right = build(*e.right, shared);
            if (!left || !right)
                return nullptr;
            return compares(e.symbol) ? comparison(e, std::move(left), std::move(right), shared)
                                      : operation(e.symbol, std::move(left), std::move(right),
                                                  number, e.span, e.left->span, e.right->span);
        }
        case Kind::call: {
            auto result = call(e, number);
            if (result && result->kind == model::Expression::Kind::call &&
                !primitives::functions()[result->index].result)
                return withoutValue(e);
            return result;
        }
        }
        return nullptr;
    }
    // What holds no other expression, except the place of an element.
    CYAL_APART model::ExpressionPtr simple(const syntax::Expression& e, NumberType number,
                                           bool negative = false) {
        using Kind = syntax::Expression::Kind;
        if (e.kind == Kind::name)
            return read({e.text, e.span});
        if (e.kind == Kind::member)
            return member(e);
        if (e.kind == Kind::element)
            return element(e);
        auto result = make(model::Expression::Kind::constant, {number, 0});
        return literal(e.text, e.span, number, result->constant, negative) ? std::move(result)
                                                                           : nullptr;
    }
    CYAL_APART std::nullptr_t withoutValue(const syntax::Expression& e) {
        error(Code::invalidType, e.span, quote(e.called.text) + " gives no value");
        return nullptr;
    }
    // --- Choices: a parameter, or the quality asked by the host ---
    struct Choices {
        std::vector<ChoiceDescription> all;
        std::optional<std::uint32_t> parameter; // Otherwise the quality.
    };
    std::optional<Choices> choicesOf(std::string_view name) const {
        if (findLocal(name))
            return std::nullopt;
        if (const auto parameter = find(processor_->parameters, name)) {
            const auto& choices = processor_->parameters[*parameter].choices;
            return choices.empty() ? std::nullopt : std::optional(Choices{choices, parameter});
        }
        if (name != "quality" || find(processor_->ports, name) ||
            find(processor_->resources, name) || find(processor_->memories, name) ||
            find(processor_->constants, name))
            return std::nullopt;
        Choices result;
        for (const auto quality : qualities)
            result.all.push_back({std::string(quality), {}});
        return result;
    }
    std::optional<Choices> choicesOf(const syntax::Expression& e) const {
        return e.kind == syntax::Expression::Kind::name ? choicesOf(e.text) : std::nullopt;
    }
    CYAL_APART bool isChoice(const syntax::Expression& e) const {
        return choicesOf(e).has_value();
    }
    std::nullptr_t onlyCompared(const std::string& name, const Choices& choices, Span span) {
        error(Code::invalidType, span,
              quote(name) + " is a choice: compare it with one of its own, as in " + name +
                  " == " + name + '.' + choices.all[0].name);
        return nullptr;
    }
    // name == name.choice, in any order.
    CYAL_APART model::ExpressionPtr choice(const syntax::Expression& e) {
        using Kind = model::Expression::Kind;
        const bool first = choicesOf(*e.left).has_value();
        const auto &variable = first ? *e.left : *e.right, &value = first ? *e.right : *e.left;
        const auto choices = *choicesOf(variable);
        if ((e.symbol != Operator::equal && e.symbol != Operator::notEqual) ||
            value.kind != syntax::Expression::Kind::member || value.owner->text != variable.text)
            return onlyCompared(variable.text, choices, e.span);
        const auto place = find(choices.all, value.called.text);
        if (!place) {
            error(Code::unknownName, value.called.span,
                  quote(variable.text) + " has no choice named " + quote(value.called.text));
            return nullptr;
        }
        if (choices.parameter && rate_ == Rate::prepare)
            return notPrepared({variable.text, variable.span});
        constexpr ValueType number{NumberType::float64, 0}, boolean{NumberType::boolean, 0};
        auto result = make(Kind::equal, boolean);
        result->left = make(choices.parameter ? Kind::parameter : Kind::quality, number);
        result->left->index = choices.parameter.value_or(0);
        result->right = make(Kind::constant, number);
        result->right->constant = *place;
        if (e.symbol == Operator::equal)
            return result;
        auto inverted = make(Kind::invert, boolean);
        inverted->left = std::move(result);
        return inverted;
    }
    model::ExpressionPtr member(const syntax::Expression& e) {
        if (const auto length = lengthOf(e.owner->text);
            length && !findLocal(e.owner->text) && e.called.text == "length") {
            if (early() && find(processor_->memories, e.owner->text))
                return notPrepared(*e.owner);
            auto result = make(model::Expression::Kind::constant, {NumberType::int32, 0});
            result->constant = length;
            return result;
        }
        if (const auto choices = choicesOf(e.owner->text))
            return onlyCompared(e.owner->text, *choices, e.span);
        if (find(processor_->resources, e.owner->text) && !findLocal(e.owner->text))
            return aboutResource(e);
        const auto port = find(processor_->ports, e.owner->text);
        if (port && processor_->ports[*port].kind == PortKind::audio && !findLocal(e.owner->text)) {
            const auto& found = processor_->ports[*port];
            if (e.called.text != "connected" || !found.optional) {
                error(e.called.text == "connected" ? Code::invalidType : Code::unknownName,
                      e.called.span,
                      e.called.text == "connected"
                          ? "only an optional input can miss its cable: write in optional"
                          : "an optional audio input has the value connected, and a channel is "
                            "written " +
                                found.name + "[0]");
                return nullptr;
            }
            if (early())
                return notPrepared(*e.owner);
            auto result = make(model::Expression::Kind::connected, {NumberType::boolean, 0});
            result->index = *port;
            return result;
        }
        if (port && processor_->ports[*port].kind == PortKind::note)
            return noteValue(e);
        if (!port || processor_->ports[*port].kind != PortKind::transport) {
            error(Code::unknownName, e.owner->span,
                  "no transport input is named " + quote(e.owner->text) +
                      "; a function is called with parentheses");
            return nullptr;
        }
        const auto value = indexOf(songValues, e.called.text);
        if (!value) {
            error(Code::unknownName, e.called.span,
                  "a song has the values playing, tempo, beat, barStart and beatsPerBar");
            return nullptr;
        }
        if (early())
            return notPrepared(*e.owner);
        auto result = make(model::Expression::Kind::transport, {*numberOf(e), 0});
        result->index = *value;
        return result;
    }
    // What reads a resource and has this name, among the functions or the values.
    const Function* resourceFunction(const syntax::Expression& e, Function::Kind kind) const {
        const auto resource = find(processor_->resources, e.owner->text);
        if (!resource || findLocal(e.owner->text))
            return nullptr;
        const auto own = static_cast<std::uint32_t>(processor_->resources[*resource].kind);
        for (const auto& function : primitives::functions())
            if (function.kind == kind && function.name == e.called.text &&
                (function.kinds >> own & 1) != 0)
                return &function;
        return nullptr;
    }
    const Function* resourceValue(const syntax::Expression& e) const {
        return resourceFunction(e, Function::Kind::value);
    }
    CYAL_APART model::ExpressionPtr aboutResource(const syntax::Expression& e) {
        const auto* value = resourceValue(e);
        if (!value)
            return nothingNamed(e);
        if (early())
            return notPrepared(*e.owner);
        return arguments(e, *value, NumberType::float64);
    }
    // Of a resource: tells what this kind has.
    CYAL_APART std::nullptr_t nothingNamed(const syntax::Expression& e) {
        const auto kind = processor_->resources[*find(processor_->resources, e.owner->text)].kind;
        std::string values, functions;
        for (const auto& function : primitives::functions())
            if (function.kinds >> static_cast<std::uint32_t>(kind) & 1) {
                auto& list = function.kind == Function::Kind::value ? values : functions;
                list += (list.empty() ? "" : ", ") + std::string(function.name);
                if (function.kind == Function::Kind::reading)
                    list += "(...)";
            }
        error(Code::unknownName, e.called.span,
              quoteKind(kind) + " has nothing named " + quote(e.called.text) + "; it has " +
                  (functions.empty() ? "" : functions + ", ") + values);
        return nullptr;
    }
    CYAL_APART model::ExpressionPtr noteValue(const syntax::Expression& e) {
        const auto value = indexOf(noteValues, e.called.text);
        if (!value) {
            std::string known;
            for (const auto& one : noteValues)
                known += (known.empty() ? "" : ", ") + std::string(one.name);
            error(Code::unknownName, e.called.span, "a note has the values " + known);
            return nullptr;
        }
        // The other ones change with the events only.
        if (rate_ == Rate::prepare || (early() && *value == runtime::noteHeld))
            return notPrepared(*e.owner);
        auto result = make(model::Expression::Kind::note, {noteValues[*value].type, 0});
        result->index = *value;
        return result;
    }
    CYAL_APART bool calculates(const model::Expression& value, Span span) {
        if (value.type.number != NumberType::boolean)
            return true;
        error(Code::invalidType, span, "a bool cannot be used as a number");
        return false;
    }
    // Whether an operand reaches the type of its operation without a loss.
    bool reaches(const model::Expression& value, NumberType number, Span span) {
        const auto own = value.type.number;
        if (own == number || number == NumberType::float64)
            return true;
        error(Code::integerMix, span,
              own == NumberType::int32
                  ? "a float does not hold every int: the conversion must be written"
                  : "expected an int, this value is a " + describe(own),
              {}, describe(number) + "(...)", wrapped(span, number));
        return false;
    }
    CYAL_APART model::ExpressionPtr comparison(const syntax::Expression& e,
                                               model::ExpressionPtr left,
                                               model::ExpressionPtr right, NumberType number) {
        using Kind = model::Expression::Kind;
        const bool equality = e.symbol == Operator::equal || e.symbol == Operator::notEqual;
        const bool bools =
            left->type.number == NumberType::boolean && right->type.number == NumberType::boolean;
        if (!(equality && bools) &&
            (!calculates(*left, e.left->span) || !calculates(*right, e.right->span) ||
             !reaches(*left, number, e.left->span) || !reaches(*right, number, e.right->span)))
            return nullptr;
        if (left->type.channels > 1 || right->type.channels > 1) {
            error(Code::channelMismatch, e.span,
                  "a comparison works on one value, not on several channels");
            return nullptr;
        }
        // a > b is b < a, also when one of them is NaN; a != b is the contrary of a == b.
        if (e.symbol == Operator::greater || e.symbol == Operator::greaterEqual)
            std::swap(left, right);
        auto result =
            make(equality                                                      ? Kind::equal
                 : e.symbol == Operator::less || e.symbol == Operator::greater ? Kind::less
                                                                               : Kind::lessEqual,
                 {NumberType::boolean, 0});
        result->left = convert(std::move(left), number);
        result->right = convert(std::move(right), number);
        if (e.symbol != Operator::notEqual)
            return result;
        auto inverted = make(Kind::invert, {NumberType::boolean, 0});
        inverted->left = std::move(result);
        return inverted;
    }
    // --- Calls ---
    // Null, without a report, when the name leads nowhere.
    const Function* called(const syntax::Expression& e) const {
        auto kind = Function::Kind::function;
        std::optional<std::uint32_t> owner;
        if (e.owner) {
            const auto memory = find(processor_->memories, e.owner->text);
            if (!memory && find(processor_->resources, e.owner->text))
                return resourceFunction(e, Function::Kind::reading);
            kind = memory ? Function::Kind::method : Function::Kind::maker;
            owner = memory ? processor_->memories[*memory].object : importedType(e.owner->text);
            if (!owner)
                return nullptr;
        } else if (!imports_.contains(e.called.text)) {
            return nullptr;
        }
        for (const auto& function : primitives::functions())
            if (function.kind == kind && function.name == e.called.text &&
                (!owner || function.owner == *owner))
                return &function;
        return nullptr;
    }
    // number: type of a function that has the one of its arguments.
    model::ExpressionPtr call(const syntax::Expression& e, NumberType number) {
        if (const auto memory = e.owner ? find(processor_->memories, e.owner->text) : std::nullopt;
            memory && processor_->memories[*memory].delay)
            return history(e, *memory);
        if (const auto* own = e.owner ? nullptr : element(e.called.text, Element::Kind::function))
            return own->index ? apply(e, *own->index) : nullptr; // Already reported.
        const auto* function = called(e);
        if (!function || function->kind == Function::Kind::maker)
            return notCalled(e, function);
        if ((function->kind == Function::Kind::method || function->reads()) && early())
            return notPrepared(*e.owner);
        return arguments(e, *function, number);
    }
    CYAL_APART std::nullptr_t notCalled(const syntax::Expression& e, const Function* maker) {
        if (maker) {
            error(Code::wrongRate, e.span,
                  "these settings are computed when the host prepares: write a const");
            return nullptr;
        }
        const auto memory = e.owner ? find(processor_->memories, e.owner->text) : std::nullopt;
        if (!e.owner)
            unknown(e.called, "no function is named " + quote(e.called.text) +
                                  ", in this module or among its imports");
        else if (find(processor_->ports, e.owner->text) ||
                 find(processor_->controls, e.owner->text))
            return withoutValue(e);
        else if (find(processor_->resources, e.owner->text))
            return nothingNamed(e);
        else if (importedType(e.owner->text) || (memory && processor_->memories[*memory].object))
            error(Code::unknownName, e.called.span,
                  quote(e.owner->text) + " has no function named " + quote(e.called.text));
        else
            unknown(*e.owner,
                    "no state or imported type with functions is named " + quote(e.owner->text));
        return nullptr;
    }
    // A function of the module, for each channel of the signals it receives.
    model::ExpressionPtr apply(const syntax::Expression& e, std::uint32_t index) {
        const auto& function = module_.functions[index];
        auto result = make(model::Expression::Kind::apply, {function.result, 0});
        result->index = index;
        std::vector<primitives::Argument> expected;
        for (const auto type : function.arguments)
            expected.push_back({std::nullopt, type});
        return receive(e, std::move(result), expected, nullptr);
    }
    // The value of a const of an imported type.
    model::ExpressionPtr make(const syntax::Expression& e, std::uint32_t type) {
        const auto* function = e.kind == syntax::Expression::Kind::call ? called(e) : nullptr;
        if (function && function->kind == Function::Kind::maker && function->owner == type)
            return arguments(e, *function, NumberType::float64);
        std::string known;
        for (const auto& f : primitives::functions())
            if (f.kind == Function::Kind::maker && f.owner == type)
                known += (known.empty() ? "" : ", ") + std::string(primitives::types()[type].name) +
                         '.' + std::string(f.name) + "(...)";
        error(Code::invalidType, e.span, "expected " + known);
        return nullptr;
    }
    CYAL_APART std::nullptr_t notPrepared(const syntax::Name& name) {
        const auto constant = find(processor_->constants, name.text);
        const auto port = find(processor_->ports, name.text);
        const bool changes = find(processor_->parameters, name.text) ||
                             (port && processor_->ports[*port].kind == PortKind::note) ||
                             (constant && processor_->constants[*constant].derived);
        error(Code::wrongRate, name.span,
              quote(name.text) +
                  (find(processor_->resources, name.text)
                       ? " may be replaced while the program runs: read it in sample or in an event"
                   : rate_ == Rate::derived
                       ? " belongs to the signal; a derived value uses numbers, sampleRate, "
                         "constants, parameters and the values of a note, except held"
                   : changes ? " changes while the program runs: write derived instead of const"
                             : " has no value yet when the host prepares; a const uses numbers, "
                               "sampleRate and earlier constants"));
        return nullptr;
    }
    model::ExpressionPtr arguments(const syntax::Expression& e, const Function& function,
                                   NumberType number) {
        auto expected = function.arguments;
        auto type = function.result.value_or(NumberType::float64);
        if (function.follows != Function::Follows::nothing) {
            type = admitted(number, function);
            for (auto& argument : expected)
                argument.number = type;
        }
        auto result = make(model::Expression::Kind::call, {type, 0});
        result->index = static_cast<std::uint32_t>(&function - primitives::functions().data());
        if (function.kind == Function::Kind::method)
            result->object = *find(processor_->memories, e.owner->text);
        else if (function.reads())
            result->object = *find(processor_->resources, e.owner->text);
        return receive(e, std::move(result), expected, &function);
    }
    // Fits the arguments of a call to what it expects. function: null for one of the module.
    model::ExpressionPtr receive(const syntax::Expression& e, model::ExpressionPtr result,
                                 const std::vector<primitives::Argument>& all,
                                 const Function* function) {
        if (e.arguments.size() != all.size())
            return wrongCount(e, all.size());
        result->arguments.resize(all.size());
        for (std::size_t i = 0; i < all.size(); ++i) {
            auto& argument = result->arguments[i];
            if (all[i].object) {
                if (!prepared(*e.arguments[i], *all[i].object, argument.constant))
                    return nullptr;
                continue;
            }
            argument.number = build(*e.arguments[i], all[i].number);
            if (!argument.number)
                return nullptr;
        }
        return fit(e, std::move(result), all, function);
    }
    CYAL_APART std::nullptr_t wrongCount(const syntax::Expression& e, std::size_t expected) {
        error(Code::invalidArguments, e.span,
              quote(e.called.text) + " takes " + std::to_string(expected) +
                  (expected == 1 ? " argument, " : " arguments, ") +
                  std::to_string(e.arguments.size()) + " given");
        return nullptr;
    }
    // A const of an imported type, given by its name.
    CYAL_APART bool prepared(const syntax::Expression& given, std::uint32_t type,
                             std::uint32_t& index) {
        const auto constant = given.kind == syntax::Expression::Kind::name
                                  ? find(processor_->constants, given.text)
                                  : std::nullopt;
        if (constant && processor_->constants[*constant].object == type) {
            index = *constant;
            return true;
        }
        error(Code::invalidArguments, given.span,
              "expected a const of type " + std::string(primitives::types()[type].name));
        return false;
    }
    // The same function for each channel of the signals it receives, with its own memory.
    CYAL_APART model::ExpressionPtr fit(const syntax::Expression& e, model::ExpressionPtr result,
                                        const std::vector<primitives::Argument>& all,
                                        const Function* function) {
        std::uint32_t channels = 0;
        bool receives = false;
        for (const auto& argument : result->arguments)
            if (argument.number) {
                receives = true;
                if (const auto own = argument.number->type.channels; own > 1)
                    channels = std::max(channels, own);
            }
        if (const auto own = function ? resourceOf(*function, result->object) : std::nullopt) {
            channels = function->channel ? processor_->resources[*own].channels : 0;
        } else if (function && function->kind == Function::Kind::method &&
                   (receives || function->result)) {
            auto& memory = processor_->memories[result->object];
            auto& width = widths_[result->object];
            if (!receives)
                channels = width.value_or(0);
            if (width.value_or(channels) != channels) {
                const auto shown = [](std::uint32_t count) {
                    return count ? std::to_string(count) + " channels" : std::string("one value");
                };
                error(Code::channelMismatch, e.span,
                      quote(memory.name) + " already follows " + shown(*width) + ", not " +
                          shown(channels) + "; declare another state");
                return nullptr;
            }
            width = channels;
            memory.channels = channels;
        }
        result->type.channels = channels;
        for (std::size_t i = 0; i < all.size(); ++i) {
            auto& number = result->arguments[i].number;
            if (!number)
                continue;
            number = adapt(std::move(number), {all[i].number, channels}, e.arguments[i]->span,
                           "argument " + std::to_string(i + 1) + " of " + quote(e.called.text));
            if (!number)
                return nullptr;
        }
        return result;
    }
    // What a function reads: its object, or the one of its player.
    std::optional<std::uint32_t> resourceOf(const Function& function, std::uint32_t object) const {
        return function.reads()                          ? std::optional(object)
               : function.kind == Function::Kind::method ? processor_->memories[object].resource
                                                         : std::nullopt;
    }
    static model::ExpressionPtr make(model::Expression::Kind kind, ValueType type) {
        auto result = std::make_unique<model::Expression>();
        result->kind = kind;
        result->type = type;
        return result;
    }
    static model::ExpressionPtr convert(model::ExpressionPtr value, NumberType number) {
        if (value->type.number == number)
            return value;
        auto result = make(model::Expression::Kind::convert, {number, value->type.channels});
        result->left = std::move(value);
        return result;
    }
    static constexpr std::string_view sampleRate = "sampleRate";
    model::ExpressionPtr read(const syntax::Name& name) {
        using Kind = model::Expression::Kind;
        const auto value = [](Kind kind, ValueType type, std::uint32_t index) {
            auto result = make(kind, type);
            result->index = index;
            return result;
        };
        const auto number = [](NumberType type, double known) {
            auto result = make(Kind::constant, {type, 0});
            result->constant = known;
            return result;
        };
        const auto object = [&] {
            error(Code::invalidType, name.span,
                  quote(name.text) + " is not a number; call one of its functions");
            return nullptr;
        };
        const auto array = [&] {
            error(Code::invalidType, name.span,
                  quote(name.text) + " is an array: read one of its values, as in " + name.text +
                      "[0]");
            return nullptr;
        };
        if (const auto local = findLocal(name.text))
            return picked(locals_[*local].turn ? number(NumberType::int32, *locals_[*local].turn)
                                               : value(Kind::local, locals_[*local].type, *local),
                          name);
        if (const auto* own = element(name.text, Element::Kind::constant)) {
            if (own->index)
                return picked(number(shared(name.text)->type, shared(name.text)->value), name);
            error(Code::wrongRate, name.span,
                  quote(name.text) + " has no value here: a const of the module uses the earlier "
                                     "ones");
            return nullptr;
        }
        if (const auto constant = find(processor_->constants, name.text)) {
            const auto& found = processor_->constants[*constant];
            if (found.derived && rate_ == Rate::prepare)
                return notPrepared(name);
            if (found.object || !found.values.empty())
                return found.object ? object() : array();
            return picked(value(Kind::prepared, {found.type, 0}, *constant), name);
        }
        const auto parameter = find(processor_->parameters, name.text);
        const auto memory = find(processor_->memories, name.text);
        const auto port = find(processor_->ports, name.text);
        if ((parameter && rate_ == Rate::prepare) || ((memory || port) && early()))
            return notPrepared(name);
        if (parameter) {
            if (const auto choices = choicesOf(name.text))
                return onlyCompared(name.text, *choices, name.span);
            return picked(
                value(Kind::parameter, {processor_->parameters[*parameter].type, 0}, *parameter),
                name);
        }
        if (memory) {
            const auto& found = processor_->memories[*memory];
            if (found.object || found.delay)
                return object();
            if (found.length)
                return array();
            return picked(value(Kind::memory, {found.type, found.channels}, *memory), name);
        }
        if (find(processor_->resources, name.text))
            return object();
        if (find(processor_->controls, name.text)) {
            error(Code::invalidType, name.span,
                  quote(name.text) + " belongs to the host: event " + name.text +
                      ".changed(value) { } tells its value");
            return nullptr;
        }
        if (!port) {
            if (name.text == sampleRate)
                return picked(value(Kind::sampleRate, {NumberType::float64, 0}, 0), name);
            if (const auto choices = choicesOf(name.text))
                return onlyCompared(name.text, *choices, name.span);
            error(Code::unknownName, name.span,
                  function_ ? "no argument or variable is named " + quote(name.text) +
                                  "; a function only sees those, the const of its module and "
                                  "sampleRate"
                            : "no input, parameter or variable is named " + quote(name.text));
            return nullptr;
        }
        const auto& found = processor_->ports[*port];
        if (found.kind == PortKind::midi) {
            error(Code::invalidType, name.span,
                  quote(name.text) + " carries MIDI events, not a number");
            return nullptr;
        }
        if (found.kind == PortKind::note) {
            error(Code::invalidType, name.span,
                  quote(name.text) + " is not a number; read " + name.text + ".pitch, " +
                      name.text + ".velocity or " + name.text + ".pressure");
            return nullptr;
        }
        if (found.kind == PortKind::transport) {
            error(Code::invalidType, name.span,
                  quote(name.text) + " is not a number; read " + name.text + ".beat, " + name.text +
                      ".tempo or " + name.text + ".playing");
            return nullptr;
        }
        if (rate_ != Rate::sample) {
            audioOutsideSamples(name);
            return nullptr;
        }
        auto result =
            picked(value(Kind::port, {NumberType::float32, channelsOf(found)}, *port), name);
        if (!result)
            return nullptr;
        const auto wanted = result->channel == model::Expression::every
                                ? allChannels(found.channels)
                                : std::uint64_t{1} << result->channel;
        if (found.output && (written_[*port] & wanted) != wanted) {
            error(Code::outputNotWritten, name.span,
                  "the output " + quote(name.text) + " is read before it is written");
            return nullptr;
        }
        return result;
    }
    CYAL_APART model::ExpressionPtr operation(Operator symbol, model::ExpressionPtr left,
                                              model::ExpressionPtr right, NumberType number,
                                              Span span, Span first, Span second) {
        using Kind = model::Expression::Kind;
        if (!calculates(*left, span) || !calculates(*right, span) ||
            !reaches(*left, number, first) || !reaches(*right, number, second))
            return nullptr;
        if (symbol == Operator::remainder && number != NumberType::int32) {
            error(Code::invalidType, span,
                  "'%' gives the remainder of two int; for other numbers, write "
                  "x - y * floor(x / y)");
            return nullptr;
        }
        const auto a = left->type.channels, b = right->type.channels;
        if (a && b && a != b) {
            error(Code::channelMismatch, span,
                  "signals of " + std::to_string(a) + " and " + std::to_string(b) +
                      " channels cannot be combined without an explicit conversion");
            return nullptr;
        }
        auto result = make(symbol == Operator::add        ? Kind::add
                           : symbol == Operator::subtract ? Kind::subtract
                           : symbol == Operator::multiply ? Kind::multiply
                           : symbol == Operator::divide   ? Kind::divide
                                                          : Kind::remainder,
                           {number, std::max(a, b)});
        result->left = convert(std::move(left), number);
        result->right = convert(std::move(right), number);
        return result;
    }
    // Fits a value to its target, or explains why it does not fit.
    model::ExpressionPtr adapt(model::ExpressionPtr value, ValueType target, Span span,
                               const std::string& name) {
        const auto channels = value->type.channels;
        const bool fits =
            channels == target.channels || channels == 0 || (channels == 1 && target.channels == 0);
        if (!fits) {
            error(Code::channelMismatch, span,
                  name + " expects " + describe(target) + ", this value is " +
                      describe(value->type));
            return nullptr;
        }
        if ((value->type.number == NumberType::boolean) != (target.number == NumberType::boolean)) {
            error(Code::invalidType, span,
                  name + " expects " + describe(target) + ", this value is " +
                      describe(value->type));
            return nullptr;
        }
        if (value->type.number == NumberType::float64 && target.number == NumberType::float32) {
            error(
                Code::precisionLoss, span,
                name +
                    " is a float and this value is a double; the loss of precision must be written",
                {}, "float(...)", wrapped(span, NumberType::float32));
            return nullptr;
        }
        if (value->type.number != target.number && target.number != NumberType::float64) {
            error(Code::integerMix, span,
                  name + " expects " + describe(target) + ", this value is " +
                      describe(value->type) + "; the conversion must be written",
                  {}, describe(target.number) + "(...)", wrapped(span, target.number));
            return nullptr;
        }
        return convert(std::move(value), target.number);
    }
    // --- Graph bodies ---
    struct End {
        enum class Kind : std::uint8_t { port, parameter, resource } kind = Kind::port;
        std::optional<std::uint32_t> node;
        std::uint32_t index = 0;
        const model::Port* port = nullptr;
        const model::Parameter* parameter = nullptr;
        const model::Resource* resource = nullptr;
        std::uint32_t file = 0;
        [[nodiscard]] Span declared() const noexcept {
            return port ? port->span : parameter ? parameter->span : resource->span;
        }
    };
    static std::string text(const syntax::Endpoint& e) {
        return e.node ? e.node->text + '.' + e.port.text : e.port.text;
    }
    std::optional<End> resolve(const syntax::Endpoint& e) {
        End end;
        const auto* owner = processor_;
        if (e.node) {
            end.node = find(processor_->nodes, e.node->text);
            if (!end.node) {
                error(Code::unknownName, e.node->span, "no node is named " + quote(e.node->text));
                return std::nullopt;
            }
            owner = typeOf(*end.node);
            if (!owner)
                return std::nullopt;
        }
        end.file = owner->file;
        if (const auto port = find(owner->ports, e.port.text)) {
            end.index = *port;
            end.port = &owner->ports[*port];
            return end;
        }
        if (const auto parameter = find(owner->parameters, e.port.text)) {
            end.kind = End::Kind::parameter;
            end.index = *parameter;
            end.parameter = &owner->parameters[*parameter];
            return end;
        }
        if (const auto resource = find(owner->resources, e.port.text)) {
            end.kind = End::Kind::resource;
            end.index = *resource;
            end.resource = &owner->resources[*resource];
            return end;
        }
        if (!e.node && find(processor_->nodes, e.port.text))
            error(Code::unknownName, e.port.span,
                  "name a port of the node " + quote(e.port.text) + ", as in " + e.port.text +
                      ".port");
        else
            error(Code::unknownName, e.port.span,
                  (e.node ? quote(owner->name) + " has" : std::string("there is")) +
                      " no port, parameter or resource named " + quote(e.port.text));
        return std::nullopt;
    }
    // A cable goes from an input of this processor, or an output of a node, to the reverse.
    bool rightWay(const End& end, const syntax::Endpoint& syntax, bool source) {
        bool valid = false;
        if (end.kind == End::Kind::port)
            valid = source ? end.port->output == end.node.has_value()
                           : end.port->output != end.node.has_value();
        else
            valid = !source                            ? end.node.has_value()
                    : end.kind == End::Kind::parameter ? !end.node && !end.parameter->published
                                                       : !end.node && !end.resource->published;
        if (!valid)
            error(Code::wrongDirection, syntax.span,
                  quote(text(syntax)) + (source ? " cannot be the start of a cable"
                                                : " cannot be the end of a cable"));
        return valid;
    }
    static std::string describeEnd(const End& end) {
        if (end.kind == End::Kind::resource)
            return quoteKind(end.resource->kind) + " resource";
        return end.kind == End::Kind::parameter ? describe(end.parameter->type) + " parameter"
                                                : describe(end.port->kind, end.port->channels) +
                                                      (end.port->output ? " output" : " input");
    }
    void graph(const syntax::Body<syntax::Connection>& body) {
        auto& p = *processor_;
        p.outputs.resize(p.ports.size());
        for (std::uint32_t i = 0; i < p.nodes.size(); ++i) {
            const auto* type = typeOf(i);
            p.inputs.push_back(
                {std::vector<model::Source>(type ? type->ports.size() : 0),
                 std::vector<std::optional<std::uint32_t>>(type ? type->parameters.size() : 0),
                 std::vector<std::optional<std::uint32_t>>(type ? type->resources.size() : 0)});
        }
        const auto before = diagnostics_.size();
        for (const auto& connection : body.items)
            connect(connection);
        order();
        if (hasErrorsSince(before))
            return; // The missing cable may be one of the wrong ones.
        for (std::size_t i = 0; i < p.ports.size(); ++i)
            if (p.ports[i].output && p.outputs[i].kind == model::Source::Kind::none)
                warning(Code::unconnected, p.ports[i].span,
                        "nothing feeds the output " + quote(p.ports[i].name));
        for (std::uint32_t n = 0; n < p.nodes.size(); ++n)
            if (const auto* type = typeOf(n))
                for (std::uint32_t i = 0; i < type->resources.size(); ++i)
                    if (!p.inputs[n].resources[i] && !publication(n, i))
                        missing(n, type->resources[i]);
        for (std::uint32_t n = 0; n < p.nodes.size(); ++n)
            if (const auto* type = typeOf(n))
                for (std::size_t i = 0; i < type->ports.size(); ++i)
                    if (!type->ports[i].output && !type->ports[i].optional &&
                        p.inputs[n].ports[i].kind == model::Source::Kind::none)
                        warning(Code::unconnected, p.nodes[n].span,
                                "nothing feeds " +
                                    quote(p.nodes[n].name + '.' + type->ports[i].name));
    }
    // The one that stands for the resource of a node, if any.
    const model::Resource* publication(std::uint32_t node, std::uint32_t index) const {
        for (const auto& own : processor_->resources)
            if (own.published && own.node == node && own.resource == index)
                return &own;
        return nullptr;
    }
    // The host cannot give a content that the entry does not show.
    void missing(std::uint32_t node, const model::Resource& resource) {
        const auto& own = processor_->nodes[node];
        const auto path = own.name + '.' + resource.name;
        const bool used = std::any_of(scope_.begin(), scope_.end(), [&](const auto& other) {
            return other.name == resource.name || other.id == resource.name;
        });
        const auto name = used ? own.name + '_' + resource.name : resource.name;
        const auto text = "publish " + path + " as " + name + ' ' + identifier(name) + ';';
        error(Code::unconnected, own.span,
              "nothing gives " + quote(path) + ": publish it, or give it a resource with a cable",
              {}, text, {{{own.statement.end, own.statement.end}, ' ' + text}});
    }
    void connect(const syntax::Connection& syntax) {
        const auto from = resolve(syntax.from), to = resolve(syntax.to);
        if (!from || !to)
            return;
        const bool forward = rightWay(*from, syntax.from, true);
        if (!rightWay(*to, syntax.to, false) || !forward)
            return;
        const Span declaredAt = from->declared();
        if (from->port && from->port->kind == PortKind::control && to->parameter)
            return error(Code::notSupported, syntax.to.span,
                         "a modulation inside a graph is not supported by this version; give " +
                             quote(text(syntax.from)) + " to an output of this processor");
        if (from->port && to->port && from->port->kind == PortKind::control &&
            to->port->kind == PortKind::control && from->port->bipolar != to->port->bipolar)
            return error(Code::incompatibleConnection, syntax.to.span,
                         "one of these controls is unipolar and the other one is bipolar",
                         {{declaredAt, quote(text(syntax.from)) + " declared here", from->file}});
        const bool plays =
            to->port && to->port->kind == PortKind::note && typeOf(*to->node)->role == Role::voice;
        if (plays && from->port && from->port->kind == PortKind::note)
            return error(Code::incompatibleConnection, syntax.to.span,
                         "a note is for one voice; the copies of " + quote(text(syntax.to)) +
                             " share the events of a MIDI input");
        if (from->port && from->port->kind == PortKind::midi && to->port &&
            to->port->kind == PortKind::note && !plays)
            return error(Code::incompatibleConnection, syntax.to.span,
                         quote(text(syntax.to)) + " receives the note of a voice, not the events "
                                                  "of a MIDI port");
        if (from->kind != to->kind || (from->port && from->port->kind != to->port->kind &&
                                       !(plays && from->port->kind == PortKind::midi)))
            return error(Code::incompatibleConnection, syntax.to.span,
                         describeEnd(*from) + ' ' + quote(text(syntax.from)) + " cannot feed " +
                             describeEnd(*to) + ' ' + quote(text(syntax.to)),
                         {{declaredAt, quote(text(syntax.from)) + " declared here", from->file}});
        if (from->kind == End::Kind::parameter)
            return wire(*from, *to, syntax);
        if (from->kind == End::Kind::resource)
            return supply(*from, *to, syntax);
        if (from->port->channels != to->port->channels)
            return error(Code::channelMismatch, syntax.to.span,
                         describeEnd(*from) + ' ' + quote(text(syntax.from)) + " cannot feed " +
                             describeEnd(*to) + ' ' + quote(text(syntax.to)) +
                             " without an explicit conversion",
                         {{declaredAt, quote(text(syntax.from)) + " declared here", from->file}});
        if (from->node && to->node && from->port->kind == PortKind::midi)
            return error(Code::notSupported, syntax.to.span,
                         "a MIDI cable between two nodes is not supported by this version; a node "
                         "takes its events from an input of this processor");
        auto& target = to->node ? processor_->inputs[*to->node].ports[to->index]
                                : processor_->outputs[to->index];
        if (target.kind != model::Source::Kind::none)
            return error(Code::inputAlreadyDriven, syntax.to.span,
                         quote(text(syntax.to)) + " already receives a cable; mix them first",
                         {{target.span, "first cable"}});
        target = {from->node ? model::Source::Kind::node : model::Source::Kind::port,
                  from->node.value_or(0), from->index, syntax.span};
    }
    void supply(const End& from, const End& to, const syntax::Connection& syntax) {
        const auto name = quote(text(syntax.to));
        auto& target = processor_->inputs[*to.node].resources[to.index];
        if (target)
            return error(Code::parameterAlreadyDriven, syntax.to.span,
                         name + " already receives a cable");
        if (const auto* other = publication(*to.node, to.index))
            return error(Code::parameterAlreadyDriven, syntax.to.span,
                         name + " is published, a cable cannot give it too",
                         {{other->span, "published here"}});
        const auto &a = *from.resource, &b = *to.resource;
        if (a.kind != b.kind || a.channels != b.channels || a.format != b.format)
            return error(Code::incompatibleConnection, syntax.to.span,
                         quote(text(syntax.from)) + " and " + name +
                             " have different kinds, channels or formats",
                         {{a.span, "declared here"}});
        target = from.index;
    }
    void wire(const End& from, const End& to, const syntax::Connection& syntax) {
        const auto name = quote(text(syntax.to));
        auto& target = processor_->inputs[*to.node].parameters[to.index];
        if (target)
            return error(Code::parameterAlreadyDriven, syntax.to.span,
                         name + " already receives a cable");
        for (const auto& other : processor_->parameters)
            if (other.published && other.node == *to.node && other.parameter == to.index)
                return error(Code::parameterAlreadyDriven, syntax.to.span,
                             name + " is published, a cable cannot drive it too",
                             {{other.span, "published here"}});
        if (from.parameter->type != to.parameter->type ||
            from.parameter->range != to.parameter->range ||
            from.parameter->step != to.parameter->step ||
            from.parameter->choices != to.parameter->choices)
            return error(Code::incompatibleConnection, syntax.to.span,
                         quote(text(syntax.from)) + " and " + name +
                             " have different types, ranges, steps or choices; the conversion must "
                             "be written",
                         {{from.parameter->span, "declared here"}});
        target = from.index;
    }
    // Nodes after everything they listen to; ties follow the order of the text, so that
    // reordering cables changes nothing.
    void order() {
        auto& p = *processor_;
        const auto count = static_cast<std::uint32_t>(p.nodes.size());
        std::vector<bool> placed(count);
        const auto waiting = [&](std::uint32_t node) -> const model::Source* {
            for (const auto& source : p.inputs[node].ports)
                if (source.kind == model::Source::Kind::node && !placed[source.node])
                    return &source;
            return nullptr;
        };
        while (p.order.size() < count) {
            std::uint32_t next = 0;
            while (next < count && (placed[next] || waiting(next)))
                ++next;
            if (next == count)
                return cycle(placed, waiting);
            placed[next] = true;
            p.order.push_back(next);
        }
    }
    template <class Waiting> void cycle(const std::vector<bool>& placed, const Waiting& waiting) {
        // Every remaining node waits for another remaining one: going back finds the loop.
        auto node = static_cast<std::uint32_t>(std::find(placed.begin(), placed.end(), false) -
                                               placed.begin());
        std::vector<std::uint32_t> seen;
        while (std::find(seen.begin(), seen.end(), node) == seen.end()) {
            seen.push_back(node);
            node = waiting(node)->node;
        }
        seen.erase(seen.begin(), std::find(seen.begin(), seen.end(), node));
        std::vector<DiagnosticNote> notes;
        std::string chain;
        for (auto i = seen.rbegin(); i != seen.rend(); ++i) {
            chain += processor_->nodes[*i].name + " -> ";
            notes.push_back({waiting(*i)->span, "cable of the loop"});
        }
        // The last cable in the text is most likely the one just added.
        const auto last = std::max_element(notes.begin(), notes.end(), [](auto& a, auto& b) {
            return a.span.begin < b.span.begin;
        });
        const auto span = last->span;
        notes.erase(last);
        error(Code::instantaneousCycle, span,
              "this loop has no delay: " + chain + processor_->nodes[seen.back()].name,
              std::move(notes));
    }
    static constexpr std::size_t maximumNesting = 64;
    static constexpr std::size_t maximumDeclarations = 4096; // Names are searched one by one.
    static constexpr std::uint32_t maximumLength = 65536;    // Of an array.
    static constexpr std::int64_t maximumTurns = 65536;      // Of a loop.
    static constexpr std::uint32_t maximumVoices = 256;      // Of a node.
    const syntax::File& file_;
    const std::uint32_t number_;
    model::Module& module_;
    Known& known_;
    std::vector<Diagnostic>& diagnostics_;
    std::map<std::string, Own, std::less<>> declared_;
    std::map<std::string, Import, std::less<>> imports_;
    std::vector<State> states_;
    std::vector<State::Step> functions_;
    std::vector<std::size_t> path_;
    model::Processor nothing_;
    const model::Function* function_ = nullptr; // Being read.
    // Of the processor being analyzed.
    model::Processor* processor_ = nullptr;
    std::vector<Declared> scope_;
    std::vector<std::optional<std::uint32_t>> nodes_;
    std::vector<Local> locals_;
    std::vector<std::uint32_t> visible_; // Locals of the open blocks.
    std::uint32_t loops_ = 0;            // Open around the statement being read.
    std::size_t writtenOut_ = 0;         // Turns, in the body being read.
    Rate rate_ = Rate::sample;
    std::vector<std::uint64_t> written_; // By port, one bit for each channel.
    std::vector<bool> sent_;             // By port.
    struct Recorded {
        bool always = false, maybe = false; // On every way through the body, or on one of them.
    };
    std::vector<Recorded> recorded_; // By memory: whether the delay has the value of the frame.
    std::vector<std::optional<std::uint32_t>> widths_; // Of the objects in use, by memory.
    std::vector<syntax::Name> announced_;
    const syntax::Expression* element_ = nullptr; // Channel wanted from the next name read.
    std::optional<std::uint32_t> handled_;        // MIDI input whose event is being read.
};
} // namespace
model::Module analyze(const std::vector<Unit>& files, std::vector<Diagnostic>& diagnostics) {
    model::Module module;
    Known known;
    for (const auto& unit : files)
        if (!hasErrors(diagnostics))
            Analyzer(unit, module, known, diagnostics).run();
    return module;
}
} // namespace cyal
