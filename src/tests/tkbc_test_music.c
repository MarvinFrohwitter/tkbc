#include "../../external/cassert/cassert.h"

#include "../choreographer/tkbc-mic-recorder.h"
#include "../choreographer/tkbc-sound-handler.h"
#include "../choreographer/tkbc-ui.h"
#include "../choreographer/tkbc.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../external/space/space.h"

/**
 * @brief Builds a track exactly like the loaders do: the encoded bytes, the
 * name and the path packed into one exact-size planet of the track's space.
 *
 * The music stream stays zeroed (invalid), so no audio device is needed and
 * unloading it is a no-op; what is exercised here is the arena ownership and
 * the release paths of tkbc_music_remove()/tkbc_music_remove_all() and
 * tkbc_destroy_env().
 */
static Music_Track music_test_make_track(UUID track_id, const char *name, const char *path, size_t data_size) {
    Music_Track track = {0};
    track.id = track_id;
    track.volume = 1.0f;

    size_t planet_size = space_align(8, data_size) + space_align(8, strlen(name) + 1) +
                         (path ? space_align(8, strlen(path) + 1) : 0);
    // No Test object here, so plain asserts guard the arena setup.
    assert(space_init_capacity(&track.space, planet_size));
    track.data = (unsigned char *) space_malloc(&track.space, data_size);
    track.data_size = data_size;
    track.file_name = space_strdup(&track.space, name);
    track.file_path = path ? space_strdup(&track.space, path) : NULL;
    assert(track.data != NULL);
    assert(track.file_name != NULL);
    assert(path == NULL || track.file_path != NULL);
    memset(track.data, 0xA5, data_size);
    return track;
}

static Test music_remove_releases_whole_track_space(void) {
    Test test = cassert_init_test("tkbc_music_remove() frees the per-track space");

    Env *env = tkbc_init_env();
    UUID first_id = tkbc_uuid_from_number(101);
    UUID second_id = tkbc_uuid_from_number(102);
    space_dap(&env->music_tracks.space, &env->music_tracks, music_test_make_track(first_id, "first.mp3", "/tmp/first.mp3", 4096));
    space_dap(&env->music_tracks.space, &env->music_tracks, music_test_make_track(second_id, "second.mp3", NULL, 8192));
    cassert_size_t_eq(env->music_tracks.count, 2);

    // Removing the first track releases its complete space and shifts the
    // second one (including its space header) down without losing it.
    tkbc_music_remove(env, first_id, false);
    cassert_size_t_eq(env->music_tracks.count, 1);
    cassert_ptr_eq(tkbc_music_track_find(env, first_id), NULL);
    Music_Track *remaining = tkbc_music_track_find(env, second_id);
    cassert_ptr_neq(remaining, NULL);
    cassert_string_eq(remaining->file_name, "second.mp3");
    cassert_size_t_eq(remaining->data_size, 8192);
    cassert_int_eq(remaining->data[0], 0xA5);

    tkbc_music_remove_all(env, false);
    cassert_size_t_eq(env->music_tracks.count, 0);

    tkbc_destroy_env(env);
    return test;
}

static Test music_destroy_env_releases_remaining_tracks(void) {
    Test test = cassert_init_test("tkbc_destroy_env() frees the per-track spaces");

    Env *env = tkbc_init_env();
    space_dap(&env->music_tracks.space, &env->music_tracks,
              music_test_make_track(tkbc_uuid_from_number(201), "a.mp3", "/tmp/a.mp3", 12345));
    space_dap(&env->music_tracks.space, &env->music_tracks, music_test_make_track(tkbc_uuid_from_number(202), "b.mp3", NULL, 999));
    cassert_size_t_eq(env->music_tracks.count, 2);

    // No explicit removal: destroying the env must release both spaces.
    tkbc_destroy_env(env);
    return test;
}

static Test music_failed_loads_leave_no_track_behind(void) {
    Test test = cassert_init_test("failed music loads release the track space again");

    Env *env = tkbc_init_env();

    // Missing file.
    cassert_bool_eq(tkbc_music_load_from_file(env, "definitely-not-an-audio-file.mp3"), false);
    cassert_size_t_eq(env->music_tracks.count, 0);

    // Existing file with undecodable content: the arena is allocated and
    // filled, decoding fails, and the track (with its space) is released.
    const char *garbage_path = "tkbc_music_test_garbage.mp3";
    FILE *file = fopen(garbage_path, "wb");
    cassert_ptr_neq(file, NULL);
    unsigned char garbage[2048];
    memset(garbage, 0x3C, sizeof(garbage));
    cassert_size_t_eq(fwrite(garbage, 1, sizeof(garbage), file), sizeof(garbage));
    fclose(file);
    cassert_bool_eq(tkbc_music_load_from_file(env, garbage_path), false);
    cassert_size_t_eq(env->music_tracks.count, 0);
    remove(garbage_path);

    // Undecodable in-memory bytes take the same release path.
    cassert_bool_eq(tkbc_music_load_from_memory(env, tkbc_uuid_from_number(301), "garbage.mp3", garbage,
                                                sizeof(garbage)),
                    false);
    cassert_size_t_eq(env->music_tracks.count, 0);

    tkbc_destroy_env(env);
    return test;
}

