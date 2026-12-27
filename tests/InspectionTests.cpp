#include "Fingerprint.h"
#include "Programs.h"
using namespace cyal;
TEST(Inspection, trim) {
    const auto program = test::valid(test::trimText());
    const auto* trim = program->find("Trim");
    CHECK(trim != nullptr);
    CHECK_EQUAL(program->module(), "demo.level");
    CHECK(trim->role == Role::effect);
    CHECK_EQUAL(trim->ports.size(), 2u);
    CHECK(!trim->ports[0].output && trim->ports[1].output);
    for (const auto& port : trim->ports)
        CHECK(port.kind == PortKind::audio && port.channels == 2);
    CHECK_EQUAL(trim->instances.size(), 1u);
    CHECK_EQUAL(trim->instances[0].id, "main-level");
    CHECK_EQUAL(trim->instances[0].path, "demo.level/Trim/main-level");
    CHECK_EQUAL(trim->parameters.size(), 1u);
    const auto& amount = trim->parameters[0];
    CHECK_EQUAL(amount.id, "amount");
    CHECK_EQUAL(amount.target, "demo.level/Trim/main-level/gain");
    CHECK_EQUAL(amount.initial, 0.5);
    CHECK(amount.range == (ParameterRange{0.0, 2.0}));
    CHECK_EQUAL(trim->connections.size(), 2u);
    CHECK_EQUAL(trim->connections[0].to, "demo.level/Trim/main-level/x");
}
TEST(Inspection, renamingKeepsTheIdentity) {
    auto text = test::replaced(test::trimText(), "node level", "node output");
    text = test::replaced(text, "publish level.gain as amount", "publish output.gain as volume");
    text = test::replaced(text, "-> level.x", "-> output.x");
    text = test::replaced(text, "level.y ->", "output.y ->");
    const auto before = test::valid(test::trimText()), after = test::valid(text);
    const auto &a = *before->find("Trim"), &b = *after->find("Trim");
    CHECK_EQUAL(b.instances[0].name, "output");
    CHECK_EQUAL(a.instances[0].path, b.instances[0].path);
    CHECK_EQUAL(a.parameters[0].id, b.parameters[0].id);
    CHECK_EQUAL(a.parameters[0].target, b.parameters[0].target);
}
TEST(Inspection, layoutAndCableOrderChangeNothing) {
    auto text = test::replaced(test::trimText(), "        source -> level.x;\n", "");
    text =
        test::replaced(text, "level.y -> result;", "level.y->result; /* late */ source->level.x;");
    CHECK_EQUAL(toJson(*test::valid(text)), toJson(*test::valid(test::trimText())));
}
TEST(Inspection, nestedNodesFollowTheSignal) {
    const auto program = test::valid(
        "module t;\n"
        "pub effect E { in audio<1> x; out audio<1> y; node last = Pair(); node first = Pair();\n"
        "  publish last.g as g id(\"g\");\n"
        "  graph { x -> first.x; first.y -> last.x; last.y -> y; } }\n"
        "processor Pair { in audio<1> x; out audio<1> y; node inner = Gain();\n"
        "  publish inner.g as g id(\"g\"); graph { x -> inner.x; inner.y -> y; } }\n"
        "processor Gain { in audio<1> x; out audio<1> y; param float g = 0.1 id(\"level\");\n"
        "  sample { y = x * g; } }\n");
    const auto& e = program->entries()[0];
    std::string order;
    for (const auto& i : e.instances)
        order += i.path + ' ';
    CHECK_EQUAL(order, "t/E/first t/E/first/inner t/E/last t/E/last/inner ");
    CHECK_EQUAL(e.parameters[0].target, "t/E/last/inner/level");
    CHECK(toJson(*program).find("\"initial\": 0.1,") != std::string::npos); // Not 0.10000000149.
}
TEST(Inspection, fingerprints) {
    // The examples of the standard, then every length around the size of a block.
    const auto hex = [](const std::string& text) { return toHex(fingerprint(text)); };
    CHECK_EQUAL(hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK_EQUAL(hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK_EQUAL(hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
                "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK_EQUAL(hex(std::string(1000000, 'a')),
                "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    std::string all;
    for (std::size_t size = 0; size < 200; ++size)
        all += hex(std::string(size, 'x'));
    CHECK_EQUAL(hex(all), "f61ffcc417e1f0e59eba2da7fa32fbe05b64e478b68c6bacf990455f00248b98");
    // What is heard, and nothing else.
    const auto source = [](const std::string& body) {
        return std::string(test::valid(test::stereo(body))->table().source);
    };
    CHECK_EQUAL(source("y = x*0.5;"), source("y = x  * 0.5; // half\n"));
    CHECK(source("y = x * 0.5;") != source("y = x * 0.25;"));
}
