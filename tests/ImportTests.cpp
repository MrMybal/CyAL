#include "Engines.h"
#include "Files.h"
#include <map>
// Programs made of several files.
using namespace cyal;
using Code = DiagnosticCode;
namespace {
using Out = std::vector<float>;
// Files in memory, by module.
struct Files {
    std::map<std::string, std::string, std::less<>> texts;
    mutable std::map<std::string, int, std::less<>> asked;
    [[nodiscard]] Finder finder() const {
        return [this](std::string_view module) -> FoundModule {
            ++asked[std::string(module)];
            const auto found = texts.find(module);
            if (found == texts.end())
                return {};
            return {std::make_shared<const SourceFile>(found->first + ".cyal", found->second), {}};
        };
    }
    [[nodiscard]] Compilation compile(const std::string& text,
                                      const std::shared_ptr<const Program>& previous = {}) const {
        return cyal::compile(SourceFile("main.cyal", text), previous, finder());
    }
    [[nodiscard]] std::shared_ptr<const Program> valid(const std::string& text) const {
        const auto result = compile(text);
        for (const auto& d : result.diagnostics)
            std::cerr << format(SourceFile("main.cyal", text), d, result.imported);
        CHECK(result.program != nullptr);
        return result.program;
    }
    // The errors, as "file: code at 'text'", the notes between parentheses.
    [[nodiscard]] std::vector<std::string> errors(const std::string& text) const {
        const auto result = compile(text);
        CHECK(result.program == nullptr);
        const SourceFile main("main.cyal", text);
        const auto place = [&](std::uint32_t file, Span span) {
            CHECK(file <= result.imported.size());
            const auto& source = file ? *result.imported[file - 1] : main;
            return source.name() + " '" + std::string(source.slice(span)) + "'";
        };
        std::vector<std::string> all;
        for (const auto& d : result.diagnostics) {
            auto one = std::to_string(static_cast<int>(d.code)) + " " + place(d.file, d.span);
            for (const auto& note : d.notes)
                one += " (" + place(note.file, note.span) + ")";
            all.push_back(one);
        }
        return all;
    }
};
using Errors = std::vector<std::string>;
const std::string color =
    "module studio.color;\n"
    "const float twice = 2.0;\n"
    "pub const int width = 2;\n"
    "float hidden(float v) { return v * twice; }\n"
    "pub float bend(float v, float drive) { return hidden(v) * drive; }\n"
    "processor Half { in audio<2> x; out audio<2> y; sample { y = x * 0.5; } }\n"
    "pub effect Drive { in audio<2> x; out audio<2> y; param float drive = 1.0 range(0.0, 4.0) "
    "id(\"drive\");\n"
    " node half = Half(); graph { x -> half.x; half.y -> y; } }\n"
    "pub effect Bend { in audio<2> x; out audio<2> y; param float drive = 1.0 range(0.0, 4.0) "
    "id(\"drive\");\n"
    " state audio<2> last = 0.0; sample { y = bend(x, drive) + last; last = x; } }\n";
// A module that imports others.
std::string importing(const std::string& imports, const std::string& body) {
    return "module app;\n" + imports + "\npub effect E {\n in audio<2> x;\n out audio<2> y;\n" +
           body + "\n}\n";
}
} // namespace