static Test music_track_name_input_alias_and_rename_sync(void) {
    Test test = cassert_init_test("track rename aliases file_name and syncs back");

    Env *env = tkbc_init_env();
    UUID track_id = tkbc_uuid_from_number(401);
    space_dap(&env->music_tracks.space, &env->music_tracks,
              music_test_make_track(track_id, "original.mp3", "/tmp/original.mp3", 64));
    Music_Track *track = tkbc_music_track_find(env, track_id);
    cassert_ptr_neq(track, NULL);
    cassert_ptr_eq(track->name_input.text.elements, NULL);

    // First use aliases the packed file_name buffer instead of copying it.
    tkbc_music_track_init_name_input(track);
    cassert_ptr_eq(track->name_input.text.elements, track->file_name);
    cassert_string_eq(tkbc_text_input_cstr(&track->name_input), "original.mp3");

    // A longer rename outgrows the packed allocation and reallocates into
    // the track's own space; the audio bytes before it and the file path
    // after it in the planet must stay intact.
    tkbc_text_input_set_text(&track->name_input, &track->space, "a much longer renamed track.mp3");
    tkbc_music_track_sync_file_name(track);
    cassert_string_eq(track->file_name, "a much longer renamed track.mp3");
    cassert_string_eq(track->file_path, "/tmp/original.mp3");
    cassert_size_t_eq(track->data_size, 64);
    cassert_int_eq(track->data[0], 0xA5);
    cassert_int_eq(track->data[63], 0xA5);

    // A shorter rename reuses the grown buffer and syncs the same way.
    tkbc_text_input_set_text(&track->name_input, &track->space, "short.mp3");
    tkbc_music_track_sync_file_name(track);
    cassert_string_eq(track->file_name, "short.mp3");
    cassert_int_eq(track->data[0], 0xA5);

    tkbc_music_remove(env, track_id, false);
    cassert_size_t_eq(env->music_tracks.count, 0);

    tkbc_destroy_env(env);
    return test;
}

static Test music_download_selected_tracks_writes_bytes(void) {
    Test test = cassert_init_test("download writes selected tracks only");

    Env *env = tkbc_init_env();
    env->tkbc_dir = "tkbc_music_download_test/";
    space_dap(&env->music_tracks.space, &env->music_tracks,
              music_test_make_track(tkbc_uuid_from_number(501), "alpha.mp3", "/tmp/alpha.mp3", 32));
    space_dap(&env->music_tracks.space, &env->music_tracks,
              music_test_make_track(tkbc_uuid_from_number(502), "beta.mp3", NULL, 48));
    space_dap(&env->music_tracks.space, &env->music_tracks,
              music_test_make_track(tkbc_uuid_from_number(503), "gamma.wav", "/tmp/gamma.wav", 16));

    Music_Track *alpha = tkbc_music_track_find(env, tkbc_uuid_from_number(501));
    Music_Track *beta = tkbc_music_track_find(env, tkbc_uuid_from_number(502));
    Music_Track *gamma = tkbc_music_track_find(env, tkbc_uuid_from_number(503));
    cassert_ptr_neq(alpha, NULL);
    cassert_ptr_neq(beta, NULL);
    cassert_ptr_neq(gamma, NULL);
    alpha->selected = true;
    beta->selected = false;
    gamma->selected = true;
    // Renamed without extension: the download must append the original
    // (.wav from the file path), not the .mp3 fallback.
    tkbc_music_track_init_name_input(gamma);
    tkbc_text_input_set_text(&gamma->name_input, &gamma->space, "a renamed track");
    tkbc_music_track_sync_file_name(gamma);

    tkbc_download_all_selected_music_tracks(env);

    unsigned char buffer[64] = {0};
    FILE *file = fopen("tkbc_music_download_test/alpha.mp3", "rb");
    cassert_ptr_neq(file, NULL);
    size_t read_bytes = fread(buffer, 1, sizeof(buffer), file);
    fclose(file);
    cassert_size_t_eq(read_bytes, 32);
    cassert_int_eq(buffer[0], 0xA5);
    cassert_int_eq(buffer[31], 0xA5);

    file = fopen("tkbc_music_download_test/beta.mp3", "rb");
    cassert_ptr_eq(file, NULL);

    file = fopen("tkbc_music_download_test/a renamed track.wav", "rb");
    cassert_ptr_neq(file, NULL);
    read_bytes = fread(buffer, 1, sizeof(buffer), file);
    fclose(file);
    cassert_size_t_eq(read_bytes, 16);

    remove("tkbc_music_download_test/alpha.mp3");
    remove("tkbc_music_download_test/a renamed track.wav");
    remove("tkbc_music_download_test");

    tkbc_destroy_env(env);
    return test;
}

