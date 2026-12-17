// Microphone capture through miniaudio: device enumeration for the audio
// menu's microphone popup, the record/pause/stop session behind a mic
// placeholder track's timeline, and finalizing a recording into a regular
// playable Music_Track (a WAV in memory with the same id).
//
// The vendored miniaudio is compiled as its own implementation
// (tkbc-miniaudio.c), independent of the copy embedded in raylib: the
// build-generated tkbc-miniaudio-prefix.h renames every ma_* identifier to
// tkbc_ma_* before miniaudio.h is included (below, as the last header), so
// the ma_* calls in this file bind to the vendored implementation and the
// vendored header can be updated without tracking raylib's version. See
// external/miniaudio/README.VENDOR.md.
//
// Threading model: miniaudio invokes the data callback on its own audio
// thread. The callback only copies the captured frames into a ring buffer
// and updates an atomic peak value; everything else (growing the sample
// buffer, WAV building, track replacement) happens on the main thread in
// tkbc_mic_recorder_update()/tkbc_mic_stop_recording(). Pausing is an
// atomic flag the callback checks, so paused audio is discarded on the
// audio thread and never reaches the recording.

#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../global/tkbc-utils.h"
#include "raylib.h"
#include "tkbc-mic-recorder.h"
#include "tkbc-sound-handler.h"

// Last include on purpose: the prefix macros rename every ma_* token from
// here on, and no other header may be seen through them.
#include "tkbc-miniaudio-prefix.h"

#include "../../external/miniaudio/miniaudio.h"

// Ring capacity in bytes (power of two, ~10.9 s of mono s16 audio): the main
// thread drains it once per frame, so this only has to absorb frame stalls.
#define TKBC_MIC_RING_BYTES (1u << 20)
// Shortest accepted recording (10 ms): shorter captures are treated as an
// accidental click and leave the placeholder ready to record again.
#define TKBC_MIC_MIN_FRAMES 480

/**
 * @brief The live capture behind one session: the miniaudio device plus the
 * ring the audio thread writes captured frames into.
 */
struct Mic_Process {
    ma_device device;
    ma_device_id device_id;  // Storage for the device id handed to ma_device_init().

    unsigned char *ring;
    size_t ring_mask;  // ring_capacity - 1 (capacity is a power of two)

    _Atomic size_t write_total;  // Bytes ever written (audio thread only).
    _Atomic size_t read_total;   // Bytes ever drained (main thread only).
    _Atomic bool paused;
    _Atomic int peak;  // Largest |sample| seen since the last exchange.
    _Atomic unsigned long dropped_chunks;
};

// The recorder's own ma_context, created lazily and kept alive for the
// whole run: raylib already owns one context for playback, miniaudio
// supports additional independent contexts for capture, and keeping this
// one avoids re-enumerating the backend for every popup/start.
static ma_context tkbc_mic_context;
static bool tkbc_mic_context_ready = false;

/**
 * @brief Initializes the persistent recorder ma_context on first use.
 *
 * @return True when the context is ready to enumerate/init devices from.
 */
static bool tkbc_mic_ensure_context(void) {
    if (tkbc_mic_context_ready) return true;
    if (ma_context_init(NULL, 0, NULL, &tkbc_mic_context) != MA_SUCCESS) {
        return false;
    }
    tkbc_mic_context_ready = true;
    return true;
}

/**
 * @brief Checks whether a NUL-terminated string ends with a suffix.
 */
static bool tkbc_mic_ends_with(const char *text, const char *suffix) {
    size_t text_len = strlen(text);
    size_t suffix_len = strlen(suffix);
    return text_len >= suffix_len && strcmp(text + text_len - suffix_len, suffix) == 0;
}

/**
 * @brief The miniaudio data callback: copies captured mono s16 frames into
 * the ring (dropping whole chunks if the main thread falls a ring behind)
 * and tracks the input peak for the timeline level meter. Runs on the
 * miniaudio audio thread — no allocation, no locking, no raylib calls.
 */
