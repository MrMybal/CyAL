#ifndef CYAL_MODULE_H
#define CYAL_MODULE_H
/* What a compiled module shows to its host. Plain C: any compiler can load a module, without
 * CyAL. A module imports no library, never allocates, never waits, and keeps no global state.
 *
 * Life of an instance:
 *   allocate memorySize bytes aligned on memoryAlignment, then initialize, once;
 *   prepare for a sample rate and a block size; the answer gives the latency, the tail and the
 *   size of the storage, where the long memories such as delays are;
 *   allocate this storage, aligned on CYAL_STORAGE_ALIGNMENT, and start with it;
 *   process blocks.
 * To prepare again, start again with a storage of the new size. One thread at a time for the same
 * memory.
 *
 * Every description starts with its size, so that a field can be added at its end without a new
 * version: read a field only when the size covers it. The lists of a block have a fixed layout. */
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Changes with any incompatible change below. A module answers for its own number only. */
#define CYAL_MODULE_ABI 5u
#define CYAL_MODULE_FUNCTION "cyal_module"

/* A control output gives one value per frame, from a modulator to any setting of the host. */
enum { CYAL_AUDIO = 0, CYAL_MIDI = 1, CYAL_TRANSPORT = 2, CYAL_CONTROL = 3 };
enum {
    CYAL_PROCESSOR = 0,
    CYAL_EFFECT = 1,
    CYAL_MIDI_EFFECT = 2,
    CYAL_CONTROLLER = 3,
    CYAL_INSTRUMENT = 4
};
/* Of a parameter; a choice is the place of one of its choices, counted from 0. */
enum { CYAL_FLOAT = 0, CYAL_DOUBLE = 1, CYAL_BOOL = 2, CYAL_CHOICE = 3, CYAL_INT = 4 };

/* Answer of prepare, start, process and restore. After a refusal by process or restore, nothing
 * has changed: neither the memory nor the outputs. */
enum {
    CYAL_OK = 0,
    CYAL_NOT_PREPARED = 1, /* Or not started. */
    CYAL_BLOCK_TOO_LARGE = 2,
    CYAL_TOO_MANY_EVENTS = 3, /* For hosts that set a limit; a module has none. */
    CYAL_WRONG_CHANNELS = 4,
    CYAL_UNSORTED_EVENTS = 5,
    CYAL_EVENT_OUTSIDE_BLOCK = 6,
    CYAL_UNKNOWN_PARAMETER = 7,
    CYAL_NON_FINITE_VALUE = 8,
    CYAL_PREPARATION_REFUSED = 9, /* A constant of the program is impossible at this rate. */
    CYAL_WRONG_STATE = 10,
    CYAL_UNKNOWN_PORT = 11,    /* Or an unknown control, resource or kind of event. */
    CYAL_NOT_MODULATABLE = 12, /* A modulation for a parameter that takes none. */
    CYAL_UNKNOWN_NOTE = 13,    /* One note, for a parameter that has the same value for all. */
    CYAL_WRONG_STRUCTURE = 14, /* A structure of the host is too short. */
    CYAL_WRONG_CONTENT = 15,   /* Another kind of resource, or values that make no sense. */
    CYAL_NOT_YET = 16,         /* Ask again after a later block. */
    CYAL_STATUS_MASK = 0xFF,
    /* Added to CYAL_OK by process. The samples stay as computed. */
    CYAL_NON_FINITE_INPUT = 0x100,
    CYAL_NON_FINITE_OUTPUT = 0x200,
    CYAL_LOST_ACTIONS = 0x400, /* Some did not fit in the list. */
    /* A noteOff was among them: end all the notes that the program started without a key. */
    CYAL_LOST_RELEASE = 0x800
};

/* --- Description --- */
enum {
    CYAL_OPTIONAL = 1, /* An audio input that may have no cable; the program knows it. */
    CYAL_BIPOLAR = 2   /* A control from -1 to 1, otherwise from 0 to 1. */
};
typedef struct CyalPort {
    uint32_t size;
    uint32_t kind, isOutput;
    uint32_t channels; /* 1 for a control output, 0 without a signal. */
    uint32_t flags, reserved;
    const char* name;
    const char* id;
    /* Of an audio port, with its channels in this order:
     *   mono M          stereo L R             lcr L R C              quad L R Ls Rs
     *   5.0 L R C Ls Rs     5.1 L R C LFE Ls Rs
     *   7.0 L R C Lb Rb Ls Rs     7.1 L R C LFE Lb Rb Ls Rs
     * discrete: channels without a position. Null for the other kinds of ports. */
    const char* format;
} CyalPort;

