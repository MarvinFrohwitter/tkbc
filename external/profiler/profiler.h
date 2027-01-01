#ifndef PROFILER_H_
#define PROFILER_H_

#include <stdbool.h>
#include <stddef.h>

/**
 * @brief A tiny single-header CPU profiler: named zones with last/avg/max times.
 *
 * stb-style usage: define PROFILER_IMPLEMENTATION before including this
 * header in exactly one translation unit per binary:
 *
 * @code
 * #define PROFILER_IMPLEMENTATION
 * #include "profiler.h"
 * #undef PROFILER_IMPLEMENTATION
 * @endcode
 *
 * Then record zones anywhere with:
 *
 * @code
 * Tkbc_Prof_Token token = tkbc_profiler_begin("my zone");
 * ... work ...
 * tkbc_profiler_end(token);
 * @endcode
 *
 * Disabled by default (zero cost beyond one flag check per begin). Toggle
 * with F10 in the client UI; stats reset on enable and decay (halved) every
 * second while the overlay is shown. Single-threaded by design: zones are
 * only recorded from the main loops, never from audio callbacks.
 */
typedef struct {
    const char *name;  // Zone name (string literal), NULL when disabled.
    double start_ms;   // tkbc_profiler_now_ms() at begin.
} Tkbc_Prof_Token;

typedef struct {
    const char *name;
    double last_ms;
    double avg_ms;
    double max_ms;
    unsigned long long calls;
} Tkbc_Prof_Stat;

#if defined(RELEASE)
#define TKBC_PROFILER_AVAILABLE 0

// No-op macros: in release builds every profiler call expands to
// nothing (a trivial constant / void cast), so call sites compile to
// literally nothing and no profiler functions are generated at all.
#define tkbc_profiler_now_ms() (0.0)
#define tkbc_profiler_is_enabled() false
#define tkbc_profiler_set_enabled(enabled) ((void) 0)
#define tkbc_profiler_reset() ((void) 0)
#define tkbc_profiler_begin(name) ((Tkbc_Prof_Token){NULL, 0.0})
#define tkbc_profiler_end(token) ((void) (token))
#define tkbc_profiler_update() ((void) 0)
#define tkbc_profiler_get_stats(out, capacity) (0)

#else
#define TKBC_PROFILER_AVAILABLE 1

/** @return Monotonic time in milliseconds (for zone durations). */
double tkbc_profiler_now_ms(void);

/** @return True while profiling is enabled. */
bool tkbc_profiler_is_enabled(void);

/** @brief Enables/disables profiling. Enabling resets all accumulated stats. */
void tkbc_profiler_set_enabled(bool enabled);

/** @brief Clears all accumulated zone stats. */
void tkbc_profiler_reset(void);

/** @brief Starts a zone. Pair with tkbc_profiler_end() on every exit path. */
Tkbc_Prof_Token tkbc_profiler_begin(const char *name);

/** @brief Ends a zone begun with tkbc_profiler_begin(). */
void tkbc_profiler_end(Tkbc_Prof_Token token);

/** @brief Halves accumulated stats once per second (smooth ~1 s window). Call once per frame while displayed. */
void tkbc_profiler_update(void);

/**
 * @brief Copies a snapshot of the zone stats into @p out.
 * @return The number of zones written (at most @p capacity).
 */
size_t tkbc_profiler_get_stats(Tkbc_Prof_Stat *out, size_t capacity);
#endif  // TKBC_PROFILER_AVAILABLE

#endif  // PROFILER_H_

#ifdef PROFILER_IMPLEMENTATION
#if TKBC_PROFILER_AVAILABLE

#include <string.h>
#include <time.h>

#define TKBC_PROFILER_MAX_ZONES 64

typedef struct {
    const char *name;
    double last_ms;
    double total_ms;
    double max_ms;
    double calls;  // Decayed call estimate (halved once per second by update()).
} Tkbc_Prof_Zone;

static Tkbc_Prof_Zone tkbc_profiler_zones[TKBC_PROFILER_MAX_ZONES];
static size_t tkbc_profiler_zone_count = 0;
static bool tkbc_profiler_enabled = false;
static double tkbc_profiler_last_reset_ms = 0.0;

