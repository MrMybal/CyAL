#include "Contents.h"
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <random>
// Valid programs written at random: every engine has to agree on each bit, including after
// divisions by zero, infinities and NaN.
using namespace cyal;
namespace {
class Author {
  public:
    explicit Author(std::uint32_t seed) : random_(seed) {}
    std::string module(int processors) {
        std::string text = "module random;\nimport cy.dsp.{BiquadCell, ExponentialAdsr,"
                           " PreparedBiquad, PreparedExponentialAdsr, wrappedSaw};\n"
                           "import cy.math.{abs, min, max, clamp, floor, sqrt, exp, log, pow, sin,"
                           " cos, tan, atan, tanh, decibelsToGain, gainToDecibels, noise};\n"
                           "import cy.sample.{SamplePlayer, ZonePlayer};\n"
                           "const int width = 2; const float shade = 0.75;\n";
        for (int i = 0; i < 4; ++i)
            text += function("f" + std::to_string(i));
        for (int i = 0; i < processors; ++i)
            text += processor("P" + std::to_string(i));
        voiced_ = true;
        for (int i = 0; i < 2; ++i)
            text += voice("V" + std::to_string(i));
        voiced_ = false;
        return text + graph(processors) + band();
    }

  private:
    enum Type { real, wide, logic, whole, audio };
    struct Name {
        std::string text;
        Type type;
        bool constant;
    };
    struct Known {
        std::string name;
        Type result;
        std::vector<Type> arguments;
    };
    std::uint32_t pick(std::uint32_t count) {
        return random_() % count;
    }
    std::string literal() {
        static const char* all[] = {"0.0", "0.5",    "1.0",  "3.25", "0.1",    "3",
                                    "7.0", "1.0e-3", "0.99", "2.0",  "1000.0", "12"};
        return all[pick(12)];
    }
    std::string wholeLiteral() {
        static const char* all[] = {"0", "1", "2", "3", "10", "-7", "2147483520", "-2147483648"};
        return all[pick(8)];
    }
    // The type of the arguments, of the function of cy.math that receives them.
    std::string mathematics(Type type, int depth) {
        static const char* one[] = {
            "abs",  "floor", "sqrt",           "exp",           "log", "sin", "cos", "tan",
            "atan", "tanh",  "decibelsToGain", "gainToDecibels"};
        static const char* two[] = {"min", "max", "pow"};
        const auto inside = [&] { return value(type, depth - 1); };
        switch (pick(4)) {
        case 0:
            return std::string(two[pick(type == whole ? 2 : 3)]) + '(' + inside() + ", " +
                   inside() + ')';
        case 1:
            return "clamp(" + inside() + ", " + inside() + ", " + inside() + ')';
        default:
            return std::string(one[pick(type == whole ? 1 : 12)]) + '(' + inside() + ')';
        }
    }
    // A function of the module with this result, or nothing.
    std::string application(Type type, int depth) {
        std::vector<const Known*> found;
        for (const auto& f : functions_)
            if (f.result == (type == audio ? real : type) &&
                (type != audio || f.arguments[0] == real))
                found.push_back(&f);
        if (found.empty())
            return leaf(type);
        const auto& f = *found[pick(static_cast<std::uint32_t>(found.size()))];
        std::string text = f.name + '(';
        for (std::size_t i = 0; i < f.arguments.size(); ++i)
            text += (i ? ", " : "") + value(i || type != audio ? f.arguments[i] : audio, depth - 1);
        return text + ')';
    }
    std::string name(Type type) {
        std::vector<std::string> found;
        for (const auto& n : names_)
            if (n.type == type)
                found.push_back(n.text);
        return found.empty() ? "" : found[pick(static_cast<std::uint32_t>(found.size()))];
    }
    std::string leaf(Type type) {
        if (const auto known = name(type); !known.empty() && pick(4))
            return known;
        return type == logic   ? (pick(2) ? "true" : "false")
               : type == whole ? wholeLiteral()
                               : literal();
    }
    std::string two(Type type, const char* symbol, int depth) {
        return '(' + value(type, depth - 1) + ' ' + symbol + ' ' + value(type, depth - 1) + ')';
    }
    // Read from a resource, or nothing: the processor has only some of them.
    std::string reading(Type type, int depth) {
        const auto kind = pick(4);
        if (!(resources_ >> kind & 1))
            return {};
        const auto any = [&](Type of) { return value(of, depth - 1); };
        switch (type) {
        case audio:
            return !inSample_ ? ""
                   : kind == 0
                       ? (pick(3) ? "cell.next(" + any(wide) + ')' : "tone.read(" + any(wide) + ')')
                   : kind == 1 ? "group.next(" + any(wide) + ')'
                               : "";
        case real:
            return kind == 2 ? "float(table2.read(" + any(wide) + ", " + any(wide) + ", " +
                                   any(wide) + "))"
                   : kind == 3 ? "net.at(" + any(whole) + ", " + any(whole) + ')'
                               : "";
        case wide:
            return kind == 0 ? (pick(2) ? "tone.sampleRate" : "tone.key") : "";
        case whole: {
            static const char* all[][2] = {{"tone.frames", "tone.loopEnd"},
                                           {"zones.zones", "group.group()"},
                                           {"table2.waves", "table2.frames"},
                                           {"net.rows", "net.values"}};
            return all[kind][pick(2)];
        }
        case logic: {
            static const char* all[][2] = {{"cell.active()", "cell.current()"},
                                           {"group.active()", "group.current()"},
                                           {"table2.loaded", "table2.loaded"},
                                           {"net.loaded", "net.loaded"}};
            return all[kind][pick(2)];
        }
        }
        return {};
    }
    std::string value(Type type, int depth) {
        static const char* operations[] = {"+", "-", "*", "/"};
        static const char* comparisons[] = {"<", "<=", ">", ">=", "==", "!="};
        if (depth <= 0)
            return leaf(type);
        const auto* operation = operations[pick(4)];
        if (!pick(16))
            return application(type, depth);
        if (calls_ && resources_ && !pick(8))
            if (const auto text = reading(type, depth); !text.empty())
                return text;
        if ((type == real || type == wide || type == whole) && !pick(7))
            return mathematics(type, depth);
        switch (type) {
        case whole:
            switch (pick(6)) {
            case 0:
                return "-(" + value(whole, depth - 1) + ')';
            case 1:
                return "int(" + value(pick(2) ? wide : real, depth - 1) + ')';
            case 2:
                if (voiced_ && settings_ && pick(2))
                    return pick(2) ? "note.turn" : pick(2) ? "note.part" : "note.channel";
                return calls_ ? "counts[" + moving() + " % 5]" : wholeLiteral();
            default:
                return two(whole, pick(4) ? operation : "%", depth);
            }
        case logic:
            switch (pick(8)) {
            case 6:
                return !settings_ ? two(logic, "==", depth)
                       : pick(2)  ? std::string("(mode ") + (pick(2) ? "==" : "!=") + " mode.b)"
                                  : "gate";
            case 7:
                if (voiced_ && calls_ && pick(2))
                    return "note.held";
                return !calls_   ? two(logic, "!=", depth)
                       : pick(3) ? place("flags", depth)
                       : pick(2) ? "side.connected"
                                 : "(quality == quality.offline)";
            case 0:
                return '!' + value(logic, depth - 1);
            case 1:
                return two(logic, "&&", depth);
            case 2:
                return two(logic, "||", depth);
            case 3:
                return !calls_   ? two(logic, "==", depth)
                       : pick(2) ? "envelope.active()"
                                 : "t.playing";
            default:
                return two(static_cast<Type>(std::array{real, wide, whole}[pick(3)]),
                           comparisons[pick(6)], depth);
            }
        case audio:
            if (inSample_ && !pick(5))
                return pick(2) ? "both.next(cut, x + " + value(audio, depth - 1) + ')'
                               : "line.read(" + value(wide, depth - 1) + ')';
            return pick(3) ? '(' + value(audio, depth - 1) + ' ' + operation + ' ' +
                                 value(pick(2) ? audio : real, depth - 1) + ')'
                           : '-' + value(audio, depth - 1);
        case wide:
            if (voiced_ && settings_ && !pick(5)) {
                static const char* values[] = {"key",        "velocity", "pitch", "bend",
                                               "pressure",   "volume",   "pan",   "timbre",
                                               "expression", "vibrato"};
                return std::string("note.") + values[pick(10)];
            }
            switch (pick(11)) {
            case 9:
                return calls_ ? place("table", depth) : "sampleRate";
            case 10:
                return settings_ ? "glide" : literal();
            case 0:
                return "double(" + value(pick(2) ? real : whole, depth - 1) + ')';
            case 1:
                if (const auto n = name(whole); !n.empty() && pick(2)) // Mixed without a word.
                    return '(' + value(wide, 0) + ' ' + operation + " double(" + n + "))";
                return '-' + value(wide, depth - 1);
            case 2:
                return "wrappedSaw(" + value(wide, depth - 1) + ", " + value(wide, depth - 1) + ')';
            case 3:
                return calls_ ? "envelope.next(shape)" : "sampleRate";
            case 4:
                return calls_ ? "envelope.value()" : "sampleRate";
            case 5:
                return !calls_ ? "sampleRate" : pick(2) ? "t.beat" : "(t.beat - t.barStart)";
            default:
                return two(wide, operation, depth);
            }
        case real:
            break;
        }
        switch (pick(12)) {
        case 11:
            return "noise(" + value(whole, depth - 1) + ", " + value(whole, depth - 1) + ')';
        case 7:
            return calls_ ? place(pick(2) ? "soft" : "fixed", depth) : literal();
        case 8:
            if (inSample_)
                return !pick(3) ? "side[0]" : name(audio) + channel();
            return pick(2) ? literal() : "shade";
        case 9:
            return calls_ ? "float(echo.read(" + value(wide, depth - 1) + "))" : literal();
        case 0:
            return "float(" + value(pick(2) ? wide : whole, depth - 1) + ')';
        case 1:
            return '-' + value(real, depth - 1);
        case 2:
            if (calls_)
                return "filter.next(low, " + value(real, depth - 1) + ')';
            [[fallthrough]];
        default:
            return two(real, operation, depth);
        }
    }
    // An int that the compiler does not know: a wrong place would be refused.
    std::string moving() {
        std::vector<std::string> found{"steps"};
        for (const auto& n : names_)
            if (n.type == whole && !n.constant)
                found.push_back(n.text);
        return found[pick(static_cast<std::uint32_t>(found.size()))];
    }
    std::string place(const char* array, int depth) {
        return std::string(array) + '[' +
               (pick(2)   ? std::to_string(pick(2))
                : pick(2) ? '(' + moving() + " + 1)"
                          : "double(" + value(wide, depth - 1) + ')') +
               ']';
    }
    // Known by the compiler: a number, or the variable of a loop.
    std::string channel() {
        return channel_.empty() || pick(3) ? (pick(2) ? "[0]" : "[width - 1]")
                                           : '[' + channel_ + ']';
    }
    static constexpr const char* types[] = {"float", "double", "bool", "int", "audio<width>"};
    static constexpr const char* symbols[] = {" = ", " += ", " -= ", " *= ", " /= "};
    // Of any type, for the functions: only what they see.
    std::string declaration(std::uint32_t kinds) {
        const auto type = static_cast<Type>(pick(kinds));
        const auto text = value(type, 3);
        names_.push_back({"v" + std::to_string(++count_), type, false});
        return std::string(types[type]) + ' ' + names_.back().text + " = " + text + ";\n";
    }
    std::string assignment() {
        const auto& target = names_[pick(static_cast<std::uint32_t>(names_.size()))];
        if (target.constant)
            return {};
        const auto type = target.type;
        const auto start =
            target.text +
            (type == whole && !pick(5) ? " %= " : symbols[type == logic ? 0 : pick(5)]);
        return start + value(type, 3) + ";\n";
    }
    template <class F> std::string loop(F body) {
        static const char* heads[] = {"0; $ < 3; ++$",     "0; $ < width; $++",
                                      "4; $ >= 0; $ -= 2", "-3; $ <= 9; $ += 3",
                                      "2; $ > 0; --$",     "5; $ < 5; ++$"};
        const auto kind = pick(6);
        const auto variable = "i" + std::to_string(++count_);
        std::string head = heads[kind];
        for (auto at = head.find('$'); at != std::string::npos; at = head.find('$'))
            head.replace(at, 1, variable);
        const auto visible = names_.size();
        const auto outside = channel_;
        names_.push_back({variable, whole, true});
        if (kind == 1)
            channel_ = variable;
        auto text = "for (int " + variable + " = " + head + ") {\n" + body() + "}\n";
        channel_ = outside;
        names_.resize(visible);
        return text;
    }
    // Statements of a function, which may give its result early.
    std::string steps(int depth, Type result) {
        const auto visible = names_.size();
        std::string text;
        for (std::uint32_t i = 0, count = 1 + pick(3); i < count; ++i)
            switch (pick(5)) {
            case 0:
                if (depth > 0) {
                    text += "if (" + value(logic, 2) + ") {\n" + steps(depth - 1, result) +
                            (pick(2) ? "return " + value(result, 2) + ";\n" : "") + '}';
                    text += pick(2) ? " else {\n" + steps(depth - 1, result) + "}\n" : "\n";
                }
                break;
            case 1:
                if (depth > 0)
                    text += loop([&] { return steps(depth - 1, result); });
                break;
            case 2:
                text += assignment();
                break;
            default:
                text += declaration(4);
            }
        names_.resize(visible);
        return text;
    }
    std::string function(const std::string& name) {
        names_.clear();
        calls_ = settings_ = inSample_ = false;
        Known known{name, static_cast<Type>(pick(4)), {}};
        std::string text = std::string(types[known.result]) + ' ' + name + '(';
        for (std::uint32_t i = 0, count = 1 + pick(3); i < count; ++i) {
            known.arguments.push_back(static_cast<Type>(i ? pick(4) : pick(3) ? 0 : pick(4)));
            names_.push_back({"a" + std::to_string(i), known.arguments.back(), false});
            text += (i ? ", " : "") + std::string(types[known.arguments.back()]) + ' ' +
                    names_.back().text;
        }
        text += ") {\n" + steps(2, known.result);
        text += "return " + value(known.result, 3) + ";\n}\n";
        functions_.push_back(std::move(known)); // Only the next ones may call it.
        return text;
    }
    std::string statement(int depth) {
        static const char* calls[] = {"filter.reset();",     "envelope.noteOn();",
                                      "envelope.noteOff();", "envelope.reset();",
                                      "line.clear();",       "echo.clear();"};
        switch (pick(12)) {
        case 11:
            return depth > 0 ? loop([&] { return block(depth - 1); }) : std::string();
        case 9: {
            const auto type = static_cast<Type>(pick(4));
            static const char* arrays[] = {"soft", "table", "flags", "counts"};
            return place(arrays[type], 2) + symbols[type == logic ? 0 : pick(5)] + value(type, 2) +
                   ";\n";
        }
        case 10:
            if (inSample_)
                return (pick(2) ? "y" : "kept") + channel() + symbols[pick(5)] + value(real, 2) +
                       ";\n";
            [[fallthrough]];
        case 8:
            return emission();
        case 0:
        case 1:
            return declaration(inSample_ ? 5 : 4);
        case 2:
            if (resources_ && pick(2)) {
                static const char* others[] = {"release();\n", "stop();\n"};
                const auto zones = pick(2);
                if (!(resources_ >> zones & 1))
                    return {};
                const std::string player = zones ? "group." : "cell.";
                if (!pick(3))
                    return player + others[pick(2)];
                return player + "start(" +
                       (zones ? (pick(2) ? "60.0" : value(wide, 1)) + ", " + value(wide, 1) + ", " +
                                    value(whole, 1)
                              : std::to_string(pick(40)) + ".5") +
                       ");\n";
            }
            return std::string(calls[pick(6)]) + '\n';
        case 3:
        case 4:
            if (depth > 0) {
                auto text = "if (" + value(logic, 2) + ") {\n" + block(depth - 1) + '}';
                if (pick(2))
                    text += " else if (" + value(logic, 1) + ") {\n" + block(depth - 1) + '}';
                return text + (pick(2) ? " else {\n" + block(depth - 1) + "}\n" : "\n");
            }
            [[fallthrough]];
        default:
            return assignment();
        }
    }
    // Numbers of any size: most of them give a valid event, the others give none.
    std::string emission() {
        static const char* two[] = {"noteOn", "noteOff", "control"};
        static const char* one[] = {"pressure", "pitchBend", "program"};
        const auto number = [this] {
            return pick(2) ? std::to_string(pick(140)) + ".0" : value(wide, 1);
        };
        if (voiced_)
            return inSample_ ? "if (!note.held && " + value(logic, 1) + ") { note.end(); }\n"
                   : pick(2) ? "note.group(" + value(whole, 1) + ");\n"
                             : "note.mute(" + value(whole, 1) + ");\n";
        if (inMidi_ && !pick(3))
            return pick(2) ? "o.send(m);\n" : "m.consume();\n";
        const auto channel = pick(3) ? "" : ", " + number();
        if (pick(2))
            return std::string("o.") + two[pick(3)] + '(' + number() + ", " + value(wide, 1) +
                   channel + ");\n";
        return std::string("o.") + one[pick(3)] + '(' + number() + channel + ");\n";
    }
    std::string block(int depth) {
        const auto visible = names_.size();
        std::string text;
        for (std::uint32_t i = 0, count = 1 + pick(5); i < count; ++i)
            text += statement(depth);
        names_.resize(visible);
        return text;
    }
    std::string processor(const std::string& name) {
        resources_ = pick(16);
        owned_[name] = resources_;
        std::string text =
            (voiced_ ? "processor " : "pub processor ") + name +
            " {\nin audio<width> x; in optional audio<1> side;\n"
            "out audio<2> y; out audio<1> z; in transport t;\n" +
            (voiced_ ? "in note note;\n" : "in midi m; out midi o; out control<bipolar> level;\n") +
            "param float p = 0.5 range(-2.0, 2.0) id(\"p\");\n"
            "param double q = 1.5 id(\"q\");\n"
            "param double glide = 0.5 range(-1.0, 2.0) smooth(0.0004)"
            " id(\"glide\");\n"
            // Always possible for the filter: a refused setting leaves the last
            // coefficients, which another instance cannot know.
            "param double hertz = 900.0 range(20.0, 23000.0) id(\"hertz\");\n"
            "param bool gate = true id(\"gate\");\n"
            "param int steps = 3 range(-5, 12) id(\"steps\");\n"
            "param choice mode = a choices(a id(\"a\"), b id(\"b\"), c id(\"c\"))"
            " id(\"mode\");\n"
            "state BiquadCell filter; state ExponentialAdsr envelope;\n"
            "state BiquadCell both; state delay<2> line(37.0);\n"
            "state delay<1> echo(sampleRate * 0.0003);\n"
            "state audio<2> kept = 0.5; state float soft[4] = 0.25;\n"
            "state double table[3] = -1.0; state bool flags[2] = true;\n"
            "state int counts[width + 3] = 6;\n"
            "const float fixed[3] = {1.5, -0.5, 0.25};\n"
            "derived PreparedBiquad cut = PreparedBiquad.lowPass(sampleRate, hertz,"
            " 0.9);\n"
            "const PreparedBiquad low = PreparedBiquad.lowPass(sampleRate, " +
            std::to_string(100 + pick(9000)) +
            ".0, 0.8);\nconst PreparedExponentialAdsr shape ="
            " PreparedExponentialAdsr.timeConstants(sampleRate, 4.0, 0.001, 0.002,"
            " 0.6, 0.001);\n";
        for (std::uint32_t i = 0; i < 4; ++i)
            if (resources_ >> i & 1)
                text += declarations[i];
        if (resources_ & 1)
            text += "state SamplePlayer cell(tone);\n";
        if (resources_ & 2)
            text += "state ZonePlayer group(zones);\n";
        names_.clear();
        calls_ = settings_ = inSample_ = false;
        text += "const double k = " + value(wide, 3) + ";\n";
        names_.push_back({"k", wide, true});
        text += "const float j = " + value(real, 3) + ";\n";
        names_.push_back({"j", real, true});
        text += "const bool l = " + value(logic, 3) + ";\n";
        names_.push_back({"l", logic, true});
        text += "const int n = " + value(whole, 3) + ";\n";
        names_.push_back({"n", whole, true});
        names_.push_back({"p", real, true});
        names_.push_back({"q", wide, true});
        names_.push_back({"steps", whole, true});
        settings_ = true;
        text += "derived double follow = " + value(wide, 3) + ";\n";
        names_.push_back({"follow", wide, true});
        if (!voiced_ && !pick(4))
            text += "latency = " + std::to_string(pick(6)) + ".0;\n";
        for (int i = 0; i < 8; ++i) {
            const auto type = static_cast<Type>(i < 6 ? i % 3 : 3);
            names_.push_back({"s" + std::to_string(i), type, false});
            text += std::string("state ") + types[type] + " s" + std::to_string(i) + " = " +
                    (type == logic   ? (pick(2) ? "true" : "false")
                     : type == whole ? wholeLiteral()
                                     : literal()) +
                    ";\n";
        }
        calls_ = true;
        inSample_ = false;
        text += "event p {\n" + block(2) + "}\nevent q {\n" + block(1) + "}\n";
        text += "event steps {\n" + block(1) + "}\n";
        text += "event t.start {\n" + block(1) + "}\nevent t.jump {\n" + block(1) + "}\n";
        inMidi_ = true;
        text += (voiced_ ? "event note.on {\n" : "event m {\n") + block(1) + "}\n";
        const auto shared = names_.size();
        for (const auto* argument : {"a", "b", "c"}) {
            names_.push_back({argument, wide, true});
            if (voiced_)
                break;
        }
        if (voiced_) {
            text += "event note.off(a) {\n" + block(2) + "}\n";
        } else {
            text += "event m.noteOn(a, b, c) {\n" + block(2) + "}\n";
            text += "event m.control(a, b, c) {\n" + block(1) + "}\n";
        }
        names_.resize(shared);
        inMidi_ = false;
        inSample_ = true;
        const auto visible = names_.size();
        names_.push_back({"x", audio, true});
        names_.push_back({"y", audio, false});
        names_.push_back({"kept", audio, false});
        text += "sample {\ny = x; z = 0.0;\n" + block(3);
        if (voiced_)
            text += "if (!note.held && " + value(logic, 1) + ") { note.end(); }\n";
        // Once in every case, whatever the way.
        if (resources_ & 1)
            text += "if (!cell.active()) { cell.start(0.0); }\n";
        if (resources_ & 2)
            text += "if (!group.active()) { group.start(60.0, 0.7, counts[0]); }\n";
        text += pick(2) ? "line.write(" + value(audio, 2) + ");\n"
                        : "if (" + value(logic, 1) + ") { line.write(" + value(audio, 1) +
                              "); } else { line.write(" + value(audio, 2) + "); }\n";
        text += "echo.write(" + value(real, 2) + ");\n" + block(3) + "y += " + value(audio, 4) +
                (voiced_ ? "" : ";\nlevel = " + value(real, 2)) +
                ";\nz = s0 + float(s1) + s3 + float(s4) + float(s6 % 100); // Shows the "
                "memory.\n}\n}\n";
        names_.resize(visible);
        return text;
    }
    static constexpr const char* declarations[] = {
        "resource sample<2> tone id(\"tone\");\n", "resource multisample<2> zones id(\"zones\");\n",
        "resource wavetable table2 id(\"table2\");\n",
        "resource neural net format(\"numbers\") id(\"net\");\n"};
    static std::string allDeclarations() {
        std::string text;
        for (const auto* one : declarations)
            text += one;
        return text;
    }
    // Cables from the resources around a node to its own ones.
    std::string supply(const std::string& node, const std::string& type) {
        static const char* names[] = {"tone", "zones", "table2", "net"};
        const auto found = owned_.find(type);
        std::string text;
        for (std::uint32_t i = 0; i < 4; ++i)
            if ((found == owned_.end() ? 15 : found->second) >> i & 1)
                text += std::string(names[i]) + " -> " + node + '.' + names[i] + "; ";
        return text;
    }
    // Two processors that receive the same note, one after the other.
    std::string voice(const std::string& name) {
        std::string text = processor(name + "a") + processor(name + "b");
        return text + "voice " + name +
               " { in audio<2> x; in note note; in transport t; out audio<2> y; out audio<1> z;\n" +
               allDeclarations() + "node a = " + name + "a() id(\"a\"); node b = " + name +
               "b() id(\"b\");\npublish a.p as p id(\"p\"); publish b.glide as glide"
               " id(\"glide\"); publish b.hertz as hertz id(\"hertz\");\n"
               "publish a.steps as steps id(\"steps\"); publish a.mode as mode id(\"mode\");\n"
               "graph { x -> a.x; note -> a.note; note -> b.note; t -> a.t; a.y -> b.x;"
               " a.z -> b.side; b.y -> y; " +
               (pick(2) ? "a" : "b") + ".z -> z; " + supply("a", name + "a") +
               supply("b", name + "b") + "} }\n";
    }
    // Voices between processors, with the same ports as the row below.
    std::string band() {
        std::string nodes;
        for (const auto* n : {"0", "1"}) {
            static const char* modes[] = {"poly", "poly", "mono", "legato"};
            nodes += "node v" + std::string(n) + " = V" + n + "() voices(" +
                     std::to_string(1 + pick(5)) + ") mode(" + modes[pick(4)] + ") steal(" +
                     (pick(3) ? "oldest" : "none") + ") glide(" + (pick(2) ? "time" : "0.0005") +
                     ") bend(" + (pick(2) ? "range" : "12.0") + ") unison(" +
                     (pick(2) ? "parts" : "1") + ") id(\"v" + n + "\");\n";
            for (const auto* setting : {"p", "glide", "hertz", "steps", "mode"})
                nodes += std::string("publish v") + n + '.' + setting + " as " + setting + n +
                         " id(\"" + setting + n + "\");\n";
        }
        return "pub instrument Band {\nin audio<2> x; in optional audio<1> side;\n"
               "out audio<2> y; out audio<1> z; out control<bipolar> level;\n"
               "in midi m; in transport t;\n"
               "param double time = 0.001 range(0.0, 0.002) id(\"time\");\n"
               "param double range = 2.0 range(0.0, 24.0) id(\"range\");\n"
               "param int parts = 2 range(1, 4) id(\"parts\");\n"
               "node a = P0() id(\"a\"); node b = P1() id(\"b\"); node c = P2() id(\"c\");\n" +
               nodes + allDeclarations() +
               "graph {\nx -> a.x; side -> a.side; m -> a.m; t -> a.t; a.y -> v0.x; m -> v0.note;"
               " t -> v0.t;\nv0.y -> b.x; v0.z -> b.side; b.y -> v1.x; m -> v1.note;\n"
               "v1.y -> c.x; m -> c.m; c.y -> y; v1.z -> z; c.level -> level;\n" +
               supply("a", "P0") + supply("b", "P1") + supply("c", "P2") + supply("v0", "V0") +
               supply("v1", "V1") + "}\n}\n";
    }
    // All of them in a row, with some of their settings published.
    std::string graph(int processors) {
        std::string nodes, cables, before = "x";
        for (int i = 0; i < processors; ++i) {
            const auto n = std::to_string(i);
            nodes += "node n" + n + " = P" + n + "() id(\"n" + n + "\");\n";
            cables += supply("n" + n, "P" + n) + '\n';
            if (pick(3))
                nodes += "publish n" + n + ".p as p" + n + " id(\"p" + n + "\");\n";
            cables += before + " -> n" + n + ".x;\n";
            if (!pick(3))
                nodes += "publish n" + n + ".hertz as h" + n + " id(\"h" + n + "\");\n";
            if (!pick(3))
                nodes += "publish n" + n + ".mode as m" + n + " id(\"m" + n + "\");\n";
            if (!pick(3))
                cables += "side -> n" + n + ".side;\n";
            else if (i && !pick(3))
                cables += "n" + std::to_string(i - 1) + ".z -> n" + n + ".side;\n";
            if (pick(4))
                cables += "m -> n" + n + ".m;\n";
            if (pick(4))
                cables += "t -> n" + n + ".t;\n";
            if (i < 3)
                cables += "n" + n + ".o -> o" + n + ";\n";
            if (!pick(3))
                cables += "g -> n" + n + ".q;\n";
            if (!pick(3))
                nodes += "publish n" + n + ".steps as i" + n + " id(\"i" + n + "\");\n";
            before = "n" + n + ".y";
        }
        return "pub effect Chain {\nin audio<2> x; in optional audio<1> side;\n"
               "out audio<2> y; out audio<1> z; out control<bipolar> level;\n"
               "in midi m; out midi o0; out midi o1; out midi o2; in transport t;\n"
               "param double g = 0.25 id(\"g\");\n" +
               allDeclarations() + nodes + "graph {\n" + cables + before +
               " -> y; n0.z -> z; n0.level -> level;\n}\n}\n";
    }
    std::mt19937 random_;
    std::vector<Name> names_;
    std::vector<Known> functions_;
    std::string channel_; // Variable of the loop on the channels around, if any.
    int count_ = 0;
    bool calls_ = false, settings_ = false, inSample_ = false, inMidi_ = false;
    bool voiced_ = false;         // Inside a voice: a note, and no MIDI.
    std::uint32_t resources_ = 0; // Of this processor, one bit for each of its declarations.
    std::map<std::string, std::uint32_t> owned_;
};
// What the host gives before the first frame, then after some of them.
using Contents = std::map<std::string, test::Given>;
Contents contents(bool later) {
    const auto noise = [](std::uint32_t seed, std::size_t frames, float gain = 1) {
        std::mt19937 random(seed);
        std::vector<float> all(frames);
        for (auto& x : all)
            x = gain * (static_cast<float>(random() % 2001) / 1000.f - 1.f);
        return all;
    };
    std::vector<Resource::Sound> sounds(3);
    sounds[0].channels = {noise(1, 90), noise(2, 90)};
    sounds[0].sampleRate = 44100;
    sounds[0].key = 57.25;
    sounds[0].loopStart = 20;
    sounds[0].loopEnd = 71;
    sounds[0].loopFade = 12;
    sounds[0].loopUntilRelease = true;
    sounds[1].channels = {noise(3, 33)};
    sounds[1].loopStart = 3;
    sounds[1].loopEnd = 8;
    sounds[2].channels = {noise(4, 700, 1e20f)};
    std::vector<Resource::Zone> zones(6);
    for (std::uint32_t i = 0; i < 6; ++i) {
        auto& z = zones[i];
        z.sound = i % 3;
        z.key = 50 + 5.5 * i;
        z.turns = 1 + i % 3;
        z.turn = i % 2 % z.turns;
        z.group = i % 2;
        z.mutedBy = i % 3;
        z.pan = i / 5.0 - 0.5;
        z.velocityFadeIn = 0.25 * (i % 4);
        z.velocityFadeOut = 0.1 * (i % 5);
        z.endFade = 3 * i;
        z.start = i;
    }
    zones[3].trigger = zones[4].trigger = CYAL_ON_RELEASE;
    zones[4].releaseDecay = 4000;
    zones[1].loopStart = 4;
    zones[1].loopEnd = 30;
    zones[1].loopFade = 4;
    if (later) {
        std::swap(sounds[0], sounds[1]);
        for (auto& zone : zones)
            zone.end = 20;
        zones[1].loopEnd = 25;
        zones.pop_back();
    }
    const auto model = [&](std::size_t rows, std::size_t places) {
        std::vector<std::vector<float>> all;
        for (std::size_t i = 0; i < rows; ++i)
            all.push_back(noise(static_cast<std::uint32_t>(5 + i), places));
        return Resource::model(ResourceKind::neural, all, "numbers");
    };
    Contents all{{"tone", Resource::sample(sounds[0])},
                 {"zones", Resource::multisample(sounds, zones)},
                 {"table2", later ? Resource::wavetable({noise(7, 80), noise(8, 80)}, 10)
                                  : Resource::wavetable({noise(9, 64)}, 16)},
                 {"net", later ? model(1, 2) : model(4, 5)}};
    for (const auto& [name, content] : all)
        CHECK(content != nullptr);
    return all;
}
void give(Instance& instance, const Contents& all) {
    for (const auto& [name, content] : all)
        if (const auto index = instance.findResource(name))
            CHECK(instance.give(*index, content) == ResourceStatus::ok);
}
// Between nothing and everything, as the program: a host may have found nothing yet.
std::unique_ptr<Instance> ready(const std::shared_ptr<const Executable>& executable,
                                std::string_view entry, const Contents& given) {
    auto instance = Instance::create(executable, entry);
    CHECK(instance != nullptr);
    give(*instance, given);
    return instance;
}
// The first two outputs take the place of the two inputs, crossed.
Rendering renderInPlace(Instance& instance, const std::vector<std::vector<float>>& in,
                        const BlockEvents& events, std::span<const std::uint32_t> states) {
    const auto frames = static_cast<std::uint32_t>(in[0].size());
    CHECK(instance.prepare({48000, frames, 128}));
    Rendering result{{}, {in[1], in[0], in[2], std::vector<float>(frames)}, {}};
    const float* inputs[] = {result.outputs[1].data(), result.outputs[0].data(),
                             result.outputs[2].data()};
    float* outputs[] = {result.outputs[0].data(), result.outputs[1].data(),
                        result.outputs[2].data(), result.outputs[3].data()};
    std::vector<Action> room(1 << 16);
    ActionList actions{room};
    result.result = instance.process(inputs, outputs, frames, events, actions, {states, {}});
    result.actions.assign(actions.all().begin(), actions.all().end());
    return result;
}
template <class T>
std::vector<T> between(std::span<const T> all, std::uint32_t begin, std::uint32_t end) {
    std::vector<T> result;
    for (auto item : all)
        if (item.frame >= begin && item.frame < end) {
            item.frame -= begin;
            result.push_back(item);
        }
    return result;
}
// The second instance goes on with what the first one was doing, unless it is the same one. The
// actions are left out: they name the events of their own block. later: replaces the contents
// between the two parts.
std::vector<std::vector<float>> renderInTwo(Instance& first, Instance& second, std::uint32_t cut,
                                            const std::vector<std::vector<float>>& in,
                                            const BlockEvents& events,
                                            std::span<const std::uint32_t> states,
                                            const Contents& later = {}) {
    const auto frames = static_cast<std::uint32_t>(in[0].size());
    CHECK(first.prepare({48000, 2 * frames, 128}) && second.prepare({48000, 2 * frames, 128}));
    std::vector<std::vector<float>> out(4, std::vector<float>(frames));
    const auto part = [&](Instance& instance, std::uint32_t begin, std::uint32_t end) {
        std::vector<const float*> inputs;
        std::vector<float*> outputs;
        for (const auto& channel : in)
            inputs.push_back(channel.data() + begin);
        for (auto& channel : out)
            outputs.push_back(channel.data() + begin);
        const auto parameters = between(events.parameters, begin, end);
        const auto midi = between(events.midi, begin, end);
        const auto song = between(events.song, begin, end);
        ActionList none;
        CHECK(instance
                  .process(inputs, outputs, end - begin, {parameters, midi, {}, song}, none,
                           {states, {}})
                  .status == ProcessStatus::ok);
    };
    part(first, 0, cut);
    give(first, later);
    const auto state = first.saveState();
    if (&first != &second && !second.restoreState(state)) {
        // Only a lost signal is refused: a filter full of infinities would never recover.
        CHECK(std::any_of(state.values.begin(), state.values.end(), [](const auto& v) {
            return v.format.starts_with("cydsp.") &&
                   std::any_of(v.values.begin(), v.values.end(),
                               [](double one) { return !std::isfinite(one); });
        }));
        return {};
    }
    part(second, cut, frames);
    return out;
}
template <class T> void sort(std::vector<T>& events) {
    std::stable_sort(events.begin(), events.end(),
                     [](const T& a, const T& b) { return a.frame < b.frame; });
}
int compare(std::uint32_t seed, std::size_t& asked, int& moved) {
    constexpr std::uint32_t frames = 150;
    const auto text = Author(seed).module(13);
    const auto program = test::valid(text);
    if (!program) {
        std::cerr << text;
        return 0;
    }
    const auto engines = test::engines(program);
#ifdef CYAL_NATIVE
    if (engines.size() != 3)
        std::cerr << text; // To find what cannot be compiled.
#endif
    std::mt19937 random(seed);
    int finite = 0;
    for (const auto& entry : program->entries()) {
        std::vector<std::vector<float>> in(3, std::vector<float>(frames));
        for (auto& channel : in)
            for (auto& x : channel)
                x = static_cast<float>(static_cast<int>(random() % 4001) - 2000) / 1000.f;
        // The second half meets extreme samples.
        const float extremes[] = {0.f,
                                  -0.f,
                                  1e-40f,
                                  3e38f,
                                  std::numeric_limits<float>::infinity(),
                                  std::numeric_limits<float>::quiet_NaN()};
        for (int i = 0; i < 12; ++i)
            in[random() % 3][frames / 2 + random() % (frames / 2)] = extremes[random() % 6];
        std::vector<ParameterEvent> events;
        for (int i = 0; i < 40; ++i) {
            const auto index = random() % static_cast<std::uint32_t>(entry.parameters.size());
            const auto& p = entry.parameters[index];
            const double part = static_cast<double>(random() % 5000) / 4000 - 0.125;
            const double value =
                p.range ? p.range->minimum + part * (p.range->maximum - p.range->minimum)
                        : part * 3;
            const bool modulation = p.modulatable && random() % 4 == 0;
            events.push_back({random() % frames, index, modulation ? value / 2 : value,
                              random() % 2 ? 0 : random() % 90,
                              modulation ? EventKind::modulation : EventKind::base});
            if (modulation && p.perNote && random() % 2)
                events.back().note = random() % 4;
        }
        sort(events);
        std::vector<MidiEvent> notes;
        for (int i = 0; i < 25; ++i)
            notes.push_back(test::midi(random() % frames, random() % CYAL_MIDI_KINDS,
                                       random() % 128, (random() % 1001) / 1000.0, random() % 3,
                                       1 + random() % 16));
        if (!entry.voices.empty()) // Few keys, so that they meet.
            for (int i = 0; i < 60; ++i) {
                auto& note = notes.emplace_back(test::midi(
                    random() % frames, random() % 4 ? random() % 2 : random() % CYAL_MIDI_KINDS,
                    60 + random() % 4, (random() % 1001) / 1000.0, 0, 1 + random() % 2));
                note.note = random() % 2 ? CYAL_NO_NOTE : random() % 4;
                note.ramp = random() % 2 ? 0 : random() % 40;
            }
        sort(notes);
        std::vector<SongPosition> song{
            {random() % 30, CYAL_PLAYING, 3.5, 0, 4, 333.3, 0.01},
            {60 + random() % 30, CYAL_PLAYING | CYAL_JUMP, 1, 0, 3, 77, 0},
            {120 + random() % 30, 0, 2, 0, 3, 77, 0}};
        const BlockEvents all{events, notes, {}, song};
        RenderOptions options;
        options.inputStates = {0, random() % 3};
        options.quality = static_cast<Quality>(1 + random() % 2);
        std::shared_ptr<const Executable> before;
        std::optional<Rendering> expected;
        SavedState state;
        const auto given = random() % 8 ? contents(false) : Contents{};
        const auto others = contents(true);
        const auto change = 1 + random() % 149;
        std::vector<std::vector<float>> changed;
        for (const auto& engine : engines) {
            const auto instance = ready(engine.executable, entry.name, given);
            options.blockFrames = 1 + random() % 70;
            const auto result = renderEvents(*instance, in, frames, all, options);
            CHECK(result.result.status == ProcessStatus::ok);
            if (options.quality == Quality::direct) { // The one of these two renderings.
                const auto fresh = [&](const auto& from) { return ready(from, entry.name, given); };
                CHECK(test::same(
                    renderInPlace(*fresh(engine.executable), in, all, options.inputStates),
                    result));
                const auto from = before ? before : engine.executable;
                const auto two = renderInTwo(*fresh(from), *fresh(engine.executable),
                                             1 + random() % 149, in, all, options.inputStates);
                CHECK(two.empty() || test::same({result.result, two, result.actions}, result));
                moved += !two.empty();
                // The same change of every content, with and without another instance.
                const auto one = fresh(engine.executable);
                const auto whole =
                    renderInTwo(*one, *one, change, in, all, options.inputStates, others);
                if (changed.empty())
                    changed = whole;
                CHECK(test::same({{}, whole, {}}, {{}, changed, {}}));
                const auto apart = renderInTwo(*fresh(from), *fresh(engine.executable), change, in,
                                               all, options.inputStates, others);
                CHECK(apart.empty() || test::same({{}, apart, {}}, {{}, changed, {}}));
            }
            before = engine.executable;
            if (!expected) {
                expected = result;
                state = instance->saveState();
                finite += std::isfinite(result.outputs[2][frames / 2 - 1]);
                asked += result.actions.size();
                continue;
            }
            const bool agree =
                test::same(result, *expected) && test::same(instance->saveState(), state);
            if (!agree)
                std::cerr << engine.name << " differs on " << entry.name << " of program " << seed
                          << '\n';
            CHECK(agree);
        }
    }
    return finite;
}
void compare(std::initializer_list<std::uint32_t> seeds) {
    int finite = 0;
    int moved = 0;
    std::size_t asked = 0;
    for (const auto seed : seeds)
        finite += compare(seed, asked, moved);
    CHECK(moved > 15);
    CHECK(asked > 1000);
    CHECK(finite > 15); // Comparing NaN alone would prove little.
}
} // namespace
// Several suites, which run at the same time.
TEST(Random1, enginesAgree) {
    compare({1, 2, 3});
}
TEST(Random2, enginesAgree) {
    compare({4, 5, 6});
}
TEST(Random3, enginesAgree) {
    compare({7, 8, 9});
}
TEST(Random4, enginesAgree) {
    compare({10, 11, 12});
}