enum {
    CYAL_UNIT_NONE = 0,
    CYAL_UNIT_HERTZ = 1,
    CYAL_UNIT_SECONDS = 2,
    CYAL_UNIT_MILLISECONDS = 3,
    CYAL_UNIT_DECIBELS = 4,
    CYAL_UNIT_GAIN = 5, /* Linear. */
    CYAL_UNIT_SEMITONES = 6,
    CYAL_UNIT_METRES = 7,
    CYAL_UNIT_DEGREES = 8,
    CYAL_UNIT_PERCENT = 9, /* 1.0 is shown as 100 %. */
    CYAL_UNIT_BEATS = 10,  /* Quarter notes. */
    CYAL_UNIT_TEXT = 11    /* In unitText. */
};
enum {
    CYAL_HAS_RANGE = 1,
    CYAL_MODULATABLE = 2,
    CYAL_LOGARITHMIC = 4,
    CYAL_MODULATABLE_PER_NOTE = 8 /* The voices read it: a note may have a modulation of its own. */
};
typedef struct CyalChoice {
    uint32_t size, reserved;
    const char* name;
    const char* id; /* To save instead of the place, which moves when a choice is added. */
} CyalChoice;
/* The identifier is stable: presets and automation refer to it. */
typedef struct CyalParameter {
    uint32_t size;
    uint32_t type, flags, unit, choiceCount, reserved;
    const char* name;
    const char* id;
    const char* group; /* Empty without one, as the next. */
    const char* unitText;
    /* With a range, as every bool, from 0 to 1, and every choice, from 0 to the last one. */
    double initial, minimum, maximum;
    double step; /* From the minimum. 0: any value. 1 for a bool or a choice. */
    /* In seconds. The module does it: the host sends plain values. It applies to an event without
     * a ramp, once a first frame has been computed: what comes before is there at once. */
    double smoothing;
    const CyalChoice* const* choices;
} CyalParameter;

/* Something of the application that a controller reads and changes: a volume, the play button.
 * The host gives a meaning to the identifier before it processes anything. */
typedef struct CyalControl {
    uint32_t size, reserved;
    const char* name;
    const char* id;
} CyalControl;

/* A value of the memory of the program, written by save. Another instance can take the values
 * over when it has the same paths and the same formats. */
typedef struct CyalField {
    uint32_t size;
    uint32_t copies; /* Values one after the other. The whole of one voice, or of one key, comes
                      * before the next one: a program with fewer of them takes the first ones. */
    const char* path;
    const char* format;
} CyalField;

/* A long memory of the program: the history of a signal, one frame after the other, or an array.
 * Another instance can take over what has the same path, kind and type; an array also needs the
 * same length. */
enum { CYAL_HISTORY = 0, CYAL_ARRAY = 1 };
typedef struct CyalBuffer {
    uint32_t size;
    uint32_t kind, type; /* CYAL_FLOAT, CYAL_DOUBLE, CYAL_INT, or CYAL_BOOL in a byte. */
    uint32_t copies;     /* One, or one for each voice. */
    const char* path;
} CyalBuffer;
typedef struct CyalView {
    uint32_t size, reserved;
    void* data; /* length values */
    /* Of a history: place of the present frame, and how many frames are known before it, in the
     * places before it, the last ones after the first one. */
    uint32_t length, now, filled, reserved2;
} CyalView;

/* The voices that share the notes of a MIDI input. */
typedef struct CyalVoices {
    uint32_t size;
    uint32_t most;      /* Notes heard at once. */
    uint32_t midiInput; /* Its place among them. */
    uint32_t reserved;
    const char* name;
    const char* path;
} CyalVoices;

/* --- Resources ---
 * Sounds and models that the program reads. The host loads them, on any thread but the audio one,
 * and gives a view of them: a module opens no file and writes nothing there. */
