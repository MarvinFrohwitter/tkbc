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

static float tkbc_music_clamp_volume(float volume) {
    if (volume < 0.0f) return 0.0f;
    if (volume > 1.0f) return 1.0f;
    return volume;
}

/**
 * @brief Applies a per-track volume to the live stream and stores it.
 *
 * @param track The track whose volume should change.
 * @param volume The new volume in [0, 1].
 * @param queue_network When true, the change is announced to the server and
 * every other client by the next tkbc_client_music_send_pending_actions().
 */
void tkbc_music_set_volume(Music_Track *track, float volume, bool queue_network) {
    if (!track) return;

    volume = tkbc_music_clamp_volume(volume);
    track->volume = volume;
    if (IsMusicValid(track->music)) {
        SetMusicVolume(track->music, volume);
    }

    if (queue_network) {
        track->pending_volume = true;
        track->pending_volume_value = volume;
    }
}

static const char *tkbc_music_file_ext(const char *name) {
    if (!name) return ".mp3";
    const char *dot = strrchr(name, '.');
    return dot ? dot : ".mp3";
}

/**
 * @brief Finds the loaded track with the given id.
 *
 * @param env The environment that owns the tracks.
 * @param track_id The id of the track that should be found.
 * @return The track or NULL when no track with that id is loaded.
 */
Music_Track *tkbc_music_track_find(Env *env, UUID track_id) {
    if (!env) return NULL;
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        if (tkbc_uuid_equals(env->music_tracks.elements[i].id, track_id)) {
            return &env->music_tracks.elements[i];
        }
    }
    return NULL;
}

static bool tkbc_music_delete_is_queued(Env *env, UUID track_id) {
    for (size_t i = 0; i < env->pending_music_deletes.count; ++i) {
        if (tkbc_uuid_equals(env->pending_music_deletes.elements[i], track_id)) {
            return true;
        }
    }
    return false;
}

static void tkbc_music_queue_delete(Env *env, UUID track_id) {
    if (!env || tkbc_music_delete_is_queued(env, track_id)) return;
    tkbc_dap(&env->pending_music_deletes, track_id);
}

static void tkbc_music_cancel_delete(Env *env, UUID track_id) {
    if (!env) return;
    for (size_t i = 0; i < env->pending_music_deletes.count; ++i) {
        if (!tkbc_uuid_equals(env->pending_music_deletes.elements[i], track_id)) {
            continue;
        }
        size_t remaining = env->pending_music_deletes.count - i - 1;
        if (remaining > 0) {
            memmove(&env->pending_music_deletes.elements[i], &env->pending_music_deletes.elements[i + 1],
                    remaining * sizeof(*env->pending_music_deletes.elements));
        }
        env->pending_music_deletes.count -= 1;
        return;
    }
}

static void tkbc_music_unload(Music_Track *track) {
    if (!track) return;
    if (IsMusicValid(track->music)) {
        StopMusicStream(track->music);
        UnloadMusicStream(track->music);
    }
    track->music = (Music){0};
    track->is_playing = false;
    track->position = 0;
}

static void tkbc_music_release_track(Music_Track *track) {
    if (!track) return;
    tkbc_music_unload(track);
    if (track->data) {
        free(track->data);
        track->data = NULL;
    }
    track->data_size = 0;
    if (track->file_name) {
        free(track->file_name);
        track->file_name = NULL;
    }
    if (track->file_path) {
        free(track->file_path);
        track->file_path = NULL;
    }
}

/**
 * @brief Removes one track locally.
 *
 * @param env The environment that owns the tracks.
 * @param track_id The track that should be removed.
 * @param queue_delete When true, the id is queued so the network layer can
 * announce the deletion to the server and every other client.
 */
void tkbc_music_remove(Env *env, UUID track_id, bool queue_delete) {
    if (!env) return;

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        if (!tkbc_uuid_equals(track->id, track_id)) {
            continue;
        }

        if (queue_delete) {
            tkbc_music_queue_delete(env, track->id);
        }
        tkbc_music_release_track(track);

        size_t remaining = env->music_tracks.count - i - 1;
        if (remaining > 0) {
            memmove(track, track + 1, remaining * sizeof(*track));
        }
        env->music_tracks.count -= 1;
        return;
    }
}

