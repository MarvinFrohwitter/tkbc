#ifndef TKBC_MIC_RECORDER_H_
#define TKBC_MIC_RECORDER_H_

#include "../global/tkbc-types.h"

// ===========================================================================
// ======================= Microphone Recorder ===============================
// ===========================================================================
//
// Native microphone capture through miniaudio (vendored in
// external/miniaudio/miniaudio.h and compiled into tkbc-miniaudio.c with
// its symbols renamed, independent of raylib's embedded copy — see
// external/miniaudio/README.VENDOR.md). The audio menu's plus
// button opens a small popup listing the capture devices miniaudio
// enumerates; picking one creates a placeholder Music_Track with its own
// bottom timeline. That timeline gets record controls (start / pause /
// stop) instead of the volume slider while the track is a placeholder, and
// stopping the recording finalizes the captured samples into a regular
// playable track (WAV in memory) whose timeline is hidden at first — it
// has to be activated from the audio menu again — and whose normal timeline
// play button then plays the recording back like any other soundtrack. Any number of
// placeholder tracks can exist, but only one recording session runs at a
// time (one microphone capture at a time).

// Sample format every recording is captured and stored in.
#define TKBC_MIC_SAMPLE_RATE 48000
#define TKBC_MIC_CHANNELS 1

// Fills env->mic_popup.devices by enumerating the capture devices of the
// recorder's persistent ma_context (created on first use) and stores the
// outcome in env->mic_popup.status. Monitor (loopback) sources are skipped:
// the popup offers microphones, not playback monitors.
void tkbc_mic_enumerate(Env *env);

// Opens the microphone selection popup at the current mouse position and
// enumerates the available microphones into it.
void tkbc_mic_popup_open(Env *env);

// Closes the popup and releases its device list. Closing never creates a
// track; picking a row creates the placeholder track first (see
// tkbc_mic_create_track()) and then closes through this helper.
void tkbc_mic_popup_close(Env *env);

// Appends a new empty mic placeholder track for the named device. The track
// gets a fresh "Recording N.wav" name, a visible timeline and the READY
// recording state. Returns false when the name allocation fails.
bool tkbc_mic_create_track(Env *env, const char *device_name);

// Starts capturing from the track's microphone into the single recording
// session. Only valid for a READY placeholder; failures (no backend, device
// gone, device busy, another session running) are reported in the track's
// mic_status instead of starting anything.
void tkbc_mic_start_recording(Env *env, Music_Track *track);

// Toggles pause/resume of the running session of this track. Pausing keeps
// every sample captured so far and discards (does not record) the audio
// that arrives while paused.
void tkbc_mic_toggle_pause(Env *env, Music_Track *track);

// Stops the session of this track and finalizes it: the captured samples
// become a regular loaded WAV track with the same id (timeline hidden — it
// has to be activated from the audio menu again — and queued for upload
// like a locally loaded file). A too-short or unloadable
// recording leaves the placeholder behind in the READY state instead. This
// replaces the track in env->music_tracks, so callers holding a Music_Track
// pointer (the timeline drawing loop) must stop iterating right after.
void tkbc_mic_stop_recording(Env *env, Music_Track *track);

// Drains the capture ring into the session buffer and refreshes the track's
// recorded time and level. Must be called once per frame (from the main
// loops, next to tkbc_update_music_stream()) while a session is active; a
// session whose track was deleted is aborted here.
void tkbc_mic_recorder_update(Env *env);

// Stops and releases the session, the popup device list and the persistent
// ma_context. Called by both application loops before the music tracks are
// destroyed.
void tkbc_mic_recorder_shutdown(Env *env);

// Builds a complete PCM WAV file (44-byte header, TKBC_MIC_SAMPLE_RATE Hz,
// TKBC_MIC_CHANNELS, s16le) around raw captured samples. The result is
// malloc'ed (free() it) and sized through out_size; NULL when there are no
// whole frames or allocation fails.
unsigned char *tkbc_mic_build_wav(const unsigned char *samples, size_t samples_size, size_t *out_size);

#endif  // TKBC_MIC_RECORDER_H_