enum {
    CYAL_SAMPLE = 0,
    CYAL_MULTISAMPLE = 1, /* Sounds, with zones that choose among them for each note. */
    CYAL_WAVETABLE = 2,
    CYAL_IMPULSE = 3, /* The response of a room, of a loudspeaker. */
    CYAL_NEURAL = 4,  /* Numbers in rows, as the next one: their format says what they mean. */
    CYAL_SOUND_MODEL = 5,
    CYAL_RESOURCE_KINDS = 6
};
/* What the program declares. Without a content, it hears silence. */
typedef struct CyalResource {
    uint32_t size;
    uint32_t kind;
    /* That the program hears, 0 for a model. A sound that has fewer repeats its last one; those
     * that it has in excess are not heard. */
    uint32_t channels;
    uint32_t reserved;
    const char* name;
    const char* id;     /* Stable, as the one of a parameter. */
    const char* format; /* That a model must have. Empty: any. */
} CyalResource;
/* Samples and their use. Every address stays valid until the module has given the content back.
 *
 * samples has channels addresses for each level, one level after the other, the first one as
 * recorded. The next levels are for the high notes, without what would fold back:
 *   of a sample, level n has one frame for 2^n of them, rounded up, from the same start;
 *   of a wavetable, it has as many frames, and half of the harmonics of the level before. */
enum {
    CYAL_LOOP_UNTIL_RELEASE = 1 /* The end of the note leaves the loop; otherwise it goes on. */
};
typedef struct CyalSound {
    const float* const* samples;
    double sampleRate;
    double key; /* Heard as recorded at this one, 60 for the middle C. */
    uint32_t channels, frames, levels;
    uint32_t cycle;              /* Of a wavetable: frames of a wave. 0 for the others. */
    uint32_t loopStart, loopEnd; /* The end is the frame after the last one. 0 and 0: no loop. */
    uint32_t loopFade;           /* Frames before loopEnd mixed with those before loopStart. */
    uint32_t flags;
} CyalSound;
/* Where and how a multisample plays one of its sounds. */
enum { CYAL_ON_PRESS = 0, CYAL_ON_RELEASE = 1 };
typedef struct CyalZone {
    uint32_t sound;
    uint32_t trigger;
    uint32_t lowKey, highKey;         /* Both included. */
    double lowVelocity, highVelocity; /* From 0 to 1. The second one is not included, except 1. */
    /* Velocities, after the lowest one and before the highest one, on which the zone comes in and
     * goes out at equal power: two zones that overlap by as much are mixed. */
    double velocityFadeIn, velocityFadeOut;
    double key;          /* Heard as recorded at this one. */
    double gain, pan;    /* Linear; -1 on the left to 1 on the right. */
    double releaseDecay; /* CYAL_ON_RELEASE: decibels lost for each second the key was held. */
    uint32_t start, end; /* Frames of the sound; the end is the one after the last one. */
    uint32_t endFade;    /* Frames before the end on which it fades out. */
    uint32_t loopStart, loopEnd, loopFade, flags; /* As those of a sound. */
    /* The zones that share the same keys take turns: this one plays when the number of the note,
     * divided by turns, leaves turn. 1 and 0: every note. */
    uint32_t turns, turn;
    uint32_t group, mutedBy; /* From 1, or 0: a note of the group mutedBy silences this one. */
} CyalZone;
typedef struct CyalContent {
    uint32_t size;
    uint32_t kind;
    /* Its name: a whole number from 1 to 2^53, another one for each other content. The state of an
     * instance refers to it. */
    double revision;
    const CyalSound* sounds; /* One, except for a multisample. A model has a channel by row. */
    const CyalZone* zones;
    uint32_t soundCount, soundSize; /* The sizes are those of the structures above. */
    uint32_t zoneCount, zoneSize;
    const char* format; /* Of a model, or null. */
} CyalContent;

/* --- Preparation --- */
enum { CYAL_ECONOMY = 0, CYAL_DIRECT = 1, CYAL_OFFLINE = 2 };
enum { CYAL_FLUSHES_DENORMALS = 1 }; /* The host does it around process. */
/* Processing given by the host, such as a Fourier transform. None yet. */
typedef struct CyalServices {
    uint32_t size, reserved;
} CyalServices;
typedef struct CyalPreparation {
    uint32_t size;
    uint32_t maximumFrames; /* Of a block. */
    double sampleRate;
    uint32_t quality;
    uint32_t voices; /* Notes heard at once, at most. 0: as many as the program wants. */
    uint32_t flags, reserved;
    const CyalServices* services; /* Or null. */
} CyalPreparation;
#define CYAL_ENDLESS 0xFFFFFFFFu
#define CYAL_STORAGE_ALIGNMENT 64u
/* Stays the same until the next preparation. */
typedef struct CyalPrepared {
    uint32_t size;    /* Given by the host. */
    uint32_t latency; /* In frames: every output is late by as much. */
    /* How long the outputs may last after the last sound or note received, on top of the latency.
     * With CYAL_ENDS_NOTES, after the last end of a note as well. CYAL_ENDLESS: the host never
     * stops the module by itself. */
    uint32_t tail;
    uint32_t reserved;
    uint64_t storageSize; /* In bytes. */
} CyalPrepared;

