#include "../../external/cassert/cassert.h"

#include "../choreographer/tkbc-sound-handler.h"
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

void tkbc_test_music(Tests *tests) {
    cassert_dap(tests, music_remove_releases_whole_track_space());
    cassert_dap(tests, music_destroy_env_releases_remaining_tracks());
    cassert_dap(tests, music_failed_loads_leave_no_track_behind());
}
