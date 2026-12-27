#include "Programs.h"
#include "syntax/Lexer.h"
#include <cmath>
#include <map>
#include <random>
#include <set>
using namespace cyal;
namespace {
std::string edited(const std::string& text, const std::vector<Operation>& operations,
                   const std::string& processor = "E") {
    Document document("test.cyal", text);
    const auto result = document.edit(document.revision(), processor, operations);
    if (!result.message.empty())
        std::cerr << result.message << '\n';
    CHECK(result.status == EditStatus::applied);
    return document.source().text();
}
EditStatus status(const std::string& text, const Operation& operation) {
    Document document("test.cyal", text);
    const auto result = document.edit(1, "E", {operation});
    if (result.status != EditStatus::applied) {
        CHECK_EQUAL(document.source().text(), text);
        CHECK(result.status == EditStatus::unchanged || !result.message.empty());
    }
    return result.status;
}
const std::string gain =
    "module t;\nprocessor G { in audio<1> x id(\"in\"); out audio<1> y; param float "
    "g = 0.5 id(\"level\"); sample { y = x * g; } }\n";
// The body of an effect made of a graph.
std::string effect(const std::string& body) {
    return gain + "pub effect E {" + body + "}\n";
}
} // namespace
TEST(Edit, placesFollowTheStyleOfTheFile) {
    // Comments at the end of a line stay with the statement they explain.
    CHECK_EQUAL(
        edited(effect("\n  in audio<1> i;\n  out audio<1> o;\n\n  node a = G(); // first\n\n"
                      "  graph {\n    i -> a.x; // in\n    a.y -> o; // out\n  }\n"),
               {InsertNode{"G", "b", "a/y", "o", {}, {}}}),
        effect("\n  in audio<1> i;\n  out audio<1> o;\n\n  node a = G(); // first\n"
               "  node b = G();\n\n"
               "  graph {\n    i -> a.x; // in\n    a.y -> b.x; // out\n    b.y -> o;\n  }\n"));
    // Tabs, Windows line endings, and a graph that is still empty.
    CHECK_EQUAL(
        edited(effect("\r\n\tin audio<1> i;\r\n\tout audio<1> o;\r\n\tgraph {\r\n\t}\r\n"),
               {AddNode{"G", "a", "first"}, Connect{"i", "first/in"}, Connect{"first/y", "o"}}),
        effect("\r\n\tin audio<1> i;\r\n\tout audio<1> o;\r\n"
               "\tnode a = G() id(\"first\");\r\n\tgraph {\r\n"
               "\t\ti -> a.x;\r\n\t\ta.y -> o;\r\n\t}\r\n"));
    // Everything on one line.
    CHECK_EQUAL(
        edited(effect(" in audio<1> i; out audio<1> o; graph {} "),
               {AddNode{"G", "a", {}}, Connect{"i", "a/in"}, Connect{"a/y", "o"}}),
        effect(" in audio<1> i; out audio<1> o; node a = G(); graph { i -> a.x; a.y -> o; } "));
    CHECK_EQUAL(edited(effect("graph {}"), {AddNode{"G", {}, {}}}),
                effect(" node g = G();graph {}"));
}
TEST(Edit, commentsAreNeverDeleted) {
    const auto text =
        effect("\n    in audio<1> i; out audio<1> o;\n"
               "    // before\n    node a /* name */ = G() // type\n        ; // after\n"
               "    publish a . /* which */ g as p id(\"p\");\n"
               "    graph {\n        i -> a.x;\n"
               "        a // from\n            .y -> o; i -> o;\n    }\n");
    CHECK_EQUAL(edited(text, {RemoveNode{"a"}}),
                effect("\n    in audio<1> i; out audio<1> o;\n"
                       "    // before\n    /* name */ // type\n    // after\n"
                       "    /* which */\n"
                       "    graph {\n"
                       "        // from\n        i -> o;\n    }\n"));
    CHECK_EQUAL(
        edited(text, {RenameNode{"a", "b"}}),
        effect("\n    in audio<1> i; out audio<1> o;\n"
               "    // before\n    node b /* name */ = G() id(\"a\") // type\n        ; // after\n"
               "    publish b . /* which */ g as p id(\"p\");\n"
               "    graph {\n        i -> b.x;\n"
               "        b // from\n            .y -> o; i -> o;\n    }\n"));
}
TEST(Edit, connectingReplacesTheCable) {
    const std::string start =
        "\n    in audio<1> i;\n    out audio<1> o;\n    node a = G();\n    node b = "
        "G();\n    graph {\n";
    const auto text = effect(start + "        i -> a.x;\n        a.y -> o; // main\n    }\n");
    CHECK_EQUAL(edited(text, {Connect{"b/y", "o"}}),
                effect(start + "        i -> a.x;\n        b.y -> o; // main\n    }\n"));
    CHECK_EQUAL(edited(text, {Disconnect{"i", "a/in"}}),
                effect(start + "        a.y -> o; // main\n    }\n"));
    // A draft where the text feeds the same end twice.
    CHECK_EQUAL(
        edited(effect(start + "        a.y -> o;\n        i -> o;\n        b.y -> o;\n    }\n"),
               {Connect{"i", "o"}}),
        effect(start + "        i -> o;\n    }\n"));
}
TEST(Edit, aNodeIsInsertedInACableOfItsKind) {
    const std::string types =
        "module t;\nmidiEffect M { in audio<1> side; in midi x; out midi y; event x { y.send(x); } "
        "}\nmidiEffect Two { in midi x; in midi z; out midi y; event x { y.send(x); } }\n";
    const auto keys = [&](const std::string& body) {
        return types + "pub midiEffect E {" + body + "}\n";
    };
    const std::string ports = "\n    in midi i;\n    out midi o;\n    in transport s;\n";
    const auto text = keys(ports + "    graph {\n        i -> o;\n    }\n");
    CHECK_EQUAL(edited(text, {InsertNode{"M", "m", "i", "o", {}, {}}}),
                keys(ports + "    node m = M();\n    graph {\n        i -> m.x;\n"
                             "        m.y -> o;\n    }\n"));
    CHECK(status(text, InsertNode{"Two", "m", "i", "o", {}, {}}) == EditStatus::ambiguous);
    CHECK(status(text, InsertNode{"M", "m", "s", "o", {}, {}}) == EditStatus::unknownElement);
}
TEST(Edit, controlsHaveTheirOwnCables) {
    const std::string types = "module t;\nprocessor Follow { in audio<1> x; out control level; out "
                              "audio<1> y; sample { y "
                              "= x; level = x; } }\nprocessor Half { in audio<1> x; out audio<1> "
                              "y; sample { y = x; } }\n";
    const auto keys = [&](const std::string& body) {
        return types + "pub effect E {" + body + "}\n";
    };
    const std::string ports = "\n    in audio<1> i;\n    out audio<1> o;\n    out control c;\n"
                              "    node f = Follow();\n";
    const auto text = keys(ports + "    graph {\n        i -> f.x;\n        f.y -> o;\n    }\n");
    const auto wired = keys(ports + "    graph {\n        i -> f.x;\n        f.y -> o;\n"
                                    "        f.level -> c;\n    }\n");
    CHECK_EQUAL(edited(text, {Connect{"f/level", "c"}}), wired);
    Document document("test.cyal", wired);
    CHECK(document.isValid());
    const auto graph = document.graph("E");
    CHECK(graph && graph->cables.size() == 3 && graph->cables[2].from == "f/level");
    // Nothing goes inside: a processor receives no control yet.
    const auto refused = document.edit(1, "E", {InsertNode{"Half", "h", "f/level", "c", {}, {}}});
    CHECK(refused.status == EditStatus::unknownElement);
    CHECK_EQUAL(refused.message, "'Half' has no control input");
}
TEST(Edit, aVoiceComesWithItsCopies) {
    const std::string voice =
        "module t;\nvoice V { in note note; out audio<1> y; sample { y = 0.0; "
        "note.end(); } }\n";
    const auto keys = [&](const std::string& body) {
        return voice + "pub instrument E {\n    in midi i;\n    out audio<1> o;\n" + body +
               "    graph {\n    }\n}\n";
    };
    CHECK_EQUAL(edited(keys({}), {AddNode{"V", {}, "main"}}),
                keys("    node v = V() voices(16) id(\"main\");\n"));
    // A copy has the same rules, whatever is written between them.
    const std::string first = "    node v = V() voices(4) /* four */ mode(mono) // one\n        "
                              "glide(0.5);\n";
    const auto copied = edited(keys(first), {CopyNode{"v", {}}, Connect{"i", "v2/note"}});
    CHECK(copied.find("    node v2 = V() voices(4) mode(mono) glide(0.5);\n") != std::string::npos);
    CHECK(copied.find("i -> v2.note;") != std::string::npos);
    CHECK(test::valid(copied) != nullptr);
}
TEST(Edit, theResourcesOfANodeAreGiven) {
    // One of a node, and the one that another node publishes.
    const std::string types =
        "module t;\nprocessor Reader { in audio<1> x; out audio<1> y; resource sample tone "
        "id(\"tone\"); sample { y = tone.read(x[0]); } }\nprocessor Inside { in audio<1> x; out "
        "audio<1> y; node r = Reader(); publish r.tone as heart id(\"heart\"); graph { x -> r.x; "
        "r.y -> y; } }\npub effect E {\n    in audio<1> i;\n    out audio<1> o;\n    resource "
        "sample own id(\"main\");\n";
    const std::string graph = "    graph {\n        i -> o;\n    }\n}\n";
    const auto text = types + graph;
    Document document("test.cyal", text);
    CHECK(document.isValid());
    const auto edit = [&](const std::vector<Operation>& operations) {
        const auto result = document.edit(document.revision(), "E", operations);
        CHECK(result.status == EditStatus::applied);
        CHECK(document.isValid()); // A gesture never leaves a node without its sound.
    };
    // Added, inserted, copied: published, with a free name.
    edit({AddNode{"Reader", {}, {}}, InsertNode{"Inside", {}, "i", "o", {}, {}},
          CopyNode{"reader", {}}});
    CHECK_EQUAL(document.source().text(),
                types + "    node reader = Reader();\n    node inside = Inside();\n"
                        "    node reader2 = Reader();\n"
                        "    publish reader2.tone as tone2 id(\"tone2\");\n"
                        "    publish inside.heart as heart id(\"heart\");\n"
                        "    publish reader.tone as tone id(\"tone\");\n"
                        "    graph {\n        i -> inside.x;\n        inside.y -> o;\n    }\n}\n");
    // A cable takes its place, and leaves it again.
    const auto before = document.source().text();
    edit({Connect{"main", "inside/heart"}});
    CHECK(document.source().text().find("own -> inside.heart;") != std::string::npos);
    CHECK(document.source().text().find("publish inside") == std::string::npos);
    CHECK_EQUAL(document.program()->find("E")->resources.size(), 3u);
    const auto shown = document.graph("E");
    CHECK(std::any_of(shown->cards.begin(), shown->cards.end(), [](const auto& card) {
        return card.kind == CardKind::resource && card.id == "main" && card.name == "own";
    }));
    CHECK(shown->cables.back().from == "main" && shown->cables.back().to == "inside/heart");
    edit({Disconnect{"main", "inside/heart"}});
    CHECK_EQUAL(document.program()->find("E")->resources.size(), 4u);
    edit({RemoveNode{"inside"}, RemoveNode{"reader"}, RemoveNode{"reader2"}, Connect{"i", "o"}});
    CHECK_EQUAL(document.source().text(), text);
    // Neither inside of its cable.
    edit({AddNode{"Reader", {}, {}}, Connect{"main", "reader/tone"}});
    CHECK(document
              .edit(document.revision(), "E",
                    {InsertNode{"Reader", {}, "main", "reader/tone", {}, {}}})
              .status == EditStatus::invalidValue);
}
TEST(Edit, namesAndIdentifiersAreFree) {
    const auto text =
        effect("in audio<1> i; out audio<1> sample2 id(\"g2\"); node g = G(); node a3 = G() "
               "id(\"main\"); node a = G() id(\"a4\"); graph {}");
    Document document("test.cyal", text);
    const auto result =
        document.edit(1, "E", {AddNode{"G", {}, {}}, CopyNode{"main", {}}, CopyNode{"a4", "z"}});
    CHECK(result.created == (std::vector<std::string>{"g3", "a2", "z"}));
    CHECK(document.isValid());
    CHECK(document.source().text().find("node a2 = G() id(\"a2\");") != std::string::npos);
    // The name of the copy is free as a name, not as an identifier.
    CHECK_EQUAL(document.edit(document.revision(), "E", {CopyNode{"main", "a4"}}).created.at(0),
                "main-2");
    CHECK(document.isValid());
}
TEST(Edit, refusals) {
    const auto text =
        effect("in audio<1> i; out audio<1> o; out audio<2> w; node a = G(); graph { i -> a.x; }");
    using Status = EditStatus;
    CHECK(status(text, AddNode{"Nothing", {}, {}}) == Status::unknownElement);
    CHECK(status(text, AddNode{"G", "a", {}}) == Status::nameTaken);
    CHECK(status(text, AddNode{"G", "b", "i"}) == Status::nameTaken);
    CHECK(status(text, AddNode{"G", "b", "a/b"}) == Status::invalidValue);
    CHECK(status(text, AddNode{"G", "sample", {}}) == Status::invalidValue);
    CHECK(status(text, AddNode{"G", "b; node c", {}}) == Status::invalidValue);
    CHECK(status(text, RenameNode{"a", "o"}) == Status::nameTaken);
    CHECK(status(text, RenameNode{"a", "2"}) == Status::invalidValue);
    CHECK(status(text, RenameNode{"a", "a"}) == Status::unchanged);
    CHECK(status(text, RenameNode{"i", "b"}) == Status::unknownElement);
    CHECK(status(text, Connect{"i", "a"}) == Status::unknownElement);
    CHECK(status(text, Connect{"i", "a/x"}) == Status::unknownElement); // Its identifier is "in".
    CHECK(status(text, Connect{"i", "a/"}) == Status::unknownElement);
    CHECK(status(text, Disconnect{"a/y", "o"}) == Status::unknownElement);
    CHECK(status(text, InsertNode{"G", "b", "a/y", "o", {}, {}}) == Status::unknownElement);
    CHECK(status(text, InsertNode{"E", "b", "i", "a/in", {}, {}}) == Status::ambiguous);
    CHECK(status(text, InsertNode{"E", "b", "i", "a/in", "i", "o"}) ==
          Status::applied); // Recursive draft.
    CHECK(status(text, MoveCard{"a", std::nan(""), 0}) == Status::invalidValue);
    CHECK(status(text, MoveCard{"b", 0, 0}) == Status::unknownElement);
    CHECK(status(effect("sample {}"), AddNode{"G", {}, {}}) == Status::notAGraph);
    CHECK(status(effect("node a = ; graph {}"), AddNode{"G", {}, {}}) == Status::unreadable);
    CHECK(status("module t;", AddNode{"G", {}, {}}) == Status::unknownElement);
}
namespace {
// The same tokens, written by authors with different habits.
std::string restyled(const std::string& text, int style) {
    const SourceFile source("base", text);
    std::vector<Diagnostic> ignored;
    std::string result;
    int number = 0;
    for (const auto& token : syntax::tokenize(source, ignored)) {
        auto word = std::string(source.slice(token.span));
        const bool space = token.kind == syntax::TokenKind::whitespace;
        const bool comment = token.kind == syntax::TokenKind::lineComment;
        const auto count = std::to_string(++number);
        if (style == 1 && space) // Windows line endings.
            for (std::size_t i = 0; (i = word.find('\n', i)) != std::string::npos; i += 2)
                word.insert(i, "\r");
        if (style == 2 && space) // Tabs.
            for (std::size_t i; (i = word.find("    ")) != std::string::npos;)
                word.replace(i, 4, "\t");
        if (style == 3) // One line.
            word = space ? " " : comment ? "/*" + word + "*/" : word;
        if (style == 4 && !space && !comment) // A comment behind every word.
            word += "/*" + count + "*/";
        if (style == 5 && !space && !comment) // A line for every word.
            word += "//" + count + "\n";
        if (style == 6 && !space && !comment) // Comments on several lines.
            word +=
                count.size() % 2 ? "/* " + count + "\n*/" : "\n/*" + count + "*/ //" + count + "\n";
        result += word;
    }
    return result;
}
std::multiset<std::string> comments(const std::string& text) {
    const SourceFile source("text", text);
    std::vector<Diagnostic> ignored;
    std::multiset<std::string> all;
    for (const auto& token : syntax::tokenize(source, ignored))
        if (token.kind == syntax::TokenKind::lineComment ||
            token.kind == syntax::TokenKind::blockComment) {
            auto word = std::string(source.slice(token.span));
            while (word.ends_with('\r'))
                word.pop_back();
            all.insert(word);
        }
    return all;
}
// What the effect should be, kept without any text.
struct Reference {
    struct Node {
        std::string name, type;
        bool written; // Its identifier.
    };
    std::map<std::string, Node> nodes;
    std::map<std::string, std::string> cables; // From, by fed end.
    std::map<std::string, std::string> published{{"first", "lead"}};
    bool uses(const std::string& address, const std::string& node) const {
        return address.starts_with(node + '/');
    }
    std::string named(const std::string& address) const {
        const auto slash = address.find('/');
        if (slash == std::string::npos)
            return address;
        const auto& node = nodes.at(address.substr(0, slash));
        const auto port = address.substr(slash + 1);
        return node.name + '.' + (port == "in" ? "x" : port == "level" ? "g" : port);
    }
    // Written again from nothing, to compare the sound.
    std::string text() const {
        std::string body =
            " in audio<1> i; in audio<1> j; out audio<1> o; out audio<1> q; param float "
            "own = 0.75 range(0.0, 1.0) id(\"own\"); ";
        for (const auto& [id, node] : nodes)
            body += "node " + node.name + " = " + node.type + "() id(\"" + id + "\"); ";
        for (const auto& [id, name] : published)
            body += "publish " + nodes.at(id).name + ".g as " + name + " id(\"" + name + "\"); ";
        body += "graph { ";
        for (const auto& [to, from] : cables)
            body += named(from) + " -> " + named(to) + "; ";
        return body + "} ";
    }
};
const std::string library =
    "// Library\nmodule t;\n\n/* One gain. */\nprocessor G {\n    in audio<1> x id(\"in\");\n"
    "    out audio<1> y;\n    param float g = 0.5 range(0.0, 1.0) id(\"level\"); // linear\n\n"
    "    sample { y = x * g; }\n}\nprocessor M {\n    in audio<1> a;\n    in audio<1> b;\n"
    "    out audio<1> y;\n\n    sample { y = a - b; } // difference\n}\n";
const std::string start =
    library +
    "\n// Edited\npub effect E {\n    in audio<1> i;\n    in audio<1> j;\n"
    "    out audio<1> o; // left\n    out audio<1> q;\n"
    "    param float own = 0.75 range(0.0, 1.0) id(\"own\");\n\n"
    "    // Nodes\n    node one = G() id(\"first\"); // the first\n    node mix = M();\n\n"
    "    publish one.g as lead id(\"lead\"); /* shown */\n\n"
    "    graph {\n        // Cables\n        i -> one.x; // input\n        one.y -> mix.a;\n"
    "        j -> mix.b;\n        mix.y -> o; // output\n        own -> one.g;\n    }\n}\n";
std::vector<std::vector<float>> sound(const std::shared_ptr<const Program>& program) {
    const auto instance = Instance::create(program, "E");
    return render(*instance, {{1.f, 0.25f, -3.f}, {0.5f, 2.f, 7.f}}, 3, {}, 2).outputs;
}
} // namespace
TEST(Edit, randomGesturesMatchAReferenceInEveryStyle) {
    std::mt19937 random(20261227);
    const auto below = [&](std::size_t limit) {
        return static_cast<std::size_t>(random() % limit);
    };
    int gestures = 0, valid = 0, invalid = 0;
    for (int round = 0; round < 210; ++round) {
        const int style = round % 7;
        // One source per setting: the first node is published, so it receives no cable.
        const auto text = restyled(test::replaced(start, "        own -> one.g;\n", ""), style);
        const auto library_ = text.substr(0, text.find("Edited"));
        const auto kept = comments(text);
        Document document("random.cyal", text);
        CHECK(document.isValid());
        Reference reference;
        reference.nodes = {{"first", {"one", "G", true}}, {"mix", {"mix", "M", false}}};
        reference.cables = {
            {"first/in", "i"}, {"mix/a", "first/y"}, {"mix/b", "j"}, {"o", "mix/y"}};
        int created = 0, steps = 0;
        for (int step = 0; step < 12; ++step) {
            const auto anyNode = [&] {
                auto found = reference.nodes.begin();
                std::advance(found, below(reference.nodes.size()));
                return found;
            };
            const auto fresh = [&] { return "n" + std::to_string(++created); };
            std::vector<std::string> from{"i", "j"}, to{"o", "q"};
            for (const auto& [id, node] : reference.nodes) {
                from.push_back(id + "/y");
                to.push_back(id + (node.type == "G" ? "/in" : "/a"));
                if (node.type == "M")
                    to.push_back(id + "/b");
            }
            Operation operation;
            const auto choice = below(8);
            if (choice == 0 || reference.nodes.empty()) {
                const auto name = fresh();
                const std::string type = below(2) ? "G" : "M";
                operation = AddNode{type, name, {}};
                reference.nodes[name] = {name, type, false};
            } else if (choice == 1) {
                const auto original = anyNode()->second;
                const auto id = anyNode()->first;
                const auto name = fresh();
                operation = CopyNode{id, name};
                reference.nodes[name] = {name, reference.nodes.at(id).type,
                                         reference.nodes.at(id).written};
            } else if (choice == 2 && !reference.cables.empty()) {
                auto cable = reference.cables.begin();
                std::advance(cable, below(reference.cables.size()));
                const auto [end, source] = *cable;
                const auto name = fresh();
                operation = InsertNode{"G", name, source, end, {}, {}};
                reference.nodes[name] = {name, "G", false};
                reference.cables[end] = name + "/y";
                reference.cables[name + "/in"] = source;
            } else if (choice == 3) {
                const auto node = anyNode();
                const auto name = fresh();
                operation = RenameNode{node->first, name};
                node->second.name = name;
                node->second.written = true;
            } else if (choice == 4) {
                const auto id = anyNode()->first;
                operation = RemoveNode{id};
                std::erase_if(reference.cables, [&](const auto& cable) {
                    return reference.uses(cable.first, id) || reference.uses(cable.second, id);
                });
                reference.nodes.erase(id);
                reference.published.erase(id);
            } else if (choice == 5 && !reference.cables.empty()) {
                auto cable = reference.cables.begin();
                std::advance(cable, below(reference.cables.size()));
                operation = Disconnect{cable->second, cable->first};
                reference.cables.erase(cable);
            } else {
                const Connect connect{from[below(from.size())], to[below(to.size())]};
                operation = connect;
                reference.cables[connect.to] = connect.from;
            }
            const auto result = document.edit(document.revision(), "E", {operation});
            CHECK(result.status == EditStatus::applied || result.status == EditStatus::unchanged);
            steps += result.status == EditStatus::applied;
            ++gestures;
            const auto& now = document.source().text();
            CHECK(now.starts_with(library_));
            CHECK(comments(now) == kept);
            CHECK(std::none_of(document.diagnostics().begin(), document.diagnostics().end(),
                               [](const Diagnostic& d) { return static_cast<int>(d.code) < 400; }));
            if (style == 0)
                CHECK(now.find(" \n") == std::string::npos &&
                      now.find("\n\n\n") == std::string::npos);
            const auto graph = document.graph("E");
            CHECK(graph && graph->editable);
            std::map<std::string, std::string> names, cables;
            for (const auto& card : graph->cards)
                if (card.kind == CardKind::node)
                    names[card.id] = card.name + ':' + card.type;
            for (const auto& cable : graph->cables)
                CHECK(cables.emplace(cable.to, cable.from).second);
            std::map<std::string, std::string> expected;
            for (const auto& [id, node] : reference.nodes) {
                expected[id] = node.name + ':' + node.type;
                CHECK((now.find("id(\"" + id + "\")") != std::string::npos) == node.written ||
                      style >= 4);
            }
            CHECK(names == expected);
            CHECK(cables == reference.cables);
            const auto rewritten = compile(
                SourceFile("reference", library + "pub effect E {" + reference.text() + "}"));
            CHECK_EQUAL(document.isValid(), rewritten.program != nullptr);
            (document.isValid() ? valid : invalid) += 1;
            if (document.isValid() && rewritten.program)
                CHECK(sound(document.program()) == sound(rewritten.program));
        }
        const auto last = document.source().text();
        for (int i = 0; i < steps; ++i)
            CHECK(document.undo());
        CHECK(!document.undo());
        CHECK(document.source().text() == text);
        CHECK(document.isValid());
        while (document.redo())
            --steps;
        CHECK_EQUAL(steps, 0);
        CHECK(document.source().text() == last);
    }
    CHECK_EQUAL(gestures, 210 * 12);
    CHECK(valid > 500 && invalid > 100); // Both kinds of drafts were really exercised.
}
TEST(Edit, damagedTextsAreNeverMadeWorse) {
    std::mt19937 random(99);
    const auto text = test::trimText();
    int applied = 0, refused = 0;
    for (int round = 0; round < 3000; ++round) {
        auto damaged = text;
        for (std::uint32_t i = 0, count = random() % 3; i < count; ++i) {
            const auto at = random() % damaged.size();
            random() % 2 ? damaged.erase(at, 1 + random() % 9)
                         : damaged.insert(at, 1, " ;{}\"/*.\n"[random() % 9]);
        }
        Document document("damaged.cyal", damaged);
        const auto before = comments(damaged);
        const std::vector<Operation> choices{
            InsertNode{"Level", {}, "main-level/y", "result", {}, {}}, RemoveNode{"main-level"},
            RenameNode{"main-level", "other"}, CopyNode{"main-level", {}},
            Connect{"source", "result"}};
        const auto result = document.edit(1, "Trim", {choices[random() % choices.size()]});
        CHECK(comments(document.source().text()) == before);
        if (result.status == EditStatus::applied) {
            ++applied;
            CHECK(document.undo());
        } else {
            ++refused;
        }
        CHECK(document.source().text() == damaged);
    }
    CHECK(applied > 300 && refused > 300);
}
