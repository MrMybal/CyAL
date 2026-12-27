/* The smallest host of compiled modules: C, the header of the interface and the system.
 *
 * client <library> <function> <entry> <frames> [<frame>:<parameter>=<value>[,<ramp>]]...
 *        [<frame>:modulation/<parameter>=<value>[,<ramp>]]...
 *        [<frame>:midi/<port>/<kind>=<number>]... [<frame>:control/<index>=<value>]...
 *        [unconnected=<input>]... [rate=<frames per second>]
 *
 * Shows what the module says of the entry, then what it asks for and the samples of each frame.
 * Input channel c receives 1 / (c + 1), the MIDI events have a value of 0.5 and the song plays at
 * 120 beats a minute. A choice is given by its identifier. Halfway, another instance takes over
 * from the first one: settings, values and long memories.
 *
 * client --compare <samples> <samples>
 *
 * Succeeds when both files give the same numbers, however they are written. */
#define _CRT_SECURE_NO_WARNINGS
#include "Module.h"
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
enum {
    MAXIMUM_CHANNELS = 16,
    MAXIMUM_PORTS = 16,
    MAXIMUM_EVENTS = 64,
    MAXIMUM_PARAMETERS = 64,
    MAXIMUM_FIELDS = 256,
    MAXIMUM_FRAMES = 4096
};
static int fail(const char* reason) {
    fprintf(stderr, "client: %s\n", reason);
    return 1;
}
static const char* const numbers[] = {"float", "double", "bool", "choice", "int"};
static const char* const roles[] = {"processor", "effect", "midiEffect", "controller"};
static const char* const kinds[] = {"audio", "midi", "transport", "control"};
static const char* const units[] = {"none",     "hertz",   "seconds",   "milliseconds",
                                    "decibels", "gain",    "semitones", "metres",
                                    "degrees",  "percent", "beats"};
static float inputs[MAXIMUM_CHANNELS][MAXIMUM_FRAMES];
static float outputs[MAXIMUM_CHANNELS][MAXIMUM_FRAMES];
static CyalEvent events[MAXIMUM_EVENTS];
static CyalMidi midi[MAXIMUM_EVENTS];
static CyalChange changes[MAXIMUM_EVENTS];
static uint32_t eventCount, midiCount, changeCount;
static CyalAction actions[2 * MAXIMUM_EVENTS];
static double state[MAXIMUM_FIELDS];
static CyalSetting settings[MAXIMUM_PARAMETERS];
static uint32_t inputStates[MAXIMUM_PORTS], outputStates[MAXIMUM_PORTS];
static double rate = 48000;
/* An instance and its two memories. */
typedef struct Instance {
    void* memory;
    void* storage;
} Instance;