/**
 * @brief Removes every loaded track locally.
 *
 * @param env The environment that owns the tracks.
 * @param queue_delete When true, every removed id is queued for deletion.
 */
void tkbc_music_remove_all(Env *env, bool queue_delete) {
    if (!env) return;

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        if (queue_delete) {
            tkbc_music_queue_delete(env, track->id);
        }
        tkbc_music_release_track(track);
    }
    env->music_tracks.count = 0;
}

/**
 * @brief Adds a track from an in-memory audio file.
 *
 * The supplied id is the identity used by the network protocol. The caller
 * keeps ownership of data; this function copies it.
 *
 * @param env The environment that should own the track.
 * @param track_id The id of the new track.
 * @param file_name The display name of the track.
 * @param data The encoded audio bytes.
 * @param data_size The amount of audio bytes.
 * @return True when the audio stream could be created, otherwise false.
 */
bool tkbc_music_load_from_memory(Env *env, UUID track_id, const char *file_name, const unsigned char *data,
                                 size_t data_size) {
    if (!env || !data || data_size == 0) return false;

    // A second load with the same id replaces the old track. A queued
    // deletion for this id is obsolete now that the track is loaded again.
    tkbc_music_cancel_delete(env, track_id);
    float previous_volume = 1.0f;
    Music_Track *previous = tkbc_music_track_find(env, track_id);
    if (previous) {
        previous_volume = previous->volume;
    }
    tkbc_music_remove(env, track_id, false);

    unsigned char *copy = (unsigned char *) malloc(data_size);
    if (!copy) return false;
    memcpy(copy, data, data_size);

    Music_Track track = {0};
    track.id = track_id;
    track.volume = tkbc_music_clamp_volume(previous_volume);
    track.data = copy;
    track.data_size = data_size;
    track.file_name = strdup(file_name ? file_name : "music.mp3");
    track.music = LoadMusicStreamFromMemory(tkbc_music_file_ext(file_name), track.data, (int) track.data_size);
    track.music.looping = false;

    if (!IsMusicValid(track.music)) {
        tkbc_music_release_track(&track);
        return false;
    }

    SetMusicVolume(track.music, track.volume);
    tkbc_dap(&env->music_tracks, track);
    return true;
}

bool tkbc_music_load_from_file(Env *env, const char *file_path) {
    if (!env || !file_path) return false;

    Content data = {0};
    if (tkbc_read_entire_file(file_path, &data) < 0) {
        return false;
    }

    UUID track_id = tkbc_uuid_generate();
    bool ok = tkbc_music_load_from_memory(env, track_id, GetFileName(file_path), (const unsigned char *) data.elements,
                                          data.count);
    if (data.elements) free(data.elements);

    if (ok) {
        Music_Track *track = tkbc_music_track_find(env, track_id);
        if (track) {
            // Remember where the file came from so the video encoder can mux
            // it. Network tracks have no local path.
            track->file_path = strdup(file_path);
            track->pending_upload = true;
        }
    }
    return ok;
}

static float tkbc_music_clamp_position(Music_Track *track, float position) {
    if (position < 0) position = 0;
    float length = GetMusicTimeLength(track->music);
    if (length > 0 && position > length) position = length;
    return position;
}

void tkbc_music_apply_play(Music_Track *track, float position) {
    if (!track || !IsMusicValid(track->music)) return;
    position = tkbc_music_clamp_position(track, position);
    float current = GetMusicTimePlayed(track->music);
    float drift = current - position;
    if (drift < 0) drift = -drift;

    if (!IsMusicStreamPlaying(track->music)) {
        PlayMusicStream(track->music);
        SeekMusicStream(track->music, position);
    } else if (drift > 0.35f) {
        // Only hard-seek when noticeably out of sync (avoids audible glitches).
        SeekMusicStream(track->music, position);
    }
    track->is_playing = true;
    track->position = GetMusicTimePlayed(track->music);
}

