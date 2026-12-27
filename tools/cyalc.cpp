#include "SoundFiles.h"
#include "cyal/CyAL.h"
#ifdef CYAL_NATIVE
#include "cyal/Native.h"
#endif
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif
namespace {
constexpr const char* usage =
    "usage:\n"
    "  cyalc check   <file> [--format json]\n"
    "  cyalc inspect <file> [--format json]\n"
    "  cyalc render  <file> [--entry <name>] [--frames <count>] [--block <frames>]\n"
    "                 [--input <value>[,<value>...]] [--unconnected <input>]...\n"
    "                 [--event <frame>:<id>=<value>[,<ramp>]]...\n"
    "                 [--modulation <frame>:<id>[@<note>]=<value>[,<ramp>]]...\n"
    "                 [--midi <frame>:[<input>/]<kind>[@<note>]=<number>[,<value>[,<channel>\n"
    "                                                          [,<ramp>]]]]...\n"
    "                 [--change <frame>:<control>=<value>]... [--tempo <beats per minute>]\n"
    "                 [--rate <frames per second>] [--quality economy|direct|offline]\n"
    "                 [--voices <count>] [--resource <id>=<file>]...\n"
    "                 [--engine evaluator|jit]\n"
    "  cyalc build   <file> [--output <module>] [--format json]\n"
    "  cyalc edit    <file> <processor> <operation>... [--write]\n"
    "  cyalc describe\n"
    "  cyalc --version\n"
    "\n"
    "With --format json, check and build write their errors and warnings to the output, as JSON,\n"
    "with the changes that would correct them. describe writes, as JSON, everything that this\n"
    "version knows: roles, types, functions, units, formats, codes of the errors.\n"
    "\n"
    "Imported modules are looked for in the *.cyal files of the same folder, and in those of the\n"
    "folders given with --library <folder>, as many times as needed, after any command.\n"
    "\n"
    "render writes the samples of each frame as text, and what the program asks to the host, such\n"
    "as the notes of its outputs. Every input channel receives a constant, 1 by default. An event\n"
    "sets a parameter from its frame, counted from 0, and a modulation is added to it; both may\n"
    "take some frames to arrive, the ramp. A choice is given by its identifier. midi gives an\n"
    "event to an input, the only one by default: noteOn, noteOff, noteStop, notePressure,\n"
    "noteBend, noteVolume, notePan, noteTimbre, noteExpression, noteVibrato, control, pressure,\n"
    "pitchBend or program. A number after @ is the identity of a note. change tells that the\n"
    "application has changed something. With a tempo, the song plays from the first frame, in\n"
    "4/4. voices limits the notes heard at once. resource gives a WAV file, or for a multisample\n"
    "an SFZ file as well, and lines of numbers for a model. The evaluator is the reference; jit\n"
    "runs machine code.\n"
    "\n"
    "build writes a module of machine code, <file> with the extension dll by default, and\n"
    "<module>.json which describes it to a host. A name that ends with .obj only gives the object\n"
    "file, before the link.\n"
    "\n"
    "edit applies the same operations as a graph editor, all of them or none:\n"
    "  --add <type> <name>                 --rename <node> <name>\n"
    "  --insert <type> <name> <from> <to>  --copy <node> <name>\n"
    "  --connect <from> <to>               --remove <node>\n"
    "  --disconnect <from> <to>            --move <card> <x> <y>\n"
    "Elements are given by identifier: main-level, main-level/x, result. A type of another file "
    "is\n"
    "given with its module, studio.color.Drive, and its import is written. The new text is shown,\n"
    "or saved with --write if it is valid. Positions are saved in <file>.layout.\n"
    "\n"
    "exit code: 0 success, 1 the program has errors, 2 wrong command or unreadable file\n";
using Arguments = std::vector<std::string_view>;
std::string quote(std::string_view text) {
    return "'" + std::string(text) + "'";
}
int refuse(const std::string& message) {
    std::cerr << "cyalc: " << message << '\n';
    return 2;
}
template <class T> std::optional<T> parse(std::string_view text) {
    T value{};
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end)
        return std::nullopt;
    return value;
}
// Numbers separated by commas.
template <class T> std::optional<std::vector<T>> parseList(std::string_view text) {
    std::vector<T> values;
    for (std::size_t start = 0; start <= text.size();) {
        const auto end = std::min(text.find(',', start), text.size());
        const auto value = parse<T>(text.substr(start, end - start));
        if (!value)
            return std::nullopt;
        values.push_back(*value);
        start = end + 1;
    }
    return values;
}
struct EventArgument {
    std::uint32_t frame;
    std::string_view id;
    std::vector<double> values;
    std::string_view word; // Instead of the values.
    std::uint32_t note = CYAL_NO_NOTE;
};
std::optional<EventArgument> parseEvent(std::string_view text, std::size_t most, bool words) {
    const auto colon = text.find(':'), equal = text.rfind('=');
    if (colon == std::string_view::npos || equal == std::string_view::npos || equal < colon)
        return std::nullopt;
    const auto frame = parse<std::uint32_t>(text.substr(0, colon));
    auto id = text.substr(colon + 1, equal - colon - 1);
    const auto given = text.substr(equal + 1);
    std::uint32_t note = CYAL_NO_NOTE;
    if (const auto at = id.rfind('@'); at != std::string_view::npos) {
        const auto identity = parse<std::uint32_t>(id.substr(at + 1));
        if (!identity)
            return std::nullopt;
        note = *identity;
        id = id.substr(0, at);
    }
    const auto values = parseList<double>(given);
    if (frame && words && !values && !given.empty())
        return EventArgument{*frame, id, {}, given, note};
    if (!frame || !values || values->size() > most)
        return std::nullopt;
    return EventArgument{*frame, id, *values, {}, note};
}
// As the language names them, in the order of CYAL_NOTE_ON and the following ones.
constexpr const char* midiKinds[] = {"noteOn",         "noteOff",     "notePressure", "noteBend",
                                     "control",        "pressure",    "pitchBend",    "program",
                                     "other",          "noteVolume",  "notePan",      "noteTimbre",
                                     "noteExpression", "noteVibrato", "noteStop"};