static const char* yes(uint32_t flag) {
    return flag ? "ON" : "OFF";
}
/* In the words of the description that comes with the file. */
static void describe(const CyalEntry* e) {
    uint32_t i, k;
    printf("%s %s %s\n", roles[e->role], e->path, yes(e->flags & CYAL_UNREPEATABLE));
    for (i = 0; i < e->portCount; ++i) {
        const CyalPort* p = e->ports[i];
        printf("port %s %s %s", p->id, p->isOutput ? "out" : "in", kinds[p->kind]);
        if (p->kind == CYAL_AUDIO)
            printf(" %u %s", p->channels, p->format);
        if (p->kind == CYAL_AUDIO && !p->isOutput)
            printf(" %s", yes(p->flags & CYAL_OPTIONAL));
        if (p->kind == CYAL_CONTROL)
            printf(" %s", yes(p->flags & CYAL_BIPOLAR));
        printf("\n");
    }
    for (i = 0; i < e->controlCount; ++i)
        printf("control %s\n", e->controls[i]->id);
    for (i = 0; i < e->parameterCount; ++i) {
        const CyalParameter* p = e->parameters[i];
        printf("parameter %s %s (%s)", p->id, numbers[p->type], p->group);
        if (p->type == CYAL_CHOICE) {
            printf(" %s %s:", p->choices[(uint32_t)p->initial]->id,
                   yes(p->flags & CYAL_MODULATABLE));
            for (k = 0; k < p->choiceCount; ++k)
                printf(" %s/%s", p->choices[k]->name, p->choices[k]->id);
        } else if (p->type == CYAL_BOOL) {
            printf(" %s %s", yes(p->initial != 0), yes(p->flags & CYAL_MODULATABLE));
        } else {
            printf(" %g", p->initial);
            if (p->flags & CYAL_HAS_RANGE)
                printf(" from %g to %g", p->minimum, p->maximum);
            if (p->step > 0)
                printf(" by %g", p->step);
            printf(" in %s", p->unit == CYAL_UNIT_TEXT ? p->unitText : units[p->unit]);
            printf(" %s %g %s", p->flags & CYAL_LOGARITHMIC ? "logarithmic" : "linear",
                   p->smoothing, yes(p->flags & CYAL_MODULATABLE));
        }
        printf("\n");
    }
    for (i = 0; i < e->fieldCount; ++i)
        printf("state %s %s\n", e->fields[i]->path, e->fields[i]->format);
    for (i = 0; i < e->bufferCount; ++i)
        printf("buffer %s %s %s\n", e->buffers[i]->path,
               e->buffers[i]->kind == CYAL_ARRAY ? "array" : "history",
               numbers[e->buffers[i]->type]);
}
/* The module has to write what it reads. */
static void* allocate(uint64_t size, uint64_t alignment) {
    void* memory = _aligned_malloc((size_t)size + 1, (size_t)alignment);
    if (memory)
        memset(memory, 0xCD, (size_t)size);
    return memory;
}
static int start(const CyalEntry* e, uint32_t frames, Instance* result, CyalPrepared* prepared) {
    CyalPreparation wanted;
    memset(&wanted, 0, sizeof wanted);
    wanted.size = sizeof wanted;
    wanted.maximumFrames = frames;
    wanted.sampleRate = rate;
    wanted.quality = CYAL_DIRECT;
    prepared->size = sizeof *prepared;
    result->memory = allocate(e->memorySize, e->memoryAlignment);
    if (!result->memory)
        return 0;
    e->initialize(e, result->memory);
    if (e->prepare(e, result->memory, &wanted, prepared) != CYAL_OK)
        return 0;
    result->storage = allocate(prepared->storageSize, CYAL_STORAGE_ALIGNMENT);
    return result->storage && e->start(e, result->memory, result->storage) == CYAL_OK;
}
static void release(Instance* instance) {
    _aligned_free(instance->memory);
    _aligned_free(instance->storage);
}
/* The second instance goes on from where the first one is. */
static int hand(const CyalEntry* e, const Instance* from, const Instance* to) {
    uint32_t i, k, copy;
    e->save(e, from->memory, settings, state);
    if (e->restore(e, to->memory, settings, state) != CYAL_OK)
        return 0;
    for (i = 0; i < e->bufferCount; ++i)
        for (copy = 0; copy < e->buffers[i]->copies; ++copy) {
            const size_t width = e->buffers[i]->type == CYAL_DOUBLE ? 8
                                 : e->buffers[i]->type == CYAL_BOOL ? 1
                                                                    : 4;
            CyalView old, now;
            old.size = now.size = sizeof old;
            e->view(e, from->memory, i, copy, &old);
            e->view(e, to->memory, i, copy, &now);
            if (now.length != old.length)
                return 0;
            if (e->buffers[i]->kind == CYAL_ARRAY) {
                memcpy(now.data, old.data, width * old.length);
                continue;
            }
            /* The frames known, the oldest one first. */
            for (k = 0; k < old.filled; ++k)
                memcpy((char*)now.data + width * k,
                       (const char*)old.data +
                           width * ((old.now + old.length - old.filled + k) % old.length),
                       width);
            if (e->place(e, to->memory, i, copy, old.filled % old.length, old.filled) != CYAL_OK)
                return 0;
        }
    return 1;
}
/* Whether the module says which outputs are silent. */
static int silences(const CyalEntry* e, uint32_t begin, uint32_t end) {
    uint32_t i, k, c = 0, port = 0, right = 1;
    for (i = 0; i < e->portCount; ++i) {
        uint32_t silent = CYAL_SILENT, last;
        if (!e->ports[i]->isOutput || !e->ports[i]->channels)
            continue;
        for (last = c + e->ports[i]->channels; c < last; ++c)
            for (k = begin; k < end; ++k)
                if (outputs[c][k] != 0)
                    silent = 0;
        right = right && outputStates[port++] == silent;
    }
    return right && port == e->outputPorts;
}
/* The addresses of an input without a cable are never read. */
static void connect(const CyalEntry* e, const float** in, uint32_t begin) {
    uint32_t i, k, c = 0, port = 0;
    for (i = 0; i < e->portCount; ++i)
        if (!e->ports[i]->isOutput && e->ports[i]->kind == CYAL_AUDIO) {
            for (k = 0; k < e->ports[i]->channels; ++k, ++c)
                in[c] = inputStates[port] ? NULL : inputs[c] + begin;
            ++port;
        }
}
/* Frames of the whole signal, with the events that fall inside. */
static uint32_t play(const CyalEntry* e, void* memory, uint32_t begin, uint32_t end) {
    const float* in[MAXIMUM_CHANNELS];
    float* out[MAXIMUM_CHANNELS];
    CyalEvent inside[MAXIMUM_EVENTS];
    CyalMidi notes[MAXIMUM_EVENTS];
    CyalChange changed[MAXIMUM_EVENTS];
    CyalTransport song = {0, CYAL_PLAYING, 0, 0, 4, 120, 0};
    CyalBlock block;
    uint32_t i, result, asked = 0;
    connect(e, in, begin);
    for (i = 0; i < MAXIMUM_CHANNELS; ++i)
        out[i] = outputs[i] + begin;
    memset(&block, 0, sizeof block);
    block.size = sizeof block;
    for (i = 0; i < eventCount; ++i)
        if (events[i].frame >= begin && events[i].frame < end) {
            inside[block.eventCount] = events[i];
            inside[block.eventCount++].frame -= begin;
        }
    for (i = 0; i < midiCount; ++i)
        if (midi[i].frame >= begin && midi[i].frame < end) {
            notes[block.midiCount] = midi[i];
            notes[block.midiCount++].frame -= begin;
        }
    for (i = 0; i < changeCount; ++i)
        if (changes[i].frame >= begin && changes[i].frame < end) {
            changed[block.changeCount] = changes[i];
            changed[block.changeCount++].frame -= begin;
        }
    song.beat = begin * 120.0 / (60 * 48000.0);
    block.inputs = in;
    block.outputs = out;
    block.inputStates = inputStates;
    block.outputStates = outputStates;
    block.events = inside;
    block.midi = notes;
    block.changes = changed;
    block.transport = &song;
    block.transportCount = 1;
    block.actions = actions;
    block.actionCount = &asked;
    block.actionCapacity = 2 * MAXIMUM_EVENTS;
    block.inputChannels = e->inputChannels;
    block.outputChannels = e->outputChannels;
    block.frames = end - begin;
    result = e->process(e, memory, &block);
    for (i = 0; i < asked; ++i)
        printf("action %u kind %u port %u channel %u: %g %g\n", begin + actions[i].frame,
               actions[i].kind, actions[i].port, actions[i].channel, actions[i].number,
               actions[i].value);
    if (result == CYAL_OK && !silences(e, begin, end))
        return CYAL_WRONG_STRUCTURE;
    return result;
}
/* Whether a block with a date after its end is refused, without anything asked. */
static int refuses(const CyalEntry* e, void* memory) {
    const float* in[MAXIMUM_CHANNELS];
    float* out[MAXIMUM_CHANNELS];
    CyalTransport late = {1, CYAL_PLAYING | CYAL_JUMP, 9, 0, 4, 60, 0};
    CyalBlock block;
    uint32_t i, asked = 7;
    connect(e, in, 0);
    for (i = 0; i < MAXIMUM_CHANNELS; ++i)
        out[i] = outputs[i];
    memset(&block, 0, sizeof block);
    block.size = sizeof block;
    block.inputStates = inputStates;
    block.inputs = in;
    block.outputs = out;
    block.inputChannels = e->inputChannels;
    block.outputChannels = e->outputChannels;
    block.frames = 1;
    block.transport = &late;
    block.transportCount = 1;
    block.actions = actions;
    block.actionCount = &asked;
    block.actionCapacity = 1;
    return e->process(e, memory, &block) == CYAL_EVENT_OUTSIDE_BLOCK && asked == 0;
}
/* Reads "midi/0/3" or "control/2", after the frame. */
static int special(uint32_t frame, const char* id, double value) {
    CyalMidi note = {0, 0, 0, 1, 0, CYAL_NO_NOTE, 0, 0, 0, 0.5};
    if (sscanf(id, "midi/%u/%u", &note.port, &note.kind) == 2 && midiCount < MAXIMUM_EVENTS) {
        note.frame = frame;
        note.number = value;
        midi[midiCount++] = note;
        return 1;
    }
    if (sscanf(id, "control/%u", &changes[changeCount].control) == 1 &&
        changeCount + 1 < MAXIMUM_EVENTS) {
        changes[changeCount].frame = frame;
        changes[changeCount++].value = value;
        return 1;
    }
    return 0;
}
/* Reads "cutoff=440,64" or "modulation/cutoff=-0.5", after the frame. */
static int setting(const CyalEntry* e, uint32_t frame, const char* id, const char* value) {
    CyalEvent event = {0, 0, CYAL_BASE, 0, CYAL_NO_NOTE, 0, 0};
    const char* ramp = strchr(value, ',');
    const CyalParameter* p;
    uint32_t k;
    if (!strncmp(id, "modulation/", 11)) {
        event.kind = CYAL_MODULATION;
        id += 11;
    }
    while (event.parameter < e->parameterCount && strcmp(e->parameters[event.parameter]->id, id))
        ++event.parameter;
    if (event.parameter == e->parameterCount || eventCount == MAXIMUM_EVENTS)
        return 0;
    p = e->parameters[event.parameter];
    event.frame = frame;
    event.ramp = ramp ? (uint32_t)strtoul(ramp + 1, NULL, 10) : 0;
    event.value = strtod(value, NULL);
    for (k = 0; k < p->choiceCount; ++k)
        if (!strcmp(p->choices[k]->id, value))
            event.value = k;
    events[eventCount++] = event;
    return 1;
}
static int unconnect(const CyalEntry* e, const char* id) {
    uint32_t i, port = 0;
    for (i = 0; i < e->portCount; ++i)
        if (!e->ports[i]->isOutput && e->ports[i]->kind == CYAL_AUDIO) {
            if (!strcmp(e->ports[i]->id, id)) {
                inputStates[port] = CYAL_UNCONNECTED;
                return 1;
            }
            ++port;
        }
    return 0;
}
static int compare(const char* first, const char* second) {
    FILE* files[2];
    char words[2][64];
    int found[2], same = 1, total = 0;
    files[0] = fopen(first, "r");
    files[1] = fopen(second, "r");
    if (!files[0] || !files[1])
        return fail("a file cannot be read");
    do {
        found[0] = fscanf(files[0], "%63s", words[0]);
        found[1] = fscanf(files[1], "%63s", words[1]);
        same = same && found[0] == found[1] &&
               (found[0] != 1 || strtof(words[0], NULL) == strtof(words[1], NULL));
        ++total;
    } while (same && found[0] == 1);
    fclose(files[0]);
    fclose(files[1]);
    return same && total > 2 ? 0 : fail("the samples are different");
}
int main(int count, char** values) {
    HMODULE library;
    CyalModuleFunction function;
    const CyalModule* module;
    const CyalEntry* entry = NULL;
    Instance first = {NULL, NULL}, second = {NULL, NULL};
    CyalPrepared prepared;
    uint32_t i, c, frames;
    if (count == 4 && !strcmp(values[1], "--compare"))
        return compare(values[2], values[3]);
    if (count < 5)
        return fail("library, function, entry and frames are needed");
    library = LoadLibraryA(values[1]);
    if (!library)
        return fail("the library cannot be loaded");
    function = (CyalModuleFunction)(void*)GetProcAddress(library, values[2]);
    module = function ? function(CYAL_MODULE_ABI) : NULL;
    if (!module || module->abi != CYAL_MODULE_ABI || module->size < sizeof *module)
        return fail("the library is not a module of this interface");
    for (i = 0; i < module->entryCount; ++i)
        if (!strcmp(module->entries[i]->name, values[3]))
            entry = module->entries[i];
    frames = (uint32_t)strtoul(values[4], NULL, 10);
    if (!entry || entry->size < sizeof *entry || entry->requirements || !frames ||
        frames > MAXIMUM_FRAMES || entry->valueCount > MAXIMUM_FIELDS ||
        entry->parameterCount > MAXIMUM_PARAMETERS || entry->inputPorts > MAXIMUM_PORTS ||
        entry->outputPorts > MAXIMUM_PORTS || entry->inputChannels > MAXIMUM_CHANNELS ||
        entry->outputChannels > MAXIMUM_CHANNELS)
        return fail("the entry is missing or too large");
    for (i = 5; i < (uint32_t)count; ++i) {
        char* id;
        char* value = strrchr(values[i], '=');
        const uint32_t frame = (uint32_t)strtoul(values[i], &id, 10);
        if (!value)
            return fail("an event is <frame>:<parameter>=<value>");
        *value++ = 0;
        if (!strcmp(values[i], "rate"))
            rate = strtod(value, NULL);
        else if (!strcmp(values[i], "unconnected")
                     ? !unconnect(entry, value)
                     : *id != ':' || (!special(frame, id + 1, strtod(value, NULL)) &&
                                      !setting(entry, frame, id + 1, value)))
            return fail("no such parameter or input");
    }
    describe(entry);
    for (c = 0; c < entry->inputChannels; ++c)
        for (i = 0; i < frames; ++i)
            inputs[c][i] = 1.f / (float)(c + 1);
    if (!start(entry, frames, &first, &prepared) || !start(entry, frames, &second, &prepared))
        return fail("the entry cannot be prepared");
    if (prepared.latency)
        printf("latency: %u frames\n", prepared.latency);
    if (play(entry, first.memory, 0, frames / 2) != CYAL_OK)
        return fail("the first block was refused");
    if (!refuses(entry, first.memory))
        return fail("a wrong block was not refused");
    if (!hand(entry, &first, &second))
        return fail("the memory was refused");
    if (play(entry, second.memory, frames / 2, frames) != CYAL_OK)
        return fail("the second block was refused");
    for (i = 0; i < frames && entry->outputChannels; ++i) {
        printf("%u:", i);
        for (c = 0; c < entry->outputChannels; ++c)
            printf(" %.9g", outputs[c][i]);
        printf("\n");
    }
    release(&first);
    release(&second);
    return FreeLibrary(library) ? 0 : fail("the library cannot be released");
}