static void tkbc_mic_data_callback(ma_device *device, void *output, const void *input, ma_uint32 frame_count) {
    (void) output;
    Mic_Process *proc = device != NULL ? (Mic_Process *) device->pUserData : NULL;
    if (proc == NULL || input == NULL || frame_count == 0) {
        return;
    }
    if (atomic_load_explicit(&proc->paused, memory_order_relaxed)) {
        return;  // Paused: the audio arriving now is not part of the take.
    }

    const int16_t *samples = (const int16_t *) input;
    int peak = atomic_load_explicit(&proc->peak, memory_order_relaxed);
    for (ma_uint32 i = 0; i < frame_count; ++i) {
        int value = samples[i];
        if (value < 0) value = -value;
        if (value > peak) peak = value;
    }
    atomic_store_explicit(&proc->peak, peak, memory_order_relaxed);

    const unsigned char *bytes = (const unsigned char *) input;
    size_t chunk = (size_t) frame_count * sizeof(int16_t) * TKBC_MIC_CHANNELS;
    size_t write_total = atomic_load_explicit(&proc->write_total, memory_order_relaxed);
    size_t read_total = atomic_load_explicit(&proc->read_total, memory_order_acquire);
    size_t capacity = proc->ring_mask + 1;
    if (chunk > capacity - (write_total - read_total)) {
        atomic_fetch_add_explicit(&proc->dropped_chunks, 1, memory_order_relaxed);
        return;
    }

    size_t at = write_total & proc->ring_mask;
    size_t first = capacity - at;
    if (first > chunk) first = chunk;
    memcpy(proc->ring + at, bytes, first);
    if (chunk > first) {
        memcpy(proc->ring, bytes + first, chunk - first);
    }
    atomic_store_explicit(&proc->write_total, write_total + chunk, memory_order_release);
}

/**
 * @brief Copies everything the callback wrote since the last drain into the
 * session sample buffer. Main thread only; the read counter is owned here.
 */
static void tkbc_mic_drain(Env *env) {
    Mic_Process *proc = env->mic_recorder.process;
    if (proc == NULL) return;

    size_t write_total = atomic_load_explicit(&proc->write_total, memory_order_acquire);
    size_t read_total = atomic_load_explicit(&proc->read_total, memory_order_relaxed);
    size_t available = (write_total - read_total) & ~(size_t) 0x1;  // whole frames only
    if (available == 0) return;

    Mic_Rec_Session *session = &env->mic_recorder;
    if (session->samples_count + available > session->samples_capacity) {
        size_t capacity = session->samples_capacity != 0 ? session->samples_capacity : 64 * 1024;
        while (capacity < session->samples_count + available) capacity *= 2;
        unsigned char *grown = realloc(session->samples, capacity);
        if (grown == NULL) {
            tkbc_fprintf(stderr, "ERROR", "Out of memory while recording from the microphone.\n");
            return;
        }
        session->samples = grown;
        session->samples_capacity = capacity;
    }

    size_t capacity = proc->ring_mask + 1;
    size_t at = read_total & proc->ring_mask;
    size_t first = capacity - at;
    if (first > available) first = available;
    memcpy(session->samples + session->samples_count, proc->ring + at, first);
    if (available > first) {
        memcpy(session->samples + session->samples_count + first, proc->ring, available - first);
    }
    session->samples_count += available;
    atomic_store_explicit(&proc->read_total, read_total + available, memory_order_release);
}

/**
 * @brief Builds a complete PCM WAV file around captured samples.
 *
 * @param samples Raw s16le samples (TKBC_MIC_CHANNELS channels).
 * @param samples_size Length of samples in bytes.
 * @param out_size Receives the WAV file size when non-NULL.
 * @return Malloc'ed WAV bytes (free() them) or NULL when there is no whole
 * frame or allocation fails.
 */