static Test music_timeline_visible_apply_and_pending(void) {
    Test test = cassert_init_test("tkbc_music_set_timeline_visible() apply + pending");

    Env *env = tkbc_init_env();
    UUID track_id = tkbc_uuid_from_number(601);
    space_dap(&env->music_tracks.space, &env->music_tracks,
              music_test_make_track(track_id, "timeline.mp3", NULL, 16));
    Music_Track *track = tkbc_music_track_find(env, track_id);
    cassert_ptr_neq(track, NULL);
    // Freshly loaded tracks start hidden by default.
    cassert_bool_eq(track->timeline_visible, false);

    // Local change queued for the network, like a volume change.
    tkbc_music_set_timeline_visible(track, false, true);
    cassert_bool_eq(track->timeline_visible, false);
    cassert_bool_eq(track->pending_timeline_visible, true);
    cassert_bool_eq(track->pending_timeline_value, false);

    // Offline pending cleanup drops the announcement, keeps the state.
    tkbc_music_clear_pending_network(env);
    cassert_bool_eq(track->pending_timeline_visible, false);
    cassert_bool_eq(track->timeline_visible, false);

    // Applying a received broadcast must not queue another announcement.
    // Hiding/showing also cancels a running bar drag when hiding.
    track->bar_interaction = true;
    track->volume_interaction = true;
    tkbc_music_set_timeline_visible(track, true, false);
    cassert_bool_eq(track->timeline_visible, true);
    cassert_bool_eq(track->pending_timeline_visible, false);
    tkbc_music_set_timeline_visible(track, false, false);
    cassert_bool_eq(track->timeline_visible, false);
    cassert_bool_eq(track->bar_interaction, false);
    cassert_bool_eq(track->volume_interaction, false);

    tkbc_music_remove(env, track_id, false);
    tkbc_destroy_env(env);
    return test;
}

static Test mic_create_track_makes_ready_placeholder(void) {
    Test test = cassert_init_test("tkbc_mic_create_track() creates a ready placeholder timeline");

    Env *env = tkbc_init_env();
    cassert_bool_eq(tkbc_mic_create_track(env, "Test Microphone"), true);
    cassert_bool_eq(tkbc_mic_create_track(env, "Second Microphone"), true);
    cassert_size_t_eq(env->music_tracks.count, 2);

    Music_Track *first = &env->music_tracks.elements[0];
    cassert_bool_eq(first->is_mic_recording_track, true);
    cassert_int_eq(first->mic_rec_state, MIC_REC_READY);
    cassert_bool_eq(first->timeline_visible, true);
    cassert_bool_eq(first->data == NULL, true);
    cassert_string_eq(first->mic_device_name, "Test Microphone");
    cassert_string_eq(first->file_name, "Recording 1.wav");

    // The second placeholder gets the next unused Recording name.
    cassert_string_eq(env->music_tracks.elements[1].file_name, "Recording 2.wav");
    cassert_string_eq(env->music_tracks.elements[1].mic_device_name, "Second Microphone");

    // Removing a placeholder releases its space like any other track.
    tkbc_music_remove(env, first->id, false);
    cassert_size_t_eq(env->music_tracks.count, 1);
    cassert_string_eq(env->music_tracks.elements[0].file_name, "Recording 2.wav");

    tkbc_destroy_env(env);
    return test;
}