static_assert(std::size(midiKinds) == CYAL_MIDI_KINDS);
bool hasNumber(std::uint32_t kind) {
    return kind != CYAL_PRESSURE && kind != CYAL_PITCH_BEND;
}
bool hasValue(std::uint32_t kind) {
    return kind != CYAL_PROGRAM && kind != CYAL_NOTE_STOP;
}
bool hasRamp(std::uint32_t kind) {
    return kind == CYAL_NOTE_PRESSURE || kind == CYAL_NOTE_BEND ||
           (kind >= CYAL_NOTE_VOLUME && kind <= CYAL_NOTE_VIBRATO);
}
template <class T> std::string digits(T value) {
    char text[32];
    return {text, std::to_chars(text, text + sizeof text, value).ptr};
}
// "bass.noteOn(60, 0.5, 1)", nearly as the program says it.
std::string describe(const cyal::Action& a, const CyalEntry& entry) {
    if (a.kind == CYAL_END_NOTES)
        return "end of the notes without a key";
    if (a.kind == CYAL_SET || a.kind == CYAL_PRESS || a.kind == CYAL_RELEASE)
        return std::string(entry.controls[a.port]->id) + (a.kind == CYAL_PRESS ? ".press()"
                                                          : a.kind == CYAL_RELEASE
                                                              ? ".release()"
                                                              : ".set(" + digits(a.value) + ')');
    std::string port;
    std::uint32_t index = 0;
    for (std::uint32_t i = 0; i < entry.portCount; ++i)
        if (const auto& p = *entry.ports[i];
            p.kind == CYAL_MIDI &&
            (p.isOutput != 0) == (a.kind != CYAL_CONSUME && a.kind != CYAL_NOTE_ENDED))
            if (index++ == a.port)
                port = p.id;
    if (a.kind == CYAL_SEND || a.kind == CYAL_CONSUME)
        return port + (a.kind == CYAL_SEND ? ".send" : ".consume") + ", event " +
               std::to_string(a.index);
    if (a.kind == CYAL_NOTE_ENDED)
        return port + ", end of the note " + digits(a.number) +
               (a.note == CYAL_NO_NOTE ? "" : " @" + std::to_string(a.note));
    auto text = port + '.' + midiKinds[a.kind] + '(';
    if (hasNumber(a.kind))
        text += digits(a.number) + ", ";
    if (hasValue(a.kind))
        text += digits(a.value) + ", ";
    return text + std::to_string(a.channel) + ')';
}
const char* describe(cyal::ProcessStatus status) {
    using cyal::ProcessStatus;
    switch (status) {
    case ProcessStatus::ok:
        return "success";
    case ProcessStatus::notPrepared:
        return "the block size is not valid, or the program refuses this sample rate";
    case ProcessStatus::unsortedEvents:
        return "events must be given in time order";
    case ProcessStatus::eventOutsideBlock:
        return "an event is after the last frame";
    case ProcessStatus::nonFiniteValue:
        return "an event has a value that is not a number";
    default:
        return "the block was refused";
    }
}
// Reason of a refusal by a part that needs LLVM.
#ifndef CYAL_NATIVE
constexpr const char* withoutLlvm = "this cyalc was built without LLVM";
#endif
int render(const std::shared_ptr<const cyal::Program>& program, const Arguments& arguments) {
    std::string entry;
    bool jit = false;
    std::uint32_t frames = 16, block = 0;
    std::vector<float> values;
    std::vector<EventArgument> requested, modulations, notes, told;
    std::vector<std::string_view> unconnected, resources;
    cyal::RenderOptions options;
    double tempo = 0;
    for (std::size_t i = 0; i < arguments.size(); i += 2) {
        const auto option = arguments[i];
        if (i + 1 == arguments.size())
            return refuse(quote(option) + " needs a value");
        const auto text = arguments[i + 1];
        bool valid = true;
        if (option == "--entry") {
            entry = text;
        } else if (option == "--engine") {
            jit = text == "jit";
            valid = jit || text == "evaluator";
        } else if (option == "--frames" || option == "--block") {
            const auto count = parse<std::uint32_t>(text);
            valid = count && *count > 0 && *count <= 1 << 24;
            (option == "--frames" ? frames : block) = count.value_or(0);
        } else if (option == "--input") {
            const auto list = parseList<float>(text);
            valid = list.has_value();
            values = list.value_or(std::vector<float>{});
        } else if (option == "--event" || option == "--modulation" || option == "--midi" ||
                   option == "--change") {
            const auto event = parseEvent(text,
                                          option == "--midi"     ? 4
                                          : option == "--change" ? 1
                                                                 : 2,
                                          option == "--event");
            valid = event &&
                    (event->note == CYAL_NO_NOTE || option == "--midi" || option == "--modulation");
            if (valid)
                (option == "--event"        ? requested
                 : option == "--modulation" ? modulations
                 : option == "--midi"       ? notes
                                            : told)
                    .push_back(*event);
        } else if (option == "--unconnected") {
            unconnected.push_back(text);
        } else if (option == "--resource") {
            resources.push_back(text);
            valid = text.find('=') != std::string_view::npos;
        } else if (option == "--rate") {
            options.sampleRate = parse<double>(text).value_or(0);
            valid = options.sampleRate > 0;
        } else if (option == "--quality") {
            constexpr std::string_view known[] = {"economy", "direct", "offline"};
            const auto found = std::find(std::begin(known), std::end(known), text);
            valid = found != std::end(known);
            options.quality = static_cast<cyal::Quality>(found - std::begin(known));
        } else if (option == "--voices") {
            options.voices = parse<std::uint32_t>(text).value_or(0);
            valid = options.voices > 0;
        } else if (option == "--tempo") {
            tempo = parse<double>(text).value_or(0);
            valid = tempo >= 1 && tempo <= 1000;
        } else {
            return refuse("unknown option " + quote(option));
        }
        if (!valid)
            return refuse(quote(text) + " is not valid for " + std::string(option));
    }
    std::string names;
    for (const auto& e : program->entries())
        names += (names.empty() ? "" : ", ") + e.name;
    if (names.empty())
        return refuse("this module has no public processor");
    if (entry.empty()) {
        if (program->entries().size() > 1)
            return refuse("choose an entry with --entry: " + names);
        entry = program->entries()[0].name;
    }
    std::shared_ptr<const cyal::Executable> executable = program;
    if (jit) {
#ifdef CYAL_NATIVE
        std::string error;
        const auto code = cyal::native::generate(*program, error);
        executable = code ? cyal::native::load(*code, error) : nullptr;
        if (!executable)
            return refuse(error);
#else
        return refuse(withoutLlvm);
#endif
    }
    const auto instance = cyal::Instance::create(executable, entry);
    if (!instance)
        return refuse("no entry is named " + quote(entry) + "; this module has: " + names);
    for (const auto resource : resources) {
        const auto equal = resource.find('=');
        const auto id = resource.substr(0, equal), file = resource.substr(equal + 1);
        const auto index = instance->findResource(id);
        if (!index)
            return refuse(quote(entry) + " has no resource identified by " + quote(id));
        std::string error, warning;
        const auto content = cyal::files::load(
            *instance->entry().resources[*index],
            std::filesystem::path(std::u8string(file.begin(), file.end())), error, warning);
        if (!content)
            return refuse(error);
        if (!warning.empty())
            std::cerr << "cyalc: warning: " << warning << '\n';
        if (instance->give(*index, content) != cyal::ResourceStatus::ok)
            return refuse(quote(file) + " does not suit " + quote(id));
    }
    if (values.empty())
        values.assign(instance->inputChannels(), 1.f);
    if (values.size() != instance->inputChannels())
        return refuse(quote(entry) + " has " + std::to_string(instance->inputChannels()) +
                      " input channels, --input gives " + std::to_string(values.size()));
    std::vector<cyal::ParameterEvent> events;
    for (const auto* list : {&requested, &modulations})
        for (const auto& event : *list) {
            const auto index = instance->findParameter(event.id);
            if (!index)
                return refuse(quote(entry) + " has no parameter identified by " + quote(event.id));
            const auto& p = *instance->entry().parameters[*index];
            double value = 0, ramp = event.values.size() > 1 ? event.values[1] : 0;
            if (event.values.empty()) {
                const auto* last = p.choices + p.choiceCount;
                const auto* found = std::find_if(
                    p.choices, last, [&](const CyalChoice* c) { return event.word == c->id; });
                if (found == last)
                    return refuse(quote(event.id) + " has no value " + quote(event.word));
                value = static_cast<double>(found - p.choices);
            } else {
                value = event.values[0];
            }
            if (!(ramp >= 0 && ramp <= 1 << 30))
                return refuse("a ramp is a number of frames");
            const bool all = event.note == CYAL_NO_NOTE;
            if (list == &modulations &&
                !(p.flags & (all ? CYAL_MODULATABLE : CYAL_MODULATABLE_PER_NOTE)))
                return refuse(quote(event.id) + " accepts no modulation" +
                              (all ? "" : " of a single note"));
            events.push_back(
                {event.frame, *index, value, static_cast<std::uint32_t>(ramp),
                 list == &modulations ? cyal::EventKind::modulation : cyal::EventKind::base,
                 event.note});
        }
    if (!modulations.empty()) // Two lists, each in the order of the command.
        std::stable_sort(events.begin(), events.end(),
                         [](const auto& a, const auto& b) { return a.frame < b.frame; });
    if (!unconnected.empty()) {
        const auto& shown = instance->entry();
        std::vector<std::string_view> ports;
        for (std::uint32_t i = 0; i < shown.portCount; ++i)
            if (shown.ports[i]->kind == CYAL_AUDIO && !shown.ports[i]->isOutput)
                ports.push_back(shown.ports[i]->id);
        options.inputStates.assign(ports.size(), 0);
        for (const auto id : unconnected) {
            const auto found = std::find(ports.begin(), ports.end(), id);
            if (found == ports.end())
                return refuse(quote(entry) + " has no audio input identified by " + quote(id));
            options.inputStates[static_cast<std::size_t>(found - ports.begin())] = CYAL_UNCONNECTED;
        }
    }
    std::vector<cyal::ControlChange> changes;
    for (const auto& change : told) {
        const auto index = instance->findControl(change.id);
        if (!index)
            return refuse(quote(entry) + " has no control identified by " + quote(change.id));
        changes.push_back({change.frame, *index, change.values[0]});
    }
    std::vector<cyal::MidiEvent> midi;
    for (const auto& note : notes) {
        const auto slash = note.id.rfind('/');
        const auto name = note.id.substr(slash == std::string_view::npos ? 0 : slash + 1);
        const auto kind = std::find(std::begin(midiKinds), std::end(midiKinds), name);
        if (kind == std::end(midiKinds))
            return refuse(quote(name) + " is not a kind of MIDI event");
        std::uint32_t port = 0;
        if (slash != std::string_view::npos) {
            const auto id = note.id.substr(0, slash);
            const auto found = instance->findMidi(id);
            const auto& shown = instance->entry();
            if (!found || std::none_of(shown.ports, shown.ports + shown.portCount,
                                       [&](const auto* p) { return id == p->id && !p->isOutput; }))
                return refuse(quote(entry) + " has no MIDI input identified by " + quote(id));
            port = *found;
        } else if (instance->entry().midiInputs != 1) {
            return refuse(quote(entry) + " has " + std::to_string(instance->entry().midiInputs) +
                          " MIDI inputs: write <input>/" + std::string(name));
        }
        // The arguments that this kind has, in the order of the language.
        const auto index = static_cast<std::uint32_t>(kind - std::begin(midiKinds));
        std::size_t used = 0;
        const auto take = [&](bool present, double otherwise) {
            return present && used < note.values.size() ? note.values[used++] : otherwise;
        };
        const auto number = take(hasNumber(index), 0), value = take(hasValue(index), 0),
                   channel = take(true, 1), ramp = take(hasRamp(index), 0);
        if (used < note.values.size() || !(channel >= 1 && channel <= 16) ||
            !(ramp >= 0 && ramp <= 1 << 30))
            return refuse("a " + std::string(name) + " has too many values or a wrong channel");
        midi.push_back({note.frame, port, index, static_cast<std::uint32_t>(channel), 0, note.note,
                        number, value, static_cast<std::uint32_t>(ramp)});
    }
    std::vector<cyal::SongPosition> song;
    if (tempo > 0)
        song.push_back({0, CYAL_PLAYING, 0, 0, 4, tempo, 0});
    std::vector<std::vector<float>> inputs;
    for (const auto value : values)
        inputs.emplace_back(frames, value);
    options.blockFrames = block ? block : frames;
    const auto rendering =
        cyal::renderEvents(*instance, inputs, frames, {events, midi, changes, song}, options);
    if (rendering.result.status != cyal::ProcessStatus::ok)
        return refuse(describe(rendering.result.status));
    if (rendering.result.nonFiniteInput || rendering.result.nonFiniteOutput)
        std::cerr << "cyalc: warning: the signal contains infinities or NaN\n";
    std::string text;
    if (instance->latency())
        text = "latency: " + std::to_string(instance->latency()) + " frames\n";
    auto action = rendering.actions.begin();
    for (std::uint32_t frame = 0; frame < frames; ++frame) {
        for (; action != rendering.actions.end() && action->frame == frame; ++action)
            text += std::to_string(frame) + ' ' + describe(*action, instance->entry()) + '\n';
        if (rendering.outputs.empty())
            continue;
        text += std::to_string(frame) + ':';
        for (const auto& channel : rendering.outputs) {
            text += ' ' + digits(channel[frame]);
        }
        text += '\n';
    }
    std::cout << text;
    return 0;
}
std::optional<std::string> read(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(file), {}};
    return file ? std::optional(std::move(text)) : std::nullopt;
}
// Written beside the file, then put in its place: an interruption never leaves half a file.
bool save(const std::filesystem::path& path, const std::string& text) {
    auto temporary = path;
    temporary += ".cyalc-tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file << text;
    file.close();
    std::error_code error;
    if (file)
        std::filesystem::rename(temporary, path, error);
    if (file && !error)
        return true;
    std::filesystem::remove(temporary, error);
    return false;
}
int build(const cyal::Program& program, const std::filesystem::path& source,
          const Arguments& arguments) {
    if (!arguments.empty() && (arguments.size() != 2 || arguments[0] != "--output"))
        return refuse("build only accepts --output and a file name");
    auto module = source;
    if (arguments.empty())
        module.replace_extension(".dll");
    else
        module = std::filesystem::path(std::string(arguments[1]));
    if (program.entries().empty())
        return refuse("this module has no public processor");
#ifdef CYAL_NATIVE
    std::string error;
    const auto code = cyal::native::generate(program, error);
    if (code && module.extension() == ".obj")
        return save(module, {code->bytes.data(), code->bytes.size()})
                   ? 0
                   : refuse("the object file cannot be written");
    if (!code || !cyal::native::link(*code, module, error))
        return refuse(error);
    auto description = module;
    description += ".json";
    if (!save(description, cyal::native::manifest(program, module)))
        return refuse("the description of the module cannot be written");
    return 0;
#else
    return refuse(withoutLlvm);
#endif
}
int edit(const std::string& name, std::string text, const Arguments& arguments,
         const cyal::Finder& find) {
    if (arguments.empty() || arguments[0].starts_with("--"))
        return refuse("edit needs the name of a processor");
    std::vector<cyal::Operation> operations;
    bool write = false;
    for (std::size_t i = 1; i < arguments.size();) {
        const std::string option(arguments[i++]);
        const auto take = [&](std::size_t count) {
            std::vector<std::string> values;
            while (values.size() < count && i < arguments.size() && !arguments[i].starts_with("--"))
                values.emplace_back(arguments[i++]);
            return values;
        };
        if (option == "--write") {
            write = true;
            continue;
        }
        const std::map<std::string, std::size_t> counts{
            {"--add", 2},    {"--insert", 4},  {"--copy", 2},       {"--rename", 2},
            {"--remove", 1}, {"--connect", 2}, {"--disconnect", 2}, {"--move", 3}};
        const auto known = counts.find(option);
        if (known == counts.end())
            return refuse("unknown option " + quote(option));
        const auto count = known->second;
        const auto v = take(count);
        if (v.size() < count)
            return refuse(quote(option) + " needs " + std::to_string(count) + " values");
        if (option == "--add")
            operations.emplace_back(cyal::AddNode{v[0], v[1], {}});
        else if (option == "--insert")
            operations.emplace_back(cyal::InsertNode{v[0], v[1], v[2], v[3], {}, {}});
        else if (option == "--copy")
            operations.emplace_back(cyal::CopyNode{v[0], v[1]});
        else if (option == "--rename")
            operations.emplace_back(cyal::RenameNode{v[0], v[1]});
        else if (option == "--remove")
            operations.emplace_back(cyal::RemoveNode{v[0]});
        else if (option == "--connect")
            operations.emplace_back(cyal::Connect{v[0], v[1]});
        else if (option == "--disconnect")
            operations.emplace_back(cyal::Disconnect{v[0], v[1]});
        else {
            const auto x = parse<double>(v[1]), y = parse<double>(v[2]);
            if (!x || !y)
                return refuse("a position is a pair of numbers");
            operations.emplace_back(cyal::MoveCard{v[0], *x, *y});
        }
    }
    if (operations.empty())
        return refuse("edit needs an operation");
    std::error_code error;
    const auto path = std::filesystem::canonical(name, error);
    auto layoutPath = path;
    layoutPath += ".layout";
    cyal::Layout layout;
    if (std::filesystem::exists(layoutPath, error)) {
        const auto stored = read(layoutPath);
        auto parsed = stored ? cyal::parseLayout(*stored) : std::nullopt;
        if (!parsed)
            return refuse(quote(name + ".layout") + " is damaged; repair it or delete it first");
        layout = std::move(*parsed);
    }
    cyal::Document document(name, std::move(text), layout, find);
    const auto original = document.source().text();
    const auto result = document.edit(document.revision(), std::string(arguments[0]), operations);
    if (!result.message.empty())
        return refuse(result.message);
    for (const auto& diagnostic : document.diagnostics())
        std::cerr << cyal::format(document.source(), diagnostic, document.imported());
    if (!write)
        std::cout << document.source().text();
    if (!document.isValid())
        return 1;
    if (write && ((document.source().text() != original && !save(path, document.source().text())) ||
                  (document.layout() != layout && !save(layoutPath, toText(document.layout())))))
        return refuse(quote(name) + " cannot be written");
    return 0;
}
// Takes `--format json` away from the arguments. Empty when it is another format.
std::optional<bool> takeFormat(Arguments& arguments) {
    const auto option = std::find(arguments.begin(), arguments.end(), "--format");
    if (option == arguments.end())
        return false;
    if (option + 1 == arguments.end() || option[1] != "json") {
        refuse("the only format is json");
        return std::nullopt;
    }
    arguments.erase(option, option + 2);
    return true;
}
// Takes the folders away from the arguments. Empty when one is missing.
std::optional<std::vector<std::filesystem::path>> takeLibraries(Arguments& arguments) {
    std::vector<std::filesystem::path> folders;
    for (std::size_t i = 0; i < arguments.size();) {
        if (arguments[i] != "--library") {
            ++i;
            continue;
        }
        std::error_code error;
        if (i + 1 == arguments.size() || !std::filesystem::is_directory(arguments[i + 1], error)) {
            refuse(i + 1 == arguments.size() ? "'--library' needs a folder"
                                             : quote(arguments[i + 1]) + " is not a folder");
            return std::nullopt;
        }
        folders.emplace_back(arguments[i + 1]);
        arguments.erase(arguments.begin() + static_cast<std::ptrdiff_t>(i),
                        arguments.begin() + static_cast<std::ptrdiff_t>(i) + 2);
    }
    return folders;
}
int run(const Arguments& arguments) {
    if (arguments.size() == 1 && arguments[0] == "--version") {
        std::cout << "cyalc " << cyal::version() << '\n';
        return 0;
    }
    if (arguments.size() == 1 && arguments[0] == "--help") {
        std::cout << usage;
        return 0;
    }
    if (arguments.size() == 1 && arguments[0] == "describe") {
        std::cout << cyal::languageToJson();
        return 0;
    }
    const auto command = arguments.empty() ? std::string_view{} : arguments[0];
    if (arguments.size() < 2 || (command != "check" && command != "inspect" &&
                                 command != "render" && command != "build" && command != "edit")) {
        std::cerr << usage;
        return 2;
    }
    Arguments options(arguments.begin() + 2, arguments.end());
    auto folders = takeLibraries(options);
    if (!folders)
        return 2;
    const auto json = command == "check" || command == "inspect" || command == "build"
                          ? takeFormat(options)
                          : false;
    if (!json)
        return 2;
    if ((command == "check" || command == "inspect") && !options.empty())
        return refuse("unknown option " + quote(options.back()));
    const std::string name(arguments[1]);
    const std::filesystem::path path(name);
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error))
        return refuse(quote(name) + " is not a file");
    auto text = read(path);
    if (!text)
        return refuse(quote(name) + " cannot be read");
    folders->insert(folders->begin(), path.parent_path());
    // Most programs import nothing: the folders are read at the first need.
    std::optional<cyal::Library> library;
    const cyal::Finder find = [&](std::string_view module) {
        if (!library)
            library.emplace(*folders);
        return library->find(module);
    };
    if (command == "edit")
        return edit(name, std::move(*text), options, find);
    const cyal::SourceFile source(name, std::move(*text));
    const auto result = cyal::compile(source, nullptr, find);
    if (*json && command != "inspect") // Which writes the program itself.
        std::cout << cyal::toJson(source, result.diagnostics, result.imported);
    else
        for (const auto& diagnostic : result.diagnostics)
            std::cerr << cyal::format(source, diagnostic, result.imported);
    if (!result.program)
        return 1;
    if (command == "inspect")
        std::cout << cyal::toJson(*result.program);
    if (command == "build")
        return build(*result.program, path, options);
    return command == "render" ? render(result.program, options) : 0;
}
} // namespace
int main(int count, char** values) {
#ifdef _WIN32
    // Quoted source lines may hold any character. The console keeps its own setting afterwards.
    // Line endings are written as they are.
    _setmode(_fileno(stdout), _O_BINARY);
    const auto page = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
#endif
    int code = 2;
    try {
        code = run({values + 1, values + count});
    } catch (const std::exception& error) {
        code = refuse(error.what());
    }
#ifdef _WIN32
    if (page)
        SetConsoleOutputCP(page);
#endif
    return code;
}