void tkbc_music_apply_pause(Music_Track *track, float position) {
    if (!track || !IsMusicValid(track->music)) return;
    position = tkbc_music_clamp_position(track, position);
    float current = GetMusicTimePlayed(track->music);
    float drift = current - position;
    if (drift < 0) drift = -drift;

    if (!IsMusicStreamPlaying(track->music)) {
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
            PlayMusicStream(track->music);
            SeekMusicStream(track->music, position);
            UpdateMusicStream(track->music);
            PauseMusicStream(track->music);
        }
    } else {
        // Only hard-seek when noticeably out of sync (avoids audible glitches/jumps).
        if (drift > 0.35f) SeekMusicStream(track->music, position);
        PauseMusicStream(track->music);
    }
    track->is_playing = false;
    track->position = GetMusicTimePlayed(track->music);
}

void tkbc_music_apply_seek(Music_Track *track, float position) {
    if (!track || !IsMusicValid(track->music)) return;
    position = tkbc_music_clamp_position(track, position);
    bool was_playing = IsMusicStreamPlaying(track->music);
    float current = GetMusicTimePlayed(track->music);
    float drift = current - position;
    if (drift < 0) drift = -drift;
    // if (drift <= 0.05f) {
    if (drift <= MAX_DRIFT) {
        track->position = current;
        track->is_playing = was_playing;
        return;
    }
    if (!was_playing) {
        // Seek while paused: start, seek, pause.
        PlayMusicStream(track->music);
        SeekMusicStream(track->music, position);
        UpdateMusicStream(track->music);
        PauseMusicStream(track->music);
    } else {
        SeekMusicStream(track->music, position);
    }
    track->position = position;
    track->is_playing = was_playing;
}

/**
 * @brief The function updates every music stream so the buffered audio keeps
 * playing. It has to be called once per frame while music is loaded.
 *
 * @param env The environment that holds the current state of the application.
 */
void tkbc_update_music_stream(Env *env) {
    if (!env) return;

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        if (!IsMusicValid(track->music)) continue;

        bool was_playing = IsMusicStreamPlaying(track->music);
        UpdateMusicStream(track->music);
        bool is_playing = IsMusicStreamPlaying(track->music);

        if (was_playing && !is_playing) {
            // UpdateMusicStream() stops a non-looping stream once it reaches
            // the end. Report that as an explicit pause at the start so the
            // server and every other client stop as well. Without this the
            // server keeps the playing flag and periodic sync replies would
            // restart the finished track over and over.
            track->pending_play = false;
            track->pending_pause = true;
            track->pending_pause_pos = 0;
            track->last_local_action_time = tkbc_get_time();
        }

        track->position = GetMusicTimePlayed(track->music);
        track->is_playing = is_playing;
    }
}

/**
 * @brief Unloads every music stream and closes the audio device.
 *
 * @param env The environment that holds the tracks.
 */
void tkbc_music_destroy_all(Env *env) {
    if (!env) return;

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        tkbc_music_unload(&env->music_tracks.elements[i]);
    }
    CloseAudioDevice();
}

/**
 * @brief Clears all network bookkeeping for the local tracks.
 *
 * Used by the standalone choreographer and by an offline client where no
 * server can receive the pending uploads or actions.
 */
void tkbc_music_clear_pending_network(Env *env) {
    if (!env) return;

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        track->pending_upload = false;
        track->pending_play = false;
        track->pending_pause = false;
        track->seek_commit = false;
        track->pending_volume = false;
    }
    env->pending_music_deletes.count = 0;
}

static float tkbc_music_bar_position_from_mouse(Music_Track *track) {
    float length = GetMusicTimeLength(track->music);
    if (length <= 0 || track->bar_base.width <= 0) return 0;
    Vector2 mouse_pos = GetMousePosition();
    float t = (mouse_pos.x - track->bar_base.x) / track->bar_base.width;
    t = tkbc_clamp(t, 0, 1);
    return t * length;
}

static void tkbc_music_queue_play(Music_Track *track, float position) {
    track->pending_play = true;
    track->pending_play_pos = position;
    track->pending_pause = false;
    track->last_local_action_time = tkbc_get_time();
}