double tkbc_profiler_now_ms(void) {
#if defined(_WIN32)
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double) ts.tv_sec * 1000.0 + (double) ts.tv_nsec / 1e6;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double) ts.tv_sec * 1000.0 + (double) ts.tv_nsec / 1e6;
#endif
}

bool tkbc_profiler_is_enabled(void) {
    return tkbc_profiler_enabled;
}

void tkbc_profiler_reset(void) {
    memset(tkbc_profiler_zones, 0, sizeof(tkbc_profiler_zones));
    tkbc_profiler_zone_count = 0;
    tkbc_profiler_last_reset_ms = tkbc_profiler_now_ms();
}

void tkbc_profiler_set_enabled(bool enabled) {
    tkbc_profiler_enabled = enabled;
    if (enabled) {
        tkbc_profiler_reset();
    }
}

Tkbc_Prof_Token tkbc_profiler_begin(const char *name) {
    Tkbc_Prof_Token token = {NULL, 0.0};
    if (!tkbc_profiler_enabled) {
        return token;
    }
    token.name = name;
    token.start_ms = tkbc_profiler_now_ms();
    return token;
}

void tkbc_profiler_end(Tkbc_Prof_Token token) {
    if (!tkbc_profiler_enabled || token.name == NULL) {
        return;
    }
    double duration_ms = tkbc_profiler_now_ms() - token.start_ms;
    if (duration_ms < 0.0) {
        duration_ms = 0.0;
    }
    Tkbc_Prof_Zone *zone = NULL;
    for (size_t i = 0; i < tkbc_profiler_zone_count; ++i) {
        if (strcmp(tkbc_profiler_zones[i].name, token.name) == 0) {
            zone = &tkbc_profiler_zones[i];
            break;
        }
    }
    if (zone == NULL) {
        if (tkbc_profiler_zone_count >= TKBC_PROFILER_MAX_ZONES) {
            return;
        }
        zone = &tkbc_profiler_zones[tkbc_profiler_zone_count++];
        memset(zone, 0, sizeof(*zone));
        zone->name = token.name;
    }
    zone->last_ms = duration_ms;
    zone->total_ms += duration_ms;
    if (duration_ms > zone->max_ms) {
        zone->max_ms = duration_ms;
    }
    zone->calls += 1.0;
}

void tkbc_profiler_update(void) {
    if (!tkbc_profiler_enabled) {
        return;
    }
    double now_ms = tkbc_profiler_now_ms();
    if (now_ms - tkbc_profiler_last_reset_ms >= 1000.0) {
        // Decay instead of resetting to zero: a hard reset makes every zone
        // read zero calls for a frame each second, which visibly flickers
        // the overlay (rows vanish/reappear and reorder). Halving keeps a
        // ~1 s effective window while values evolve smoothly.
        for (size_t i = 0; i < tkbc_profiler_zone_count; ++i) {
            tkbc_profiler_zones[i].last_ms *= 0.5;
            tkbc_profiler_zones[i].total_ms *= 0.5;
            tkbc_profiler_zones[i].max_ms *= 0.5;
            tkbc_profiler_zones[i].calls *= 0.5;
        }
        tkbc_profiler_last_reset_ms = now_ms;
    }
}

size_t tkbc_profiler_get_stats(Tkbc_Prof_Stat *out, size_t capacity) {
    if (out == NULL) {
        return 0;
    }
    size_t written = 0;
    for (size_t i = 0; i < tkbc_profiler_zone_count && written < capacity; ++i) {
        const Tkbc_Prof_Zone *zone = &tkbc_profiler_zones[i];
        out[written] = (Tkbc_Prof_Stat){
            .name = zone->name,
            .last_ms = zone->last_ms,
            .avg_ms = zone->calls > 0.0 ? zone->total_ms / zone->calls : 0.0,
            .max_ms = zone->max_ms,
            .calls = (unsigned long long) (zone->calls + 0.5),
        };
        written += 1;
    }
    return written;
}

#undef TKBC_PROFILER_MAX_ZONES
#endif  // TKBC_PROFILER_AVAILABLE
#endif  // PROFILER_IMPLEMENTATION
