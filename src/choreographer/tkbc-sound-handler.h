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
void tkbc_input_music_handler(Env *env);
void tkbc_music_destroy_all(Env *env);
void tkbc_music_clear_pending_network(Env *env);

Music_Track *tkbc_music_track_find(Env *env, UUID track_id);
bool tkbc_music_load_from_file(Env *env, const char *file_path);
bool tkbc_music_load_from_memory(Env *env, UUID track_id, const char *file_name, const unsigned char *data,
                                 size_t data_size);
void tkbc_music_remove(Env *env, UUID track_id, bool queue_delete);
void tkbc_music_remove_all(Env *env, bool queue_delete);
void tkbc_music_track_init_name_input(Music_Track *track);
void tkbc_music_track_sync_file_name(Music_Track *track);
void tkbc_download_all_selected_music_tracks(Env *env);
void tkbc_music_apply_play(Music_Track *track, float position);
void tkbc_music_apply_pause(Music_Track *track, float position);
void tkbc_music_apply_seek(Music_Track *track, float position);
void tkbc_music_set_volume(Music_Track *track, float volume, bool queue_network);
void tkbc_music_set_timeline_visible(Music_Track *track, bool visible, bool queue_network);
void tkbc_music_toggle_playback(Music_Track *track);
void tkbc_music_restart(Music_Track *track);

// Network-aware handlers: when online send messages, when offline apply locally.
void tkbc_client_music_send_load(Client *client, Env *env);
void tkbc_client_music_send_pending_deletes(Client *client, Env *env);
void tkbc_client_music_send_play(Client *client, Music_Track *track, float position);
void tkbc_client_music_send_pause(Client *client, Music_Track *track, float position);
void tkbc_client_music_send_seek(Client *client, Music_Track *track, float position);
void tkbc_client_music_send_volume(Client *client, Music_Track *track, float volume);
void tkbc_client_music_send_timeline_visible(Client *client, Music_Track *track, bool visible);
void tkbc_client_music_send_sync_request(Client *client, Music_Track *track);
void tkbc_client_music_send_pending_actions(Client *client, Env *env);

#endif  // TKBC_SOUND_H_
