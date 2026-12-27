#pragma once
#include "plan/Evaluator.h"
#include <memory>
namespace cyal {
// Everything known about one entry, with its description in the form a host reads. The generator
// writes the same table into a module, with compiled functions.
struct CompiledEntry {
    EntryDescription description;
    Plan plan;
    std::vector<CyalPort> ports;
    std::vector<std::vector<CyalChoice>> choices; // By parameter.
    std::vector<CyalParameter> parameters;
    std::vector<CyalControl> controls;
    std::vector<CyalField> fields;
    std::vector<CyalBuffer> buffers;
    std::vector<CyalVoices> voices;
    std::vector<CyalResource> resources;
    // A host finds each description by its address, whatever its size.
    std::vector<std::vector<const CyalChoice*>> choiceList;
    std::vector<const CyalPort*> portList;
    std::vector<const CyalParameter*> parameterList;
    std::vector<const CyalControl*> controlList;
    std::vector<const CyalField*> fieldList;
    std::vector<const CyalBuffer*> bufferList;
    std::vector<const CyalVoices*> voicesList;
    std::vector<const CyalResource*> resourceList;
    std::vector<runtime::Value> parameterValues, states, clock;
    std::vector<runtime::Object> objects;
    std::vector<runtime::Room> rooms;
    std::vector<std::uint32_t> connections, resourcePlaces;
    // By group of voices.
    struct Voices {
        std::vector<runtime::VoiceParameter> parameters;
        std::vector<runtime::Value> states;
        std::vector<runtime::Object> objects;
    };
    std::vector<Voices> voiceParts;
    std::vector<runtime::Group> groups;
    std::vector<runtime::Render> stages;
    EvaluatedEntry entry;
};
// The result holds pointers to itself: it is never moved.
[[nodiscard]] std::unique_ptr<CompiledEntry> makeEntry(EntryDescription, Plan);
} // namespace cyal
