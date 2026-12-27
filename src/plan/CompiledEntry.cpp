#include "plan/CompiledEntry.h"
#include "primitives/Primitives.h"
#include <algorithm>
namespace cyal {
namespace {
template <class T> std::vector<const T*> addresses(const std::vector<T>& items) {
    std::vector<const T*> result;
    for (const auto& item : items)
        result.push_back(&item);
    return result;
}
template <class T> std::uint32_t count(const std::vector<T>& items) {
    return static_cast<std::uint32_t>(items.size());
}
template <class T> constexpr std::uint32_t sizeOf = sizeof(T);
CyalParameter shown(const ParameterDescription& p, const std::vector<const CyalChoice*>& choices) {
    CyalParameter result{};
    result.size = sizeOf<CyalParameter>;
    result.type = choices.empty() ? static_cast<std::uint32_t>(p.type) : CYAL_CHOICE;
    result.flags = (p.modulatable ? CYAL_MODULATABLE : 0) | (p.logarithmic ? CYAL_LOGARITHMIC : 0) |
                   (p.perNote ? CYAL_MODULATABLE_PER_NOTE : 0);
    result.unit = p.unit;
    result.choiceCount = count(choices);
    result.name = p.name.c_str();
    result.id = p.id.c_str();
    result.group = p.group.c_str();
    result.unitText = p.unitText.c_str();
    result.initial = p.initial;
    result.step = p.step;
    result.smoothing = p.smoothing;
    result.choices = choices.data();
    if (p.range) {
        result.flags |= CYAL_HAS_RANGE;
        result.minimum = p.range->minimum;
        result.maximum = p.range->maximum;
    } else if (p.type == NumberType::boolean || !choices.empty()) {
        result.flags |= CYAL_HAS_RANGE;
        result.maximum = choices.empty() ? 1 : static_cast<double>(choices.size() - 1);
        result.step = 1;
    }
    return result;
}
} // namespace
std::unique_ptr<CompiledEntry> makeEntry(EntryDescription description, Plan plan) {
    auto result = std::make_unique<CompiledEntry>();
    auto& r = *result;
    r.description = std::move(description);
    r.plan = std::move(plan);
    const auto& d = r.description;
    std::uint32_t inputPorts = 0, outputPorts = 0;
    for (const auto& p : d.ports) {
        CyalPort port{};
        port.size = sizeOf<CyalPort>;
        port.kind = static_cast<std::uint32_t>(p.kind);
        port.isOutput = p.output;
        port.channels = p.channels;
        port.flags = (p.optional ? CYAL_OPTIONAL : 0) | (p.bipolar ? CYAL_BIPOLAR : 0);
        port.name = p.name.c_str();
        port.id = p.id.c_str();
        port.format = p.kind == PortKind::audio ? p.format.c_str() : nullptr;
        r.ports.push_back(port);
        inputPorts += !p.output && p.kind == PortKind::audio;
        outputPorts += p.output && (p.kind == PortKind::audio || p.kind == PortKind::control);
    }
    for (const auto& c : d.controls)
        r.controls.push_back({sizeOf<CyalControl>, 0, c.name.c_str(), c.id.c_str()});
    for (const auto& p : d.parameters) {
        auto& choices = r.choices.emplace_back();
        for (const auto& c : p.choices)
            choices.push_back({sizeOf<CyalChoice>, 0, c.name.c_str(), c.id.c_str()});
    }
    for (std::size_t i = 0; i < d.parameters.size(); ++i)
        r.choiceList.push_back(addresses(r.choices[i]));
    for (std::size_t i = 0; i < d.parameters.size(); ++i)
        r.parameters.push_back(shown(d.parameters[i], r.choiceList[i]));
    for (const auto& f : d.fields)
        r.fields.push_back({sizeOf<CyalField>, f.copies, f.path.c_str(), f.format.c_str()});
    for (const auto& b : d.buffers)
        r.buffers.push_back({sizeOf<CyalBuffer>,
                             static_cast<std::uint32_t>(b.array ? CYAL_ARRAY : CYAL_HISTORY),
                             static_cast<std::uint32_t>(b.type), b.copies, b.path.c_str()});
    for (const auto& v : d.voices)
        r.voices.push_back(
            {sizeOf<CyalVoices>, v.most, v.midiInput, 0, v.name.c_str(), v.path.c_str()});
    for (const auto& s : d.resources)
        r.resources.push_back({sizeOf<CyalResource>, static_cast<std::uint32_t>(s.kind), s.channels,
                               0, s.name.c_str(), s.id.c_str(), s.format.c_str()});
    r.portList = addresses(r.ports);
    r.parameterList = addresses(r.parameters);
    r.controlList = addresses(r.controls);
    r.fieldList = addresses(r.fields);
    r.bufferList = addresses(r.buffers);
    r.voicesList = addresses(r.voices);
    r.resourceList = addresses(r.resources);
    const auto value = [&](std::uint32_t index) -> runtime::Value {
        const auto& slot = r.plan.slots[index];
        return {slot.isKept() ? slot.offset : 0, static_cast<std::uint32_t>(slot.type),
                slot.initial};
    };
    const auto values = [&](const std::vector<std::uint32_t>& slots) {
        std::vector<runtime::Value> all;
        for (const auto index : slots)
            all.push_back(value(index));
        return all;
    };
    const auto objects = [&](const std::vector<std::uint32_t>& memories) {
        std::vector<runtime::Object> all;
        for (const auto index : memories) {
            const auto& object = r.plan.objects[index];
            all.push_back({primitives::types()[object.type].layout, object.offset});
        }
        return all;
    };
    r.parameterValues = values(r.plan.parameters);
    r.states = values(r.plan.states);
    r.clock = values(r.plan.clock);
    r.objects = objects(r.plan.memories);
    for (const auto& b : r.plan.buffers)
        r.rooms.push_back({b.offset, static_cast<std::uint32_t>(b.type), b.array, b.length,
                           b.array ? 0 : r.plan.slots[b.longest].offset, b.voice, b.initial});
    std::size_t voiceOutputs = 0;
    for (const auto& v : r.plan.voices) {
        auto& parts = r.voiceParts.emplace_back();
        for (const auto& p : v.parameters)
            parts.parameters.push_back({p.parameter, r.plan.slots[p.slot].offset});
        parts.states = values(v.states);
        parts.objects = objects(v.memories);
        voiceOutputs = std::max(voiceOutputs, v.outputs.size());
    }
    for (std::size_t i = 0; i < r.plan.voices.size(); ++i) {
        const auto& v = r.plan.voices[i];
        const auto& parts = r.voiceParts[i];
        r.groups.push_back({v.count,
                            v.places,
                            v.mode,
                            v.steals,
                            v.midiInput,
                            count(parts.parameters),
                            count(parts.states),
                            count(parts.objects),
                            count(v.outputs),
                            v.keys,
                            v.place,
                            v.stride,
                            v.own,
                            v.ownEnd,
                            v.settings,
                            v.settingsEnd,
                            value(v.glide),
                            value(v.bend),
                            value(v.unison),
                            parts.parameters.data(),
                            parts.states.data(),
                            parts.objects.data(),
                            v.sums.data(),
                            evaluatorRender()});
    }
    for (std::size_t i = 0; i < r.plan.stages.size(); ++i)
        r.stages.push_back(r.plan.stages[i].isEmpty() && i + 1 < r.plan.stages.size()
                               ? nullptr
                               : evaluatorRender());
    for (const auto slot : r.plan.connections)
        r.connections.push_back(slot ? r.plan.slots[slot].offset : 0);
    for (const auto object : r.plan.resources)
        r.resourcePlaces.push_back(r.plan.objects[object].offset);
    auto& shown = r.entry.shown;
    shown.size = sizeOf<CyalEntry>;
    shown.role = static_cast<std::uint32_t>(d.role);
    shown.flags =
        (d.unrepeatable ? CYAL_UNREPEATABLE : 0) | (d.voices.empty() ? 0 : CYAL_ENDS_NOTES);
    for (const auto& p : d.parameters)
        shown.flags |= p.perNote ? CYAL_PER_NOTE : 0;
    for (const auto& f : d.fields)
        shown.valueCount += f.copies;
    shown.name = d.name.c_str();
    shown.path = d.path.c_str();
    shown.ports = r.portList.data();
    shown.parameters = r.parameterList.data();
    shown.controls = r.controlList.data();
    shown.fields = r.fieldList.data();
    shown.buffers = r.bufferList.data();
    shown.voices = r.voicesList.data();
    shown.voicesCount = count(r.voices);
    shown.resources = r.resourceList.data();
    shown.resourceCount = count(r.resources);
    shown.portCount = count(r.ports);
    shown.parameterCount = count(r.parameters);
    shown.controlCount = count(r.controls);
    shown.fieldCount = count(r.fields);
    shown.bufferCount = count(r.buffers);
    shown.inputPorts = inputPorts;
    shown.outputPorts = outputPorts;
    shown.inputChannels = count(r.plan.inputs);
    shown.outputChannels = count(r.plan.outputs);
    shown.midiInputs = r.plan.midiInputs;
    shown.midiOutputs = r.plan.midiOutputs;
    shown.midiKinds = CYAL_MIDI_KINDS;
    shown.memorySize = evaluatorMemory(r.plan);
    shown.memoryAlignment = r.plan.memoryAlignment;
    auto& e = r.entry;
    e.stateCount = count(r.states);
    e.objectCount = count(r.objects);
    e.parameters = r.parameterValues.data();
    e.states = r.states.data();
    e.objects = r.objects.data();
    e.clock = r.clock.empty() ? nullptr : r.clock.data();
    e.rooms = r.rooms.data();
    e.connections = r.connections.data();
    e.resources = r.resourcePlaces.data();
    e.settings = r.plan.settings;
    e.moving = r.plan.active;
    e.signals = r.plan.pointers;
    e.sums = r.plan.sums;
    e.voiceOutputs = static_cast<std::uint32_t>(voiceOutputs);
    e.groups = r.groups.data();
    e.groupCount = count(r.groups);
    e.stages = r.stages.data();
    e.latency = r.plan.slots[r.plan.latency].offset;
    e.tail = r.plan.slots[r.plan.tail].offset;
    e.plan = &r.plan;
    useEvaluator(e);
    return result;
}
} // namespace cyal