unsigned char *tkbc_mic_build_wav(const unsigned char *samples, size_t samples_size, size_t *out_size) {
    if (out_size != NULL) *out_size = 0;
    if (samples == NULL) return NULL;

    const size_t frame_bytes = sizeof(int16_t) * TKBC_MIC_CHANNELS;
    const size_t frames = samples_size / frame_bytes;
    if (frames == 0) return NULL;

    const uint32_t data_bytes = (uint32_t) (frames * frame_bytes);
    const size_t total = 44 + data_bytes;
    unsigned char *wav = malloc(total);
    if (wav == NULL) return NULL;

    // Little-endian field writers: WAV is little-endian by definition.
    memcpy(wav + 0, "RIFF", 4);
    uint32_t riff_size = (uint32_t) (total - 8);
    memcpy(wav + 4, &riff_size, 4);
    memcpy(wav + 8, "WAVE", 4);
    memcpy(wav + 12, "fmt ", 4);
    uint32_t fmt_size = 16;
    memcpy(wav + 16, &fmt_size, 4);
    uint16_t format_pcm = 1;
    memcpy(wav + 20, &format_pcm, 2);
    uint16_t channels = TKBC_MIC_CHANNELS;
    memcpy(wav + 22, &channels, 2);
    uint32_t sample_rate = TKBC_MIC_SAMPLE_RATE;
    memcpy(wav + 24, &sample_rate, 4);
    uint32_t byte_rate = TKBC_MIC_SAMPLE_RATE * frame_bytes;
    memcpy(wav + 28, &byte_rate, 4);
    uint16_t block_align = (uint16_t) frame_bytes;
    memcpy(wav + 32, &block_align, 2);
    uint16_t bits = 16;
    memcpy(wav + 34, &bits, 2);
    memcpy(wav + 36, "data", 4);
    memcpy(wav + 40, &data_bytes, 4);
    memcpy(wav + 44, samples, data_bytes);

    if (out_size != NULL) *out_size = total;
    return wav;
}

/**
 * @brief Renames a freed popup device list slot away and resets the list.
 */
static void tkbc_mic_devices_clear(Mic_Devices *devices) {
    free(devices->elements);
    devices->elements = NULL;
    devices->count = 0;
    devices->capacity = 0;
}

void tkbc_mic_enumerate(Env *env) {
    if (env == NULL) return;
    Mic_Popup *popup = &env->mic_popup;
    tkbc_mic_devices_clear(&popup->devices);
    popup->top = 0;
    popup->status[0] = '\0';

    if (!tkbc_mic_ensure_context()) {
        snprintf(popup->status, sizeof(popup->status), "No audio backend available");
        return;
    }

    ma_device_info *playback = NULL;
    ma_device_info *capture = NULL;
    ma_uint32 playback_count = 0;
    ma_uint32 capture_count = 0;
    if (ma_context_get_devices(&tkbc_mic_context, &playback, &playback_count, &capture, &capture_count) != MA_SUCCESS) {
        snprintf(popup->status, sizeof(popup->status), "Could not enumerate microphones");
        return;
    }

    for (ma_uint32 i = 0; i < capture_count; ++i) {
        ma_device_info *info = &capture[i];
        if (info->name[0] == '\0') continue;

        // Skip loopback/monitor sources: on the PulseAudio and ALSA names
        // miniaudio reports, monitors end in ".monitor" (and PulseAudio
        // labels them "Monitor of ...").
        char id_text[257];
        memcpy(id_text, info->id.pulse, 256);
        id_text[256] = '\0';
        if (tkbc_mic_ends_with(id_text, ".monitor") || strncmp(info->name, "Monitor of ", strlen("Monitor of ")) == 0) {
            continue;
        }

        Mic_Device device = {0};
        snprintf(device.name, sizeof(device.name), "%s", info->name);
        device.is_default = info->isDefault != 0;
        tkbc_dap(&popup->devices, device);
    }

    if (popup->devices.count == 0) {
        snprintf(popup->status, sizeof(popup->status), "No microphone found");
    }
}

void tkbc_mic_popup_open(Env *env) {
    if (env == NULL) return;
    Mic_Popup *popup = &env->mic_popup;
    Vector2 mouse = GetMousePosition();
    popup->base.x = mouse.x;
    popup->base.y = mouse.y;
    popup->scrollbar = (Scrollbar){0};
    tkbc_mic_enumerate(env);
    popup->active = true;
}

void tkbc_mic_popup_close(Env *env) {
    if (env == NULL) return;
    Mic_Popup *popup = &env->mic_popup;
    popup->active = false;
    popup->top = 0;
    popup->scrollbar.interaction = false;
    popup->status[0] = '\0';
    tkbc_mic_devices_clear(&popup->devices);
}

/**
 * @brief Appends one mic placeholder track with the given id and name.
 */
static bool tkbc_mic_create_track_with_id(Env *env, UUID track_id, const char *name, const char *device_name) {
    Music_Track track = {0};
    track.id = track_id;
    track.volume = 1.0f;
    track.timeline_visible = true;
    track.is_mic_recording_track = true;
    track.mic_rec_state = MIC_REC_READY;
    snprintf(track.mic_device_name, sizeof(track.mic_device_name), "%s", device_name != NULL ? device_name : "");

    const char *track_name = name != NULL ? name : "Recording.wav";
    if (!space_init_capacity(&track.space, space_align(8, strlen(track_name) + 1))) {
        space_free_space(&track.space);
        return false;
    }
    track.file_name = space_strdup(&track.space, track_name);
    if (track.file_name == NULL) {
        space_free_space(&track.space);
        return false;
    }

    space_dap(&env->music_tracks.space, &env->music_tracks, track);
    return true;
}