/* --- Parameters ---
 * A parameter has a base, which presets and automation set, and a modulation, which is added to
 * it and never saved. The program reads the sum, limited to the range and to the steps. */
enum { CYAL_BASE = 0, CYAL_MODULATION = 1 };
#define CYAL_NO_NOTE 0xFFFFFFFFu
/* Every list of a block is in frame order. At the same frame, ramps move first, then comes the
 * transport, then the parameters, the changes of controls and the MIDI events, each list in its
 * order. The modulations of a single note come last, so that a note may start at this frame; then
 * the frame is computed. */
typedef struct CyalEvent {
    uint32_t frame, parameter;
    uint32_t kind;
    /* Frames to reach the value, in a straight line: it is there at frame + ramp. The parameter
     * starts from where it is, in the middle of another ramp or not. */
    uint32_t ramp;
    /* Of a modulation: one note, by its identity, or CYAL_NO_NOTE for all. The first one is added
     * to the other one, and ends with the note. */
    uint32_t note;
    uint32_t reserved;
    double value;
} CyalEvent;
/* On its way from one value to the other. The value is there once elapsed is length. */
typedef struct CyalGlide {
    double from, to;
    uint32_t length, elapsed;
} CyalGlide;
/* What an instance knows of a parameter. A preset keeps base.to, under the identifier of the
 * parameter, and nothing else. It is loaded with events. */
typedef struct CyalSetting {
    CyalGlide base, modulation;
} CyalSetting;

/* What a MIDI event says, whatever the protocol that carried it. A Note On of MIDI 1 with a
 * velocity of zero is CYAL_NOTE_OFF. */
enum {
    CYAL_NOTE_ON = 0,        /* number: key, value: velocity from 0 to 1 */
    CYAL_NOTE_OFF = 1,       /* The same. */
    CYAL_NOTE_PRESSURE = 2,  /* number: key, value: 0 to 1 */
    CYAL_NOTE_BEND = 3,      /* number: key, value: semitones */
    CYAL_CONTROL_CHANGE = 4, /* number: controller, value: 0 to 1 */
    CYAL_PRESSURE = 5,       /* value: 0 to 1 */
    CYAL_PITCH_BEND = 6,     /* value: -1 to 1 */
    CYAL_PROGRAM = 7,        /* number: 0 to 127 */
    CYAL_OTHER_MIDI = 8,     /* Anything else, such as SysEx: it can only be passed on. */
    /* The expression of a note, in the units of CLAP. number: key, as the next ones. */
    CYAL_NOTE_VOLUME = 9,      /* value: a gain from 0 to 4 */
    CYAL_NOTE_PAN = 10,        /* value: 0 on the left, 0.5, 1 on the right */
    CYAL_NOTE_TIMBRE = 11,     /* value: 0 to 1 */
    CYAL_NOTE_EXPRESSION = 12, /* value: 0 to 1 */
    CYAL_NOTE_VIBRATO = 13,    /* value: 0 to 1 */
    CYAL_NOTE_STOP = 14,       /* Ends the note at once, without its release. */
    CYAL_MIDI_KINDS = 15
};
/* Values keep the precision of the message: nothing is reduced to 7 bits.
 * An event with an identity concerns this note alone. Without one, it concerns the notes that have
 * the same source, channel and key, whatever the channel when it is 0; a note off then ends the
 * oldest one that is held. */
typedef struct CyalMidi {
    uint32_t frame;
    uint32_t port; /* Among the MIDI inputs of the entry, in their order. */
    uint32_t kind;
    uint32_t channel; /* 1 to 16, or 0 when there is none. */
    uint32_t source;  /* Tells two keyboards apart. */
    uint32_t note;    /* Identity of the note, chosen by the host, or CYAL_NO_NOTE. */
    /* Of the bend, the pressure and the expression of a note: frames to reach the value, as for a
     * parameter. A program that reads the events itself receives the value at once. */
    uint32_t ramp;
    uint32_t reserved;
    double number, value;
} CyalMidi;

/* The application changed a control. */
typedef struct CyalChange {
    uint32_t frame, control;
    double value;
} CyalChange;

/* Position of the song from this frame on, until the next one given, in this block or later. It
 * moves forward at the tempo while the song plays. */
