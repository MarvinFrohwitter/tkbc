// ========================== Sound Handler ==================================

#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include "../network/messages/tkbc-interface.h"
#include "../network/tkbc-servers-common.h"
#include "raylib.h"
#include "tkbc-keymaps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DRIFT 0.001f

static const char *tkbc_music_file_ext(const char *name) {
    if (!name) return ".mp3";
    const char *dot = strrchr(name, '.');
    return dot ? dot : ".mp3";
}

static void tkbc_music_unload_current(Env *env) {
    if (IsMusicValid(env->music)) {
        StopMusicStream(env->music);
        UnloadMusicStream(env->music);
    }
    env->music = (Music){0};
    env->music_is_playing = false;
    env->music_position = 0;
}

/**
 * @brief Removes the current track locally without telling anybody.
 *
 * Used for remote deletions.
 */
void tkbc_music_clear(Env *env) {
    if (!env) return;

    tkbc_music_unload_current(env);

    if (env->music_data) {
        free(env->music_data);
        env->music_data = NULL;
    }
    env->music_data_size = 0;

    if (env->sound_file_name) {
        free(env->sound_file_name);
        env->sound_file_name = NULL;
    }

    env->music_pending_upload = false;
    env->music_pending_delete = false;
    env->music_pending_play = false;
    env->music_pending_pause = false;
    env->music_seek_commit = false;
    env->music_server_time = 0;
    env->music_sync_pending_token = 0;
}

/**
 * @brief Deletes the current track locally and queues a broadcast deletion.
 *
 * The network layer drains music_pending_delete and sends it to the server, so
 * every other client removes the same track.
 */
void tkbc_music_delete(Env *env) {
    if (!env) return;

    tkbc_music_clear(env);
    env->music_pending_delete = true;
}

bool tkbc_music_load_from_memory(Env *env, const char *file_name, const unsigned char *data, size_t data_size) {
    if (!env || !data || data_size == 0) return false;
    // Keep a copy of raw bytes (needed for network sync / reload).
    unsigned char *copy = (unsigned char *) malloc(data_size);
    if (!copy) return false;
    memcpy(copy, data, data_size);

    tkbc_music_unload_current(env);

    if (env->music_data) free(env->music_data);
    env->music_data = copy;
    env->music_data_size = data_size;

    if (env->sound_file_name) {
        free(env->sound_file_name);
        env->sound_file_name = NULL;
    }
    if (file_name) {
        env->sound_file_name = strdup(file_name);
    }

    env->music = LoadMusicStreamFromMemory(tkbc_music_file_ext(file_name), env->music_data, (int) env->music_data_size);
    env->music.looping = false;
    if (!IsMusicValid(env->music)) {
        // The new file could not be decoded. Remove it together with whatever
        // track was loaded before, so no stale track stays around.
        tkbc_music_clear(env);
        return false;
    }
    // A successful load supersedes a deletion that has not been sent yet.
    env->music_pending_delete = false;
    return true;
}

bool tkbc_music_load_from_file(Env *env, const char *file_path) {
    if (!env || !file_path) return false;
    // Read file into memory so we can share it over network and use memory stream.
    bool ok = true;

    Content data = {0};
    if (tkbc_read_entire_file(file_path, &data) < 0) {
        check_return(false);
    }

    ok = tkbc_music_load_from_memory(env, GetFileName(file_path), (const unsigned char *) data.elements, data.count);
check:
    if (data.elements) free(data.elements);
    return ok;
}

static float tkbc_music_clamp_position(Env *env, float position) {
    if (position < 0) position = 0;
    float length = GetMusicTimeLength(env->music);
    if (length > 0 && position > length) position = length;
    return position;
}

void tkbc_music_apply_play(Env *env, float position) {
    if (!env || !IsMusicValid(env->music)) return;
    position = tkbc_music_clamp_position(env, position);
    float current = GetMusicTimePlayed(env->music);
    float drift = current - position;
    if (drift < 0) drift = -drift;

    if (!IsMusicStreamPlaying(env->music)) {
        PlayMusicStream(env->music);
        SeekMusicStream(env->music, position);
    } else if (drift > 0.35f) {
        // Only hard-seek when noticeably out of sync (avoids audible glitches).
        SeekMusicStream(env->music, position);
    }
    env->music_is_playing = true;
    env->music_position = GetMusicTimePlayed(env->music);
}