bool tkbc_mic_create_track(Env *env, const char *device_name) {
    if (env == NULL) return false;

    // "Recording N.wav" with the first N that no loaded track carries yet,
    // so repeated recordings get distinct (but renameable) names.
    char name[64];
    for (size_t n = 1;; ++n) {
        snprintf(name, sizeof(name), "Recording %zu.wav", n);
        bool clash = false;
        for (size_t i = 0; i < env->music_tracks.count; ++i) {
            const char *existing = env->music_tracks.elements[i].file_name;
            if (existing != NULL && strcmp(existing, name) == 0) {
                clash = true;
                break;
            }
        }
        if (!clash) break;
    }

    return tkbc_mic_create_track_with_id(env, tkbc_uuid_generate(), name, device_name);
}

/**
 * @brief Stops the device, releases the capture process and clears the
 * session without finalizing (shutdown and deleted-track paths).
 */
static void tkbc_mic_abort_session(Env *env) {
    Mic_Process *proc = env->mic_recorder.process;
    if (proc == NULL) return;

    ma_device_stop(&proc->device);
    ma_device_uninit(&proc->device);

    free(env->mic_recorder.samples);
    free(proc->ring);
    free(proc);

    env->mic_recorder.process = NULL;
    env->mic_recorder.samples = NULL;
    env->mic_recorder.samples_count = 0;
    env->mic_recorder.samples_capacity = 0;
    env->mic_recorder.track_id = tkbc_uuid_nil();
}

void tkbc_mic_start_recording(Env *env, Music_Track *track) {
    if (env == NULL || track == NULL || !track->is_mic_recording_track) return;
    if (track->mic_rec_state != MIC_REC_READY) return;
    if (env->mic_recorder.process != NULL) {
        snprintf(track->mic_status, sizeof(track->mic_status), "Finish the current recording first");
        return;
    }
    if (!tkbc_mic_ensure_context()) {
        snprintf(track->mic_status, sizeof(track->mic_status), "No audio backend available");
        return;
    }

    Mic_Process *proc = calloc(1, sizeof(*proc));
    if (proc == NULL) {
        snprintf(track->mic_status, sizeof(track->mic_status), "Out of memory");
        return;
    }
    proc->ring = malloc(TKBC_MIC_RING_BYTES);
    if (proc->ring == NULL) {
        free(proc);
        snprintf(track->mic_status, sizeof(track->mic_status), "Out of memory");
        return;
    }
    proc->ring_mask = TKBC_MIC_RING_BYTES - 1;
    atomic_init(&proc->write_total, 0);
    atomic_init(&proc->read_total, 0);
    atomic_init(&proc->paused, false);
    atomic_init(&proc->peak, 0);
    atomic_init(&proc->dropped_chunks, 0);

    // Re-resolve the picked device by name in this context: the popup's
    // enumeration owned the matching ma_device_id, these are fresh copies.
    ma_device_info *playback = NULL;
    ma_device_info *capture = NULL;
    ma_uint32 playback_count = 0;
    ma_uint32 capture_count = 0;
    bool found = false;
    bool use_default = track->mic_device_name[0] == '\0';
    if (ma_context_get_devices(&tkbc_mic_context, &playback, &playback_count, &capture, &capture_count) == MA_SUCCESS) {
        for (ma_uint32 i = 0; i < capture_count && !found; ++i) {
            if ((use_default && capture[i].isDefault) ||
                (!use_default && strcmp(capture[i].name, track->mic_device_name) == 0)) {
                proc->device_id = capture[i].id;
                found = true;
            }
        }
    }
    if (!found) {
        free(proc->ring);
        free(proc);
        snprintf(track->mic_status, sizeof(track->mic_status), "Microphone not found");
        tkbc_fprintf(stderr, "WARNING", "Microphone '%s' is no longer available.\n", track->mic_device_name);
        return;
    }

    ma_device_config config = ma_device_config_init(ma_device_type_capture);
    config.capture.format = ma_format_s16;
    config.capture.channels = TKBC_MIC_CHANNELS;
    config.capture.shareMode = ma_share_mode_shared;
    config.sampleRate = TKBC_MIC_SAMPLE_RATE;
    config.dataCallback = tkbc_mic_data_callback;
    config.pUserData = proc;
    config.capture.pDeviceID = &proc->device_id;

    ma_result result = ma_device_init(&tkbc_mic_context, &config, &proc->device);
    if (result != MA_SUCCESS) {
        free(proc->ring);
        free(proc);
        snprintf(track->mic_status, sizeof(track->mic_status), "Could not open microphone");
        tkbc_fprintf(stderr, "WARNING", "Could not open microphone '%s': %s\n", track->mic_device_name,
                     ma_result_description(result));
        return;
    }
    if (proc->device.capture.format != ma_format_s16 || proc->device.capture.channels != TKBC_MIC_CHANNELS) {
        ma_device_uninit(&proc->device);
        free(proc->ring);
        free(proc);
        snprintf(track->mic_status, sizeof(track->mic_status), "Microphone format not supported");
        return;
    }

    result = ma_device_start(&proc->device);
    if (result != MA_SUCCESS) {
        ma_device_uninit(&proc->device);
        free(proc->ring);
        free(proc);
        snprintf(track->mic_status, sizeof(track->mic_status), "Could not start microphone");
        tkbc_fprintf(stderr, "WARNING", "Could not start microphone '%s': %s\n", track->mic_device_name,
                     ma_result_description(result));
        return;
    }

    free(env->mic_recorder.samples);
    env->mic_recorder.samples = NULL;
    env->mic_recorder.samples_count = 0;
    env->mic_recorder.samples_capacity = 0;
    env->mic_recorder.process = proc;
    env->mic_recorder.track_id = track->id;

    track->mic_rec_state = MIC_REC_RECORDING;
    track->mic_recorded_seconds = 0.0;
    track->mic_level = 0.0f;
    track->mic_status[0] = '\0';
    tkbc_fprintf(stderr, "INFO", "Recording microphone '%s' into track '%s'.\n", track->mic_device_name,
                 track->file_name != NULL ? track->file_name : "(unnamed)");
}

