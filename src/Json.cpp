#include "Formats.h"
#include "Words.h"
#include "cyal/Program.h"
#include "primitives/Primitives.h"
#include "syntax/Lexer.h"
#include <charconv>
namespace cyal {
namespace {
// Changes with the layout of any of the documents below.
constexpr const char* header = "{\n  \"schema\": 7,\n  ";
// Shortest text that gives the same number back, at the precision of the parameter.
std::string number(double value, NumberType type) {
    if (type == NumberType::int32)
        return std::to_string(static_cast<std::int32_t>(value));
    char text[32];
    const auto end = type == NumberType::float32
                         ? std::to_chars(text, text + sizeof text, static_cast<float>(value)).ptr
                         : std::to_chars(text, text + sizeof text, value).ptr;
    return {text, end};
}
// Names, identifiers and paths need no escape; groups, units, messages and files are any text.
std::string field(const char* name, std::string_view value) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string text = '"' + std::string(name) + "\": \"";
    for (const char c : value) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20)
            (((text += "\\u00") += digits[byte >> 4]) += digits[byte & 15]);
        else if (c == '"' || c == '\\')
            (text += '\\') += c;
        else
            text += c;
    }
    return text + '"';
}
std::string field(const char* name, bool value) {
    return '"' + std::string(name) + "\": " + (value ? "true" : "false");
}
// Otherwise a text between quotes becomes a bool.
std::string field(const char* name, const char* value) {
    return field(name, std::string_view(value));
}
std::string_view name(NumberType type) {
    return numberTypes[static_cast<std::size_t>(type)];
}
template <class T, class Write>
std::string list(const char* name, const std::vector<T>& items, const Write& write) {
    std::string text = std::string("      \"") + name + "\": [";
    for (std::size_t i = 0; i < items.size(); ++i)
        text += (i ? ",\n        {" : "\n        {") + write(items[i]) + '}';
    return text + (items.empty() ? "]" : "\n      ]");
}
std::string write(const PortDescription& p) {
    auto text = field("name", p.name) + ", " + field("id", p.id) + ", " +
                field("direction", p.output ? "out" : "in") + ", " +
                field("type", p.kind == PortKind::midi        ? "midi"
                              : p.kind == PortKind::note      ? "note"
                              : p.kind == PortKind::transport ? "transport"
                              : p.kind == PortKind::control   ? "control"
                                                              : "audio");
    if (p.kind == PortKind::audio)
        text += ", \"channels\": " + std::to_string(p.channels) + ", " + field("format", p.format);
    if (p.kind == PortKind::audio && !p.output)
        text += ", " + field("optional", p.optional);
    if (p.kind == PortKind::control)
        text += ", " + field("bipolar", p.bipolar);
    return text;
}
// Whether the host may modulate it, for everything and for a single note.
std::string modulation(const ParameterDescription& p) {
    return field("modulatable", p.modulatable) + ", " + field("perNote", p.perNote);
}
std::string write(const ParameterDescription& p) {
    auto text = field("name", p.name) + ", " + field("id", p.id) + ", " +
                field("target", p.target) + ", " + field("group", p.group) + ", ";
    if (!p.choices.empty()) {
        // By identifier, as in a preset: a place changes when a choice is added.
        const auto& initial = p.choices[static_cast<std::size_t>(p.initial)];
        text += field("type", "choice") + ", " + field("initial", initial.id) + ", \"choices\": [";
        for (std::size_t i = 0; i < p.choices.size(); ++i)
            text += (i ? ", {" : "{") + field("name", p.choices[i].name) + ", " +
                    field("id", p.choices[i].id) + '}';
        return text + "], " + modulation(p);
    }
    text += field("type", name(p.type));
    if (p.type == NumberType::boolean)
        return text + ", " + field("initial", p.initial != 0) + ", " + modulation(p);
    text += ", \"initial\": " + number(p.initial, p.type);
    if (p.range)
        text += ", \"minimum\": " + number(p.range->minimum, p.type) +
                ", \"maximum\": " + number(p.range->maximum, p.type);
    if (p.step > 0)
        text += ", \"step\": " + number(p.step, NumberType::float64);
    // A text of the author, or one of the known units.
    text += ", " + (p.unit == CYAL_UNIT_TEXT ? field("unitText", p.unitText)
                                             : field("unit", units[p.unit]));
    return text + ", " + field("scale", p.logarithmic ? "logarithmic" : "linear") +
           ", \"smoothing\": " + number(p.smoothing, NumberType::float64) + ", " + modulation(p);
}
std::string write(const ControlDescription& c) {
    return field("name", c.name) + ", " + field("id", c.id);
}
std::string_view name(ResourceKind kind) {
    return resourceKinds[static_cast<std::size_t>(kind)].name;
}
std::string write(const ResourceDescription& r) {
    auto text = field("name", r.name) + ", " + field("id", r.id) + ", " +
                field("target", r.target) + ", " + field("kind", name(r.kind));
    if (r.channels)
        return text + ", \"channels\": " + std::to_string(r.channels);
    return text + ", " + field("format", r.format);
}
std::string_view name(Role role) {
    return roles[static_cast<std::size_t>(role)].name;
}
std::string write(const InstanceDescription& i) {
    return field("name", i.name) + ", " + field("id", i.id) + ", " + field("path", i.path) + ", " +
           field("type", i.type);
}
std::string write(const FieldDescription& f) {
    return field("path", f.path) + ", " + field("format", f.format) +
           ", \"copies\": " + std::to_string(f.copies);
}
std::string write(const BufferDescription& b) {
    return field("path", b.path) + ", " + field("kind", b.array ? "array" : "history") + ", " +
           field("type", name(b.type)) + ", \"copies\": " + std::to_string(b.copies);
}
std::string write(const ConnectionDescription& c) {
    return field("from", c.from) + ", " + field("to", c.to);
}
} // namespace
std::string toJson(const Program& program) {
    const auto item = [](const auto& i) { return write(i); };
    auto text = header + field("module", program.module()) + ",\n  \"entries\": [";
    bool first = true;
    for (const auto& e : program.entries()) {
        text += first ? "\n    {\n" : ",\n    {\n";
        first = false;
        std::vector<std::string> notes; // The MIDI inputs, in order.
        for (const auto& p : e.ports)
            if (p.kind == PortKind::midi && !p.output)
                notes.push_back(p.id);
        const auto voices = [&](const VoicesDescription& v) {
            return field("name", v.name) + ", " + field("path", v.path) +
                   ", \"most\": " + std::to_string(v.most) + ", " +
                   field("input", notes[v.midiInput]);
        };
        text += "      " + field("name", e.name) + ",\n      " + field("path", e.path) +
                ",\n      " + field("role", name(e.role)) + ",\n      " +
                field("unrepeatable", e.unrepeatable) + ",\n" + list("ports", e.ports, item) +
                ",\n" + list("parameters", e.parameters, item) + ",\n" +
                list("controls", e.controls, item) + ",\n" + list("resources", e.resources, item) +
                ",\n" + list("instances", e.instances, item) + ",\n" +
                list("connections", e.connections, item) + ",\n" +
                list("voices", e.voices, voices) + ",\n" + list("state", e.fields, item) + ",\n" +
                list("buffers", e.buffers, item) + "\n    }";
    }
    return text + (first ? "]\n}\n" : "\n  ]\n}\n");
}
namespace {
// Lines of a list at the first level: one object, or one text, on each.
std::string lines(const char* name, const std::vector<std::string>& items) {
    auto text = "  \"" + std::string(name) + "\": [";
    for (std::size_t i = 0; i < items.size(); ++i)
        text += (i ? ",\n    " : "\n    ") + items[i];
    return text + (items.empty() ? "]" : "\n  ]");
}
template <class T, class Write>
std::string lines(const char* name, const T& items, const Write& write) {
    std::vector<std::string> texts;
    for (const auto& item : items)
        texts.push_back('{' + write(item) + '}');
    return lines(name, texts);
}
std::string literal(std::string_view text) {
    return field("", text).substr(4); // Without the name.
}
std::string characters(std::string_view text) {
    std::size_t count = 0;
    for (const char c : text)
        count += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    return std::to_string(count);
}
std::string place(const SourceFile& file, Span span) {
    const auto at = file.position(span.begin);
    return field("file", file.name()) + ", \"line\": " + std::to_string(at.line) +
           ", \"column\": " + std::to_string(at.column) +
           ", \"length\": " + characters(file.slice(span)) +
           ", \"begin\": " + std::to_string(span.begin) + ", \"end\": " + std::to_string(span.end);
}
std::string described(std::string_view name, std::string_view about) {
    return field("name", name) + ", " + field("about", about);
}
// Kinds of resources that have a function or a value.
std::string kindsOf(const primitives::Function& f) {
    std::string all;
    for (std::size_t i = 0; i < std::size(resourceKinds); ++i)
        if (f.kinds >> i & 1)
            all += (all.empty() ? "" : ", ") + literal(resourceKinds[i].name);
    return "\"resources\": [" + all + ']';
}
std::string write(const primitives::Function& f) {
    using Kind = primitives::Function::Kind;
    using Follows = primitives::Function::Follows;
    const auto type = [&](NumberType number) {
        return f.follows == Follows::reals     ? "real"
               : f.follows == Follows::numbers ? "number"
                                               : name(number);
    };
    auto text = field("name", f.name) + ", " +
                field("kind", f.kind == Kind::function  ? "function"
                              : f.kind == Kind::method  ? "method"
                              : f.kind == Kind::reading ? "reading"
                                                        : "maker") +
                ", " + (f.kinds ? kindsOf(f) : field("library", f.library));
    if (f.kind == Kind::method || f.kind == Kind::maker)
        text += ", " + field("owner", primitives::types()[f.owner].name);
    text += ", \"arguments\": [";
    auto names = f.names;
    for (std::size_t i = 0; i < f.arguments.size(); ++i) {
        const auto& argument = f.arguments[i];
        const auto end = std::min(names.find(' '), names.size());
        text += (i ? ", {" : "{") + field("name", names.substr(0, end)) + ", " +
                field("type", argument.object ? primitives::types()[*argument.object].name
                                              : type(argument.number)) +
                '}';
        names.remove_prefix(std::min(end + 1, names.size()));
    }
    text += ']';
    if (f.kind == Kind::maker || f.result)
        text += ", " + field("result", f.kind == Kind::maker ? primitives::types()[f.owner].name
                                                             : type(*f.result));
    return text + ", " + field("available", f.run != nullptr) + ", " + field("about", f.about);
}
std::string write(const Call& c) {
    auto text = field("name", c.name) + ", " + field("kind", "method") + ", " +
                field("owner", c.owner) + ", \"arguments\": [";
    if (!c.argument.empty())
        text += '{' + field("name", c.argument) + ", " + field("type", c.type) + '}';
    text += ']';
    if (!c.result.empty())
        text += ", " + field("result", c.result);
    return text + ", " + field("available", true) + ", " + field("about", c.about);
}
std::string write(const MidiWord& w) {
    return field("name", w.name) + ", \"arguments\": [" + (w.number ? "\"number\", " : "") +
           (w.value ? "\"value\", " : "") + "\"channel\"], " + field("sent", w.sent);
}
} // namespace
std::string toJson(const SourceFile& source, const std::vector<Diagnostic>& diagnostics,
                   const std::vector<std::shared_ptr<const SourceFile>>& imported) {
    const auto file = [&](std::uint32_t number) -> const SourceFile& {
        return number && number <= imported.size() ? *imported[number - 1] : source;
    };
    std::vector<std::string> files;
    for (const auto& one : imported)
        files.push_back(literal(one->name()));
    const auto write = [&](const Diagnostic& d) {
        auto text = field("code", codeText(d.code)) + ", " +
                    field("severity", d.severity == Severity::error ? "error" : "warning") + ", " +
                    place(file(d.file), d.span) + ",\n     " + field("message", d.message);
        text += ",\n     \"notes\": [";
        for (std::size_t i = 0; i < d.notes.size(); ++i)
            text += (i ? ", {" : "{") + place(file(d.notes[i].file), d.notes[i].span) + ", " +
                    field("message", d.notes[i].message) + '}';
        text += "],\n     ";
        if (!d.suggestion.empty())
            text += field("suggestion", d.suggestion) + ", ";
        text += "\"fixes\": [";
        for (std::size_t i = 0; i < d.fixes.size(); ++i)
            text += (i ? ", {" : "{") + place(file(d.file), d.fixes[i].span) + ", " +
                    field("text", d.fixes[i].text) + '}';
        return text + ']';
    };
    return header + field("valid", !hasErrors(diagnostics)) + ",\n  " +
           field("file", source.name()) + ",\n" + lines("imported", files) + ",\n" +
           lines("diagnostics", diagnostics, write) + "\n}\n";
}
std::string languageToJson() {
    const auto word = [](const Word& w) { return described(w.name, w.about); };
    const auto texts = [](const auto& names) {
        std::string all;
        for (const auto one : names)
            all += (all.empty() ? "" : ", ") + literal(one);
        return '[' + all + ']';
    };
    std::vector<std::string> types, functions;
    for (const auto& t : builtInTypes)
        types.push_back('{' + field("name", t.name) + ", " + field("kind", t.kind) + ", " +
                        field("about", t.about) + '}');
    for (const auto& t : primitives::types())
        if (!t.name.empty())
            types.push_back('{' + field("name", t.name) + ", " +
                            field("kind", t.prepared ? "prepared" : "memory") + ", " +
                            field("library", t.library) + ", " +
                            (t.plays ? field("plays", name(*t.plays)) + ", " : "") +
                            field("available", t.layout != nullptr) + '}');
    for (const auto& f : primitives::functions())
        if (f.kind != primitives::Function::Kind::value)
            functions.push_back('{' + write(f) + '}');
    for (const auto& c : builtInCalls)
        functions.push_back('{' + write(c) + '}');
    for (const auto type : {NumberType::float32, NumberType::float64, NumberType::int32})
        functions.push_back(
            '{' + field("name", name(type)) + ", " + field("kind", "conversion") +
            ", \"arguments\": [{" + field("name", "value") + ", " + field("type", "number") +
            "}], " + field("result", name(type)) + ", " + field("available", true) + ", " +
            field("about", type == NumberType::int32
                               ? "Goes towards zero, and stays in the range of an int."
                               : "The closest value.") +
            '}');
    std::vector<std::string> values;
    for (const auto& v : builtInValues)
        values.push_back('{' + (v.owner.empty() ? "" : field("owner", v.owner) + ", ") +
                         field("name", v.name) + ", " + field("type", v.type) + ", " +
                         field("about", v.about) + '}');
    for (const auto& v : noteValues)
        values.push_back('{' + field("owner", "note") + ", " + field("name", v.name) + ", " +
                         field("type", name(v.type)) + ", " + field("about", v.about) + '}');
    for (const auto& f : primitives::functions())
        if (f.kind == primitives::Function::Kind::value)
            values.push_back('{' + field("owner", "resource") + ", " + kindsOf(f) + ", " +
                             field("name", f.name) + ", " + field("type", name(*f.result)) + ", " +
                             field("about", f.about) + '}');
    return header + field("version", version()) +
           ",\n  \"moduleAbi\": " + std::to_string(CYAL_MODULE_ABI) + ",\n" +
           lines("roles", roles, word) + ",\n" + lines("types", types) + ",\n" +
           lines("functions", functions) + ",\n" + lines("settings", settingWords, word) + ",\n" +
           lines("voices", voiceWords, word) + ",\n  \"voiceModes\": " + texts(voiceModes) +
           ",\n  \"stealing\": " + texts(stealing) + ",\n" +
           lines("announcements", announcements, word) + ",\n" +
           lines("midi", midiWords, [](const MidiWord& w) { return write(w); }) +
           ",\n  \"transport\": " + texts(songEvents) + ",\n  \"note\": " + texts(noteEvents) +
           ",\n" + lines("values", values) + ",\n  \"qualities\": " + texts(qualities) +
           ",\n  \"units\": " + texts(units) + ",\n" +
           lines("formats", formats,
                 [](const Format& f) {
                     return field("name", f.name) + ", \"channels\": " + std::to_string(f.channels);
                 }) +
           ",\n" + lines("resources", resourceKinds, word) + ",\n" +
           lines("resourceWords", resourceWords, word) +
           ",\n  \"keywords\": " + texts(syntax::keywords()) +
           ",\n  \"later\": " + texts(laterElements) + ",\n" +
           lines("diagnostics", diagnosticCodes,
                 [](const CodeWord& c) {
                     return field("code", codeText(c.code)) + ", " + described(c.name, c.about);
                 }) +
           "\n}\n";
}
} // namespace cyal