enum {
    CYAL_PLAYING = 1,
    CYAL_JUMP = 2 /* A loop, a seek or a start: not the end of what came before. */
};
typedef struct CyalTransport {
    uint32_t frame, flags;
    double beat; /* In quarter notes, as the next ones. */
    double barStart, beatsPerBar;
    double tempo;          /* Quarter notes per minute. */
    double tempoIncrement; /* Added to the tempo at each frame. */
} CyalTransport;

/* What the program asks for, in the order it did. The kinds of MIDI events come first: the
 * program made such an event itself. */
enum {
    CYAL_SEND = 16,      /* Passes the MIDI event of the cause on, as it is, to the port. */
    CYAL_CONSUME = 17,   /* Nobody else should use the MIDI event of the cause. */
    CYAL_SET = 18,       /* port: control, value: new value */
    CYAL_PRESS = 19,     /* port: control */
    CYAL_RELEASE = 20,   /* port: control */
    CYAL_END_NOTES = 21, /* The song stopped or jumped: ends the notes started without a key. */
    /* Nothing is heard any more of a note received. port: the MIDI input, with the source, the
     * channel, the identity and the key of the note. Once for each note, played or not. */
    CYAL_NOTE_ENDED = 22
};
enum { CYAL_NO_CAUSE = 0, CYAL_CAUSE_MIDI = 1, CYAL_CAUSE_CHANGE = 2 };
/* A note started while a CYAL_NOTE_ON is handled belongs to that key: the host remembers it, and
 * ends it when the key is lifted, even if the program or its settings changed meanwhile. The
 * program ends the other ones itself. NoteRouter.h does all this for a host written in C++. */
/* The actions are in frame order as well. When the list is full, the earliest ones stay. */
typedef struct CyalAction {
    uint32_t frame, kind;
    uint32_t port;    /* Among the MIDI outputs, the controls, or the MIDI inputs to consume. */
    uint32_t channel; /* 1 to 16 */
    uint32_t cause, index; /* What was handled: its place in the list of the block. */
    uint32_t handled;      /* MIDI events of the block handled so far, this one included. */
    uint32_t note;         /* CYAL_NO_NOTE without an identity. */
    uint32_t ramp;         /* For later: 0. */
    uint32_t source;       /* Of a note that ended. */
    double number, value;  /* Whole numbers from 0 to 127; values inside their limits. */
} CyalAction;

/* A note that sounds, to show it or to find again those whose end was lost. */
enum { CYAL_HELD = 1, CYAL_SUSTAINED = 2, CYAL_RELEASED = 3, CYAL_LEAVING = 4 };
typedef struct CyalNote {
    uint32_t voices;                /* Place of its voices among those of the entry. */
    uint32_t source, channel, note; /* As in the event that started it. */
    uint32_t state;                 /* CYAL_LEAVING: another note took its place. */
    uint32_t reserved;
    double key, velocity;
    double pitch; /* Where its glide and its bends are now. */
} CyalNote;

/* Of an audio port during a block. The samples of an input that has one of them are not read: the
 * program receives silence, and the addresses may be null. Any other bit has no meaning yet, and
 * changes nothing. */
enum { CYAL_UNCONNECTED = 1, CYAL_SILENT = 2 };
/* Channels of the audio and control ports, one after the other in the order of the ports. An
 * output may share the memory of an input. */
typedef struct CyalBlock {
    uint32_t size;
    uint32_t frames;
    const float* const* inputs;
    float* const* outputs;
    const uint32_t* inputStates; /* One for each audio input port, or null: all connected. */
    uint32_t* outputStates;      /* CYAL_SILENT or 0, written for each output port. May be null. */
    const CyalEvent* events;
    const CyalMidi* midi;
    const CyalChange* changes;
    const CyalTransport* transport;
    CyalAction* actions;   /* Written by process, actionCapacity at most. */
    uint32_t* actionCount; /* Written as well. May be null when the capacity is 0. */
    uint32_t inputChannels, outputChannels;
    uint32_t eventCount, midiCount, changeCount, transportCount, actionCapacity, reserved;
} CyalBlock;

