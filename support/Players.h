#pragma once
#include "runtime/Sounds.h"
// What the programs call to read their resources, by the names of src/primitives/Primitives.cpp.
// Built into the support code, or by the compiler at hand when there is no LLVM: whoever includes
// this file says how with SHORT and LONG. LONG ones are functions of their own; their name tells
// that their work is bounded.
#define PLAYER(name, lanes)                                                                        \
    LONG void cyal_sound_##name##_release(void* p, const void* r, double channel) {                \
        cyal::sounds::release<lanes>(p, r, channel);                                               \
    }                                                                                              \
    LONG void cyal_sound_##name##_stop(void* p, const void* r, double) {                           \
        cyal::sounds::stop<lanes>(p, r);                                                           \
    }                                                                                              \
    LONG float cyal_sound_##name##_next(void* p, const void* r, double pitch, double channel) {    \
        return cyal::sounds::next<lanes>(p, r, pitch, channel);                                    \
    }                                                                                              \
    LONG std::int32_t cyal_sound_##name##_active(const void* p, const void*) {                     \
        return cyal::sounds::active<lanes>(p);                                                     \
    }                                                                                              \
    LONG std::int32_t cyal_sound_##name##_current(const void* p, const void* r) {                  \
        return cyal::sounds::current<lanes>(p, r);                                                 \
    }
PLAYER(sample, cyal::sounds::sampleLanes)
PLAYER(zone, cyal::sounds::zoneLanes)
#undef PLAYER
LONG void cyal_sound_sample_start(void* p, const void* r, double position, double channel) {
    cyal::sounds::start<cyal::sounds::sampleLanes>(p, r, position, channel);
}
LONG void cyal_sound_zone_start(void* p, const void* r, double key, double velocity,
                                std::int32_t turn, double channel) {
    cyal::sounds::start<cyal::sounds::zoneLanes>(p, r, key, velocity, turn, channel);
}
SHORT std::int32_t cyal_sound_zone_group(const void* p, const void*) {
    return cyal::sounds::groupOf(p);
}
SHORT std::int32_t cyal_sound_zone_muted(const void* p, const void*) {
    return cyal::sounds::mutedBy(p);
}
LONG float cyal_sound_read(const void* r, double position, double channel) {
    return cyal::sounds::read(r, position, channel);
}
LONG float cyal_sound_wave(const void* r, double phase, double wave, double step, double channel) {
    return cyal::sounds::wave(r, phase, wave, step, channel);
}
SHORT float cyal_sound_number(const void* r, std::int32_t row, std::int32_t place) {
    return cyal::sounds::number(r, row, place);
}
#define ABOUT(name, type)                                                                          \
    SHORT type cyal_sound_about_##name(const void* r) {                                            \
        return static_cast<type>(cyal::sounds::about(r, cyal::sounds::About::name));               \
    }
ABOUT(loaded, std::int32_t)
ABOUT(frames, std::int32_t)
ABOUT(channels, std::int32_t)
ABOUT(sampleRate, double)
ABOUT(key, double)
ABOUT(loopStart, std::int32_t)
ABOUT(loopEnd, std::int32_t)
ABOUT(waves, std::int32_t)
ABOUT(zones, std::int32_t)
#undef ABOUT
