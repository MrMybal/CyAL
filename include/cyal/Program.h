#pragma once
#include "cyal/Diagnostic.h"
#include "cyal/Executable.h"
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
namespace cyal {
// The values of the C interface, as the next ones.
enum class NumberType : std::uint8_t {
    float32 = CYAL_FLOAT,
    float64 = CYAL_DOUBLE,
    boolean = CYAL_BOOL,
    int32 = CYAL_INT
};
enum class PortKind : std::uint8_t {
    audio,
    midi,
    transport,
    control,
    note // Of a voice, which is never an entry.
};
enum class Role : std::uint8_t {
    processor,
    effect,
    midiEffect,
    controller,
    instrument,
    voice // Of a node only.
};
struct ParameterRange {
    double minimum = 0, maximum = 0;
    friend bool operator==(const ParameterRange&, const ParameterRange&) = default;
};
struct PortDescription {
    std::string name, id;
    bool output = false;
    PortKind kind = PortKind::audio;
    std::uint32_t channels = 0; // Of an audio port; 1 for a control.
    std::string format;         // Of an audio port: "stereo", "5.1" or "discrete".
    bool optional = false;      // Audio input that may have no cable.
    bool bipolar = false;       // Control from -1 to 1, otherwise from 0 to 1.
};
// Something of the application, that the host knows by this identifier.
struct ControlDescription {
    std::string name, id;
};
struct ChoiceDescription {
    std::string name, id;
    friend bool operator==(const ChoiceDescription&, const ChoiceDescription&) = default;
};
struct ParameterDescription {
    std::string name, id;
    std::string target; // Path of the setting it stands for; its own path unless published.
    // Of a parameter with choices: float64, the place of the present one in the list.
    NumberType type = NumberType::float32;
    double initial = 0;
    std::optional<ParameterRange> range;
    double step = 0;      // From the minimum. 0: any value.
    double smoothing = 0; // In seconds.
    std::uint32_t unit = CYAL_UNIT_NONE;
    std::string unitText, group; // Any text.
    bool logarithmic = false, modulatable = true;
    bool perNote = false; // Read by a voice: a note may have a modulation of its own.
    std::vector<ChoiceDescription> choices;
};
// What a program reads and the host loads.
enum class ResourceKind : std::uint8_t {
    sample = CYAL_SAMPLE,
    multisample = CYAL_MULTISAMPLE,
    wavetable = CYAL_WAVETABLE,
    impulse = CYAL_IMPULSE,
    neural = CYAL_NEURAL,
    soundModel = CYAL_SOUND_MODEL
};
struct ResourceDescription {
    std::string name, id;
    std::string target; // As the one of a parameter.
    ResourceKind kind = ResourceKind::sample;
    std::uint32_t channels = 1; // That the program hears. 0 for a model.
    std::string format;         // That a model must have. Empty: any.
};
struct InstanceDescription {
    std::string name, id;
    std::string path; // module/entry/node ids, stable when a node is renamed or moved.
    std::string type;
};
// Paths of both ends, at any level of nesting.
struct ConnectionDescription {
    std::string from, to;
};
// Part of a saved state. Another program can take it over under the same path and format.
struct FieldDescription {
    std::string path, format;
    std::uint32_t copies = 1; // Values one after the other: for a voice, one for each place.
};
// A delay or an array, which a host moves from one instance to another as a whole.
struct BufferDescription {
    std::string path;
    bool array = false; // Otherwise the history of a signal.
    NumberType type = NumberType::float32;
    std::uint32_t copies = 1; // One for each place of a voice.
};
// The voices that share the notes of a MIDI input.
struct VoicesDescription {
    std::string name, path;
    std::uint32_t most = 0; // Notes heard at once.
    std::uint32_t midiInput = 0;
};
// A public processor or effect, ready to be instantiated.
struct EntryDescription {
    std::string name, path;
    Role role = Role::processor;
    std::vector<PortDescription> ports;
    std::vector<ParameterDescription> parameters;
    std::vector<ControlDescription> controls; // Of a controller.
    std::vector<ResourceDescription> resources;
    // Every nested node, parents first, each level in execution order.
    std::vector<InstanceDescription> instances;
    std::vector<ConnectionDescription> connections;
    // What the processors keep from one frame to the next, except the parameters.
    std::vector<FieldDescription> fields;
    std::vector<BufferDescription> buffers;
    std::vector<VoicesDescription> voices;
    bool unrepeatable = false; // Depends on chance or on a phase that turns freely.
};
struct CompiledEntry;
// Immutable result of a compilation, shared by the instances that use it. Its functions are run
// by the evaluator, the reference for every compiled version.
class Program : public Executable {
  public:
    struct Data;
    explicit Program(std::unique_ptr<const Data>) noexcept;
    ~Program() override;
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;
    [[nodiscard]] const std::string& module() const noexcept;
    [[nodiscard]] const std::vector<EntryDescription>& entries() const noexcept;
    [[nodiscard]] const EntryDescription* find(std::string_view entry) const noexcept;
    [[nodiscard]] const CyalModule& table() const noexcept override;
    [[nodiscard]] const CompiledEntry* compiled(std::string_view entry) const noexcept; // Internal.
    // The text it comes from, without spaces and comments, and those of the files that it imports.
    [[nodiscard]] const std::string& code() const noexcept;
    [[nodiscard]] const std::vector<std::string>& importedCode() const noexcept;

  private:
    std::unique_ptr<const Data> data_;
};
// --- Imports ---
struct FoundModule {
    std::shared_ptr<const SourceFile> file; // Null when there is none.
    std::string problem;                    // Why, when it is not only missing.
};
// Gives the file that starts with `module name;`. The host decides where the files are: in a
// project, in a library, in memory. Class Library reads them in folders. Called at most once for
// each module of a compilation.
using Finder = std::function<FoundModule(std::string_view module)>;
struct Compilation {
    std::shared_ptr<const Program> program; // Null when there is an error.
    // Those of the text compiled first, then file by file, each in the order of the text.
    std::vector<Diagnostic> diagnostics;
    std::vector<std::shared_ptr<const SourceFile>> imported; // Directly or not.
};
// Returns the previous program itself when only spaces and comments differ, imports included.
// Only the public processors of the text itself are entries.
[[nodiscard]] Compilation compile(const SourceFile&,
                                  const std::shared_ptr<const Program>& previous = nullptr,
                                  const Finder& = {});
// Everything above as JSON, with a "schema" number that changes with the layout.
[[nodiscard]] std::string toJson(const Program&);
// Everything that this version knows, from the tables of the compiler: roles, types, functions
// with their arguments, words of a param, units, formats, MIDI events, kinds of resources, reserved
// words and codes of the diagnostics.
[[nodiscard]] std::string languageToJson();
[[nodiscard]] const char* version() noexcept;
} // namespace cyal