TEST(Import, everyKindOfElement) {
    const Files files{{{"studio.color", color}}, {}};
    const auto program = files.valid(importing(
        "import studio.color.{bend, Bend, width};",
        " state delay<width> line(width);\n sample { line.write(x); y = bend(line.read(1.0), "
        "3.0) + float(width); }"));
    CHECK(test::everywhere(program, {{1, 2, 3}, {0, -1, 0}}, 3).outputs ==
          (std::vector<Out>{{2, 8, 14}, {2, 2, -4}}));
    // As a node, with its own private parts, its parameters and its memory.
    const auto graph = files.valid(importing(
        "import studio.color.Bend;\nimport studio.color.Drive;",
        " node bend = Bend() id(\"b\"); node drive = Drive(); publish bend.drive as d id(\"d\");\n"
        " graph { x -> bend.x; bend.y -> drive.x; drive.y -> y; }"));
    const std::vector<ParameterEvent> events{{1, 0, 2.0}};
    CHECK(test::everywhere(graph, {{1, 2, 3}, {0, 0, 1}}, 3, {events, {}, {}, {}}).outputs ==
          (std::vector<Out>{{1, 4.5f, 7}, {0, 0, 2}}));
    // Only what the text itself shares is offered to the host.
    CHECK_EQUAL(graph->module(), "app");
    CHECK_EQUAL(graph->entries().size(), std::size_t{1});
    const auto& entry = graph->entries()[0];
    CHECK_EQUAL(entry.path, "app/E");
    CHECK_EQUAL(entry.instances[0].path, "app/E/b");
    CHECK_EQUAL(entry.instances[0].type, "Bend");
    CHECK_EQUAL(entry.parameters[0].target, "app/E/b/drive");
}
TEST(Import, filesThatImportOthers) {
    // The same file twice, by two ways: it is read once.
    const Files files{{{"a", "module a;\npub float one(float v) { return v + 1.0; }\n"},
                       {"b", "module b;\nimport a.one;\npub float two(float v) { return "
                             "one(one(v)); }\n"},
                       {"c", "module c;\nimport a.one;\nimport b.two;\npub float three(float v) { "
                             "return one(two(v)); }\n"}},
                      {}};
    const auto text =
        importing("import c.three;\nimport a.one;", " sample { y = three(x) * one(x); }");
    const auto result = files.compile(text);
    CHECK(result.program && result.diagnostics.empty());
    CHECK_EQUAL(result.imported.size(), std::size_t{3});
    CHECK(files.asked == (std::map<std::string, int, std::less<>>{{"a", 1}, {"b", 1}, {"c", 1}}));
    CHECK(test::everywhere(result.program, {{1, 2}, {0, -1}}, 2).outputs ==
          (std::vector<Out>{{8, 15}, {3, 0}}));
    // What a file imports is not given to those that import it.
    CHECK(files.errors(importing("import b.one;", " sample { y = one(x); }")) ==
          (Errors{"305 main.cyal 'one'", "305 main.cyal 'one'"}));
}
TEST(Import, theSamePrivateNamesInTwoFiles) {
    const std::string scale =
        "const float k = K; float f(float v) { return v * k; }\n"
        "processor P { in audio<1> x; out audio<1> y; sample { y = f(x) + k; } }\n";
    const Files files{{{"a", "module a;\n" + test::replaced(scale, "K", "2.0") +
                                 "pub float fa(float v) { return f(v); }\n"
                                 "pub processor A { in audio<1> x; out audio<1> y; node p = P();"
                                 " graph { x -> p.x; p.y -> y; } }\n"}},
                      {}};
    const auto program = files.valid(
        "module app;\nimport a.{fa, A};\n" + test::replaced(scale, "K", "10.0") +
        "pub processor E { in audio<1> x; out audio<1> y; out audio<1> z; node p = P();"
        " node a = A(); node q = Q(); graph { x -> p.x; x -> a.x; p.y -> y; a.y -> q.x; q.y -> z; "
        "} }\n"
        "processor Q { in audio<1> x; out audio<1> y; sample { y = x + fa(x) + f(x); } }\n");
    CHECK(test::everywhere(program, {{1, 2}}, 2).outputs == (std::vector<Out>{{20, 30}, {52, 78}}));
}
TEST(Import, whatIsWrongIsExplained) {
    Files files{{{"studio.color", color}, {"other", "module another;\n"}}, {}};
    const std::string body = " sample { y = x; }";
    CHECK(files.errors(importing("import studio.colour.bend;", body)) ==
          Errors{"305 main.cyal 'studio.colour'"});
    CHECK(files.errors(importing("import studio.color.bent;", body)) ==
          Errors{"305 main.cyal 'bent'"});
    CHECK(files.errors(importing("import studio.color.{Half, twice};", body)) ==
          (Errors{"305 main.cyal 'Half'", "305 main.cyal 'twice'"}));
    CHECK(files.errors(importing("import studio.color.{bend, bend};", body)) ==
          Errors{"301 main.cyal 'bend' (main.cyal 'bend')"});
    CHECK(files.errors(importing("import studio.color.bend;\nfloat bend(float v) { return v; }",
                                 body)) == Errors{"301 main.cyal 'bend' (main.cyal 'bend')"});
    CHECK(files.errors(importing("import other.thing;", body)) == Errors{"305 main.cyal 'other'"});
    CHECK_EQUAL(files.compile(importing("import other.thing;", body)).diagnostics.at(0).message,
                "'other.cyal' gives the module 'another', not 'other'");
    // The host may say more than that a file is missing.
    const auto refused =
        compile(SourceFile("main.cyal", importing("import a.b;", body)), nullptr,
                [](std::string_view) { return FoundModule{nullptr, "two files give 'a'"}; });
    CHECK_EQUAL(refused.diagnostics.at(0).message, "two files give 'a'");
    // Without any way to find files, as with the one of version 0.6.
    CHECK_EQUAL(compile(SourceFile("main.cyal", importing("import a.b;", body))).diagnostics.size(),
                std::size_t{1});
}
TEST(Import, circles) {
    const Files files{{{"a", "module a;\nimport b.f;\npub float g(float v) { return f(v); }\n"},
                       {"b", "module b;\nimport a.g;\npub float f(float v) { return g(v); }\n"},
                       {"c", "module c;\nimport app.E;\npub float h(float v) { return v; }\n"}},
                      {}};
    // The one that closes the circle, then the imports that lead to it.
    CHECK(files.errors(importing("import a.g;", " sample { y = g(x); }")) ==
          (Errors{"308 main.cyal 'a' (b.cyal 'a')", "308 a.cyal 'b' (b.cyal 'a')",
                  "307 b.cyal 'a'"}));
    CHECK(files.errors(importing("import c.h;", " sample { y = h(x); }")) ==
          (Errors{"308 main.cyal 'c' (c.cyal 'app')", "307 c.cyal 'app'"}));
    CHECK(files.errors(importing("import app.E;", " sample { y = x; }")) ==
          Errors{"307 main.cyal 'app'"});
    const auto message = files.compile(importing("import a.g;", " sample { y = g(x); }"));
    CHECK(message.diagnostics.back().message.ends_with("a -> b -> a"));
}
TEST(Import, errorsOfAnImportedFile) {
    // In its text, then in its meaning. The report shows each file.
    Files files{{{"a", "module a;\npub float g(float v) { return v }\n"},
                 {"b", "module b;\npub float f(float v) { return w; }\n"},
                 {"c", "module c;\nimport b.f;\npub float h(float v) { return f(v); }\n"},
                 {"d", "module d;\npub const float k = 1.0;\nfloat k(float v) { return v; }\n"}},
                {}};
    CHECK(files.errors(importing("import a.g;", " sample { y = g(x); }")) ==
          (Errors{"308 main.cyal 'a' (a.cyal '')", "201 a.cyal ''"}));
    const auto text = importing("import c.h;", " sample { y = h(x); }");
    CHECK(files.errors(text) == (Errors{"308 main.cyal 'c' (b.cyal 'w')",
                                        "308 c.cyal 'b' (b.cyal 'w')", "305 b.cyal 'w'"}));
    const auto result = files.compile(text);
    CHECK_EQUAL(format(SourceFile("main.cyal", text), result.diagnostics.at(0), result.imported),
                "main.cyal:2:8: error CY0308: 'c' has errors\n"
                "    import c.h;\n"
                "           ^\n"
                "b.cyal:2:31: note: no argument or variable is named 'w'; a function only sees "
                "those, the const of its module and sampleRate\n"
                "    pub float f(float v) { return w; }\n"
                "                                  ^\n");
    // The notes of an imported file are its own.
    CHECK(files.errors(importing("import d.k;", " sample { y = x * k; }")) ==
          (Errors{"308 main.cyal 'd' (d.cyal 'k')", "301 d.cyal 'k' (d.cyal 'k')"}));
    // A warning in an imported file is no error.
    files.texts["a"] = "module a;\nprocessor P { in audio<1> x; out audio<1> y; sample { y = x; } }"
                       "\npub processor Q { out audio<1> y; node p = P(); graph { p.y -> y; } }\n";
    const auto warned = files.compile(
        "module t; import a.Q; pub processor E { out audio<1> y; node q = Q(); graph { q.y -> y; "
        "} }");
    CHECK(warned.program != nullptr);
    CHECK_EQUAL(warned.diagnostics.size(), std::size_t{1});
    CHECK(warned.diagnostics.at(0).code == Code::unconnected);
    CHECK_EQUAL(warned.diagnostics.at(0).file, 1u);
    // Nor is it the reason of an error somewhere else.
    CHECK(files.errors("module t; import a.Q; pub processor E { out audio<1> y; node q = Q(); "
                       "graph { q.z -> y; } }") == (Errors{"305 main.cyal 'z'", "551 a.cyal 'p'"}));
    // Not a text, or too large a one.
    files.texts["a"] = "module a;\n// \xFF\n";
    CHECK(files.errors(importing("import a.g;", " sample { y = x; }")) ==
          (Errors{"308 main.cyal 'a' (a.cyal '\xFF')", "105 a.cyal '\xFF'"}));
    files.texts["a"] = "module a;\n" + std::string(SourceFile::maximumSize, ' ');
    CHECK(files.errors(importing("import a.g;", " sample { y = x; }")) ==
          (Errors{"308 main.cyal 'a' (a.cyal '')", "105 a.cyal ''"}));
}
TEST(Import, manyFilesAndManyLevels) {
    const auto chain = [](std::size_t count) {
        Files files;
        for (std::size_t i = 0; i < count; ++i) {
            const auto name = "m" + std::to_string(i), next = "m" + std::to_string(i + 1);
            files.texts[name] =
                "module " + name + ";\n" +
                (i + 1 < count ? "import " + next + ".f" + std::to_string(i + 1) + ";\n" : "") +
                "pub float f" + std::to_string(i) + "(float v) { return " +
                (i + 1 < count ? "f" + std::to_string(i + 1) + "(v)" : std::string("v")) +
                " + 1.0; }\n";
        }
        return files;
    };
    const auto text = importing("import m0.f0;", " sample { y = f0(x); }");
    CHECK(test::everywhere(chain(63).valid(text), {{1}, {0}}, 1).outputs ==
          (std::vector<Out>{{64}, {63}}));
    const auto refused = chain(100).compile(text);
    CHECK(refused.program == nullptr);
    CHECK(refused.diagnostics.back().code == Code::programTooLarge);
    Files wide;
    std::string imports;
    for (int i = 0; i < 300; ++i) {
        const auto name = "w" + std::to_string(i);
        wide.texts[name] =
            "module " + name + ";\npub const float k" + std::to_string(i) + " = 1.0;\n";
        imports += "import " + name + ".k" + std::to_string(i) + ";\n";
        if (i == 255)
            CHECK(wide.compile(importing(imports, " sample { y = x * k255; }")).program != nullptr);
    }
    const auto many = wide.compile(importing(imports, " sample { y = x; }"));
    CHECK(many.program == nullptr && many.diagnostics.at(0).code == Code::programTooLarge);
}
TEST(Import, aChangeOfAnImportedFileChangesTheProgram) {
    Files files{{{"studio.color", color}}, {}};
    const auto text = importing("import studio.color.bend;", " sample { y = bend(x, 1.0); }");
    const auto first = files.compile(text).program;
    CHECK(first != nullptr);
    CHECK(files.compile(text, first).program == first);
    // Spaces and comments do not count, there either.
    files.texts["studio.color"] = "// A comment.\n" + color;
    CHECK(files.compile(text, first).program == first);
    files.texts["studio.color"] = test::replaced(color, "twice = 2.0", "twice = 3.0");
    const auto second = files.compile(text, first).program;
    CHECK(second && second != first);
    CHECK(second && std::string(second->table().source) != first->table().source);
    CHECK(test::everywhere(second, {{1}, {0}}, 1).outputs == (std::vector<Out>{{3}, {0}}));
    // The document follows it, with the same revision.
    Document document("main.cyal", text, {}, files.finder());
    CHECK(document.isValid() && document.revision() == 1);
    files.texts["studio.color"] = "module studio.color;\n";
    document.refresh();
    CHECK(!document.isValid() && document.revision() == 1);
    CHECK(document.program() != nullptr);
    CHECK_EQUAL(document.imported().size(), std::size_t{1});
    document.refresh([](std::string_view) {
        return FoundModule{std::make_shared<const SourceFile>("new.cyal", color), {}};
    });
    CHECK(document.isValid());
    CHECK_EQUAL(document.imported().at(0)->name(), "new.cyal");
}
TEST(Import, aGraphUsesTheTypesOfOtherFiles) {
    const Files files{{{"studio.color", color}}, {}};
    const std::string empty = "module app;\n\npub effect E {\n    in audio<2> x;\n    out audio<2> "
                              "y;\n    graph {\n        x -> y;\n    }\n}\n";
    Document document("main.cyal", empty, {}, files.finder());
    const auto edit = [&](const std::vector<Operation>& operations) {
        const auto result = document.edit(document.revision(), "E", operations);
        if (!result.message.empty())
            std::cerr << result.message << '\n';
        return result.status;
    };
    CHECK(edit({InsertNode{"studio.color.Drive", {}, "x", "y", {}, {}},
                InsertNode{"Bend", {}, "drive/y", "y", {}, {}}}) == EditStatus::unknownElement);
    CHECK_EQUAL(document.source().text(), empty);
    CHECK(edit({InsertNode{"studio.color.Drive", {}, "x", "y", {}, {}},
                InsertNode{"studio.color.Bend", "after", "drive/y", "y", {}, {}},
                AddNode{"Drive", "spare", {}}}) == EditStatus::applied);
    CHECK_EQUAL(
        document.source().text(),
        "module app;\nimport studio.color.Drive;\nimport studio.color.Bend;\n\npub effect E "
        "{\n    in audio<2> x;\n    out audio<2> y;\n    node drive = Drive();\n    node "
        "after = Bend();\n    node spare = Drive();\n    graph {\n        x -> drive.x;\n   "
        "     drive.y -> after.x;\n        after.y -> y;\n    }\n}\n");
    CHECK(document.isValid());
    CHECK(edit({RemoveNode{"spare"}}) == EditStatus::applied);
    CHECK(document.isValid());
    const auto graph = document.graph("E");
    CHECK(graph && graph->cards.size() == 4 && graph->cables.size() == 3);
    CHECK_EQUAL(graph->cards[2].type, "Drive");
    CHECK_EQUAL(graph->cards[2].module, "studio.color");
    CHECK_EQUAL(graph->cards[0].module, "");
    CHECK_EQUAL(graph->cables[1].from, "drive/y");
    // Private, unknown, or a name that already means something here.
    CHECK(edit({AddNode{"studio.color.Half", {}, {}}}) == EditStatus::unknownElement);
    CHECK(edit({AddNode{"studio.sound.Half", {}, {}}}) == EditStatus::unknownElement);
    Document taken("main.cyal", empty + "processor Drive { }\n", {}, files.finder());
    CHECK(taken.edit(1, "E", {AddNode{"studio.color.Drive", {}, {}}}).status ==
          EditStatus::nameTaken);
    CHECK(taken.edit(1, "E", {AddNode{"app.Drive", {}, {}}}).status == EditStatus::applied);
    // Two modules that give the same name: the text can only use one of them.
    const Files both{{{"studio.color", color},
                      {"studio.dirt", test::replaced(color, "studio.color", "studio.dirt")}},
                     {}};
    Document one("main.cyal", empty, {}, both.finder());
    CHECK(one.edit(1, "E", {AddNode{"studio.color.Drive", {}, {}}}).status == EditStatus::applied);
    CHECK(one.edit(one.revision(), "E", {AddNode{"studio.dirt.Drive", {}, {}}}).status ==
          EditStatus::nameTaken);
    CHECK(one.edit(one.revision(), "E", {AddNode{"studio.color.Drive", {}, {}}}).status ==
          EditStatus::applied);
}
TEST(Import, aLibraryReadsFolders) {
    auto folder = test::newFile("-library");
    folder += std::filesystem::path(u8" d\u2019\u00e9t\u00e9");
    std::filesystem::create_directories(folder / "inside");
    const auto write = [&](const char* name, const std::string& text) {
        std::ofstream(folder / name, std::ios::binary) << text;
    };
    write("Any name.cyal", "// First a comment.\n" + color);
    write("nothing.cyal", "processor P { }\n");
    write("notes.txt", "module notes;\n");
    write("inside/deep.cyal", "module deep;\n");
    Library library({folder, folder / "missing", folder / "."});
    CHECK(library.modules() == std::vector<std::string>{"studio.color"});
    CHECK(library.find("studio.color").file != nullptr);
    CHECK(library.find("deep").file == nullptr && library.find("deep").problem.empty());
    const auto text = importing("import studio.color.bend;", " sample { y = bend(x, 1.0); }");
    CHECK(compile(SourceFile("main.cyal", text), nullptr, library.finder()).program != nullptr);
    // Two files for one name: nobody can tell which one is meant.
    write("copy.cyal", color);
    CHECK(library.find("studio.color").file != nullptr);
    library.refresh();
    const auto found = library.find("studio.color");
    CHECK(found.file == nullptr);
    CHECK(found.problem.find("Any name.cyal, ") != std::string::npos);
    CHECK(found.problem.ends_with("copy.cyal"));
    std::filesystem::remove_all(folder);
}