void tkbc_mic_toggle_pause(Env *env, Music_Track *track) {
    if (env == NULL || track == NULL || env->mic_recorder.process == NULL) return;
    if (!tkbc_uuid_equals(env->mic_recorder.track_id, track->id)) return;

    Mic_Process *proc = env->mic_recorder.process;
    if (track->mic_rec_state == MIC_REC_RECORDING) {
        atomic_store_explicit(&proc->paused, true, memory_order_relaxed);
        track->mic_rec_state = MIC_REC_PAUSED;
        track->mic_level = 0.0f;
    } else if (track->mic_rec_state == MIC_REC_PAUSED) {
        atomic_store_explicit(&proc->paused, false, memory_order_relaxed);
        track->mic_rec_state = MIC_REC_RECORDING;
    }
}

/**
 * @brief Turns captured samples into the finished track: loads them as a WAV
 * under the placeholder's id (which replaces the placeholder) and queues
 * the result for upload like a locally loaded file, but leaves its
 * timeline hidden — the recording timeline disappears as soon as the
 * recording stops, and the finished track's timeline has to be activated
 * from the audio menu (CONFIRM) again like any other loaded track.
 * Too-short captures and load failures leave a READY placeholder behind
 * instead of losing the timeline. The caller keeps ownership of samples.
 */
