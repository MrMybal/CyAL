#pragma once
#include "cyal/Diagnostic.h"
#include "cyal/Module.h"
#include "cyal/Program.h"
#include <algorithm>
#include <optional>
#include <string_view>
// The words of the language. The parser and the analyzer read them here, and languageToJson
// gives them to the tools: nothing is written twice. Primitives.h has the imported functions,
// Formats.h the formats and the units.
namespace cyal {
struct Word {
    std::string_view name, about;
};
template <std::size_t N>
constexpr std::optional<std::uint32_t> indexOf(const std::string_view (&names)[N],
                                               std::string_view name) {
    const auto found = std::find(std::begin(names), std::end(names), name);
    return found == std::end(names)
               ? std::nullopt
               : std::optional(static_cast<std::uint32_t>(found - std::begin(names)));
}
template <class T, std::size_t N>
    requires requires(const T& word) { word.about; }
constexpr std::optional<std::uint32_t> indexOf(const T (&words)[N], std::string_view name) {
    const auto found = std::find_if(std::begin(words), std::end(words),
                                    [&](const T& word) { return word.name == name; });
    return found == std::end(words)
               ? std::nullopt
               : std::optional(static_cast<std::uint32_t>(found - std::begin(words)));
}
// By Role.
inline constexpr Word roles[] = {
    {"processor", "any calculation, such as an instrument that reads its notes"},
    {"effect", "an audio effect: it has an audio input and an audio output"},
    {"midiEffect", "changes or makes notes: it has a MIDI input and a MIDI output"},
    {"controller", "links a device to the application, and is never a node: it has a MIDI input or "
                   "a control"},
    {"instrument", "plays notes: it has a MIDI input and an audio output"},
    {"voice", "plays one note, and is a node of a graph that makes several copies of it: it has a "
              "note input and an audio output"}};
// By CYAL_FLOAT and the next ones, as NumberType.
inline constexpr std::string_view numberTypes[] = {"float", "double", "bool", "choice", "int"};
struct TypeWord {
    std::string_view name, kind, about;
};
inline constexpr TypeWord builtInTypes[] = {
    {"float", "number", "32 bits; an audio sample is one"},
    {"double", "number", "64 bits"},
    {"int", "number", "32 bits with a sign; goes around when it is too large"},
    {"bool", "number", "true or false; never mixed with the others"},
    {"real", "family", "float or double: the result is a float when every argument is one"},
    {"number", "family", "float, double or int: the result has the largest type of the arguments"},
    {"choice", "setting", "a param that has one of a few names"},
    {"audio", "signal", "audio<N>, or audio<format>: one float for each channel and each frame"},
    {"control", "signal", "output from 0 to 1, or from -1 to 1 for control<bipolar>"},
    {"midi", "port", "events of notes and controllers"},
    {"note", "port", "input of a voice, or of what a voice contains: the note that it plays"},
    {"transport", "port", "input: position and tempo of the song"},
    {"delay", "memory", "delay<N> name(frames): the past of a signal"}};
// After a param.
inline constexpr Word settingWords[] = {
    {"id", "identifier kept by presets and automation, the only one required: id(\"cutoff\")"},
    {"range", "smallest and largest values: range(20.0, 20000.0)"},
    {"step", "from one value to the next, counted from the smallest one: step(1.0)"},
    {"unit", "one of the units, or a quoted text: unit(hertz)"},
    {"scale", "linear or logarithmic, for its display: scale(logarithmic)"},
    {"smooth", "seconds to reach a new value: smooth(0.02)"},
    {"group", "where it is displayed: group(\"Filter\")"},
    {"modulation", "on or off: whether the host may modulate it"},
    {"choices", "of a choice, each one with its identifier: choices(soft id(\"soft\"))"}};
// After a node that is a voice.
inline constexpr Word voiceWords[] = {
    {"voices", "how many notes sound at once, the only one required: voices(16)"},
    {"mode",
     "poly, mono for one note at a time, or legato to join the notes that overlap: mode(mono)"},
    {"steal", "oldest or none: what a new note does when every voice plays: steal(oldest)"},
    {"glide",
     "seconds from the last pitch to the new one, or a param; in legato, only for the notes that "
     "overlap: glide(0.05)"},
    {"bend", "semitones of the pitch wheel, on each side, or a param: bend(2.0)"},
    {"unison", "voices that play each note, or a param of type int: unison(2)"}};
inline constexpr std::string_view voiceModes[] = {"poly", "mono", "legato"};
inline constexpr std::string_view stealing[] = {"none", "oldest"};
// By ResourceKind, after the word resource.
inline constexpr Word resourceKinds[] = {
    {"sample", "a recorded sound: resource sample<2> tone id(\"tone\");"},
    {"multisample", "recorded sounds, with zones that choose among them for each note"},
    {"wavetable", "waves of one period, read at any speed without folding"},
    {"impulse", "the response of a room or of a loudspeaker"},
    {"neural", "the numbers of a neural model, in rows"},
    {"soundModel", "the numbers of another model, such as partials or grains, in rows"}};
// After a resource.
inline constexpr Word resourceWords[] = {
    {"id", "identifier kept by projects, the only one required: id(\"piano\")"},
    {"format", "of a model: the one that its content must have: format(\"com.example.amp.1\")"}};
// What a processor tells of itself.
inline constexpr Word announcements[] = {
    {"latency", "delay of the outputs, in frames: latency = 64.0;"},
    {"tail", "frames that the sound lasts after the last input, or endless: tail = endless;"},
    {"unrepeatable", "two renderings may differ"}};
// What a name after the point means, for the events of a MIDI input and for the calls of a MIDI
// output. The values come in this order: number, value, channel.
struct MidiWord {
    std::string_view name;
    std::uint32_t kind;
    bool number, value, sent; // sent: whether an output has it too.
};
inline constexpr MidiWord midiWords[] = {
    {"noteOn", CYAL_NOTE_ON, true, true, true},
    {"noteOff", CYAL_NOTE_OFF, true, true, true},
    {"noteStop", CYAL_NOTE_STOP, true, false, false},
    {"notePressure", CYAL_NOTE_PRESSURE, true, true, false},
    {"noteBend", CYAL_NOTE_BEND, true, true, false},
    {"noteVolume", CYAL_NOTE_VOLUME, true, true, false},
    {"notePan", CYAL_NOTE_PAN, true, true, false},
    {"noteTimbre", CYAL_NOTE_TIMBRE, true, true, false},
    {"noteExpression", CYAL_NOTE_EXPRESSION, true, true, false},
    {"noteVibrato", CYAL_NOTE_VIBRATO, true, true, false},
    {"control", CYAL_CONTROL_CHANGE, true, true, true},
    {"pressure", CYAL_PRESSURE, false, true, true},
    {"pitchBend", CYAL_PITCH_BEND, false, true, true},
    {"program", CYAL_PROGRAM, true, false, true}};
// By model::SongValue.
inline constexpr std::string_view songValues[] = {"playing", "tempo", "beat", "barStart",
                                                  "beatsPerBar"};
inline constexpr std::string_view songEvents[] = {"start", "stop", "jump"};
// Of a note, the second one with the velocity of the release.
inline constexpr std::string_view noteEvents[] = {"on", "off"};
// By runtime::NoteValue.
struct NoteWord {
    std::string_view name;
    NumberType type;
    std::string_view about;
};
inline constexpr NoteWord noteValues[] = {
    {"key", NumberType::float64, "The key, 60 for the middle C."},
    {"velocity", NumberType::float64, "From 0 to 1."},
    {"pitch", NumberType::float64, "The key on its glide, with every bend: the pitch to play."},
    {"bend", NumberType::float64, "Semitones added to the key, by the note and by its channel."},
    {"pressure", NumberType::float64, "From 0 to 1, of the note or of its channel."},
    {"volume", NumberType::float64, "A gain from 0 to 4, 1 when nothing is said."},
    {"pan", NumberType::float64, "From 0 on the left to 1 on the right, 0.5 when nothing is said."},
    {"timbre", NumberType::float64, "From 0 to 1, 0.5 when nothing is said."},
    {"expression", NumberType::float64, "From 0 to 1, 1 when nothing is said."},
    {"vibrato", NumberType::float64, "From 0 to 1."},
    {"channel", NumberType::int32, "From 1 to 16, 0 when it is not known."},
    {"part", NumberType::int32, "Among the voices that play this note, counted from 0."},
    {"parts", NumberType::int32, "How many voices play this note."},
    {"turn", NumberType::int32, "How many notes the same key started before this one."},
    {"held", NumberType::boolean, "Whether the key or the pedal still holds the note."}};
// By CYAL_ECONOMY and the next ones.
inline constexpr std::string_view qualities[] = {"economy", "direct", "offline"};
// Functions of what is declared, that need no import.
struct Call {
    std::string_view owner, name, argument, type, result, about;
};
inline constexpr Call builtInCalls[] = {
    {"delay", "read", "age", "double", "float", "The value that is this many frames old."},
    {"delay", "write", "input", "float", {}, "Keeps the present frame, exactly once in each one."},
    {"delay", "clear", {}, {}, {}, "Forgets everything."},
    {"midi", "send", "input", "midi", {}, "Of an output: passes the event received, as it is."},
    {"midi", "consume", {}, {}, {}, "Of an input: nobody else uses this event."},
    {"note", "end", {}, {}, {}, "The voice is over once this frame is computed."},
    {"note", "group", "number", "int", {}, "In an event: the group of this voice, from 1."},
    {"note", "mute", "number", "int", {}, "In an event: stops the other voices of a group."},
    {"control", "set", "value", "double", {}, "Asks the application for a value."},
    {"control", "press", {}, {}, {}, "Asks the application to press it."},
    {"control", "release", {}, {}, {}, "Asks the application to release it."}};
// What can be read without a declaration, or in something declared.
struct Value {
    std::string_view owner, name, type, about;
};
inline constexpr Value builtInValues[] = {
    {{}, "sampleRate", "double", "Frames in a second."},
    {{}, "quality", "quality", "Compared with quality.economy and the other ones."},
    {"array", "length", "int", "How many values it has, known by the compiler."},
    {"audio", "connected", "bool", "Whether the host feeds this optional input."},
    {"transport", "playing", "bool", "Whether the song goes forward."},
    {"transport", "tempo", "double", "Quarter notes in a minute."},
    {"transport", "beat", "double", "Position in quarter notes, at this frame."},
    {"transport", "barStart", "double", "Position where the bar starts."},
    {"transport", "beatsPerBar", "double", "Quarter notes in a bar, 0 when it is not known."}};
// Reserved for the next versions, before a name.
inline constexpr std::string_view laterElements[] = {"modulator", "sequencer", "analyzer", "struct",
                                                     "class"};
struct CodeWord {
    DiagnosticCode code;
    std::string_view name, about;
};
inline constexpr CodeWord diagnosticCodes[] = {
    {DiagnosticCode::unknownCharacter, "unknownCharacter", "a character without a meaning"},
    {DiagnosticCode::unterminatedComment, "unterminatedComment", "a comment never closed"},
    {DiagnosticCode::unterminatedString, "unterminatedString", "a text not closed on its line"},
    {DiagnosticCode::invalidNumber, "invalidNumber", "a number written in a wrong way"},
    {DiagnosticCode::invalidSource, "invalidSource", "a file too large, or not in UTF-8"},
    {DiagnosticCode::expected, "expected", "something else is expected here"},
    {DiagnosticCode::notSupported, "notSupported", "planned for a later version"},
    {DiagnosticCode::tooDeep, "tooDeep", "too many levels"},
    {DiagnosticCode::duplicateName, "duplicateName", "a name used twice"},
    {DiagnosticCode::duplicateIdentifier, "duplicateIdentifier", "an identifier used twice"},
    {DiagnosticCode::missingIdentifier, "missingIdentifier", "an identifier must be written"},
    {DiagnosticCode::invalidIdentifier, "invalidIdentifier", "an identifier with a wrong text"},
    {DiagnosticCode::unknownName, "unknownName", "nothing has this name"},
    {DiagnosticCode::recursiveType, "recursiveType", "something contains or calls itself"},
    {DiagnosticCode::circularImport, "circularImport", "files that import each other"},
    {DiagnosticCode::damagedImport, "damagedImport", "the imported file has errors"},
    {DiagnosticCode::incompatibleConnection, "incompatibleConnection",
     "a cable between two different kinds"},
    {DiagnosticCode::channelMismatch, "channelMismatch", "different numbers of channels"},
    {DiagnosticCode::precisionLoss, "precisionLoss", "a double becomes a float: write it"},
    {DiagnosticCode::integerMix, "integerMix", "an int meets a number that is not one: write it"},
    {DiagnosticCode::invalidChannelCount, "invalidChannelCount", "a wrong number of channels"},
    {DiagnosticCode::invalidType, "invalidType", "a type that has no use here"},
    {DiagnosticCode::invalidTarget, "invalidTarget", "this cannot be written"},
    {DiagnosticCode::invalidRange, "invalidRange", "a range, a step or a scale that is impossible"},
    {DiagnosticCode::unrepresentableNumber, "unrepresentableNumber",
     "the type does not hold this number"},
    {DiagnosticCode::invalidArguments, "invalidArguments", "wrong arguments"},
    {DiagnosticCode::wrongRate, "wrongRate", "this does not exist at this moment"},
    {DiagnosticCode::outOfRange, "outOfRange", "a channel or a place that does not exist"},
    {DiagnosticCode::instantaneousCycle, "instantaneousCycle", "a loop of cables without a delay"},
    {DiagnosticCode::inputAlreadyDriven, "inputAlreadyDriven", "two cables for one input"},
    {DiagnosticCode::wrongDirection, "wrongDirection", "a cable the wrong way round"},
    {DiagnosticCode::parameterAlreadyDriven, "parameterAlreadyDriven", "two sources for a setting"},
    {DiagnosticCode::invalidBody, "invalidBody", "a body that is missing, double or misplaced"},
    {DiagnosticCode::outputNotWritten, "outputNotWritten", "a path that gives no value"},
    {DiagnosticCode::programTooLarge, "programTooLarge", "a program above the limits"},
    {DiagnosticCode::unconnected, "unconnected",
     "nothing feeds this: a warning, or an error for a resource"}};
// "CY0401"
[[nodiscard]] std::string codeText(DiagnosticCode);
} // namespace cyal
