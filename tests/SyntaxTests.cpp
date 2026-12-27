#include "Programs.h"
#include "syntax/Parser.h"
using namespace cyal;
namespace {
std::string join(const SourceFile& source, const std::vector<syntax::Token>& tokens) {
    std::string text;
    std::uint32_t at = 0;
    for (const auto& token : tokens) {
        CHECK_EQUAL(token.span.begin, at);
        text += source.slice(token.span);
        at = token.span.end;
    }
    return text;
}
struct Parsed {
    SourceFile source;
    std::vector<Diagnostic> diagnostics;
    syntax::File file;
    explicit Parsed(std::string text) : source("test.cyal", std::move(text)) {
        file = syntax::parse(source, diagnostics);
    }
};
} // namespace
TEST(Syntax, tokensGiveTheFileBack) {
    const std::string texts[] = {
        test::trimText(), "", "\xEF\xBB\xBFmodule a; // no line ending",
        "module a;\r\n\t/* kept \xC3\xA9\r\n */ pub processor P { } \r\n\r\n",
        "\" /* @ # 12.3.4 \x01 -> $ \xE2\x82\xAC"};
    for (const auto& text : texts) {
        const Parsed parsed(text);
        CHECK_EQUAL(join(parsed.source, parsed.file.tokens), text);
    }
}
TEST(Syntax, trimTree) {
    const Parsed parsed(test::trimText());
    CHECK(parsed.diagnostics.empty());
    const auto& file = parsed.file;
    CHECK_EQUAL(file.module.text, "demo.level");
    CHECK_EQUAL(file.processors.size(), 2u);
    const auto& level = file.processors[0];
    CHECK_EQUAL(level.name.text, "Level");
    CHECK(level.isPublic && level.role == syntax::Role::processor);
    CHECK_EQUAL(level.parameters[0].id->text, "gain");
    CHECK_EQUAL(level.parameters[0].initial.text, "0.5");
    CHECK_EQUAL(level.parameters[0].range->maximum.text, "2.0");
    CHECK_EQUAL(parsed.source.slice(level.samples[0].items[0].value->span), "x * gain");
    const auto& trim = file.processors[1];
    CHECK(trim.role == syntax::Role::effect);
    CHECK_EQUAL(trim.nodes[0].type.text, "Level");
    CHECK_EQUAL(trim.nodes[0].id->text, "main-level");
    CHECK_EQUAL(trim.graphs[0].items[1].from.node->text, "level");
    CHECK_EQUAL(parsed.source.slice(trim.graphs[0].items[1].span), "level.y -> result");
    const auto comments =
        std::count_if(file.tokens.begin(), file.tokens.end(), [](const syntax::Token& t) {
            return t.kind == syntax::TokenKind::lineComment;
        });
    CHECK_EQUAL(comments, 2);
}
TEST(Syntax, positions) {
    const SourceFile source("a", "one\r\n\xC3\xA9\tx\n");
    CHECK(source.position(0) == (Position{1, 1}));
    CHECK(source.position(5) == (Position{2, 1}));
    CHECK(source.position(7) == (Position{2, 2}));
    CHECK(source.position(8) == (Position{2, 3}));
    CHECK(source.position(10) == (Position{3, 1}));
    CHECK(source.position(999) == (Position{3, 1}));
    CHECK_EQUAL(source.line(1), "one");
    CHECK_EQUAL(source.line(4), "");
}
TEST(Syntax, precedence) {
    const Parsed parsed(test::stereo("y = -x * 2.0 - (x + 1.0) / 3.0 - x;"));
    CHECK(parsed.diagnostics.empty());
    const auto& root = *parsed.file.processors[0].samples[0].items[0].value;
    CHECK(root.symbol == syntax::Operator::subtract);
    CHECK_EQUAL(parsed.source.slice(root.left->span), "-x * 2.0 - (x + 1.0) / 3.0");
    CHECK_EQUAL(parsed.source.slice(root.left->left->span), "-x * 2.0");
    CHECK_EQUAL(parsed.source.slice(root.left->right->left->span), "(x + 1.0)");
}
TEST(Syntax, readingResumesAfterAnError) {
    // One report per mistake, and the declarations around them are still read.
    const Parsed parsed("module a;\n"
                        "processor P {\n"
                        "    in audio<2 x;\n"
                        "    out audio<2> y;\n"
                        "    sample { y = ; y = 1.0; }\n"
                        "}\n"
                        "modulator V { sample { } }\n"
                        "processor Q { out audio<1> y\n"
                        "    sample { y = 0.0 } }\n");
    CHECK_EQUAL(parsed.diagnostics.size(), 5u);
    const std::uint32_t lines[] = {3, 5, 7, 8, 9};
    for (std::size_t i = 0; i < std::min<std::size_t>(5, parsed.diagnostics.size()); ++i)
        CHECK_EQUAL(parsed.source.position(parsed.diagnostics[i].span.begin).line, lines[i]);
    CHECK_EQUAL(parsed.file.processors.size(), 2u);
    CHECK_EQUAL(parsed.file.processors[0].samples[0].items.size(), 2u);
    CHECK_EQUAL(parsed.file.processors[1].name.text, "Q");
}
TEST(Syntax, numbers) {
    const auto accepts = [](const char* text) {
        std::vector<Diagnostic> diagnostics;
        (void)syntax::tokenize(SourceFile("a", text), diagnostics);
        return diagnostics.empty();
    };
    for (const auto* text : {"0.5", "10", "1.0e-3", "2.5E+7", "0.0"})
        CHECK(accepts(text));
    for (const auto* text : {"1.", "1.0f", "1.0e", "1.2.3", "0x10", "1e5"})
        CHECK(!accepts(text));
}