static Test mic_build_wav_wraps_samples(void) {
    Test test = cassert_init_test("tkbc_mic_build_wav() writes a PCM WAV header + payload");

    unsigned char samples[960];
    for (size_t i = 0; i < sizeof(samples); ++i) {
        samples[i] = (unsigned char) (i & 0xFF);
    }

    size_t wav_size = 0;
    unsigned char *wav = tkbc_mic_build_wav(samples, sizeof(samples), &wav_size);
    cassert_ptr_neq(wav, NULL);
    cassert_size_t_eq(wav_size, 44 + sizeof(samples));
    cassert_int_eq(memcmp(wav + 0, "RIFF", 4), 0);
    cassert_int_eq(memcmp(wav + 8, "WAVE", 4), 0);
    cassert_int_eq(memcmp(wav + 12, "fmt ", 4), 0);
    cassert_int_eq(memcmp(wav + 36, "data", 4), 0);
    cassert_int_eq(memcmp(wav + 44, samples, sizeof(samples)), 0);

    uint32_t data_bytes = 0;
    uint32_t sample_rate = 0;
    uint16_t channels = 0;
    uint16_t bits = 0;
    memcpy(&data_bytes, wav + 40, 4);
    memcpy(&sample_rate, wav + 24, 4);
    memcpy(&channels, wav + 22, 2);
    memcpy(&bits, wav + 34, 2);
    cassert_int_eq(data_bytes, (int) sizeof(samples));
    cassert_int_eq(sample_rate, TKBC_MIC_SAMPLE_RATE);
    cassert_int_eq(channels, TKBC_MIC_CHANNELS);
    cassert_int_eq(bits, 16);
    free(wav);

    cassert_ptr_eq(tkbc_mic_build_wav(samples, 0, &wav_size), NULL);
    cassert_ptr_eq(tkbc_mic_build_wav(NULL, sizeof(samples), &wav_size), NULL);

    return test;
}

static Test mic_start_with_unknown_device_stays_ready(void) {
    Test test = cassert_init_test("tkbc_mic_start_recording() with a missing device keeps the placeholder ready");

    Env *env = tkbc_init_env();
    cassert_bool_eq(tkbc_mic_create_track(env, "definitely-not-a-microphone"), true);
    Music_Track *track = &env->music_tracks.elements[0];

    tkbc_mic_start_recording(env, track);
    // Whatever the host offers (no backend / device not found / device
    // busy), nothing may start and the failure must be reported on the
    // track while staying READY for the next attempt.
    cassert_int_eq(track->mic_rec_state, MIC_REC_READY);
    cassert_ptr_eq(env->mic_recorder.process, NULL);
    cassert_bool_eq(track->mic_status[0] != '\0', true);

    // Pause without a session of its own is a no-op.
    tkbc_mic_toggle_pause(env, track);
    cassert_int_eq(track->mic_rec_state, MIC_REC_READY);

    tkbc_mic_recorder_shutdown(env);
    tkbc_destroy_env(env);
    return test;
}

static Test mic_popup_open_close_releases_devices(void) {
    Test test = cassert_init_test("mic popup open/close enumerates and releases the device list");

    Env *env = tkbc_init_env();
    tkbc_mic_popup_open(env);
    cassert_bool_eq(env->mic_popup.active, true);

    // On a host without capture devices the status text carries the result;
    // either way every listed device is a usable (non-monitor) name.
    cassert_bool_eq(env->mic_popup.devices.count > 0 || env->mic_popup.status[0] != '\0', true);
    for (size_t i = 0; i < env->mic_popup.devices.count; ++i) {
        const char *name = env->mic_popup.devices.elements[i].name;
        cassert_bool_eq(name[0] != '\0', true);
        size_t len = strlen(name);
        cassert_bool_eq(len < 8 || strcmp(name + len - 8, ".monitor") != 0, true);
    }

    tkbc_mic_popup_close(env);
    cassert_bool_eq(env->mic_popup.active, false);
    cassert_size_t_eq(env->mic_popup.devices.count, 0);
    cassert_ptr_eq(env->mic_popup.devices.elements, NULL);

    tkbc_mic_recorder_shutdown(env);
    tkbc_destroy_env(env);
    return test;
}

void tkbc_test_music(Tests *tests) {
    cassert_dap(tests, music_remove_releases_whole_track_space());
    cassert_dap(tests, music_destroy_env_releases_remaining_tracks());
    cassert_dap(tests, music_failed_loads_leave_no_track_behind());
    cassert_dap(tests, music_track_name_input_alias_and_rename_sync());
    cassert_dap(tests, music_download_selected_tracks_writes_bytes());
    cassert_dap(tests, music_timeline_visible_apply_and_pending());
    cassert_dap(tests, mic_create_track_makes_ready_placeholder());
    cassert_dap(tests, mic_build_wav_wraps_samples());
    cassert_dap(tests, mic_start_with_unknown_device_stays_ready());
    cassert_dap(tests, mic_popup_open_close_releases_devices());
}