void tkbc_music_apply_pause(Env *env, float position) {
    if (!env || !IsMusicValid(env->music)) return;
    position = tkbc_music_clamp_position(env, position);
    float current = GetMusicTimePlayed(env->music);
    float drift = current - position;
    if (drift < 0) drift = -drift;

    if (!IsMusicStreamPlaying(env->music)) {
        // Already paused. Only restart the stream when the position is
        // noticeably wrong and we actually need to seek.
        //
        // NOTE: PlayMusicStream() resets raylib's internal playback counters
        // (framesProcessed/frameCursorPos). Calling it without a follow-up
        // SeekMusicStream() makes GetMusicTimePlayed() report ~0 even though
        // the decoded audio position did not change. The periodic sync used to
        // do exactly that every couple of seconds while paused, so the music
        // bar jumped back to the start and pressing play then sent ~0 to the
        // server, resetting playback for every client.
        if (drift > 0.35f) {
            PlayMusicStream(env->music);
            SeekMusicStream(env->music, position);
            UpdateMusicStream(env->music);
            PauseMusicStream(env->music);
        }
    } else {
        // Only hard-seek when noticeably out of sync (avoids audible glitches/jumps).
        if (drift > 0.35f) SeekMusicStream(env->music, position);
        PauseMusicStream(env->music);
    }
    env->music_is_playing = false;
    env->music_position = GetMusicTimePlayed(env->music);
}

void tkbc_music_apply_seek(Env *env, float position) {
    if (!env || !IsMusicValid(env->music)) return;
    position = tkbc_music_clamp_position(env, position);
    bool was_playing = IsMusicStreamPlaying(env->music);
    float current = GetMusicTimePlayed(env->music);
    float drift = current - position;
    if (drift < 0) drift = -drift;
    // if (drift <= 0.05f) {
    if (drift <= MAX_DRIFT) {
        env->music_position = current;
        env->music_is_playing = was_playing;
        return;
    }
    if (!was_playing) {
        // Seek while paused: start, seek, pause.
        PlayMusicStream(env->music);
        SeekMusicStream(env->music, position);
        UpdateMusicStream(env->music);
        PauseMusicStream(env->music);
    } else {
        SeekMusicStream(env->music, position);
    }
    env->music_position = position;
    env->music_is_playing = was_playing;
}

/**
 * @brief The function updates the music stream so the buffered audio keeps
 * playing. It has to be called once per frame while music is loaded.
 *
 * @param env The environment that holds the current state of the application.
 */
void tkbc_update_music_stream(Env *env) {
    if (!IsMusicValid(env->music)) return;

    bool was_playing = IsMusicStreamPlaying(env->music);
    UpdateMusicStream(env->music);
    bool is_playing = IsMusicStreamPlaying(env->music);

    if (was_playing && !is_playing) {
        // UpdateMusicStream() stops a non-looping stream once it reaches the
        // end. Report that as an explicit pause at the start so the server and
        // every other client stop as well. Without this the server keeps
        // music_is_playing = true and periodic sync replies would restart the
        // finished track over and over.
        env->music_pending_play = false;
        env->music_pending_pause = true;
        env->music_pending_pause_pos = 0;
        env->music_last_local_action_time = tkbc_get_time();
    }

    env->music_position = GetMusicTimePlayed(env->music);
    env->music_is_playing = is_playing;
}

/**
 * @brief The function unloads the given music stream and closes the audiodevice.
 *
 * @param music The representation of the current loaded music stream.
 */
void tkbc_music_destroy(Music music) {
    if (IsMusicValid(music)) {
        StopMusicStream(music);
        UnloadMusicStream(music);
    }
    CloseAudioDevice();
}

static float tkbc_music_bar_position_from_mouse(Env *env) {
    float length = GetMusicTimeLength(env->music);
    if (length <= 0 || env->music_bar_base.width <= 0) return 0;
    Vector2 mouse_pos = GetMousePosition();
    float t = (mouse_pos.x - env->music_bar_base.x) / env->music_bar_base.width;
    t = tkbc_clamp(t, 0, 1);
    return t * length;
}

/**
 * @brief The function checks for key presses related to the audio.
 * Applies changes locally for responsiveness and records pending actions
 * (music_pending_* / music_seek_commit) so the network client can broadcast them.
 */