static void tkbc_music_queue_pause(Music_Track *track, float position) {
    track->pending_pause = true;
    track->pending_pause_pos = position;
    track->pending_play = false;
    track->last_local_action_time = tkbc_get_time();
}

/**
 * @brief Toggles one track between play and pause and queues the network
 * action for the client.
 *
 * @param track The track that should be toggled.
 */
void tkbc_music_toggle_playback(Music_Track *track) {
    if (!track || !IsMusicValid(track->music)) return;

    float pos = GetMusicTimePlayed(track->music);
    if (IsMusicStreamPlaying(track->music)) {
        tkbc_music_apply_pause(track, pos);
        tkbc_music_queue_pause(track, pos);
    } else {
        tkbc_music_apply_play(track, pos);
        tkbc_music_queue_play(track, pos);
    }
}

/**
 * @brief Restarts one track from the beginning while keeping its current
 * play/pause state, and queues the network action.
 *
 * @param track The track that should be restarted.
 */
void tkbc_music_restart(Music_Track *track) {
    if (!track || !IsMusicValid(track->music)) return;

    if (IsMusicStreamPlaying(track->music)) {
        tkbc_music_apply_play(track, 0);
        tkbc_music_queue_play(track, 0);
    } else {
        tkbc_music_apply_pause(track, 0);
        tkbc_music_queue_pause(track, 0);
    }
}

/**
 * @brief The function checks for key presses related to the audio.
 * Applies changes locally for responsiveness and records pending actions
 * (pending_* / seek_commit) so the network client can broadcast them.
 */
void tkbc_input_music_handler(Env *env) {
    if (!env) return;

    bool any_valid = false;
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        if (!IsMusicValid(track->music)) {
            track->bar_interaction = false;
            continue;
        }
        any_valid = true;

        // Scrub: while dragging, update locally for responsiveness.
        if (track->bar_interaction && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            float pos = tkbc_music_bar_position_from_mouse(track);
            tkbc_music_apply_seek(track, pos);
            track->seek_commit_pos = pos;
            // Scrubbing is a local action as well: keep in-flight sync replies
            // from pulling the position back to the server's older state while
            // dragging.
            track->last_local_action_time = tkbc_get_time();
        }
        // On release, commit the seek (network layer may broadcast).
        if (track->bar_interaction && IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
            // Derive the final position from the mouse instead of
            // GetMusicTimePlayed(): the stream is updated asynchronously and the
            // reported playback time can lag behind the slider, which would send
            // an outdated position to the server.
            float pos = tkbc_music_bar_position_from_mouse(track);
            tkbc_music_apply_seek(track, pos);
            track->bar_interaction = false;
            track->position = pos;
            track->seek_commit = true;
            track->seek_commit_pos = pos;
            track->last_local_action_time = tkbc_get_time();
        }
        if (IsMouseButtonUp(MOUSE_BUTTON_LEFT)) {
            track->bar_interaction = false;
        }
    }

    if (!any_valid) return;

    bool restart = tkbc_check_keymaps_full(env->keymaps, KMH_RESUMES_SOUND, KEY_MAP_CHECK_KEY_PRESSED_MOD_DOWN);
    bool toggle = tkbc_check_keymaps_full(env->keymaps, KMH_PLAY_PAUSES_SOUND, KEY_MAP_CHECK_KEY_PRESSED);
    if (!restart && !toggle) return;

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        if (!IsMusicValid(track->music)) continue;

        if (restart) {
            // SHIFT+M: restart from beginning, but keep current play/pause state.
            tkbc_music_restart(track);
        } else {
            // M: pause a playing track, otherwise start/play it.
            tkbc_music_toggle_playback(track);
        }
    }
}

// --- network-aware music control (client side) ---

static bool tkbc_music_can_send(Client *client) {
    return client && client->socket_id != -1 && client->handshake_passed;
}

