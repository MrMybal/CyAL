#include "Formats.h"
#include "Programs.h"
#include "primitives/Primitives.h"
#include "syntax/Lexer.h"
#include <map>
#include <set>
// What the tools are told: corrections that work, and words that exist.
using namespace cyal;
using Code = DiagnosticCode;
namespace {
std::string apply(std::string text, std::vector<DiagnosticFix> fixes) {
    std::stable_sort(fixes.begin(), fixes.end(), [](const auto& a, const auto& b) {
        return a.span.begin > b.span.begin; // From the end, so that the places stay right.
    });
    for (const auto& fix : fixes)
        text.replace(fix.span.begin, fix.span.end - fix.span.begin, fix.text);
    return text;
}
// Applies the first correction until the program is right.
std::string corrected(std::string text) {
    for (int i = 0; i < 20; ++i) {
        const SourceFile source("test.cyal", text);
        const auto result = compile(source);
        if (result.program)
            return text;
        const auto found = std::find_if(result.diagnostics.begin(), result.diagnostics.end(),
                                        [](const Diagnostic& d) { return !d.fixes.empty(); });
        if (found == result.diagnostics.end())
            return "no correction for:\n" + format(source, result.diagnostics.at(0));
        text = apply(text, found->fixes);
    }
    return "never right: " + text;
}
std::string effect(const std::string& declarations, const std::string& sample) {
    return "pub effect E { in audio<2> x; out audio<2> y; " + declarations + " sample { " + sample +
           " } }\n";
}
// The program that this one becomes.
void becomes(const std::string& text, const std::string& expected, const std::string& head = {}) {
    CHECK_EQUAL(corrected("module t;\n" + text), "module t;" + head + "\n" + expected);
}
std::shared_ptr<const Program> compiles(const std::string& text) {
    return test::valid("module t;\n" + text);
}
// Without a word after its name.
std::shared_ptr<const Program> element(std::string_view role, const std::string& body) {
    const bool complete = body.find("sample {") != std::string::npos;
    return compiles("pub " + std::string(role) + " E { " + body + (complete ? "" : " sample { }") +
                    " }\n");
}
} // namespace