static bool tkbc_mic_finalize_track(Env *env, Music_Track *track, const unsigned char *samples, size_t size) {
    const size_t frame_bytes = sizeof(int16_t) * TKBC_MIC_CHANNELS;
    if (size < (size_t) TKBC_MIC_MIN_FRAMES * frame_bytes) {
        track->mic_rec_state = MIC_REC_READY;
        track->mic_recorded_seconds = 0.0;
        track->mic_level = 0.0f;
        snprintf(track->mic_status, sizeof(track->mic_status), "Recording too short");
        return false;
    }

    // Copy everything the load needs out of the placeholder first: loading
    // with the same id removes the placeholder (and its space) before the
    // name parameter is copied.
    UUID track_id = track->id;
    char name[256];
    char device_name[256];
    snprintf(name, sizeof(name), "%s", track->file_name != NULL ? track->file_name : "Recording.wav");
    snprintf(device_name, sizeof(device_name), "%s", track->mic_device_name);

    size_t wav_size = 0;
    unsigned char *wav = tkbc_mic_build_wav(samples, size, &wav_size);
    if (wav == NULL) {
        track->mic_rec_state = MIC_REC_READY;
        snprintf(track->mic_status, sizeof(track->mic_status), "Out of memory");
        return false;
    }

    bool loaded = tkbc_music_load_from_memory(env, track_id, name, wav, wav_size);
    free(wav);
    if (loaded) {
        Music_Track *finished = tkbc_music_track_find(env, track_id);
        if (finished != NULL) {
            // Explicitly hidden: the placeholder's recording timeline goes
            // away with the stop, and this track only gets a timeline again
            // when the user activates it from the audio menu (CONFIRM).
            //
            // This ensures that all clients get informed about an new loaded track that is possible playing.
            //
            // 17.12.2026 Marvin Frohwitter
            //
            finished->timeline_visible = false;
            finished->pending_upload = true;
        }
        tkbc_fprintf(stderr, "INFO", "Microphone recording '%s' finished (%zu bytes).\n", name, wav_size);
        return true;
    }

    tkbc_fprintf(stderr, "WARNING", "Could not load microphone recording '%s'.\n", name);
    if (tkbc_mic_create_track_with_id(env, track_id, name, device_name)) {
        Music_Track *restored = tkbc_music_track_find(env, track_id);
        if (restored != NULL) {
            snprintf(restored->mic_status, sizeof(restored->mic_status), "Could not load recording");
        }
    }
    return false;
}

void tkbc_mic_stop_recording(Env *env, Music_Track *track) {
    if (env == NULL || track == NULL || env->mic_recorder.process == NULL) return;
    if (!tkbc_uuid_equals(env->mic_recorder.track_id, track->id)) return;

    Mic_Process *proc = env->mic_recorder.process;

    // Stop and uninit join the audio thread, so no callback can touch the
    // ring after this; drain the tail, then detach the session buffers
    // before finalizing (which may replace the track in the array).
    ma_device_stop(&proc->device);
    ma_device_uninit(&proc->device);
    tkbc_mic_drain(env);

    unsigned char *samples = env->mic_recorder.samples;
    size_t samples_size = env->mic_recorder.samples_count;
    env->mic_recorder.process = NULL;
    env->mic_recorder.samples = NULL;
    env->mic_recorder.samples_count = 0;
    env->mic_recorder.samples_capacity = 0;
    env->mic_recorder.track_id = tkbc_uuid_nil();

    tkbc_mic_finalize_track(env, track, samples, samples_size);

    unsigned long dropped = atomic_load_explicit(&proc->dropped_chunks, memory_order_relaxed);
    if (dropped > 0) {
        tkbc_fprintf(stderr, "WARNING", "Microphone recording dropped %lu chunks while the UI stalled.\n", dropped);
    }

    free(samples);
    free(proc->ring);
    free(proc);
}

void tkbc_mic_recorder_update(Env *env) {
    if (env == NULL || env->mic_recorder.process == NULL) return;

    Music_Track *track = tkbc_music_track_find(env, env->mic_recorder.track_id);
    if (track == NULL || !track->is_mic_recording_track) {
        tkbc_fprintf(stderr, "WARNING", "Recording track was deleted, aborting the recording.\n");
        tkbc_mic_abort_session(env);
        return;
    }

    tkbc_mic_drain(env);

    Mic_Rec_Session *session = &env->mic_recorder;
    track->mic_recorded_seconds =
        (double) session->samples_count / (double) (TKBC_MIC_SAMPLE_RATE * TKBC_MIC_CHANNELS * sizeof(int16_t));

    int peak = atomic_exchange_explicit(&session->process->peak, 0, memory_order_relaxed);
    float level = (float) peak / 32767.0f;
    float decayed = track->mic_level * 0.85f;
    track->mic_level = level > decayed ? level : decayed;
}

void tkbc_mic_recorder_shutdown(Env *env) {
    if (env == NULL) return;

    tkbc_mic_abort_session(env);
    tkbc_mic_popup_close(env);

    if (tkbc_mic_context_ready) {
        ma_context_uninit(&tkbc_mic_context);
        tkbc_mic_context_ready = false;
    }
}