enum {
    /* The same input may give another sound, by chance or by a phase that turns freely: a render
     * keeps one take of it. */
    CYAL_UNREPEATABLE = 1,
    CYAL_PER_NOTE = 2, /* Accepts a modulation for a single note. */
    /* Tells with CYAL_NOTE_ENDED the end of every note of the MIDI inputs that voices play. */
    CYAL_ENDS_NOTES = 4
};
typedef struct CyalEntry CyalEntry;
struct CyalEntry {
    uint32_t size;
    uint32_t role, flags;
    /* What the entry cannot do without. A host refuses an entry that has a bit unknown to it. */
    uint32_t requirements;
    const char* name;
    const char* path;
    const CyalPort* const* ports;
    const CyalParameter* const* parameters;
    const CyalControl* const* controls;
    const CyalField* const* fields;
    const CyalBuffer* const* buffers;
    const CyalVoices* const* voices;
    const CyalResource* const* resources;
    uint32_t portCount, parameterCount, controlCount, fieldCount, bufferCount, voicesCount;
    uint32_t resourceCount, reserved;
    uint32_t valueCount; /* Of all the fields, with their copies. */
    /* Audio ports count in inputPorts; audio and control ones in outputPorts. */
    uint32_t inputPorts, outputPorts, inputChannels, outputChannels, midiInputs, midiOutputs;
    uint32_t midiKinds; /* The module refuses a kind of MIDI event from this number on. */
    uint64_t memorySize, memoryAlignment;
    /* Parameters at their initial values, not prepared yet. */
    void (*initialize)(const CyalEntry*, void* memory);
    /* Not for the audio thread, as start. Computes the constants; keeps the parameters. */
    uint32_t (*prepare)(const CyalEntry*, void* memory, const CyalPreparation*, CyalPrepared*);
    /* The storage may be null when its size is 0. Starts from silence. */
    uint32_t (*start)(const CyalEntry*, void* memory, void* storage);
    /* Silence: the memory of the signal starts again, the parameters stay, their ramps end. */
    void (*reset)(const CyalEntry*, void* memory);
    uint32_t (*process)(const CyalEntry*, void* memory, const CyalBlock*);
    /* What another instance needs to go on from there, between two blocks: parameterCount
     * settings, valueCount values in the order of the fields, and the buffers. */
    void (*save)(const CyalEntry*, const void* memory, CyalSetting*, double* values);
    uint32_t (*restore)(const CyalEntry*, void* memory, const CyalSetting*, const double* values);
    void (*view)(const CyalEntry*, const void* memory, uint32_t buffer, uint32_t copy, CyalView*);
    /* Once the host has written the values of a history: now and filled, as in its view. */
    uint32_t (*place)(const CyalEntry*, void* memory, uint32_t buffer, uint32_t copy, uint32_t now,
                      uint32_t filled);
    /* Works with another storage from now on, and gives the present one back. Nothing is read or
     * written: between two instances prepared alike, of the same module or of two that have the
     * same source, it moves the buffers. Where a history stands is not in the storage: read it
     * with view before the exchange, and give it to the other instance with place. */
    void* (*exchange)(const CyalEntry*, void* memory, void* storage);
    /* The notes that sound between two blocks, the oldest ones first for each group of voices.
     * Writes as many as the capacity allows, and answers how many there are. */
    uint32_t (*sounding)(const CyalEntry*, const void* memory, CyalNote*, uint32_t capacity);
    /* Whether a resource can have this content. Reads all of it, on any thread but the audio one,
     * once for the entries that declare the same thing. */
    uint32_t (*examine)(const CyalEntry*, uint32_t resource, const CyalContent*);
    /* Between two blocks, for a content already examined, or null for none. The next frames read
     * it: what the program reads directly goes from one content to the other in 10 ms, and each
     * player of cy.sample ends with the content that it started with. CYAL_NOT_YET: the last
     * change is not over, or too many contents are still read. Kept by prepare, start and reset. */
    uint32_t (*give)(const CyalEntry*, void* memory, uint32_t resource, const CyalContent*);
    /* Between two blocks. CYAL_OK: the instance never reads this content again, the host may free
     * it. CYAL_NOT_YET: it is the present one, or something still plays it. */
    uint32_t (*takeBack)(const CyalEntry*, void* memory, uint32_t resource, const CyalContent*);
};

typedef struct CyalModule {
    uint32_t size;
    uint32_t abi;
    const char* name;
    const char* compiler; /* Versions, for a report. */
    const CyalEntry* const* entries;
    uint32_t entryCount, reserved;
    /* Fingerprint of the program and of the version of CyAL that read it. Two modules with the
     * same one give the same samples and keep the same memory. */
    const char* source;
} CyalModule;

/* The only symbol of a module. Null for another ABI number. The answer never changes and lives
 * as long as the module. */
typedef const CyalModule* (*CyalModuleFunction)(uint32_t abi);

#ifdef __cplusplus
}
#endif
#endif
