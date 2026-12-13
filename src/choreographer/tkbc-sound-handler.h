#ifndef TKBC_SOUND_H_
#define TKBC_SOUND_H_

#include "../network/tkbc-servers-common.h"
#include "../global/tkbc-types.h"
#include "raylib.h"
#include <stddef.h>

// ===========================================================================
// ========================== Sound Handler ==================================
// ===========================================================================

void tkbc_update_music_stream(Env *env);
void tkbc_music_destroy(Music music);
void tkbc_input_music_handler(Env *env);

// Shared music control helpers (used by network messages and local input).
bool tkbc_music_load_from_file(Env *env, const char *file_path);
bool tkbc_music_load_from_memory(Env *env, const char *file_name, const unsigned char *data, size_t data_size);
void tkbc_music_clear(Env *env);
void tkbc_music_delete(Env *env);
void tkbc_music_apply_play(Env *env, float position);
void tkbc_music_apply_pause(Env *env, float position);
void tkbc_music_apply_seek(Env *env, float position);
// Network-aware handlers: when online send messages, when offline apply locally.
void tkbc_client_music_send_load(Client *client, Env *env);
void tkbc_client_music_send_play(Client *client, Env *env, float position);
void tkbc_client_music_send_pause(Client *client, Env *env, float position);
void tkbc_client_music_send_seek(Client *client, Env *env, float position);
void tkbc_client_music_send_sync_request(Client *client, Env *env);
void tkbc_client_music_send_delete(Client *client, Env *env);

#endif  // TKBC_SOUND_H_