void tkbc_client_music_send_load(Client *client, Env *env) {
    if (!client || !env || !tkbc_music_can_send(client)) return;

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        if (!track->pending_upload) continue;
        if (!track->data || track->data_size == 0) {
            track->pending_upload = false;
            continue;
        }

        size_t off = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                              MESSAGE_MUSIC_LOAD);
        tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, track->id);
        tkbc_message_write_c_string(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                    track->file_name ? track->file_name : "music.mp3");
        tkbc_message_write_u64(&client->send_msg_buffer, &client->send_msg_buffer_space,
                               (uint64_t) track->data_size);
        tkbc_message_write_bytes(&client->send_msg_buffer, &client->send_msg_buffer_space, track->data,
                                 track->data_size);
        tkbc_message_write_end(&client->send_msg_buffer, off);
        track->pending_upload = false;
    }
}

void tkbc_client_music_send_pending_deletes(Client *client, Env *env) {
    if (!client || !env || env->pending_music_deletes.count == 0) return;
    if (!tkbc_music_can_send(client)) return;  // keep pending until connected

    for (size_t i = 0; i < env->pending_music_deletes.count; ++i) {
        size_t off = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                              MESSAGE_MUSIC_DELETE);
        tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                env->pending_music_deletes.elements[i]);
        tkbc_message_write_end(&client->send_msg_buffer, off);
    }
    env->pending_music_deletes.count = 0;
}

void tkbc_client_music_send_play(Client *client, Music_Track *track, float position) {
    if (!client || !track || !tkbc_music_can_send(client)) return;
    size_t off =
        tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_MUSIC_PLAY);
    tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, track->id);
    tkbc_message_write_f32(&client->send_msg_buffer, &client->send_msg_buffer_space, position);
    tkbc_message_write_end(&client->send_msg_buffer, off);
}

void tkbc_client_music_send_pause(Client *client, Music_Track *track, float position) {
    if (!client || !track || !tkbc_music_can_send(client)) return;
    size_t off =
        tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_MUSIC_PAUSE);
    tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, track->id);
    tkbc_message_write_f32(&client->send_msg_buffer, &client->send_msg_buffer_space, position);
    tkbc_message_write_end(&client->send_msg_buffer, off);
}

void tkbc_client_music_send_seek(Client *client, Music_Track *track, float position) {
    if (!client || !track || !tkbc_music_can_send(client)) return;
    size_t off =
        tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_MUSIC_SEEK);
    tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, track->id);
    tkbc_message_write_f32(&client->send_msg_buffer, &client->send_msg_buffer_space, position);
    tkbc_message_write_end(&client->send_msg_buffer, off);
}

void tkbc_client_music_send_volume(Client *client, Music_Track *track, float volume) {
    if (!client || !track || !tkbc_music_can_send(client)) return;
    size_t off =
        tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_MUSIC_VOLUME);
    tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, track->id);
    tkbc_message_write_f32(&client->send_msg_buffer, &client->send_msg_buffer_space, volume);
    tkbc_message_write_end(&client->send_msg_buffer, off);
}

void tkbc_client_music_send_sync_request(Client *client, Music_Track *track) {
    if (!tkbc_music_can_send(client) || !track) return;
    uint64_t token = ++track->sync_token;
    track->sync_pending_token = token;
    track->sync_pending_time = tkbc_get_time();
    size_t off = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                          MESSAGE_MUSIC_SYNC_REQUEST);
    tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, track->id);
    tkbc_message_write_u64(&client->send_msg_buffer, &client->send_msg_buffer_space, token);
    tkbc_message_write_end(&client->send_msg_buffer, off);
}

/**
 * @brief Drains every locally queued playback action into the send buffer.
 *
 * Pending actions stay queued while the handshake is not finished, so a user
 * action performed during connection setup is not lost.
 */
void tkbc_client_music_send_pending_actions(Client *client, Env *env) {
    if (!client || !env || !tkbc_music_can_send(client)) return;

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];

        if (track->seek_commit) {
            tkbc_client_music_send_seek(client, track, track->seek_commit_pos);
            track->seek_commit = false;
        }
        if (track->pending_play) {
            tkbc_client_music_send_play(client, track, track->pending_play_pos);
            track->pending_play = false;
        }
        if (track->pending_pause) {
            tkbc_client_music_send_pause(client, track, track->pending_pause_pos);
            track->pending_pause = false;
        }
        if (track->pending_volume) {
            tkbc_client_music_send_volume(client, track, track->pending_volume_value);
            track->pending_volume = false;
        }
    }
}