TEST(Fix, resources) {
    // The identifier of a resource, the one that a player reads, and what a node needs.
    const std::string read = "sample { y = tone.read(0.0); } }\n";
    const std::string head = "processor P { out audio<1> y; resource sample tone";
    becomes(head + "; " + read, head + " id(\"tone\"); " + read);
    const std::string player = "\nimport cy.sample.SamplePlayer;\nprocessor P { out audio<1> y; "
                               "resource sample tone id(\"tone\"); state SamplePlayer p";
    const std::string play = "; sample { y = p.next(60.0); } }\n";
    becomes(player + play, player + "(tone)" + play);
    const std::string node = head + " id(\"tone\"); " + read +
                             "pub instrument E { in midi keys; out audio<1> y; node p = P() "
                             "id(\"p\");";
    const std::string graph = " graph { p.y -> y; } }\n";
    becomes(node + graph, node + " publish p.tone as tone id(\"tone\");" + graph);
    // Another name when this one is taken.
    const auto taken =
        test::replaced(node, "out audio<1> y; node p",
                       "out audio<1> y; param float tone = 0.5 id(\"tone\"); node p");
    becomes(taken + graph, taken + " publish p.tone as p_tone id(\"p_tone\");" + graph);
}
TEST(Fix, identifiers) {
    becomes(effect("param float a = 1.0 range(0.0, 2.0) /* here */;", "y = x * a;"),
            effect("param float a = 1.0 range(0.0, 2.0) /* here */ id(\"a\");", "y = x * a;"));
    becomes(effect("param choice m = low choices(low, high id(\"h\")) id(\"m\");",
                   "y = x; if (m == m.low) { y = -x; }"),
            effect("param choice m = low choices(low id(\"low\"), high id(\"h\")) id(\"m\");",
                   "y = x; if (m == m.low) { y = -x; }"));
    // Already used, written or not.
    becomes(effect("param float a = 1.0 id(\"x\");", "y = x * a;"),
            effect("param float a = 1.0 id(\"a\");", "y = x * a;"));
    becomes(effect("param float a = 1.0 id(\"b\"); state float b = 0.0;", "y = x * a + b;"),
            effect("param float a = 1.0 id(\"b\"); state float b = 0.0 id(\"b-2\");",
                   "y = x * a + b;"));
    becomes("pub controller C { in midi keys; control play; event play.changed(v) { play.press(); "
            "} }\n",
            "pub controller C { in midi keys; control play id(\"play\"); event play.changed(v) { "
            "play.press(); } }\n");
    const std::string level =
        "processor L { in audio<1> x; out audio<1> y; param float g = 1.0 id(\"g\"); sample { y = "
        "x * g; } }\n";
    becomes(level + "pub processor E { in audio<1> x; out audio<1> y; node n = L(); publish n.g as "
                    "gain group(\"All\"); graph { x -> n.x; n.y -> y; } }\n",
            level + "pub processor E { in audio<1> x; out audio<1> y; node n = L(); publish n.g as "
                    "gain group(\"All\") id(\"gain\"); graph { x -> n.x; n.y -> y; } }\n");
}
TEST(Fix, numbers) {
    becomes(effect("", "float a = -16777217; y = x * a;"),
            effect("", "float a = -16777217.0; y = x * a;"));
    becomes(effect("param float a = -16777217 id(\"a\");", "y = x * a;"),
            effect("param float a = -16777217.0 id(\"a\");", "y = x * a;"));
    becomes(effect("param int a = -3.00 id(\"a\");", "y = x * float(a);"),
            effect("param int a = -3 id(\"a\");", "y = x * float(a);"));
    becomes(effect("", "int n = 3; y = x * n + (n + 1);"),
            effect("", "int n = 3; y = x * float(n) + float((n + 1));"));
    becomes(effect("param double d = 1.0 id(\"d\");", "float a = 1.0; a *= d; int n = d; n += a; "
                                                      "y = x * d; y[0] = a * float(n);"),
            effect("param double d = 1.0 id(\"d\");",
                   "float a = 1.0; a *= float(d); int n = int(d); n += int(a); y = float(x * d); "
                   "y[0] = a * float(n);"));
    becomes("float f(float a, int b) { return a * b; }\n" +
                effect("param double d = 1.0 id(\"d\");", "y = x * f(d * 2.0, d);"),
            "float f(float a, int b) { return a * float(b); }\n" +
                effect("param double d = 1.0 id(\"d\");", "y = x * f(float(d * 2.0), int(d));"));
}
TEST(Fix, whatIsMissing) {
    becomes(effect("param float a = 1.0 id(\"a\")", "y = x * a"),
            effect("param float a = 1.0 id(\"a\");", "y = x * a;"));
    becomes("float f(float v) {\n    float w = v\n    return w\n}\n" + effect("", "y = f(x);"),
            "float f(float v) {\n    float w = v;\n    return w;\n}\n" + effect("", "y = f(x);"));
    becomes(effect("", "y = tanh(x);"), effect("", "y = tanh(x);"), "\nimport cy.math.tanh;");
    becomes("import cy.math.{tanh}; // Soft.\n" + effect("", "y = tanh(x) * sqrt(2.0);"),
            "import cy.math.{tanh};\nimport cy.math.sqrt; // Soft.\n" +
                effect("", "y = tanh(x) * sqrt(2.0);"));
#ifdef CYAL_NATIVE
    // The types, by what uses them.
    const auto filter = effect("const PreparedBiquad low = PreparedBiquad.lowPass(sampleRate, "
                               "1000.0, 0.7); state BiquadCell cell;",
                               "y = cell.next(low, x);");
    becomes(filter, filter, "\nimport cy.dsp.PreparedBiquad;\nimport cy.dsp.BiquadCell;");
#endif
}
TEST(Fix, inAnImportedFile) {
    const std::string library = "module a;\npub float f(float v) { int n = v; return float(n); }\n";
    const auto source = [&](const std::string& text) {
        return std::make_shared<const SourceFile>("a.cyal", text);
    };
    const SourceFile main("main.cyal", "module t;\nimport a.f;\n" + effect("", "y = f(x);"));
    const auto wrong =
        compile(main, nullptr, [&](std::string_view) { return FoundModule{source(library), {}}; });
    CHECK_EQUAL(wrong.diagnostics.size(), std::size_t{2});
    const auto& error = wrong.diagnostics.at(1);
    CHECK_EQUAL(error.file, 1u);
    const auto right = apply(library, error.fixes);
    CHECK(right.find("int n = int(v);") != std::string::npos);
    CHECK(compile(main, nullptr, [&](std::string_view) {
              return FoundModule{source(right), {}};
          }).program != nullptr);
}
TEST(Fix, asJson) {
    // Each place with its own file.
    const auto library = std::make_shared<const SourceFile>(
        "a.cyal", "module a;\npub float f(float v) { int n = v; return float(n); }\n");
    const auto find = [&](std::string_view) { return FoundModule{library, {}}; };
    const SourceFile main("main.cyal", "module t;\nimport a.f;\n" + effect("", "y = f(x);"));
    const auto wrong = compile(main, nullptr, find);
    const auto report = toJson(main, wrong.diagnostics, wrong.imported);
    CHECK_EQUAL(wrong.diagnostics.size(), std::size_t{2});
    const auto from = [&](std::string_view key, std::size_t start = 0) {
        const auto place = report.find(key, start);
        CHECK(place != std::string::npos);
        return report.substr(place, report.find('\n', place) - place);
    };
    CHECK(report.find("\"valid\": false") != std::string::npos);
    CHECK(from("\"notes\": [{").find("\"file\": \"a.cyal\", \"line\": 2") != std::string::npos);
    CHECK(from("\"fixes\": [{").find("\"file\": \"a.cyal\", \"line\": 2") != std::string::npos);
    // A warning does not make a program wrong.
    const SourceFile forgotten(
        "main.cyal", "module t; processor P { in audio<1> x; out audio<1> y; sample { y = "
                     "x; } } pub processor E { out audio<1> y; node p = P(); graph { p.y "
                     "-> y; } }");
    const auto warned = compile(forgotten);
    CHECK_EQUAL(warned.diagnostics.size(), std::size_t{1});
    CHECK(toJson(forgotten, warned.diagnostics).find("\"valid\": true") != std::string::npos);
}
// --- Each word of the description does what it says ---
TEST(Words, rolesTypesFormatsAndUnits) {
    const std::map<std::string_view, std::string> bodies{
        {"processor", ""},
        {"effect", "in audio<1> x; out audio<1> y; sample { y = x; }"},
        {"midiEffect", "in midi a; out midi b;"},
        {"controller", "in midi a;"},
        {"instrument", "in midi a; out audio<1> y; sample { y = 0.0; }"}};
    // A voice, inside what plays it.
    const auto voice = [](const std::string& body, const std::string& rules = "voices(2)") {
        return compiles("voice V { in note note; out audio<1> y; " + body +
                        " } pub instrument E { in midi a; out audio<1> y; node v = V() " + rules +
                        " id(\"v\"); graph { a -> v.note; v.y -> y; } }\n");
    };
    for (const auto& role : roles)
        if (role.name == "voice")
            voice("sample { y = 0.0; note.end(); }");
        else
            element(role.name, bodies.at(role.name));
    const std::map<std::string_view, std::string> rules{
        {"voices", ""},          {"mode", "mode(poly)"}, {"steal", "steal(none)"},
        {"glide", "glide(0.1)"}, {"bend", "bend(12.0)"}, {"unison", "unison(2)"}};
    for (const auto& word : voiceWords)
        voice("sample { y = 0.0; note.end(); }", "voices(2) " + rules.at(word.name));
    for (const auto mode : voiceModes)
        voice("sample { y = 0.0; note.end(); }",
              (mode == "poly" ? "voices(2) mode(" : "voices(1) mode(") + std::string(mode) + ")");
    for (const auto way : stealing)
        voice("sample { y = 0.0; note.end(); }", "voices(2) steal(" + std::string(way) + ")");
    for (const auto event : noteEvents)
        voice("sample { y = 0.0; note.end(); } event note." + std::string(event) + " { }");
    for (const auto& value : noteValues)
        voice("sample { y = 0.0; note.end(); " +
              std::string(numberTypes[static_cast<std::size_t>(value.type)]) + " r = note." +
              std::string(value.name) + "; }");
    for (const auto& c : builtInCalls)
        if (c.owner == "note")
            voice("event note.on { note." + std::string(c.name) + "(" +
                  (c.argument.empty() ? "" : "1") + "); } sample { y = 0.0; note.end(); }");
    const std::map<std::string_view, std::string> uses{
        {"float", "state float a = 0.0;"},
        {"double", "state double a = 0.0;"},
        {"int", "state int a = 0;"},
        {"bool", "state bool a = true;"},
        {"choice", "param choice a = b choices(b id(\"b\")) id(\"a\");"},
        {"audio", "in audio<3> a;"},
        {"control", "out control<bipolar> a; sample { a = 0.0; }"},
        {"midi", "in midi a;"},
        {"transport", "in transport a;"},
        {"delay", "in audio<2> x; state delay<2> a(10.0); sample { a.write(x); }"}};
    std::size_t families = 0;
    for (const auto& type : builtInTypes) {
        if (type.kind == "family")
            ++families;
        else
            type.name == "note" ? voice("sample { y = 0.0; note.end(); }")
                                : element("processor", uses.at(type.name));
    }
    CHECK_EQUAL(families + uses.size() + 1, std::size(builtInTypes));
    for (const auto& format : formats) {
        const auto program = element("processor", "in audio<" + std::string(format.name) + "> x;");
        CHECK(program && program->entries()[0].ports[0].channels == format.channels);
    }
    for (std::uint32_t i = 0; i < std::size(units); ++i) {
        const auto program = element("processor", "param float a = 1.0 unit(" +
                                                      std::string(units[i]) + ") id(\"a\");");
        CHECK(program && program->entries()[0].parameters[0].unit == i);
    }
}
TEST(Words, settingsAnnouncementsAndEvents) {
    const std::map<std::string_view, std::string> settings{{"id", ""},
                                                           {"range", "range(0.0, 2.0)"},
                                                           {"step", "range(0.0, 2.0) step(0.5)"},
                                                           {"unit", "unit(\"voices\")"},
                                                           {"scale", "scale(linear)"},
                                                           {"smooth", "smooth(0.1)"},
                                                           {"group", "group(\"All\")"},
                                                           {"modulation", "modulation(off)"},
                                                           {"choices", ""}};
    for (const auto& word : settingWords)
        element("processor", "param float a = 1.0 " + settings.at(word.name) + " id(\"a\");");
    for (const auto& word : announcements)
        element("processor",
                std::string(word.name) + (word.name == "unrepeatable" ? "" : " = 3.0") + ";");
    for (const auto& word : midiWords) {
        const std::string values =
            std::string(word.number ? "number, " : "") + (word.value ? "value, " : "") + "channel";
        const auto call = std::string(word.name) + "(" + values + ")";
        compiles("pub midiEffect E { in midi a; out midi b; event a." + call + " { " +
                 (word.sent ? "b." + call : "b.send(a)") + "; } }\n");
        if (!word.sent)
            REFUSED("module t;\npub midiEffect E { in midi a; out midi b; event a." + call +
                        " { b." + test::replaced(call, "channel", "1.0") + "; } }\n",
                    Code::unknownName, word.name);
    }
    for (const auto event : songEvents)
        compiles("pub processor E { in transport song; state int n = 0; event song." +
                 std::string(event) + " { n += 1; } }\n");
    for (const auto quality : qualities)
        compiles("pub processor E { out control y; sample { y = 0.0; if (quality == quality." +
                 std::string(quality) + ") { y = 1.0; } } }\n");
}
TEST(Words, functionsAndValues) {
    // An argument of each type, with what it needs.
    const auto call = [](std::string_view owner, std::string_view name,
                         const std::vector<std::string_view>& types, std::string_view result) {
        std::string arguments;
        for (const auto type : types)
            arguments += (arguments.empty() ? "" : ", ") + ("a" + std::string(type));
        return (result.empty() ? "" : std::string(result) + " r = ") +
               (owner.empty() ? "" : std::string(owner) + ".") + std::string(name) + "(" +
               arguments + ");";
    };
    // A resource that has this function, and what reads it in front of a call.
    const auto resource = [](ResourceKind kind) {
        return "resource " + std::string(resourceKinds[static_cast<std::size_t>(kind)].name) +
               " res id(\"res\"); ";
    };
    std::size_t readings = 0;
    for (const auto& f : primitives::functions()) {
        if (!f.run)
            continue; // Without LLVM.
        using Kind = primitives::Function::Kind;
        const auto& all = primitives::types();
        if (f.reads()) {
            CHECK(f.kinds != 0 && f.kinds < 1u << std::size(resourceKinds) && f.result);
            for (std::uint32_t kind = 0; kind < std::size(resourceKinds); ++kind)
                if (f.kinds >> kind & 1) {
                    std::vector<std::string_view> types;
                    for (const auto& argument : f.arguments)
                        types.push_back(numberTypes[static_cast<std::size_t>(argument.number)]);
                    const auto result = numberTypes[static_cast<std::size_t>(*f.result)];
                    compiles("pub processor E { out control y; " +
                             resource(static_cast<ResourceKind>(kind)) +
                             "sample { y = 0.0; double adouble = 1.0; int aint = 1; " +
                             (f.kind == Kind::value
                                  ? std::string(result) + " r = res." + std::string(f.name) + ";"
                                  : call("res", f.name, types, result)) +
                             " } }\n");
                    ++readings;
                }
            continue;
        }
        for (const std::string_view number : {"float", "double", "int"}) {
            const bool any = f.follows == primitives::Function::Follows::numbers,
                       real = any || f.follows == primitives::Function::Follows::reals;
            if ((number == "int" && !any) || (number != "double" && !real))
                continue;
            std::vector<std::string_view> types;
            std::set<std::string> imports;
            std::string prepared, memory;
            for (const auto& argument : f.arguments) {
                if (!argument.object) {
                    types.push_back(real ? number
                                         : numberTypes[static_cast<std::size_t>(argument.number)]);
                    continue;
                }
                // Made by the only function that gives it.
                const auto& type = all[*argument.object];
                types.push_back(type.name);
                imports.insert(std::string(type.name));
                for (const auto& maker : primitives::functions())
                    if (maker.kind == Kind::maker && maker.owner == *argument.object) {
                        std::string values = "sampleRate";
                        for (std::size_t i = 1; i < maker.arguments.size(); ++i)
                            values += ", 0.5";
                        prepared += "const " + std::string(type.name) + " a" +
                                    std::string(type.name) + " = " + std::string(type.name) + "." +
                                    std::string(maker.name) + "(" + values + "); ";
                    }
            }
            const auto result =
                f.result ? (real ? number : numberTypes[static_cast<std::size_t>(*f.result)])
                         : std::string_view{};
            std::string body;
            if (f.kind == Kind::maker) {
                const auto type = std::string(all[f.owner].name);
                imports.insert(type);
                std::string values = "sampleRate";
                for (std::size_t i = 1; i < f.arguments.size(); ++i)
                    values += ", 0.5";
                prepared += "const " + type + " made = " + type + "." + std::string(f.name) + "(" +
                            values + "); ";
            } else if (f.kind == Kind::method) {
                imports.insert(std::string(all[f.owner].name));
                memory = "state " + std::string(all[f.owner].name) + " cell; ";
                if (const auto kind = all[f.owner].plays)
                    memory = resource(*kind) + "state " + std::string(all[f.owner].name) +
                             " cell(res); ";
                body = call("cell", f.name, types, result);
            } else {
                imports.insert(std::string(f.name));
                body = call({}, f.name, types, result);
            }
            std::string names;
            for (const auto& name : imports)
                names += (names.empty() ? "" : ", ") + name;
            compiles("import " + std::string(f.library) + ".{" + names + "};\npub processor E { " +
                     prepared + memory +
                     "sample { float afloat = 1.0; double adouble = 1.0; int aint = 1; " + body +
                     " } }\n");
        }
        // As many names as arguments, and a text.
        const auto spaces = std::count(f.names.begin(), f.names.end(), ' ');
        CHECK_EQUAL(f.names.empty() ? 0u : static_cast<std::size_t>(spaces) + 1,
                    f.arguments.size());
        CHECK(f.about.ends_with('.') && !f.about.ends_with(" ."));
    }
#ifdef CYAL_NATIVE
    CHECK(readings > 20);
#endif
    const std::map<std::string_view, std::string> owners{
        {"delay", "pub processor E { in audio<1> x; state delay<1> d(8.0); sample { HERE } }\n"},
        {"midi", "pub midiEffect E { in midi amidi; out midi b; event amidi { HERE } }\n"},
        {"control",
         "pub controller E { in midi keys; control c id(\"c\"); event keys { HERE } }\n"}};
    for (const auto& c : builtInCalls) {
        if (c.owner == "note")
            continue; // With the voices, above.
        auto text =
            call(c.owner == "delay"     ? "d"
                 : c.owner == "control" ? "c"
                 : c.name == "send"     ? "b"
                                        : "amidi",
                 c.name, c.argument.empty() ? std::vector<std::string_view>{} : std::vector{c.type},
                 c.result);
        if (c.owner == "delay")
            text = "float afloat = x[0]; double adouble = 1.0; " + text +
                   (c.name == "write" ? "" : " d.write(x);");
        if (c.owner == "control")
            text = "double adouble = 1.0; " + text;
        compiles(test::replaced(owners.at(c.owner), "HERE", text));
    }
    const std::map<std::string_view, std::string_view> objects{
        {"array", "t."}, {"audio", "x."}, {"transport", "song."}, {"", ""}};
    for (const auto& value : builtInValues) {
        const auto read = std::string(objects.at(value.owner)) + std::string(value.name);
        compiles("pub processor E { in optional audio<1> x; in transport song; state float t[4] = "
                 "0.0; sample { " +
                 (value.type == "quality" ? "bool r = quality == quality.direct;"
                                          : std::string(value.type) + " r = " + read + ";") +
                 " } }\n");
    }
}
TEST(Words, resources) {
    CHECK_EQUAL(std::size(resourceKinds), std::size_t{CYAL_RESOURCE_KINDS});
    for (std::size_t kind = 0; kind < std::size(resourceKinds); ++kind)
        for (const auto& word : resourceWords) {
            const bool format = word.name == "format";
            const auto text = "module t;\npub processor E { out control y; resource " +
                              std::string(resourceKinds[kind].name) + " res " +
                              (format ? "format(\"f\") " : "") +
                              "id(\"r\"); sample { y = 0.0; } }\n";
            if (format && !runtime::isModel(static_cast<std::uint32_t>(kind))) {
                REFUSED(text, Code::invalidType, "format");
                continue;
            }
            const auto program = test::valid(text);
            const auto& found = program->find("E")->resources.at(0);
            CHECK(found.kind == static_cast<ResourceKind>(kind));
            CHECK_EQUAL(found.format, format ? "f" : "");
            CHECK(toJson(*program).find(std::string("\"kind\": \"") +
                                        std::string(resourceKinds[kind].name) + '"') !=
                  std::string::npos);
        }
}
TEST(Words, reservedOnesAndCodes) {
    for (const auto word : syntax::keywords()) {
        const auto text =
            "module t;\nprocessor E { state float " + std::string(word) + " = 0.0; }\n";
        CHECK(compile(SourceFile("test.cyal", text)).program == nullptr);
    }
    for (const auto word : laterElements) {
        CHECK(syntax::isKeyword(word));
        REFUSED("module t;\npub " + std::string(word) + " V { }\n", Code::notSupported, word);
    }
    for (const auto& role : roles)
        CHECK(syntax::isKeyword(role.name));
    std::set<std::string> numbers, names;
    for (const auto& code : diagnosticCodes) {
        CHECK(numbers.insert(codeText(code.code)).second);
        CHECK(names.insert(std::string(code.name)).second);
        CHECK(!code.about.empty());
    }
    // The documentation explains the same ones.
    const auto manual =
        test::readFile(std::filesystem::path(CYAL_EXAMPLES) / ".." / "docs" / "Language.fr.md");
    for (const auto& number : numbers)
        CHECK(manual.find(number) != std::string::npos);
    for (std::size_t at = manual.find("CY0"); at != std::string::npos;
         at = manual.find("CY0", at + 1))
        CHECK(numbers.contains(manual.substr(at, 6)));
}
