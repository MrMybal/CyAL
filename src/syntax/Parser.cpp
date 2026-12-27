#include "syntax/Parser.h"
#include "Apart.h"
#include "Formats.h"
#include "Report.h"
#include "Words.h"
#include <algorithm>
#include <charconv>
namespace cyal::syntax {
namespace {
constexpr std::uint32_t maximumDepth = 256;
class Parser {
  public:
    Parser(const SourceFile& source, std::vector<Diagnostic>& diagnostics)
        : source_(source), diagnostics_(diagnostics) {
        file_.tokens = tokenize(source, diagnostics);
        for (const auto& token : file_.tokens)
            if (!isTrivia(token.kind))
                tokens_.push_back(token);
    }
    File run() {
        header();
        while (!atEnd())
            declaration();
        return std::move(file_);
    }
    std::string module() {
        header();
        return failed_ ? std::string() : std::move(file_.module.text);
    }

  private:
    void header() {
        if (accept("module")) {
            const auto start = previous().begin;
            file_.module = qualifiedName();
            endStatement();
            file_.statement = {start, previous().end};
        } else {
            expected("'module' and the name of this module", current().span);
        }
    }
    // --- Tokens ---
    const Token& current() const noexcept {
        return tokens_[at_];
    }
    std::string_view text() const noexcept {
        return source_.slice(current().span);
    }
    bool atEnd() const noexcept {
        return current().kind == TokenKind::endOfFile;
    }
    bool is(std::string_view expected) const noexcept {
        return current().kind != TokenKind::string && !atEnd() && text() == expected;
    }
    void advance() noexcept {
        if (!atEnd())
            ++at_;
    }
    bool accept(std::string_view expected) noexcept {
        if (!is(expected))
            return false;
        advance();
        return true;
    }
    Span previous() const noexcept {
        return at_ ? tokens_[at_ - 1].span : Span{};
    }
    // --- Errors ---
    void error(DiagnosticCode code, Span span, std::string message) {
        // One report per token: what follows a first error is usually its consequence.
        if (reported_ != at_ + 1)
            report(diagnostics_, {code, Severity::error, span, std::move(message), {}, {}});
        reported_ = at_ + 1;
        failed_ = true;
        ++errors_;
    }
    void expected(const std::string& what, Span span) {
        const auto found = atEnd() ? std::string("the end of the file")
                                   : "'" + std::string(source_.slice(current().span)) + "'";
        error(DiagnosticCode::expected, span, "expected " + what + ", found " + found);
    }
    // A missing separator is shown right after the text it should follow.
    bool require(std::string_view symbol) {
        if (accept(symbol))
            return true;
        const auto end = previous().end;
        const auto before = diagnostics_.size();
        expected("'" + std::string(symbol) + "'", {end, end});
        if (symbol == ";" && diagnostics_.size() > before)
            diagnostics_.back().fixes.push_back({{end, end}, ";"});
        return false;
    }
    // Skips to the end of the statement, without leaving the enclosing braces.
    void recover() noexcept {
        for (int depth = 0; !atEnd(); advance()) {
            if (is("{")) {
                ++depth;
            } else if (is("}")) {
                if (depth == 0)
                    return;
                if (--depth == 0) {
                    advance();
                    return;
                }
            } else if (is(";") && depth == 0) {
                advance();
                return;
            }
        }
    }
    void endStatement() {
        if (failed_) {
            recover();
        } else if (!require(";")) {
            // Only the separator is missing when the next word starts another line.
            if (source_.slice({previous().end, current().span.begin}).find('\n') ==
                std::string_view::npos)
                recover();
        }
        failed_ = false;
    }
    void unsupported(std::string_view what) {
        error(DiagnosticCode::notSupported, current().span,
              "'" + std::string(what) + "' is reserved but not supported by this version");
    }
    // --- Shared pieces ---
    Name name(const std::string& what) {
        if (failed_)
            return {};
        if (current().kind == TokenKind::name) {
            Name result{std::string(text()), current().span};
            advance();
            return result;
        }
        if (current().kind == TokenKind::keyword)
            error(DiagnosticCode::expected, current().span,
                  "expected " + what + "; '" + std::string(text()) + "' is a reserved word");
        else
            expected(what, current().span);
        return {};
    }
    // Words after the first point may be reserved ones, as in cy.sample.
    Name qualifiedName() {
        auto result = name("a module name");
        while (!failed_ && accept(".")) {
            if (current().kind != TokenKind::name && current().kind != TokenKind::keyword) {
                expected("a name after '.'", current().span);
                break;
            }
            result.text += '.' + std::string(text());
            result.span.end = current().span.end;
            advance();
        }
        return result;
    }
    Identifier identifier() {
        if (failed_ || !is("id"))
            return std::nullopt;
        advance();
        if (!require("("))
            return std::nullopt;
        if (current().kind != TokenKind::string) {
            expected("a quoted identifier", current().span);
            return std::nullopt;
        }
        auto result = quoted();
        require(")");
        return result;
    }
    // Between the angle brackets: a number of channels, the name of a format such as 5.1, or a
    // constant of the module.
    void channels(TypeName& result) {
        if (!require("<"))
            return;
        const auto count = text();
        const auto span = current().span;
        if (current().kind != TokenKind::number && current().kind != TokenKind::name)
            return expected("a number of channels or a format", span);
        if (current().kind == TokenKind::name || count.find('.') != std::string_view::npos) {
            const auto format = std::find_if(std::begin(formats), std::end(formats),
                                             [&](const Format& f) { return f.name == count; });
            if (format == std::end(formats) && current().kind == TokenKind::name) {
                result.constant = Name{std::string(count), span};
            } else if (format == std::end(formats)) {
                std::string known;
                for (const auto& f : formats)
                    known += (known.empty() ? "" : ", ") + std::string(f.name);
                return error(DiagnosticCode::invalidChannelCount, span,
                             "'" + std::string(count) + "' is not a format; write a number of " +
                                 "channels or one of " + known);
            } else {
                result.channels = format->channels;
                result.text = count;
            }
        } else {
            const auto read =
                std::from_chars(count.data(), count.data() + count.size(), result.channels);
            if (read.ec != std::errc{} || read.ptr != count.data() + count.size() ||
                result.channels < 1 || result.channels > 64)
                return error(DiagnosticCode::invalidChannelCount, span,
                             "an audio signal has 1 to 64 channels");
        }
        advance();
        if (result.text.empty() && result.kind == TypeKind::audio) {
            result.text = result.channels == 1 ? "mono" : result.channels == 2 ? "stereo" : "";
            if (accept(",")) {
                if (!is("discrete"))
                    return expected("'discrete'", current().span);
                advance();
                result.text.clear();
                result.discrete = true;
            }
        }
        require(">");
    }
    // Port, setting or variable. An imported type is accepted where it makes sense only.
    TypeName type(bool imported = false) {
        TypeName result;
        if (failed_)
            return result;
        result.span = current().span;
        if (accept("float")) {
            result.kind = TypeKind::float32;
        } else if (accept("double")) {
            result.kind = TypeKind::float64;
        } else if (accept("bool")) {
            result.kind = TypeKind::boolean;
        } else if (accept("int")) {
            result.kind = TypeKind::int32;
        } else if (imported && accept("delay")) { // Not a reserved word, as the next ones.
            result.kind = TypeKind::delay;
            if (is("<"))
                channels(result);
        } else if (imported && current().kind == TokenKind::name) {
            result.kind = TypeKind::named;
            result.text = text();
            advance();
        } else if (accept("midi")) {
            result.kind = TypeKind::midi;
        } else if (accept("transport")) {
            result.kind = TypeKind::transport;
        } else if (!imported && accept("note")) {
            result.kind = TypeKind::note;
        } else if (accept("control")) {
            result.kind = TypeKind::control;
            if (accept("<")) {
                result.bipolar = is("bipolar");
                if (!result.bipolar && !is("unipolar"))
                    expected("'unipolar' or 'bipolar'", current().span);
                else
                    advance();
                if (!failed_)
                    require(">");
            }
        } else if (accept("choice")) {
            result.kind = TypeKind::choice;
        } else if (accept("audio")) {
            result.kind = TypeKind::audio;
            channels(result);
        } else {
            expected(imported
                         ? "a type (float, double, int, bool, audio<N>, delay or an imported type)"
                         : "a type (audio<N>, midi, note, transport, control, float, double, int "
                           "or bool)",
                     result.span);
        }
        if (failed_)
            result.kind = TypeKind::invalid;
        result.span.end = previous().end;
        return result;
    }
    // [8], after the name of an array.
    ExpressionPtr length() {
        return failed_ ? nullptr : place();
    }
    // The words after a parameter, in any order. Only id has a meaning everywhere.
    std::vector<Attribute> attributes(Identifier& id, std::optional<Range>* range = nullptr) {
        std::vector<Attribute> all;
        while (!failed_ && current().kind == TokenKind::name) {
            if (is("id") && !id) {
                id = identifier();
                continue;
            }
            if (range && !*range && accept("range")) {
                *range = limits();
                continue;
            }
            Attribute attribute;
            attribute.name = name("a word");
            if (!require("("))
                break;
            do
                attribute.values.push_back(value());
            while (!failed_ && accept(","));
            if (!failed_)
                require(")");
            attribute.span = {attribute.name.span.begin, previous().end};
            all.push_back(std::move(attribute));
        }
        return all;
    }
    Attribute::Value value() {
        using Kind = Attribute::Value::Kind;
        Attribute::Value result;
        if (current().kind == TokenKind::string) {
            result.kind = Kind::text;
            result.name = quoted();
        } else if (current().kind == TokenKind::number || is("-")) {
            result.kind = Kind::number;
            result.number = constant();
        } else {
            result.name = name("a word, a number or a quoted text");
            result.id = identifier();
        }
        return result;
    }
    Name quoted() {
        auto inside = text();
        inside.remove_prefix(1);
        if (inside.ends_with('"'))
            inside.remove_suffix(1);
        Name result{std::string(inside), current().span};
        advance();
        return result;
    }
    std::optional<Range> limits() {
        Range range;
        range.span.begin = previous().begin;
        if (require("("))
            range.minimum = constant();
        if (!failed_ && require(","))
            range.maximum = constant();
        if (failed_ || !require(")"))
            return std::nullopt;
        range.span.end = previous().end;
        return range;
    }
    Constant constant() {
        Constant result;
        if (failed_)
            return result;
        result.span = current().span;
        if (is("true") || is("false")) {
            result.text = text();
            advance();
            return result;
        }
        result.negative = accept("-");
        if (current().kind != TokenKind::number) {
            expected("a number", current().span);
            return result;
        }
        result.text = text();
        result.span.end = current().span.end;
        advance();
        return result;
    }
    // --- Declarations ---
    void declaration() {
        failed_ = false;
        if (accept("import")) {
            const auto start = previous().begin;
            file_.imports.push_back(import());
            file_.imports.back().statement = {start, previous().end};
            return;
        }
        const auto errors = errors_;
        Processor processor;
        processor.isPublic = accept("pub");
        if (accept("const"))
            return shared(processor.isPublic);
        if (is("float") || is("double") || is("int") || is("bool"))
            return function(processor.isPublic);
        if (const auto role =
                current().kind == TokenKind::keyword ? indexOf(roles, text()) : std::nullopt) {
            processor.role = static_cast<Role>(*role);
            advance();
        } else {
            if (indexOf(laterElements, text()))
                unsupported(text());
            else
                expected("a processor, an effect, a midiEffect, a controller, an instrument, a "
                         "voice, a function or a const",
                         current().span);
            const auto start = at_;
            recover();
            if (at_ == start)
                advance(); // A closing brace that nothing opened.
            failed_ = false;
            return;
        }
        processor.name = name("a name");
        if (failed_ || !require("{")) {
            recover();
            failed_ = false;
        } else {
            processor.open = previous();
            while (!atEnd() && !is("}"))
                member(processor);
            require("}");
            failed_ = false;
        }
        processor.damaged = errors_ != errors;
        file_.processors.push_back(std::move(processor));
    }
    // const int width = 2;
    void shared(bool isPublic) {
        Shared result;
        result.isPublic = isPublic;
        result.type = type();
        result.name = name("a name");
        if (!failed_ && require("="))
            result.value = expression();
        endStatement();
        file_.constants.push_back(std::move(result));
    }
    // float name(float x, int n) { ... }
    void function(bool isPublic) {
        Function result;
        const auto keyword = current().span;
        result.isPublic = isPublic;
        result.result = type();
        result.name = name("the name of a function");
        if (!failed_ && require("(") && !accept(")")) {
            do {
                auto& argument = result.arguments.emplace_back();
                argument.type = type();
                argument.name = name("the name of an argument");
            } while (!failed_ && accept(","));
            if (!failed_)
                require(")");
        }
        if (failed_)
            recover();
        else
            result.body = statements(keyword);
        failed_ = false;
        file_.functions.push_back(std::move(result));
    }
    // import cy.dsp.Name;  or  import cy.dsp.{Name, Other};
    Import import() {
        Import result;
        std::vector<Name> path{name("the name of a library")};
        while (!failed_ && accept(".")) {
            if (accept("{")) {
                do
                    result.symbols.push_back(name("an imported name"));
                while (!failed_ && accept(","));
                if (!failed_)
                    require("}");
                break;
            }
            // A library may be called by a reserved word, as cy.midi.
            if (current().kind == TokenKind::keyword) {
                path.push_back({std::string(text()), current().span});
                advance();
            } else {
                path.push_back(name("a name after '.'"));
            }
        }
        if (!failed_ && result.symbols.empty()) {
            if (path.size() < 2)
                expected("'.' and an imported name", current().span);
            result.symbols.push_back(std::move(path.back()));
            path.pop_back();
        }
        for (const auto& part : path) {
            result.library.text += (result.library.text.empty() ? "" : ".") + part.text;
            result.library.span = {path.front().span.begin, part.span.end};
        }
        endStatement();
        return result;
    }
    void member(Processor& processor) {
        failed_ = false;
        const auto keyword = current().span;
        if (is("in") || is("out")) {
            Port port;
            port.output = is("out");
            advance();
            port.optional = accept("optional"); // Not a reserved word either.
            port.type = type();
            port.name = name("a port name");
            port.id = identifier();
            endStatement();
            port.statement = {keyword.begin, previous().end};
            processor.ports.push_back(std::move(port));
        } else if (accept("param")) {
            Parameter parameter;
            parameter.type = type();
            parameter.name = name("a parameter name");
            if (!failed_ && require("=")) {
                if (parameter.type.kind == TypeKind::choice) {
                    auto first = name("the name of a choice");
                    parameter.initial = {first.text, false, first.span};
                } else {
                    parameter.initial = constant();
                }
            }
            parameter.attributes = attributes(parameter.id, &parameter.range);
            endStatement();
            parameter.statement = {keyword.begin, previous().end};
            processor.parameters.push_back(std::move(parameter));
        } else if (is("resource")) { // Not a reserved word.
            advance();
            Resource resource;
            resource.kind = {std::string(text()), current().span};
            if (current().kind == TokenKind::name || current().kind == TokenKind::keyword)
                advance();
            else
                expected("a kind of resource, such as sample", current().span);
            if (!failed_ && is("<")) {
                resource.width.emplace();
                channels(*resource.width);
            }
            resource.name = name("a name");
            resource.attributes = attributes(resource.id);
            endStatement();
            resource.statement = {keyword.begin, previous().end};
            processor.resources.push_back(std::move(resource));
        } else if (accept("state")) {
            State state;
            state.type = type(true);
            state.name = name("a name");
            state.length = length();
            if (!failed_ && accept("(")) {
                state.size = expression();
                if (state.size)
                    require(")");
            }
            if (!failed_ && accept("="))
                state.initial = constant();
            state.id = identifier();
            endStatement();
            state.statement = {keyword.begin, previous().end};
            processor.states.push_back(std::move(state));
        } else if (is("const") || is("derived")) { // The second one is not a reserved word.
            Prepared prepared;
            prepared.derived = is("derived");
            advance();
            prepared.type = type(true);
            prepared.name = name("a name");
            prepared.length = length();
            if (!failed_ && require("=")) {
                if (prepared.length && accept("{")) {
                    do
                        prepared.values.push_back(expression());
                    while (!failed_ && accept(","));
                    if (!failed_)
                        require("}");
                } else if (prepared.length) {
                    expected("the values between '{' and '}'", current().span);
                } else {
                    prepared.value = expression();
                }
            }
            endStatement();
            prepared.statement = {keyword.begin, previous().end};
            processor.constants.push_back(std::move(prepared));
        } else if (accept("event")) {
            Event event;
            event.source = name("the name of a parameter, a port or a control");
            if (!failed_ && accept("."))
                event.kind = name("an event of '" + event.source.text + "'");
            if (!failed_ && event.kind && accept("(") && !accept(")")) {
                do
                    event.arguments.push_back(name("a name for this value"));
                while (!failed_ && accept(","));
                if (!failed_)
                    require(")");
            }
            event.body = statements(keyword);
            processor.events.push_back(std::move(event));
        } else if (accept("node")) {
            Node node;
            node.name = name("a node name");
            if (!failed_ && require("="))
                node.type = name("the name of a processor");
            if (!failed_ && require("("))
                require(")");
            node.attributes = attributes(node.id);
            endStatement();
            node.statement = {keyword.begin, previous().end};
            processor.nodes.push_back(std::move(node));
        } else if (accept("publish")) {
            Publication publication;
            publication.node = name("a node name");
            if (!failed_ && require("."))
                publication.parameter = name("a parameter of this node");
            if (!failed_ && require("as"))
                publication.name = name("the published name");
            publication.attributes = attributes(publication.id);
            endStatement();
            publication.statement = {keyword.begin, previous().end};
            processor.publications.push_back(std::move(publication));
        } else if (indexOf(announcements, text())) {
            Announcement announcement;
            announcement.name = name("a word");
            if (announcement.name.text != "unrepeatable" && require("="))
                announcement.value = expression();
            endStatement();
            announcement.statement = {keyword.begin, previous().end};
            processor.announcements.push_back(std::move(announcement));
        } else if (is("control")) { // Not a reserved word either.
            advance();
            Control control;
            control.name = name("the name of a control");
            control.id = identifier();
            endStatement();
            control.statement = {keyword.begin, previous().end};
            processor.controls.push_back(std::move(control));
        } else if (accept("sample")) {
            processor.samples.push_back(statements(keyword));
        } else if (accept("graph")) {
            Body<Connection> body{keyword, {}, {}};
            if (openBody(body.open))
                while (!atEnd() && !is("}"))
                    body.items.push_back(connection());
            closeBody();
            processor.graphs.push_back(std::move(body));
        } else {
            if (is("block"))
                unsupported(text());
            else
                expected("a declaration (in, out, param, resource, state, const, derived, event, "
                         "control, node, publish, latency, tail, unrepeatable, sample or graph)",
                         current().span);
            recover();
        }
    }
    Body<Statement> statements(Span keyword) {
        Body<Statement> body{keyword, {}, {}};
        if (openBody(body.open))
            while (!atEnd() && !is("}"))
                statement(body.items.emplace_back());
        closeBody();
        return body;
    }
    bool openBody(Span& open) {
        if (!failed_ && require("{")) {
            open = previous();
            return true;
        }
        recover();
        return false;
    }
    void closeBody() {
        if (!failed_)
            require("}");
        failed_ = false;
    }
    // Written in its place: a branch in a branch takes less stack.
    void statement(Statement& result) {
        failed_ = false;
        result.span = current().span;
        if (is("if"))
            branch(result);
        else if (is("for"))
            loop(result);
        else
            simple(result);
    }
    CYAL_APART void simple(Statement& result) {
        const auto start = current().span;
        if (accept("return")) {
            result.kind = Statement::Kind::give;
            result.value = expression();
            return endStatement();
        }
        if (is("float") || is("double") || is("int") || is("bool") || is("audio"))
            result.declared = type();
        if (is("while"))
            error(DiagnosticCode::notSupported, start,
                  "a loop has a number of turns known in advance: write "
                  "for (int i = 0; i < 8; ++i)");
        result.target = name(result.declared ? "a variable name" : "an output or a variable");
        if (!failed_ && !result.declared && (is("(") || is("."))) {
            result.kind = Statement::Kind::call;
            result.value = call(start, std::move(result.target));
        } else if (!failed_) {
            if (!result.declared)
                result.place = place();
            static constexpr std::pair<std::string_view, Operator> compound[] = {
                {"+=", Operator::add},
                {"-=", Operator::subtract},
                {"*=", Operator::multiply},
                {"/=", Operator::divide},
                {"%=", Operator::remainder}};
            for (const auto& [symbol, meaning] : compound)
                if (!result.declared && accept(symbol))
                    result.compound = meaning;
            if (!failed_ && (result.compound != Operator::none || require("=")))
                result.value = expression();
        }
        endStatement();
    }
    void loop(Statement& result) {
        result.kind = Statement::Kind::loop;
        const auto start = current().span;
        advance();
        if (shallow(++nesting_, start) && require("("))
            turns(result);
        if (failed_) {
            // The semicolons of the parentheses end nothing.
            while (!atEnd() && !is("{") && !is("}"))
                advance();
            if (is("{"))
                recover();
        } else {
            block(result.body);
        }
        failed_ = false;
        --nesting_;
    }
    // int i = 0; i < 8; ++i)
    CYAL_APART void turns(Statement& result) {
        if (!is("int"))
            return expected("'int' and the variable of this loop", current().span);
        result.declared = type();
        result.target = name("the variable of this loop");
        const auto again = [&] {
            const auto same = name(shown(result.target.text));
            if (!failed_ && same.text != result.target.text)
                error(DiagnosticCode::expected, same.span,
                      "this loop is about " + shown(result.target.text));
            return !failed_;
        };
        if (!failed_ && require("="))
            result.value = expression();
        if (failed_ || !require(";") || !again())
            return;
        static constexpr std::pair<std::string_view, Operator> tests[] = {
            {"<", Operator::less},
            {"<=", Operator::lessEqual},
            {">", Operator::greater},
            {">=", Operator::greaterEqual}};
        for (const auto& [symbol, meaning] : tests)
            if (result.test == Operator::none && accept(symbol))
                result.test = meaning;
        if (result.test == Operator::none)
            return expected("'<', '<=', '>' or '>='", current().span);
        result.limit = expression();
        if (failed_ || !require(";"))
            return;
        const bool before = one(result.compound);
        if (!again())
            return;
        if (!before && !one(result.compound)) {
            if (accept("+="))
                result.compound = Operator::add;
            else if (accept("-="))
                result.compound = Operator::subtract;
            else
                return expected("'++', '--', '+=' or '-='", current().span);
            result.step = expression();
        }
        if (!failed_)
            require(")");
    }
    // ++ or --, which are not symbols of their own: a - -b keeps its meaning.
    bool one(Operator& direction) {
        for (const auto& [symbol, meaning] :
             {std::pair{"+", Operator::add}, std::pair{"-", Operator::subtract}})
            if (is(symbol) && at_ + 1 < tokens_.size() &&
                source_.slice(tokens_[at_ + 1].span) == symbol &&
                tokens_[at_ + 1].span.begin == current().span.end) {
                advance();
                advance();
                direction = meaning;
                return true;
            }
        return false;
    }
    static std::string shown(const std::string& name) {
        return "'" + name + "'";
    }
    void branch(Statement& result) {
        result.kind = Statement::Kind::branch;
        const auto start = current().span;
        advance();
        if (shallow(++nesting_, start) && require("(")) {
            result.value = expression();
            if (result.value)
                require(")");
        }
        if (failed_) {
            recover();
            while (accept("else"))
                recover();
        } else {
            block(result.body);
            if (accept("else"))
                block(result.otherwise);
        }
        failed_ = false;
        --nesting_;
    }
    void block(std::vector<Statement>& result) {
        if (!accept("{"))
            return statement(result.emplace_back());
        while (!atEnd() && !is("}"))
            statement(result.emplace_back());
        closeBody();
    }
    Endpoint endpoint() {
        Endpoint result;
        result.port = name("a port");
        result.span = result.port.span;
        if (!failed_ && accept(".")) {
            result.node = std::move(result.port);
            result.port = name("a port of '" + result.node->text + "'");
            result.span.end = previous().end;
        }
        return result;
    }
    Connection connection() {
        failed_ = false;
        Connection result;
        result.span = current().span;
        result.from = endpoint();
        if (!failed_ && require("->"))
            result.to = endpoint();
        result.span.end = previous().end;
        endStatement();
        result.statement = {result.span.begin, previous().end};
        return result;
    }
    // --- Expressions ---
    ExpressionPtr make(Expression::Kind kind, Span span) {
        auto result = std::make_unique<Expression>();
        result->kind = kind;
        result->span = span;
        return result;
    }
    // Bounds every later walk of the tree, long chains of operators included.
    bool shallow(std::uint32_t depth, Span span) {
        if (depth <= maximumDepth)
            return true;
        error(DiagnosticCode::tooDeep, span,
              "this expression is too long or too nested; use intermediate variables");
        return false;
    }
    ExpressionPtr binary(Operator symbol, ExpressionPtr left, ExpressionPtr right) {
        if (!left || !right)
            return nullptr;
        auto result = make(Expression::Kind::binary, {left->span.begin, right->span.end});
        result->symbol = symbol;
        result->depth = 1 + std::max(left->depth, right->depth);
        if (!shallow(result->depth, result->span))
            return nullptr;
        result->left = std::move(left);
        result->right = std::move(right);
        return result;
    }
    // Reads operators of this priority or of a stronger one. A loop instead of a function per
    // priority: a nested expression then takes little stack from the thread of the host.
    ExpressionPtr expression(int weakest = 0) {
        struct Symbol {
            std::string_view text;
            Operator meaning;
            int priority;
        };
        static constexpr Symbol symbols[] = {
            {"||", Operator::either, 0},  {"&&", Operator::both, 1},
            {"==", Operator::equal, 2},   {"!=", Operator::notEqual, 2},
            {"<", Operator::less, 3},     {"<=", Operator::lessEqual, 3},
            {">", Operator::greater, 3},  {">=", Operator::greaterEqual, 3},
            {"+", Operator::add, 4},      {"-", Operator::subtract, 4},
            {"*", Operator::multiply, 5}, {"/", Operator::divide, 5},
            {"%", Operator::remainder, 5}};
        auto left = factor();
        while (left && !failed_) {
            const auto found = std::find_if(std::begin(symbols), std::end(symbols),
                                            [this](const Symbol& s) { return is(s.text); });
            if (found == std::end(symbols) || found->priority < weakest)
                break;
            advance();
            left = binary(found->meaning, std::move(left), expression(found->priority + 1));
        }
        return left;
    }
    // [index], or null when there is none.
    ExpressionPtr place() {
        if (!accept("["))
            return nullptr;
        auto result = expression();
        return result && require("]") ? std::move(result) : nullptr;
    }
    // From the point or the parenthesis that follows the first name. A name after the point and
    // no parenthesis read a value.
    ExpressionPtr call(Span start, Name first, bool member = false) {
        auto result = make(Expression::Kind::call, start);
        result->called = std::move(first);
        if (accept(".")) {
            result->owner = std::move(result->called);
            result->called = name("a function of '" + result->owner->text + "'");
            if (member && !failed_ && !is("(")) {
                result->kind = Expression::Kind::member;
                result->span = {start.begin, previous().end};
                return result;
            }
        }
        if (failed_ || !require("("))
            return nullptr;
        if (!accept(")")) {
            do {
                auto argument = expression();
                if (!argument)
                    return nullptr;
                result->depth = std::max(result->depth, 1 + argument->depth);
                result->arguments.push_back(std::move(argument));
            } while (accept(","));
            if (!require(")"))
                return nullptr;
        }
        result->span = {start.begin, previous().end};
        return shallow(result->depth, result->span) ? std::move(result) : nullptr;
    }
    ExpressionPtr factor() {
        const auto start = current().span;
        if (!shallow(++nesting_, start)) {
            --nesting_;
            return nullptr;
        }
        auto result = factorInside(start);
        --nesting_;
        return result;
    }
    ExpressionPtr wrap(Expression::Kind kind, Span start, ExpressionPtr inside) {
        if (!inside)
            return nullptr;
        auto result = make(kind, {start.begin, previous().end});
        result->depth = 1 + inside->depth;
        if (!shallow(result->depth, result->span))
            return nullptr;
        result->left = std::move(inside);
        return result;
    }
    ExpressionPtr factorInside(Span start) {
        if (accept("-"))
            return wrap(Expression::Kind::negate, start, factor());
        if (accept("!"))
            return wrap(Expression::Kind::invert, start, factor());
        if (accept("(")) {
            auto inside = expression();
            if (!inside || !require(")"))
                return nullptr;
            inside->span = {start.begin, previous().end};
            return inside;
        }
        if (is("float") || is("double") || is("int")) {
            const auto target = type();
            if (!require("("))
                return nullptr;
            auto inside = expression();
            if (!inside || !require(")"))
                return nullptr;
            auto result = wrap(Expression::Kind::convert, start, std::move(inside));
            if (result)
                result->type = target;
            return result;
        }
        const bool named = current().kind == TokenKind::name;
        if (named || current().kind == TokenKind::number || is("true") || is("false")) {
            auto result = make(named ? Expression::Kind::name : Expression::Kind::literal, start);
            result->text = text();
            advance();
            if (named && is("[")) {
                auto inside = place();
                auto element = wrap(Expression::Kind::element, start, std::move(inside));
                if (element)
                    element->text = result->text;
                return element;
            }
            return named && (is("(") || is(".")) ? call(start, {result->text, start}, true)
                                                 : std::move(result);
        }
        expected("an expression", start);
        return nullptr;
    }
    const SourceFile& source_;
    std::vector<Diagnostic>& diagnostics_;
    File file_;
    std::vector<Token> tokens_; // Without comments, spaces and unknown characters.
    std::size_t at_ = 0, reported_ = 0, errors_ = 0;
    std::uint32_t nesting_ = 0;
    bool failed_ = false; // The current statement is wrong; skip the rest of it.
};
} // namespace
File parse(const SourceFile& source, std::vector<Diagnostic>& diagnostics) {
    return Parser(source, diagnostics).run();
}
std::string moduleOf(const SourceFile& source) {
    std::vector<Diagnostic> ignored;
    return Parser(source, ignored).module();
}
} // namespace cyal::syntax