void tkbc_input_music_handler(Env *env) {
    if (!env || !IsMusicValid(env->music)) {
        if (env) env->music_bar_interaction = false;
        return;
    }

    // Scrub: while dragging, update locally for responsiveness.
    if (env->music_bar_interaction && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        float pos = tkbc_music_bar_position_from_mouse(env);
        tkbc_music_apply_seek(env, pos);
        env->music_seek_commit_pos = pos;
        // Scrubbing is a local action as well: keep in-flight sync replies from
        // pulling the position back to the server's older state while dragging.
        env->music_last_local_action_time = tkbc_get_time();
    }
    // On release, commit the seek (network layer may broadcast).
    if (env->music_bar_interaction && IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
        // Derive the final position from the mouse instead of
        // GetMusicTimePlayed(): the stream is updated asynchronously and the
        // reported playback time can lag behind the slider, which would send
        // an outdated position to the server.
        float pos = tkbc_music_bar_position_from_mouse(env);
        tkbc_music_apply_seek(env, pos);
        env->music_bar_interaction = false;
        env->music_position = pos;
        env->music_seek_commit = true;
        env->music_seek_commit_pos = pos;
        env->music_last_local_action_time = tkbc_get_time();
        return;
    }
    if (IsMouseButtonUp(MOUSE_BUTTON_LEFT)) {
        env->music_bar_interaction = false;
    }

    // SHIFT+M: restart from beginning, but keep current play/pause state.
    if (tkbc_check_keymaps_full(env->keymaps, KMH_RESUMES_SOUND, KEY_MAP_CHECK_KEY_PRESSED_MOD_DOWN)) {
        if (IsMusicStreamPlaying(env->music)) {
            tkbc_music_apply_play(env, 0);
            env->music_pending_play = true;
            env->music_pending_play_pos = 0;
            env->music_pending_pause = false;
            env->music_last_local_action_time = tkbc_get_time();
        } else {
            tkbc_music_apply_pause(env, 0);
            env->music_pending_pause = true;
            env->music_pending_pause_pos = 0;
            env->music_pending_play = false;
            env->music_last_local_action_time = tkbc_get_time();
        }
        // M: pause a playing track, otherwise start/play it.
    } else if (tkbc_check_keymaps_full(env->keymaps, KMH_PLAY_PAUSES_SOUND, KEY_MAP_CHECK_KEY_PRESSED)) {
        if (IsMusicStreamPlaying(env->music)) {
            float pos = GetMusicTimePlayed(env->music);
            tkbc_music_apply_pause(env, pos);
            env->music_pending_pause = true;
            env->music_pending_pause_pos = pos;
            env->music_pending_play = false;
            env->music_last_local_action_time = tkbc_get_time();
        } else {
            float pos = GetMusicTimePlayed(env->music);
            tkbc_music_apply_play(env, pos);
            env->music_pending_play = true;
            env->music_pending_play_pos = pos;
            env->music_pending_pause = false;
            env->music_last_local_action_time = tkbc_get_time();
        }
    }
}

// --- network-aware music control (client side) ---

static bool tkbc_music_can_send(Client *client) {
    return client && client->socket_id != -1 && client->handshake_passed;
}

void tkbc_client_music_send_load(Client *client, Env *env) {
    if (!client || !env || !env->music_pending_upload) return;
    if (!env->music_data || env->music_data_size == 0) {
        env->music_pending_upload = false;
        return;
    }
    if (!tkbc_music_can_send(client)) return;  // keep pending until connected
    size_t off = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_MUSIC_LOAD);
    tkbc_message_write_c_string(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                env->sound_file_name ? env->sound_file_name : "music.mp3");
    tkbc_message_write_u64(&client->send_msg_buffer, &client->send_msg_buffer_space, (uint64_t) env->music_data_size);
    tkbc_message_write_bytes(&client->send_msg_buffer, &client->send_msg_buffer_space, env->music_data,
                             env->music_data_size);
    tkbc_message_write_end(&client->send_msg_buffer, off);
    env->music_pending_upload = false;
}

void tkbc_client_music_send_play(Client *client, Env *env, float position) {
    (void) env;
    if (!tkbc_music_can_send(client)) return;
    size_t off = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_MUSIC_PLAY);
    tkbc_message_write_f32(&client->send_msg_buffer, &client->send_msg_buffer_space, position);
    tkbc_message_write_end(&client->send_msg_buffer, off);
}

void tkbc_client_music_send_pause(Client *client, Env *env, float position) {
    (void) env;
    if (!tkbc_music_can_send(client)) return;
    size_t off =
        tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_MUSIC_PAUSE);
    tkbc_message_write_f32(&client->send_msg_buffer, &client->send_msg_buffer_space, position);
    tkbc_message_write_end(&client->send_msg_buffer, off);
}

void tkbc_client_music_send_seek(Client *client, Env *env, float position) {
    (void) env;
    if (!tkbc_music_can_send(client)) return;
    size_t off = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_MUSIC_SEEK);
    tkbc_message_write_f32(&client->send_msg_buffer, &client->send_msg_buffer_space, position);
    tkbc_message_write_end(&client->send_msg_buffer, off);
}

void tkbc_client_music_send_sync_request(Client *client, Env *env) {
    if (!tkbc_music_can_send(client) || !env) return;
    uint64_t token = ++env->music_sync_token;
    env->music_sync_pending_token = token;
    env->music_sync_pending_time = tkbc_get_time();
    size_t off =
        tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_MUSIC_SYNC_REQUEST);
    tkbc_message_write_u64(&client->send_msg_buffer, &client->send_msg_buffer_space, token);
    tkbc_message_write_end(&client->send_msg_buffer, off);
}

void tkbc_client_music_send_delete(Client *client, Env *env) {
    if (!client || !env || !env->music_pending_delete) return;
    if (!tkbc_music_can_send(client)) return;  // keep pending until connected
    size_t off =
        tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_MUSIC_DELETE);
    tkbc_message_write_end(&client->send_msg_buffer, off);
    env->music_pending_delete = false;
}
