// Sometime the server does not broadcast the new script and this is not because of and actually valid parsing_skip but
// the function returns earl before the script can be send back.

#include "tkbc-servers-common.h"

#define SPACE_IMPLEMENTATION
#include "../../external/space/space.h"
#undef SPACE_IMPLEMENTATION

#define TKBC_UTILS_IMPLEMENTATION
#include "../global/tkbc-utils.h"
#undef TKBC_UTILS_IMPLEMENTATION

#define ORBIT_IMPLEMENTATION
#include "../../external/orbit/orbit.h"
#undef ORBIT_IMPLEMENTATION

#define PROFILER_IMPLEMENTATION
#include "../../external/profiler/profiler.h"
#undef PROFILER_IMPLEMENTATION

#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define _WINUSER_
#define _WINGDI_
#define _IMM_
#define _WINCON_
#include <windows.h>
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#endif

#include "poll-server.h"
#include "tkbc-network-common.h"
#include "tkbc-servers-common.h"

#include "messages/tkbc-messages.h"

#include "../choreographer/tkbc-asset-handler.h"
#include "../choreographer/tkbc-script-api.h"
#include "../choreographer/tkbc-script-handler.h"
#include "../choreographer/tkbc.h"

#define MAX_BUFFER_CAPACITY 1024 * 1024
#define BUFFER_CAPACITY 1024 * 1024
#define HANDSHAKE_TIMEOUT_SECONDS (5.0 * 60.0)
static Sockets server_sockets;
Env *env = {0};
Clients clients = {0};
FDs fds = {0};
// The elements ptr is allocated inside of the t_space.
thread_local Message t_message = {0};

// Last CLIENTKITES snapshot broadcast for each overwrite_is_active mode, heap
// allocated. Used to skip fan-out on ticks where no kite data changed (e.g.
// during script holds). Invalidated whenever other kite-affecting messages are
// sent or received between ticks.
// TODO: Add a space allocator to this instead of realloc.
static Message last_clientkites_broadcast[2] = {0};
static bool last_clientkites_broadcast_valid[2] = {0};

static void tkbc_server_invalidate_clientkites_broadcast_cache(void) {
    last_clientkites_broadcast_valid[0] = false;
    last_clientkites_broadcast_valid[1] = false;
}

// A message handler may decide that another client must be disconnected.
// Deferring the shutdown keeps client-array iteration safe.
static int pending_shutdown_client_fds[SERVER_CONNETCTIONS];
static size_t pending_shutdown_client_fds_count = 0;

static void tkbc_server_defer_client_shutdown(int fd) {
    if (fd < 0) return;
    for (size_t i = 0; i < pending_shutdown_client_fds_count; ++i) {
        if (pending_shutdown_client_fds[i] == fd) return;
    }
    if (pending_shutdown_client_fds_count < SERVER_CONNETCTIONS) {
        pending_shutdown_client_fds[pending_shutdown_client_fds_count++] = fd;
    }
}

Assets assets = {0};

/**
 * @brief Finds a stored music track by its network id.
 *
 * The server keeps the raw bytes and the playback state for every uploaded
 * track, but never creates an audio stream itself.
 */
static Music_Track *tkbc_server_music_track_find(Env *env, UUID track_id) {
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        if (tkbc_uuid_equals(env->music_tracks.elements[i].id, track_id)) {
            return &env->music_tracks.elements[i];
        }
    }
    return NULL;
}

/**
 * @brief Removes one track and frees the memory owned by the server copy.
 *
 * The encoded bytes, name and path live in the track's per-track space, so
 * freeing that space releases everything the server copy owns.
 */
static void tkbc_server_music_track_remove(Env *env, UUID track_id) {
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        if (!tkbc_uuid_equals(track->id, track_id)) continue;

        space_free_space(&track->space);
        size_t remaining = env->music_tracks.count - i - 1;
        if (remaining > 0) {
            memmove(track, track + 1, remaining * sizeof(*track));
        }
        env->music_tracks.count -= 1;
        return;
    }
}

/**
 * @brief Returns an empty server-side track for the given id, creating it when
 * necessary. An existing track is reset and its old bytes are released.
 */
static Music_Track *tkbc_server_music_track_upsert(Env *env, UUID track_id) {
    Music_Track *track = tkbc_server_music_track_find(env, track_id);
    if (track) {
        // Frees the encoded bytes, name and path of the previous copy. The
        // caller installs the replacement space into the zeroed track.
        space_free_space(&track->space);
        *track = (Music_Track){0};
        track->id = track_id;
        track->volume = 1.0f;
        return track;
    }

    Music_Track new_track = {0};
    new_track.id = track_id;
    new_track.volume = 1.0f;
    space_dap(&env->music_tracks.space, &env->music_tracks, new_track);
    return &env->music_tracks.elements[env->music_tracks.count - 1];
}

/**
 * @brief  The function can be used to get the pollfd structure that corresponds
 * to the given file descriptor.
 *
 * @param fd The file descriptor for that the corresponding pollfd structure is
 * returned.
 * @return The found pollfd structure or NULL if the fd is not a valid
 * registered one.
 */
struct pollfd *tkbc_get_pollfd_by_fd(int fd) {
    for (size_t i = 0; i < fds.count; ++i) {
        if ((int) fds.elements[i].fd == fd) {
            return &fds.elements[i];
        }
    }
    return NULL;
}

/**
 * @brief Checks whether the given descriptor is one of the listening sockets.
 *
 * @param fd The descriptor to check.
 * @return True if it belongs to a listening socket, otherwise false.
 */
static bool tkbc_is_server_socket(int fd) {
    for (size_t i = 0; i < server_sockets.count; ++i) {
        if (server_sockets.elements[i] == fd) {
            return true;
        }
    }
    return false;
}

/**
 * @brief The function can be used to get the Client structure that corresponds
 * to the given kite_id.
 *
 * @param kite_id The id that represents a kite.
 * @return The found Client if it is available, otherwise NULL.
 */
Client *tkbc_get_client_by_kite_id(int kite_id) {
    for (size_t i = 0; i < clients.count; ++i) {
        if (clients.elements[i].kite_id == kite_id) {
            return &clients.elements[i];
        }
    }
    return NULL;
}

/**
 * @brief The function can be used to get the Client structure that corresponds
 * to the given file descriptor.
 *
 * @param fd The file descriptor that is stored for the client.
 * @return The found Client if it is available, otherwise NULL.
 */
Client *tkbc_get_client_by_fd(int fd) {
    for (size_t i = 0; i < clients.count; ++i) {
        if (clients.elements[i].socket_id == fd) {
            return &clients.elements[i];
        }
    }
    return NULL;
}

/**
 * @brief Checks if the given client currently controls the given kite.
 *
 * @param client The client to inspect.
 * @param kite_id The id of the kite.
 * @return True if the client has a selection for the kite, otherwise false.
 */
bool tkbc_server_client_has_kite_selection(const Client *client, size_t kite_id) {
    if (!client) {
        return false;
    }
    for (size_t i = 0; i < client->selected_kite_ids.count; ++i) {
        if (client->selected_kite_ids.elements[i] == kite_id) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Adds the given kite to the selections of the client. Adding an
 * already selected kite keeps the collection unchanged.
 *
 * @param client The client that selected the kite.
 * @param kite_id The id of the kite.
 * @return True if the selection was added, false if it already existed.
 */
bool tkbc_server_client_add_kite_selection(Client *client, size_t kite_id) {
    if (!client || tkbc_server_client_has_kite_selection(client, kite_id)) {
        return false;
    }
    tkbc_dap(&client->selected_kite_ids, kite_id);
    return true;
}

/**
 * @brief Removes the given kite from the selections of the client.
 *
 * @param client The client that deselected the kite.
 * @param kite_id The id of the kite.
 * @return True if the selection was removed, false if it did not exist.
 */
bool tkbc_server_client_remove_kite_selection(Client *client, size_t kite_id) {
    if (!client) {
        return false;
    }
    for (size_t i = 0; i < client->selected_kite_ids.count; ++i) {
        if (client->selected_kite_ids.elements[i] == kite_id) {
            client->selected_kite_ids.elements[i] =
                client->selected_kite_ids.elements[client->selected_kite_ids.count - 1];
            client->selected_kite_ids.count -= 1;
            return true;
        }
    }
    return false;
}

/**
 * @brief Counts how many clients currently control the given kite.
 *
 * @param kite_id The id of the kite.
 * @return The amount of clients that have a selection for the kite.
 */
size_t tkbc_server_kite_controller_count(size_t kite_id) {
    size_t count = 0;
    for (size_t i = 0; i < clients.count; ++i) {
        if (tkbc_server_client_has_kite_selection(&clients.elements[i], kite_id)) {
            count += 1;
        }
    }
    return count;
}

/**
 * @brief Broadcasts one selection change to the clients.
 *
 * @param kite_id The id of the kite whose selection changed.
 * @param source_kite_id The authenticated client kite id that made the change.
 * @param selected True if the source selected the kite, false if it
 * deselected it.
 * @param controller_count The amount of clients that control the kite after
 * the change.
 * @param except_fd A socket that should be skipped, or -1 to send to all.
 */
void tkbc_server_broadcast_kite_selection(size_t kite_id, int64_t source_kite_id, bool selected,
                                          size_t controller_count, int except_fd) {
    size_t offset = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_KITE_SELECTION);
    tkbc_message_write_u64(&t_message, space_get_tspace(), (uint64_t) kite_id);
    tkbc_message_write_u64(&t_message, space_get_tspace(), (uint64_t) source_kite_id);
    tkbc_message_write_bool(&t_message, space_get_tspace(), selected);
    tkbc_message_write_u64(&t_message, space_get_tspace(), (uint64_t) controller_count);
    tkbc_message_write_end(&t_message, offset);

    if (except_fd >= 0) {
        tkbc_write_to_all_send_msg_buffers_except(t_message, except_fd);
    } else {
        tkbc_write_to_all_send_msg_buffers(t_message);
    }

    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief Broadcasts the server's authoritative kite array order (including
 * the per-kite start-position selections) to every client.
 *
 * The message is rebuilt from the server array after an incoming order was
 * applied, so kites the sending client did not know (joined or got removed
 * in the meantime) are normalized into the broadcast instead of echoing the
 * client's payload back verbatim. Receiving clients apply but never
 * re-send it, so this cannot loop.
 */
void tkbc_server_broadcast_kite_array_order(void) {
    tkbc_message_write_kite_array_order(&t_message, space_get_tspace(), &env->kite_array);
    tkbc_write_to_all_send_msg_buffers(t_message);
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief Sends the server's authoritative kite array order to one client.
 * Used for a joining client right after the CLIENTKITES snapshot, whose
 * kite values carry no start-position selection.
 *
 * @param client The client that should receive the order.
 */
void tkbc_server_send_kite_array_order_to_client(Client *client) {
    tkbc_message_write_kite_array_order(&t_message, space_get_tspace(), &env->kite_array);
    tkbc_write_to_send_msg_buffer(client, t_message);
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief Removes every selection of one client, optionally informing the other
 * clients about each deselection.
 *
 * The controller count is computed after the selection has been removed, so
 * the receivers see the count that remains without this client.
 *
 * @param fd The socket of the client whose selections are cleared.
 * @param broadcast True to broadcast the deselections.
 * @param except_fd A socket that should be skipped during the broadcasts, or
 * -1 to send to all.
 */
void tkbc_server_clear_client_kite_selections(int fd, bool broadcast, int except_fd) {
    Client *client = tkbc_get_client_by_fd(fd);
    if (!client) {
        return;
    }

    while (client->selected_kite_ids.count > 0) {
        size_t kite_id = client->selected_kite_ids.elements[client->selected_kite_ids.count - 1];
        client->selected_kite_ids.count -= 1;

        if (broadcast) {
            tkbc_server_broadcast_kite_selection(kite_id, (int64_t) client->kite_id, false,
                                                 tkbc_server_kite_controller_count(kite_id), except_fd);
        }
    }
}

/**
 * @brief Removes every selection of every client, optionally informing the
 * clients about the deselections.
 *
 * Used when a script is changed or unloaded/deleted, because the selections
 * refer to kites of the previous script. Every broadcast carries the final
 * controller count zero, so no client is tricked into sending a last update
 * for a kite that is about to disappear.
 *
 * @param broadcast True to broadcast the deselections.
 * @param except_fd A socket that should be skipped during the broadcasts, or
 * -1 to send to all.
 */
void tkbc_server_clear_all_kite_selections(bool broadcast, int except_fd) {
    typedef struct {
        size_t kite_id;
        size_t source_kite_id;
    } Pending_Deselection;
    typedef struct {
        Pending_Deselection *elements;
        size_t count;
        size_t capacity;
    } Pending_Deselections;

    Pending_Deselections deselections = {0};

    // Remove every selection first. Broadcasting while the array is still being
    // emptied tells the clients that one controller remains after the first
    // removal. That client then sends a last authoritative update for a kite
    // whose script is already being unloaded. After the switch that update is
    // stale, but it can still make the old kite visible in a snapshot.
    for (size_t client_index = 0; client_index < clients.count; ++client_index) {
        Client *client = &clients.elements[client_index];
        while (client->selected_kite_ids.count > 0) {
            size_t kite_id = client->selected_kite_ids.elements[client->selected_kite_ids.count - 1];
            client->selected_kite_ids.count -= 1;
            Pending_Deselection deselection = {
                .kite_id = kite_id,
                .source_kite_id = client->kite_id,
            };
            tkbc_dap(&deselections, deselection);
        }
    }

    // All selections are gone now, so every deselection has a final controller
    // count of zero. Clients clear their ghosts and never push a stale update.
    if (broadcast) {
        for (size_t i = 0; i < deselections.count; ++i) {
            tkbc_server_broadcast_kite_selection(deselections.elements[i].kite_id,
                                                 (int64_t) deselections.elements[i].source_kite_id, false, 0,
                                                 except_fd);
        }
    }

    free(deselections.elements);
}

/**
 * @brief Removes every selection that points at a kite which no longer exists,
 * optionally informing the other clients about each deselection.
 *
 * This keeps the selections of a still running script intact when another
 * script (and with it only its own kites) is deleted.
 *
 * @param broadcast True to broadcast the deselections.
 * @param except_fd A socket that should be skipped during the broadcasts, or
 * -1 to send to all.
 */
void tkbc_server_clear_missing_kite_selections(bool broadcast, int except_fd) {
    for (size_t client_index = 0; client_index < clients.count; ++client_index) {
        Client *client = &clients.elements[client_index];
        for (size_t i = client->selected_kite_ids.count; i > 0; --i) {
            size_t kite_id = client->selected_kite_ids.elements[i - 1];
            if (tkbc_get_kite_state_by_id(env, kite_id) != NULL) {
                continue;
            }

            tkbc_server_client_remove_kite_selection(client, kite_id);
            if (broadcast) {
                tkbc_server_broadcast_kite_selection(kite_id, (int64_t) client->kite_id, false,
                                                     tkbc_server_kite_controller_count(kite_id), except_fd);
            }
        }
    }
}

/**
 * @brief Removes every selection that points at a kite of the given script,
 * optionally informing the clients about each deselection.
 *
 * Used when one script of the execution list is (re)started or stopped:
 * only that script's kites teleport/hide, so only their controllers lose
 * authority; selections of the other executing scripts stay intact. Like
 * tkbc_server_clear_all_kite_selections all removals happen first, so every
 * broadcast carries the final controller count.
 *
 * @param script_id The script whose kite selections should be released.
 */
void tkbc_server_clear_kite_selections_for_script(UUID script_id) {
    Script *script = tkbc_find_script_by_id(env, script_id);
    if (!script) {
        return;
    }

    Space temp_space = {0};
    Kite_Ids script_kite_ids = {0};
    tkbc_collect_script_kite_ids(&temp_space, script, &script_kite_ids);

    typedef struct {
        size_t kite_id;
        size_t source_kite_id;
    } Pending_Deselection;
    typedef struct {
        Pending_Deselection *elements;
        size_t count;
        size_t capacity;
    } Pending_Deselections;
    Pending_Deselections deselections = {0};

    for (size_t client_index = 0; client_index < clients.count; ++client_index) {
        Client *client = &clients.elements[client_index];
        for (size_t i = client->selected_kite_ids.count; i > 0; --i) {
            size_t kite_id = client->selected_kite_ids.elements[i - 1];
            if (!tkbc_contains_id(script_kite_ids, kite_id)) {
                continue;
            }
            tkbc_server_client_remove_kite_selection(client, kite_id);
            Pending_Deselection deselection = {
                .kite_id = kite_id,
                .source_kite_id = client->kite_id,
            };
            tkbc_dap(&deselections, deselection);
        }
    }

    for (size_t i = 0; i < deselections.count; ++i) {
        tkbc_server_broadcast_kite_selection(deselections.elements[i].kite_id,
                                             (int64_t) deselections.elements[i].source_kite_id, false,
                                             tkbc_server_kite_controller_count(deselections.elements[i].kite_id), -1);
    }

    free(deselections.elements);
    space_free_space(&temp_space);
}

/**
 * @brief The function checks for Kite_State's  that are hold in memory but
 * nobody is using them. This could occur if a client has disconnected and the
 * removal was just partially.
 *
 * @param orphan Returns true if an orphan Kite_State has been found.
 * @return The first orphan Kite_State if one exists, otherwise NULL.
 */
Kite_State *tkbc_check_for_orphan_kite_states(bool *orphan) {
    Kite_State *state = NULL;
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        state = &env->kite_array.elements[i];
        if (state->is_script_kite) {
            continue;
        }
        Id kite_id = state->kite_id;
        Client *client = tkbc_get_client_by_kite_id(kite_id);
        if (client == NULL) {
            // orphan client found
            *orphan = true;
            return state;
        }
    }
    *orphan = false;
    return NULL;
}

/**
 * @brief The function appends the given message to the client send messages
 * buffer that later is send in a batch to the client.
 *
 * Until the handshake has passed (client answered the server HELLO and the
 * server queued HELLO_PASSED) only the handshake protocol itself
 * (MESSAGE_HELLO, MESSAGE_HELLO_PASSED) is queued. Any other framed message
 * in @p message is dropped for that client so a joining client can never
 * observe script, kite or texture traffic before HELLO_PASSED.
 *
 * @param client The client where the message should be send to.
 * @param message The message that should be send to the given client.
 */
void tkbc_write_to_send_msg_buffer(Client *client, Message message) {
    if (message.count == 0 || message.elements == NULL) {
        return;
    }

    if (!client->handshake_passed) {
        size_t pos = 0;
        size_t appended = 0;
        while (pos + sizeof(uint32_t) <= message.count) {
            uint32_t payload_size;
            memcpy(&payload_size, message.elements + pos, sizeof(payload_size));
            size_t total = sizeof(uint32_t) + payload_size;
            if (pos + total > message.count) {
                break;
            }
            uint8_t kind = (uint8_t) message.elements[pos + sizeof(uint32_t)];
            if (tkbc_server_message_kind_allowed_before_handshake(kind)) {
                space_dapc(&client->send_msg_buffer_space, &client->send_msg_buffer, message.elements + pos, total);
                appended += total;
            } else {
#ifdef TKBC_LOGGING_WARNING
                tkbc_fprintf(stderr, "WARNING", "Dropped %u for " CLIENT_FMT " before handshake.\n", kind,
                             CLIENT_ARG(*client));
#endif
            }
            pos += total;
        }
        if (appended == 0) {
            return;
        }
    } else {
        space_dapc(&client->send_msg_buffer_space, &client->send_msg_buffer, message.elements, message.count);
    }

    struct pollfd *pollfd = tkbc_get_pollfd_by_fd(client->socket_id);
    if (pollfd != NULL) {
        pollfd->events = POLLWRNORM;
    }
}

/**
 * @brief The function appends the given message to all the registered clients
 * send messages buffers that later are send in a batch to the clients.
 *
 * Clients whose handshake has not passed yet are silently skipped unless the
 * batch contains only handshake protocol frames (see
 * tkbc_write_to_send_msg_buffer() which drops the rest per frame).
 *
 * @param message The message that should be send to the given clients.
 */
void tkbc_write_to_all_send_msg_buffers(Message message) {
    if (message.count > sizeof(uint32_t) && message.elements != NULL &&
        (uint8_t) message.elements[sizeof(uint32_t)] != MESSAGE_CLIENTKITES) {
        tkbc_server_invalidate_clientkites_broadcast_cache();
    }
    bool handshake_only = tkbc_server_message_batch_allowed_before_handshake(&message);
    for (size_t i = 0; i < clients.count; ++i) {
        if (!clients.elements[i].handshake_passed && !handshake_only) {
            continue;
        }
        tkbc_write_to_send_msg_buffer(&clients.elements[i], message);
    }
}

/**
 * @brief The function appends the given message to all the registered clients
 * send message buffers except the one given by the fd.
 *
 * Clients whose handshake has not passed yet are silently skipped unless the
 * batch contains only handshake protocol frames (see
 * tkbc_write_to_send_msg_buffer() which drops the rest per frame).
 *
 * @param message The message that should be send to the clients except the
 * one specified with the fd..
 * @param fd The file descriptor where the message should not be send to.
 */
void tkbc_write_to_all_send_msg_buffers_except(Message message, int fd) {
    if (message.count > sizeof(uint32_t) && message.elements != NULL &&
        (uint8_t) message.elements[sizeof(uint32_t)] != MESSAGE_CLIENTKITES) {
        tkbc_server_invalidate_clientkites_broadcast_cache();
    }
    bool handshake_only = tkbc_server_message_batch_allowed_before_handshake(&message);
    for (size_t i = 0; i < clients.count; ++i) {
        if (clients.elements[i].socket_id != fd) {
            if (!clients.elements[i].handshake_passed && !handshake_only) {
                continue;
            }
            tkbc_write_to_send_msg_buffer(&clients.elements[i], message);
        }
    }
}

/**
 * @brief [TODO:description]
 *
 * @param env [TODO:parameter]
 */
bool tkbc_admin_should_remove_client_kite_by_click_force(Env *env, Id kite_id, bool is_ghost_kite) {
    if (is_ghost_kite) {
        for (size_t i = 0; i < env->ghost_kites.count; ++i) {
            Kite_State *ks = &env->ghost_kites.elements[i];
            if (ks->kite_id != kite_id) continue;
            tkbc_server_broadcast_kite_selection(ks->kite_id, (int64_t) ks->ghost_source_kite_id, false,
                                                 tkbc_server_kite_controller_count(ks->kite_id), -1);
            return true;
        }
        return false;
    }

    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *ks = &env->kite_array.elements[i];
        if (ks->kite_id != kite_id) continue;

        if (ks->is_script_kite) continue;
        return true;
    }
    return false;
}

/**
 * @brief The function can be used to remove a client specified by the fd from
 * the server clients list.
 *
 * @param fd The file descriptor of the client that should be removed from the
 * server.
 * @return True if the client was found and removed, otherwise the client was
 * not found and false is returned
 */
bool tkbc_remove_client_by_fd(int fd) {
    for (size_t i = 0; i < clients.count; ++i) {
        if (clients.elements[i].socket_id == fd) {
            Client client_tmp = clients.elements[i];
            space_free_space(&client_tmp.send_msg_buffer_space);
            space_free_space(&client_tmp.recv_msg_buffer_space);

            client_tmp.recv_msg_buffer.elements = NULL;
            client_tmp.send_msg_buffer.elements = NULL;

            free(client_tmp.selected_kite_ids.elements);
            client_tmp.selected_kite_ids.elements = NULL;
            client_tmp.selected_kite_ids.count = 0;
            client_tmp.selected_kite_ids.capacity = 0;

            tkbc_fprintf(stderr, "INFO", "Removed client:" CLIENT_FMT "\n", CLIENT_ARG(client_tmp));

            clients.elements[i] = clients.elements[clients.count - 1];
            clients.elements[clients.count - 1] = client_tmp;
            clients.count -= 1;
            return true;
        }
    }
    return false;
}

/**
 * @brief The function can be used to remove a pollfd specified by the fd from
 * the poll descriptor array in an unordered way.
 *
 * @param fd The file descriptor of the pollfd structure that should be removed.
 * @return Returns true if the pollfd was found and removed, otherwise false.
 */
bool tkbc_remove_fd_unorderd(int fd) {
    for (size_t i = 0; i < fds.count; ++i) {
        if ((int) fds.elements[i].fd == fd) {
            typeof(fds.elements[i]) pollfd_tmp = fds.elements[i];
            fds.elements[i] = fds.elements[fds.count - 1];
            fds.elements[fds.count - 1] = pollfd_tmp;
            fds.count -= 1;
            return true;
        }
    }
    return false;
}

/**
 * @brief The function can be used to remove a client specified by the fd from
 * the server clients list and it also tries to remove the corresponding kite.
 *
 * @param client The client that should be disconnected from the server.
 * @param retry The boolean indicator if the client should retry to disconnect
 * the client from the server.
 * @return 0 If the client kite has been removed from the list and the server
 * hat disconnected the client socket connection. 1 if the client kite count
 * not be removed, in this case the function can be recalled with the retry
 * option on that will then try to remove the network connection. -1 is
 * returned if tue removal of the network connection hat failed in that case
 * the kite was removed if no retry is on, if retry is on the kite list will
 * be changed.
 */
int tkbc_remove_connection(Client client, bool retry) {
    if (!retry) {
        if (!tkbc_remove_unordered_kite_from_list(&env->kite_array, client.kite_id)) {
            tkbc_fprintf(stderr, "INFO", "Client:" CLIENT_FMT ":Kite could not be removed: not found.\n",
                         CLIENT_ARG(client));
            return 1;
        }
    }

    if (!tkbc_remove_client_by_fd(client.socket_id)) {
        tkbc_fprintf(stderr, "INFO", "Client:" CLIENT_FMT ": Fd could not be removed.\n", CLIENT_ARG(client));
        return -1;
    }

    tkbc_remove_fd_unorderd(client.socket_id);

    return 0;
}

/**
 * @brief The function is a wrapper around tkbc_remove_connection() that
 * automatically retries the disconnection for the client if first attempted
 * failed. For more information check the documentation for
 * tkbc_remove_connection().
 *
 * @param client The client that should be removed from the server.
 */
void tkbc_remove_connection_retry(Client client) {
    if (1 == tkbc_remove_connection(client, false)) {
        if (0 != tkbc_remove_connection(client, true)) {
            tkbc_fprintf(stderr, "ERROR", "Could not remove Client from list:" CLIENT_FMT "\n", CLIENT_ARG(client));
        }
    }
}

/**
 * @brief Close a socket file descriptor in a cross platform way and logs the
 * error.
 *
 * @param __fd The socket file descriptor to close.
 * @return true on success, false on error.
 */
bool tkbc_close(int __fd) {
#ifdef _WIN32
    if (closesocket(__fd) == -1) {
        tkbc_fprintf(stderr, "ERROR", "Could not close socket: %d\n", WSAGetLastError());
        return false;
    }
#else
    if (close(__fd) == -1) {
        tkbc_fprintf(stderr, "ERROR", "Could not close socket: %s\n", strerror(errno));
        return false;
    }
#endif  // _WIN32
    return true;
}

/**
 * @brief The function shutdown the client connection that is given by the
 * client argument.
 *
 * @param client The client connection that should be closed.
 * @param force Represents that every action that might not shutdown the
 * client immediately is omitted.
 */
void tkbc_server_shutdown_client(Client client, bool force) {
    shutdown(client.socket_id, SHUT_WR);
    for (char b[1024]; recv(client.socket_id, b, sizeof(b), 0) > 0;);

    tkbc_close(client.socket_id);

    if (!force) {
        // Release the selections before the client disappears so the other
        // clients remove this client's ghosts and lower their controller count.
        tkbc_server_clear_client_kite_selections(client.socket_id, true, client.socket_id);

        size_t offset = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_CLIENT_DISCONNECT);
        tkbc_message_write_u64(&t_message, space_get_tspace(), (uint64_t) client.kite_id);
        tkbc_message_write_end(&t_message, offset);
        tkbc_write_to_all_send_msg_buffers_except(t_message, client.socket_id);
        tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
    }

    tkbc_remove_connection_retry(client);
}

/**
 * @brief The function constructs the hello message. That is used to establish
 * the handshake with the server respecting the current PROTOCOL_VERSION.
 *
 * @param client The client id where the message should be send to.
 */
void tkbc_message_hello_write_to_send_msg_buffer(Client *client) {
    size_t offset = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_HELLO);
    tkbc_message_write_c_string(&t_message, space_get_tspace(), "Hello client from server!" PROTOCOL_VERSION);
    tkbc_message_write_end(&t_message, offset);
    tkbc_write_to_send_msg_buffer(client, t_message);
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief The function appends every kite design asset that this side knows to
 * the send message buffer of the given client.
 *
 * The baked in base assets are not send, because append_assets() gives them the
 * same deterministic uuid on every side, so the client already holds all of
 * them. Only the designs that were created at runtime - like a colorizer result
 * of a client - have to be transferred.
 *
 * This is the counterpart of tkbc_message_script(), which also sends everything
 * it knows to a joining client and relies on the receiver to skip the entries
 * it already has.
 *
 * @param client The client that should get the kite designs.
 */
void tkbc_message_kite_designs_write_to_send_msg_buffer(Client *client) {
    for (size_t i = KITE_NEW_DESIGNS_BEGIN; i < assets.count; ++i) {
        if (_tkbc_get_asset(i).type != ASSETS_KITE_DESIGN) {
            continue;
        }
        Asset *asset = &_tkbc_get_asset_kite_design(i);

        size_t offset = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_SEND_TEXTURE);
        tkbc_message_append_image_data(space_get_tspace(), &t_message, asset);
        tkbc_message_write_end(&t_message, offset);
    }

    tkbc_write_to_send_msg_buffer(client, t_message);
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief The function constructs the message SINGLE_KITE_ADD that is send to
 * all clients, whenever a new client has connected to the server.
 *
 * @param client_index The id of the client that has connected.
 * @return True if id was found and the sending has nor raised any errors.
 */
bool tkbc_message_kiteadd_write_to_all_send_msg_buffers(size_t client_index) {
    bool ok = true;
    size_t offset = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_SINGLE_KITE_ADD);
    if (!tkbc_message_append_clientkite(client_index, &t_message, space_get_tspace())) {
        check_return(false);
    }
    tkbc_message_write_end(&t_message, offset);
    tkbc_write_to_all_send_msg_buffers(t_message);

check:
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
    return ok;
}

/**
 * @brief The function constructs the message CLIENTKITES.
 *
 * @param message The message buffer where the constructed message should be
 * appended to.
 * @param tspace A temp space to allocate the sending message.
 * @param overwrite_is_active Via this flag the you can overwrite the check
 * is_active and so all kites get treated as active.
 */
void tkbc_message_clientkites(Message *t_message, Space *tspace, bool overwrite_is_active) {
    size_t active_count = 0;
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        if (env->kite_array.elements[i].is_active) {
            active_count++;
        }
    }
    if (overwrite_is_active) {
        active_count = env->kite_array.count;
    }

    size_t offset = tkbc_message_write_begin(t_message, tspace, MESSAGE_CLIENTKITES);
    tkbc_message_write_u64(t_message, tspace, (uint64_t) active_count);
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *kite_state = &env->kite_array.elements[i];
        if (!kite_state->is_active && !overwrite_is_active) {
            continue;
        }

        // We already hold the element from the array: append it directly
        // instead of re-scanning kite_array by id for every single kite
        // (which made this per-tick snapshot O(n^2)).
        tkbc_message_append_kite(kite_state, t_message, tspace);
    }
    tkbc_message_write_end(t_message, offset);
}

/**
 * @brief Queues a MESSAGE_CLIENTKITES frame for one client, coalescing away
 * superseded unsent periodic snapshots when the client cannot keep up.
 *
 * A CLIENTKITES snapshot is absolute state for the kites it carries, so when
 * the socket backs up, older unsent periodic snapshots only add latency and
 * memory/CPU load. Compaction never touches bytes before send_msg_buffer.i
 * (already handed to the socket, including the prefix of a partially sent
 * frame). Special snapshots (overwrite_is_active=true or subset snapshots)
 * are never coalesced.
 *
 * @param client The client that should receive the message.
 * @param message The complete serialized CLIENTKITES message frame.
 * @param special True when this snapshot must not be coalesced.
 */
static void tkbc_write_clientkites_to_client_buffer(Client *client, Message message, bool special) {
    Message *buf = &client->send_msg_buffer;

    if (buf->count <= buf->i) {
        buf->count = 0;
        buf->i = 0;
        client->send_buf_special_clientkites = 0;
    }

    if (!client->handshake_passed) {
        // Pre-handshake CLIENTKITES is dropped by the filter below.
        tkbc_write_to_send_msg_buffer(client, message);
        return;
    }

    if (special) {
        client->send_buf_special_clientkites++;
        tkbc_write_to_send_msg_buffer(client, message);
        return;
    }

    if (client->send_buf_special_clientkites == 0 && buf->count > 0) {
        // Every queued CLIENTKITES frame is now a periodic full snapshot of all
        // active kites, so all unsent ones are superseded by the new frame.
        size_t pos = 0;
        size_t write_pos = 0;
        while (pos + sizeof(uint32_t) <= buf->count) {
            uint32_t payload_size;
            memcpy(&payload_size, buf->elements + pos, sizeof(payload_size));
            size_t total = sizeof(uint32_t) + (size_t) payload_size;
            if (total <= sizeof(uint32_t) || pos + total > buf->count) {
                break;
            }
            if (pos < buf->i) {
                // Fully sent or partially sent: keep untouched in place.
                write_pos = pos + total;
                pos += total;
                continue;
            }
            uint8_t kind = (uint8_t) buf->elements[pos + sizeof(uint32_t)];
            if (kind != MESSAGE_CLIENTKITES) {
                if (write_pos != pos) {
                    memmove(buf->elements + write_pos, buf->elements + pos, total);
                }
                write_pos += total;
            }
            pos += total;
        }
        if (pos < buf->count) {
            size_t tail = buf->count - pos;
            if (write_pos != pos) {
                memmove(buf->elements + write_pos, buf->elements + pos, tail);
            }
            write_pos += tail;
        }
        buf->count = write_pos;
    }

    tkbc_write_to_send_msg_buffer(client, message);
}

/**
 * @brief Broadcasts a non-periodic/subset MESSAGE_CLIENTKITES frame that must
 * not be coalesced away by periodic snapshots (e.g. generated kite positions).
 *
 * @param message The complete serialized CLIENTKITES message.
 */
void tkbc_write_special_clientkites_to_all_send_msg_buffers(Message message) {
    for (size_t i = 0; i < clients.count; ++i) {
        Client *client = &clients.elements[i];
        if (!client->handshake_passed) {
            continue;
        }
        tkbc_write_clientkites_to_client_buffer(client, message, true);
    }
}

/**
 * @brief The function constructs and send the message CLIENTKITES that
 * contain all the data from the current registered kites.
 *
 * @param client The client that should get the message.
 * @param overwrite_is_active Via this flag the you can overwrite the check
 * is_active and so all kites get treated as active.
 */
void tkbc_message_clientkites_write_to_send_msg_buffer(Client *client, bool overwrite_is_active) {
    tkbc_message_clientkites(&t_message, space_get_tspace(), overwrite_is_active);
    tkbc_write_clientkites_to_client_buffer(client, t_message, overwrite_is_active);

    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief The function combines the fist initial construction of the kite for
 * a new client and sends the fist hello message and sends the positions for
 * all the rest of the registered kites.
 *
 * @param client The new client that should get a kite associated with.
 */
void tkbc_client_prolog(Client *client) {
    tkbc_message_hello_write_to_send_msg_buffer(client);
}

/**
 * @brief The function handles the accept call of new clients.
 *
 * @param listening_socket The listening socket that received the connection.
 * @return True if the accept has worked and a new client was registered, false
 * if an error occurred.
 */
bool tkbc_server_accept(int listening_socket) {

    struct sockaddr_storage client_address;
    SOCKLEN address_length = sizeof(client_address);
    int client_socket_id = accept(listening_socket, (struct sockaddr *) &client_address, &address_length);

    if (client_socket_id == -1) {
#ifdef _WIN32
        if (WSAGetLastError() != WSAEWOULDBLOCK) {
            tkbc_socket_error("accept()");
            return false;
        }
#else
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            tkbc_socket_error("accept()");
            return false;
        }
#endif
    } else {
        if (!tkbc_set_socket_non_blocking(client_socket_id)) {
            tkbc_close_socket(client_socket_id);
            return false;
        }

        int nodelay = 1;
        if (setsockopt(client_socket_id, IPPROTO_TCP, TCP_NODELAY, (const char *) &nodelay, sizeof(nodelay)) == -1) {
            tkbc_socket_error("setsockopt(TCP_NODELAY)");
        }

        struct pollfd client_fd = {
            .fd = client_socket_id,
            .events = POLLRDNORM,
            .revents = 0,
        };
        // This can cause reallocation so it is important to iterate the fds by
        // index.
        tkbc_dap(&fds, client_fd);

        // There are up to CLIENT_BASE_IDs possible for the scripts but then there
        // are conflicts.
        // To avoid having conflicts with useful ids such as 0,1,2 and so on,
        // those could be hard-coded in scripts, the client kite ids start hight.
        static Id counter_not_for_the_scripts_to_remove_confilcts = CLIENT_BASE_ID;
        Client client = {
            .kite_id = counter_not_for_the_scripts_to_remove_confilcts++,
            .socket_id = client_socket_id,
            .client_address = client_address,
            .client_address_length = address_length,
            .handshake_passed = false,
            .connected_time = tkbc_get_time(),
        };

        space_init_capacity(&client.send_msg_buffer_space, BUFFER_CAPACITY);
        space_init_capacity(&client.recv_msg_buffer_space, BUFFER_CAPACITY);

        tkbc_fprintf(stderr, "INFO", "CLIENT: " CLIENT_FMT " has connected.\n", CLIENT_ARG(client));
        tkbc_dap(&clients, client);

        tkbc_client_prolog(&clients.elements[clients.count - 1]);
    }
    return true;
}

/**
 * @brief The function tries to read messages from the socket connection.
 *
 * @param client The client where the data should be read from.
 * @return True if data was read, otherwise false.
 */
bool tkbc_sockets_read(Client *client) {
    Message *recv_buffer = &client->recv_msg_buffer;
    size_t length = BUFFER_CAPACITY;

    if (recv_buffer->count == 0 && recv_buffer->capacity > MAX_BUFFER_CAPACITY) {
        tkbc_fprintf(stderr, "INFO", "freed recv_buffer space: old capacity: %zu\n", recv_buffer->capacity);

        // Free the whole buffer space, not just the planet holding the current
        // elements: space_realloc() strands a copy of the buffer in the arena
        // at every growth step, and for a large upload (e.g. an audio track)
        // those copies add up to hundreds of MB that only a disconnect would
        // otherwise release.
        space_free_space(&client->recv_msg_buffer_space);

        recv_buffer->elements = NULL;
        recv_buffer->capacity = 0;
    }

    if (recv_buffer->capacity < recv_buffer->count + length) {
        size_t old_capacity = recv_buffer->capacity;
        if (recv_buffer->capacity == 0) {
            recv_buffer->capacity = length;
        }

        // Grow by doubling instead of one BUFFER_CAPACITY step at a time: each
        // step strands the previous buffer copy in the arena, so linear
        // growth retains 1+2+...+N MB for an N MB message while doubling
        // retains only ~N MB in total.
        while (recv_buffer->capacity < recv_buffer->count + length) {
            recv_buffer->capacity *= 2;
        }

        recv_buffer->elements = space_realloc(&client->recv_msg_buffer_space, recv_buffer->elements,
                                              sizeof(*recv_buffer->elements) * old_capacity,
                                              sizeof(*recv_buffer->elements) * recv_buffer->capacity);

        if (recv_buffer->elements == NULL) {
            fprintf(stderr, "The allocation for the dynamic array has failed in: %s: %d\n", __FILE__, __LINE__);
            abort();
        }
    }

    int n = recv(client->socket_id, client->recv_msg_buffer.elements + client->recv_msg_buffer.count, length, 0);

    if (n < 0) {
#ifdef _WIN32
        int err_errno = WSAGetLastError();
        if (err_errno != WSAEWOULDBLOCK) {
            tkbc_fprintf(stderr, "ERROR", "Read: %d\n", err_errno);
            return false;
        } else {
            return true;
        }
#else
        if (errno != EAGAIN) {
            tkbc_fprintf(stderr, "ERROR", "Read: %s\n", strerror(errno));
            return false;
        } else {
            return true;
        }
#endif  // _WIN32
    }

    if (n == 0) {
        tkbc_fprintf(stderr, "ERROR", "No bytes could be read:" CLIENT_FMT "\n", CLIENT_ARG(*client));
        return false;
    }

    assert(n != -1);
    // New client traffic may modify kite states; next tick must broadcast again
    // even if the periodic snapshot matches a previously cached one.
    tkbc_server_invalidate_clientkites_broadcast_cache();
    recv_buffer->count += n;
    return true;
}

/**
 * @brief Removes queued messages that are not part of the handshake protocol
 * from a client whose handshake has not passed yet.
 *
 * This is the last line of defense before bytes hit the wire: it drops fully
 * unsent frames whose kind is neither MESSAGE_HELLO nor MESSAGE_HELLO_PASSED.
 * Already (partially) sent bytes are left untouched so the stream stays
 * parseable. With the filtering in tkbc_write_to_send_msg_buffer() this
 * should normally find nothing to drop; it only covers direct writes to
 * @c client->send_msg_buffer that bypassed that filter.
 *
 * @param client The client whose unsent send buffer region is pruned.
 */
static void tkbc_server_prune_send_buffer_for_handshake(Client *client) {
    if (client->handshake_passed) {
        return;
    }
    Message *buffer = &client->send_msg_buffer;
    if (buffer->count == 0 || buffer->elements == NULL) {
        return;
    }
    size_t pos = 0;
    while (pos + sizeof(uint32_t) <= buffer->count) {
        uint32_t payload_size;
        memcpy(&payload_size, buffer->elements + pos, sizeof(payload_size));
        size_t total = sizeof(uint32_t) + payload_size;
        if (pos + total > buffer->count) {
            break;
        }
        if (pos + total <= buffer->i) {
            pos += total;
            continue;
        }
        if (pos < buffer->i) {
            // Partially sent frame, the prefix already hit the wire and can
            // no longer be recalled. Keep the remainder to keep the stream
            // parseable.
            pos += total;
            continue;
        }
        uint8_t kind = (uint8_t) buffer->elements[pos + sizeof(uint32_t)];
        if (tkbc_server_message_kind_allowed_before_handshake(kind)) {
            pos += total;
        } else {
#ifdef TKBC_LOGGING_WARNING
            tkbc_fprintf(stderr, "WARNING", "Dropped queued %u for " CLIENT_FMT " before handshake.\n", kind,
                         CLIENT_ARG(*client));
#endif
            memmove(buffer->elements + pos, buffer->elements + pos + total, buffer->count - (pos + total));
            buffer->count -= total;
        }
    }
}

/**
 * @brief The function manages sending the internal message stored in the
 * send_msg_buffer from the client to the client.
 *
 * @param client The client where the message stored in the send_msg_buffer in
 * the client structure should be send to.
 * @return The amount send to the client socket, 0 if not data was send, -1 if
 * an error occurred or -11 if the error was EAGAIN.
 */
int tkbc_socket_write(Client *client) {
    tkbc_server_prune_send_buffer_for_handshake(client);
    if (client->send_msg_buffer.count <= client->send_msg_buffer.i) {
        client->send_msg_buffer.count = 0;
        client->send_msg_buffer.i = 0;
        client->send_buf_special_clientkites = 0;
        return 0;
    }
    size_t length = BUFFER_CAPACITY;
    size_t diff = (client->send_msg_buffer.count - client->send_msg_buffer.i);
    size_t amount = diff < length ? diff : length;

    ssize_t n = send(client->socket_id, client->send_msg_buffer.elements + client->send_msg_buffer.i, amount, 0);

    if (n < 0) {
#ifdef _WIN32
        int err_errno = WSAGetLastError();
        if (err_errno != WSAEWOULDBLOCK) {
            tkbc_fprintf(stderr, "ERROR", "Write: %d\n", err_errno);
            return -1;
        } else {
            return -11;
        }
#else
        if (errno != EAGAIN) {
            tkbc_fprintf(stderr, "ERROR", "Write: %s\n", strerror(errno));
            return -1;
        } else {
            return -11;
        }
#endif  // _WIN32
    }

    if (n == 0) {
        tkbc_fprintf(stderr, "ERROR", "No bytes where written to:" CLIENT_FMT "\n", CLIENT_ARG(*client));
    }

    assert(n != -1);
    if ((size_t) n == client->send_msg_buffer.count - client->send_msg_buffer.i) {
        client->send_msg_buffer.count = 0;
        client->send_msg_buffer.i = 0;
    } else {
        client->send_msg_buffer.i += n;
    }

    if (client->send_msg_buffer.count == 0 && client->send_msg_buffer.capacity > MAX_BUFFER_CAPACITY) {
        tkbc_fprintf(stderr, "INFO", "freed send_msg_buffer space: old capacity: %zu\n",
                     client->send_msg_buffer.capacity);

        // Free the whole buffer space, not just the planet holding the current
        // elements: space_realloc() strands a copy of the buffer in the arena
        // at every growth step (e.g. while a track is queued for a joining
        // client), and those copies are only released by freeing the space.
        space_free_space(&client->send_msg_buffer_space);

        client->send_msg_buffer.elements = NULL;
        client->send_msg_buffer.capacity = 0;
    }
    return n;
}

/**
 * @brief The function encapsulates the reading and writing communication of
 * the given client.
 *
 * @param client The client where the message stored in the send_msg_buffer in
 * @return True if the handling (reading or writing data) of the clients has
 * succeeded, otherwise false.
 */
bool tkbc_server_handle_client(Client *client) {
    if (!client) {
        return false;
    }
    struct pollfd *pollfd = tkbc_get_pollfd_by_fd(client->socket_id);
    if (!pollfd) {
        return false;
    }
    int result;
    switch (pollfd->events) {
    case POLLRDNORM:
        result = tkbc_sockets_read(client);
        // Switch to the next write state.
        pollfd->events = POLLWRNORM;
        return result;
    case POLLWRNORM:
        if (client->send_msg_buffer.count <= 0) {
            pollfd->events = POLLRDNORM;
            return true;
        }

        result = tkbc_socket_write(client);

        if (result == -1) {
            return false;
        }

        // A non-blocking write can hand fewer bytes to the kernel than
        // requested. Stay in the write state until the entire send buffer has
        // been flushed, otherwise the remainder is stranded until the client
        // sends again (which receivers never do).
        if (client->send_msg_buffer.count - client->send_msg_buffer.i > 0) {
            pollfd->events = POLLWRNORM;
        } else {
            pollfd->events = POLLRDNORM;
        }
        return true;
    default: assert(0 && "UNKNOWN EVENT"); return false;
    }
}

/**
 * @brief The function handles new incoming connections and checks for the
 * data on the sockets after an updates was detected.
 */
void tkbc_socket_handling(void) {
    for (ssize_t idx = 0; idx < (ssize_t) fds.count; ++idx) {
        if (fds.elements[idx].revents == 0) {
            continue;
        }

        if (tkbc_is_server_socket((int) fds.elements[idx].fd)) {
            // This can cause realloc so it is important to iterate the fds by
            // index.
            tkbc_server_accept((int) fds.elements[idx].fd);
        } else {
            int fd = fds.elements[idx].fd;
            Client *client = tkbc_get_client_by_fd(fd);
            if (client == NULL) {
                //
                // We lost a client reference somewhere! This is a bug in the server.
                //

                // Try to remove a kite that has no corresponding client anymore, if
                // it can be found.
                bool orphan;
                Kite_State *s = tkbc_check_for_orphan_kite_states(&orphan);
                if (orphan) {
                    tkbc_remove_unordered_kite_from_list(&env->kite_array, s->kite_id);
                }
                tkbc_remove_fd_unorderd(fd);
                tkbc_close(fd);
                continue;
            }
            bool result = tkbc_server_handle_client(client);
            if (!result) {
                tkbc_server_shutdown_client(*client, false);
                idx--;
                continue;
            }
        }
    }
}

/**
 * @brief The function constructs and sends the message CLIENTKITES to all
 * registered kites.
 *
 * @param overwrite_is_active Via this flag the you can overwrite the check
 * is_active and so all kites get treated as active.
 */
void tkbc_message_clientkites_write_to_all_send_msg_buffers(bool overwrite_is_active) {
    // Without any client that has passed the handshake, nobody receives the
    // snapshot. Skip building it so is_texture_new flags are not cleared for
    // textures no client has received yet.
    size_t recipients = 0;
    for (size_t i = 0; i < clients.count; ++i) {
        if (clients.elements[i].handshake_passed) {
            recipients++;
        }
    }
    if (recipients == 0) {
        return;
    }

    tkbc_message_clientkites(&t_message, space_get_tspace(), overwrite_is_active);

    size_t slot = overwrite_is_active ? 1 : 0;
    Message *cache = &last_clientkites_broadcast[slot];
    if (last_clientkites_broadcast_valid[slot] && cache->count == t_message.count && t_message.count > 0 &&
        memcmp(cache->elements, t_message.elements, t_message.count) == 0) {
        // Identical to the last broadcast and no other kite message was sent in
        // between: clients already hold this exact state.
        tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
        return;
    }

    // Broadcast directly (bypassing tkbc_write_to_all_send_msg_buffers so the
    // unchanged-check cache is not invalidated by its own CLIENTKITES frame).
    for (size_t i = 0; i < clients.count; ++i) {
        Client *client = &clients.elements[i];
        if (!client->handshake_passed) {
            continue;
        }
        tkbc_write_clientkites_to_client_buffer(client, t_message, overwrite_is_active);
    }

    if (t_message.count > 0) {
        char *copy = (char *) realloc(cache->elements, t_message.count);
        if (copy != NULL) {
            memcpy(copy, t_message.elements, t_message.count);
            cache->elements = copy;
            cache->count = t_message.count;
            cache->capacity = t_message.count;
            last_clientkites_broadcast_valid[slot] = true;
        } else {
            last_clientkites_broadcast_valid[slot] = false;
        }
    } else {
        last_clientkites_broadcast_valid[slot] = false;
    }

    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief Writes a script meta data message into the given message buffer.
 * Describes one execution: its current timeline position/play state and
 * whether it is executing (false announces the removal of its timeline).
 *
 * @param message The message buffer that receives the message.
 * @param script_id The id of the script.
 * @param script_count The number of timeline blocks of the script.
 * @param frames_index The index of the frames block described by the message.
 * @param script_finished Whether script playback is currently paused/finished.
 * @param script_elapsed Script seconds at frames_index (times_valid only).
 * @param script_duration Total script seconds (times_valid only).
 * @param times_valid Whether the elapsed/duration fields are meaningful.
 * @param executing Whether the script is executing after this message.
 */
void tkbc_message_script_meta_data(Message *message, UUID script_id, size_t script_count, size_t frames_index,
                                   bool script_finished, float script_elapsed, float script_duration, bool times_valid,
                                   bool executing) {
    size_t off = tkbc_message_write_begin(message, space_get_tspace(), MESSAGE_SCRIPT_META_DATA);
    tkbc_message_write_uuid(message, space_get_tspace(), script_id);
    tkbc_message_write_u64(message, space_get_tspace(), (uint64_t) script_count);
    tkbc_message_write_u64(message, space_get_tspace(), (uint64_t) frames_index);
    tkbc_message_write_bool(message, space_get_tspace(), script_finished);
    // Optional trailing fields for newer clients, like script_finished above:
    // older clients stop reading after the bool and are unaffected.
    if (times_valid) {
        tkbc_message_write_f32(message, space_get_tspace(), script_elapsed);
        tkbc_message_write_f32(message, space_get_tspace(), script_duration);
    }
    tkbc_message_write_bool(message, space_get_tspace(), executing);
    tkbc_message_write_end(message, off);
}

/**
 * @brief Fills the meta data values of one server-side execution. The
 * timestamps are derived from the executing script's frame durations on
 * this side, so clients only have to display them.
 */
static void tkbc_message_script_meta_data_for_execution_values(Script_Execution *execution, size_t *script_count,
                                                               size_t *frames_index, bool *script_finished,
                                                               float *script_elapsed, float *script_duration,
                                                               bool *times_valid) {
    *script_count = execution ? execution->frames_count : 0;
    *frames_index = execution ? execution->frames_index : 0;
    *script_finished = execution ? execution->finished : true;
    *script_elapsed = 0.0f;
    *script_duration = 0.0f;
    *times_valid = false;
    if (!execution) {
        return;
    }
    Script *script = tkbc_find_script_by_id(env, execution->script_id);
    if (script && script->count > 0) {
        *script_count = script->count;
        tkbc_script_timeline_times(script, execution->frames_index, script_elapsed, script_duration);
        *times_valid = true;
    }
}

/**
 * @brief Sends script meta data to all connected clients. The timestamps
 * are derived from the legacy loaded script when it matches, like the
 * former single-script writer did (used for the nil clear broadcast).
 */
void tkbc_message_script_meta_data_write_to_all_send_msg_buffers(UUID script_id, size_t script_count,
                                                                 size_t frames_index, bool script_finished) {
    float script_elapsed = 0.0f;
    float script_duration = 0.0f;
    bool has_script_times = env->script != NULL && script_count > 0 && tkbc_uuid_equals(env->script->id, script_id);
    if (has_script_times) {
        tkbc_script_timeline_times(env->script, frames_index, &script_elapsed, &script_duration);
    }
    tkbc_message_script_meta_data(&t_message, script_id, script_count, frames_index, script_finished, script_elapsed,
                                  script_duration, has_script_times, !tkbc_uuid_is_nil(script_id));
    tkbc_write_to_all_send_msg_buffers(t_message);
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief Sends script meta data to a single client.
 */
void tkbc_message_script_meta_data_write_to_send_msg_buffer(Client *client, UUID script_id, size_t script_count,
                                                            size_t frames_index, bool script_finished) {
    float script_elapsed = 0.0f;
    float script_duration = 0.0f;
    bool has_script_times = env->script != NULL && script_count > 0 && tkbc_uuid_equals(env->script->id, script_id);
    if (has_script_times) {
        tkbc_script_timeline_times(env->script, frames_index, &script_elapsed, &script_duration);
    }
    tkbc_message_script_meta_data(&t_message, script_id, script_count, frames_index, script_finished, script_elapsed,
                                  script_duration, has_script_times, !tkbc_uuid_is_nil(script_id));
    tkbc_write_to_send_msg_buffer(client, t_message);
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief Sends the meta data of one executing script to all clients.
 *
 * @param execution The execution to announce.
 */
void tkbc_message_script_meta_data_write_to_all_send_msg_buffers_for_execution(Script_Execution *execution) {
    if (!execution) {
        return;
    }
    size_t script_count;
    size_t frames_index;
    bool script_finished;
    float script_elapsed;
    float script_duration;
    bool times_valid;
    tkbc_message_script_meta_data_for_execution_values(execution, &script_count, &frames_index, &script_finished,
                                                       &script_elapsed, &script_duration, &times_valid);
    tkbc_message_script_meta_data(&t_message, execution->script_id, script_count, frames_index, script_finished,
                                  script_elapsed, script_duration, times_valid, true);
    tkbc_write_to_all_send_msg_buffers(t_message);
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief Sends the meta data of one executing script to a single client.
 *
 * @param client The client that should receive it.
 * @param execution The execution to announce.
 */
void tkbc_message_script_meta_data_write_to_send_msg_buffer_for_execution(Client *client, Script_Execution *execution) {
    if (!execution) {
        return;
    }
    size_t script_count;
    size_t frames_index;
    bool script_finished;
    float script_elapsed;
    float script_duration;
    bool times_valid;
    tkbc_message_script_meta_data_for_execution_values(execution, &script_count, &frames_index, &script_finished,
                                                       &script_elapsed, &script_duration, &times_valid);
    tkbc_message_script_meta_data(&t_message, execution->script_id, script_count, frames_index, script_finished,
                                  script_elapsed, script_duration, times_valid, true);
    tkbc_write_to_send_msg_buffer(client, t_message);
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief Announces to all clients that one script stopped executing, so
 * they remove just its timeline (the other executions stay).
 *
 * @param script_id The script that stopped.
 */
void tkbc_message_script_meta_data_write_to_all_send_msg_buffers_for_removed(UUID script_id) {
    tkbc_message_script_meta_data(&t_message, script_id, 0, 0, true, 0.0f, 0.0f, false, false);
    tkbc_write_to_all_send_msg_buffers(t_message);
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
}

/**
 * @brief The function constructs the message SINGLE_KITE_UPDATE that contains
 * a data serialization for one specified kite.
 *
 * @param client_id The client id that corresponds to the data that should be
 * appended.
 * @return True if the serialization has finished without errors, otherwise
 * false.
 */
bool tkbc_message_kite_value_write_to_all_send_msg_buffers_except(size_t client_id, size_t source_kite_id, int fd) {
    bool ok = true;
    size_t offset = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_SINGLE_KITE_UPDATE);
    if (!tkbc_message_append_clientkite(client_id, &t_message, space_get_tspace())) {
        check_return(false);
    }
    // The source id lets the receiving clients keep one ghost per remote client.
    tkbc_message_write_u64(&t_message, space_get_tspace(), source_kite_id);
    // More than one controller means the receiving clients must show this
    // update as a ghost instead of moving their locally controlled original.
    tkbc_message_write_u64(&t_message, space_get_tspace(), (uint64_t) tkbc_server_kite_controller_count(client_id));
    tkbc_message_write_end(&t_message, offset);
    tkbc_write_to_all_send_msg_buffers_except(t_message, fd);

check:
    tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
    return ok;
}

/**
 * @brief The function parses the messages out of the given
 * receive_message_queue data. A message is only handed to the handlers after
 * its whole frame (length header + payload) has arrived. If a message is
 * invalid the remaining frames of the buffer are dropped and the parser stops
 * there as recovery.
 *
 * @param client The client, that holds the received message to parse.
 * @return True if every message is parsed correctly from the data, false if
 * an parsing error has occurred.
 */
bool tkbc_received_message_handler(Client *client) {
    bool ok = true;
    Message *message = &client->recv_msg_buffer;
    if (message->count == 0) {
        return true;
    }

    size_t pos = 0;
    while (tkbc_is_message_complete(message, pos)) {
        Message reader = tkbc_message_reader(message, pos);
        uint8_t kind;
        if (!tkbc_message_read_u8(&reader, &kind)) {
            goto err;
        }

        if (kind != MESSAGE_HELLO && !client->handshake_passed) {
            goto err;
        }

        static_assert(MESSAGE_COUNT == 33, "NEW MESSAGE_COUNT WAS INTRODUCED");
        switch (kind) {
        case MESSAGE_HELLO: {
            if (!tkbc_messages_hello_verification(&reader, "Hello server from client!" PROTOCOL_VERSION)) {
                goto err;
            }

            size_t offset = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                                     MESSAGE_HELLO_PASSED);
            tkbc_message_write_end(&client->send_msg_buffer, offset);
            client->handshake_passed = true;

            // Moved out of tkbc_client_prolog to protect against dos attacks that just connect to the right IP and
            // PORT and create there own kites without having passed the handshake.
            {
                Kite_State kite_state = tkbc_init_kite();
                kite_state.kite_id = client->kite_id;
                kite_state.is_active = true;
                float r = (float) rand() / (float) RAND_MAX;
                kite_state.kite->body_color = ColorFromHSV(r * 360, 0.6, (r + 3) / 4);
                // A joining client stays hidden while the server executes at least one
                // script (playing or paused); otherwise it joins the free-fly view like
                // everyone else. Only the kites of the executing scripts are displayed.
                if (tkbc_has_active_script_execution(env)) {
                    kite_state.is_active = false;
                }
                tkbc_kite_array_append(&env->kite_array, kite_state);
            }

            // Send every kite design this side knows before anything that can
            // reference one. The scripts and the kites below point at their
            // designs by uuid, so the client resolves them right away instead of
            // having to fall back to KITE_COLORIZER and request them one by one.
            tkbc_message_kite_designs_write_to_send_msg_buffer(client);

            // Send all the scripts to the client
            tkbc_message_script(client, true);
            // The joining client has to learn every executing script (and
            // its timeline), otherwise it stays in free-fly mode and its
            // kite would become visible again through its own
            // SINGLE_KITE_UPDATEs. Send before CLIENTKITES so the client
            // blanks its view first and then fills it with the
            // executions-only snapshot.
            for (size_t i = 0; i < env->script_executions.count; ++i) {
                tkbc_message_script_meta_data_write_to_send_msg_buffer_for_execution(
                    client, &env->script_executions.elements[i]);
            }
            if (env->script_executions.count == 0 && env->script != NULL && env->frames != NULL) {
                tkbc_message_script_meta_data_write_to_send_msg_buffer(client, env->script->id, env->script->count,
                                                                       env->frames->frames_index, env->script_finished);
            }
            // Sync every loaded track to the joining client.
            for (size_t i = 0; i < env->music_tracks.count; ++i) {
                Music_Track *track = &env->music_tracks.elements[i];
                if (!track->data || track->data_size == 0) continue;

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

                // Also sync playback state/position. If the track is playing,
                // compensate for time elapsed since the last position update.
                float sync_pos = track->position;
                if (track->is_playing && track->server_time > 0) {
                    double now = tkbc_get_time();
                    double elapsed = now - track->server_time;
                    if (elapsed > 0) sync_pos += (float) elapsed;
                }
                if (sync_pos < 0) sync_pos = 0;
                uint8_t k = track->is_playing ? MESSAGE_MUSIC_PLAY : MESSAGE_MUSIC_PAUSE;
                off = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, k);
                tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, track->id);
                tkbc_message_write_f32(&client->send_msg_buffer, &client->send_msg_buffer_space, sync_pos);
                tkbc_message_write_end(&client->send_msg_buffer, off);

                off = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                               MESSAGE_MUSIC_VOLUME);
                tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, track->id);
                tkbc_message_write_f32(&client->send_msg_buffer, &client->send_msg_buffer_space, track->volume);
                tkbc_message_write_end(&client->send_msg_buffer, off);

                off = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                               MESSAGE_MUSIC_TIMELINE_VISIBLE);
                tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, track->id);
                tkbc_message_write_bool(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                        track->timeline_visible);
                tkbc_message_write_end(&client->send_msg_buffer, off);
            }
            tkbc_message_kiteadd_write_to_all_send_msg_buffers(client->kite_id);
            tkbc_message_clientkites_write_to_send_msg_buffer(client, true);
            // The kite values above carry no start-position selection, so
            // tell the joining client the authoritative order/selection too.
            tkbc_server_send_kite_array_order_to_client(client);

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "HELLO\n");
        } break;
        case MESSAGE_SEND_TEXTURE: {
            if (!tkbc_messages_send_texture(&reader)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SEND_TEXTURE\n");
        } break;
        case MESSAGE_GET_TEXTURE: {
            if (!tkbc_messages_get_texture(&reader, client)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "GET_TEXTURE\n");
        } break;
        case MESSAGE_GET_TEXTURE_ID: {
            if (!tkbc_messages_get_texture_id(&reader, client)) {
                goto err;
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "GET_TEXTURE_ID\n");
        } break;
        case MESSAGE_SINGLE_KITE_UPDATE: {
            size_t kite_id;
            UUID texture_id;
            UUID inline_texture_id;
            UUID wire_owner_script_id;
            int texture_width, texture_height, texture_format, texture_data_size = 0;
            Space *data_space = space_get_tspace();
            unsigned char *texture_data = NULL;
            float x, y, angle;
            Color color;
            bool is_reversed, is_active, is_script_kite, is_dual_line;

            if (!tkbc_parse_message_kite_value(&reader, &kite_id, &x, &y, &angle, &color, &texture_id, &texture_width,
                                               &texture_height, &texture_format, data_space, &texture_data,
                                               &texture_data_size, &inline_texture_id, &is_reversed, &is_active,
                                               &is_script_kite, &is_dual_line, &wire_owner_script_id)) {

                space_reset_tspace();
                goto err;
            }
            (void) wire_owner_script_id;

            // The clients send their own kite id, but only the authenticated id
            // of the connection is trusted for the ghost separation.
            uint64_t claimed_source_kite_id = 0;
            if (!tkbc_message_read_u64(&reader, &claimed_source_kite_id)) {
                space_reset_tspace();
                goto err;
            }

            Kite_State *state = tkbc_get_kite_state_by_id(env, kite_id);
            if (state == NULL) {
                // A script deletion removes its kites on the server while
                // other clients can still have updates for them in flight.
                // Those updates are stale, not a protocol error: ignoring them
                // keeps the lagging client connected until it processes the
                // SCRIPT_DELETE/SCRIPT_META_DATA broadcasts.
                space_reset_tspace();
                tkbc_fprintf(stderr, "WARNING", "SINGLE_KITE_UPDATE: unknown kite id %zu, ignoring stale update.\n",
                             kite_id);
                break;
            }
            // A "Live Script" kite belongs to exactly one client connection
            // and may only be moved by that client.
            if (tkbc_is_client_live_script_kite(env, state) &&
                !tkbc_client_live_kite_belongs_to_client(env, state, (size_t) client->kite_id)) {
                space_reset_tspace();
                tkbc_fprintf(stderr, "WARNING", "SINGLE_KITE_UPDATE: kite %zu belongs to another client, ignoring.\n",
                             kite_id);
                break;
            }
            if (tkbc_uuid_is_nil(texture_id)) {
                // Store the image under the uuid the client assigned to it, so
                // the server and the other clients recognize the very same
                // design instead of adding a second entry for it.
                texture_id = tkbc_append_kite_image_and_kite_texture_with_id(
                    texture_data, texture_data_size, texture_width, texture_height, texture_format, inline_texture_id,
                    is_dual_line);
                tkbc_set_kite_texture_id(state->kite, texture_id);
                space_reset_tspace();
            }

            // TEXTURE lager and Unknown

            Asset *found = tkbc_find_asset_from_id(texture_id);
            if (!found) {
                size_t texture_offset = tkbc_message_write_begin(&client->send_msg_buffer,
                                                                 &client->send_msg_buffer_space, MESSAGE_GET_TEXTURE);
                tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, texture_id);
                tkbc_message_write_end(&client->send_msg_buffer, texture_offset);
                texture_id = tkbc_get_colorizer_asset(is_dual_line)->id;
                tkbc_set_kite_texture_id(state->kite, texture_id);
            }

            // Only kites of the currently active view may be made visible by
            // an update: while a script is loaded that means script kites,
            // after NO SCRIPT it means the free-fly kites. A client that has
            // not processed the unload yet keeps sending updates for kites of
            // the old script. Without the reverse guard those updates would
            // reactivate the old script kites on the server and, through the
            // rebroadcast, on every other client as well.
            if (tkbc_has_active_script_execution(env) != state->is_script_kite) {
                is_active = false;
            }
            // Pass the real source id through to the ownership check. With
            // multiple controllers a client can keep sending updates after the
            // server switched scripts (it has not processed the deselection
            // yet). Those updates must not revive kites owned by the previous
            // script: the next CLIENTKITES snapshot would otherwise make them
            // visible on every client again.
            // The controller count is only meaningful on clients, where it
            // decides whether a remote edit becomes a ghost. Passing zero keeps
            // the server from creating client-side ghost states while still
            // applying the ownership check above.
            // The wire owner is deliberately not passed on: the server
            // generated these kites itself, so their recorded owner (and
            // the local membership fallback) is authoritative here.
            tkbc_assign_values_to_kitestate_from_source(state, x, y, angle, color, texture_id, is_reversed, is_active,
                                                        is_script_kite, (ssize_t) claimed_source_kite_id, 0,
                                                        tkbc_uuid_nil());

            if (!tkbc_message_kite_value_write_to_all_send_msg_buffers_except(kite_id, (size_t) client->kite_id,
                                                                              client->socket_id)) {
                goto err;  // Disconnect the client.
            }

            state->kite->is_texture_new = false;

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SINGLE_KITE_UPDATE\n");
        } break;
        case MESSAGE_KITE_SELECTION: {
            uint64_t kite_id;
            bool selected;
            if (!tkbc_message_read_u64(&reader, &kite_id) || !tkbc_message_read_bool(&reader, &selected)) {
                goto err;
            }

            Kite_State *state = tkbc_get_kite_state_by_id(env, (size_t) kite_id);
            if (state == NULL) {
                // The kite might just have been removed by a script change.
                // There is nothing to track, so the message is ignored.
                tkbc_fprintf(stderr, "WARNING", "KITE_SELECTION: unknown kite id: %llu\n",
                             (unsigned long long) kite_id);
                break;
            }

            // A "Live Script" kite belongs to exactly one client connection;
            // other clients must not select/control it.
            if (tkbc_is_client_live_script_kite(env, state) &&
                !tkbc_client_live_kite_belongs_to_client(env, state, (size_t) client->kite_id)) {
                break;
            }

            if (selected) {
                tkbc_server_client_add_kite_selection(client, (size_t) kite_id);
            } else {
                tkbc_server_client_remove_kite_selection(client, (size_t) kite_id);
            }

            tkbc_server_broadcast_kite_selection((size_t) kite_id, (int64_t) client->kite_id, selected,
                                                 tkbc_server_kite_controller_count((size_t) kite_id), -1);

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "KITE_SELECTION\n");
        } break;
        case MESSAGE_ADMIN_KITE_DELETION: {
            uint64_t kite_id;
            bool is_ghost_kite;

            if (!tkbc_message_read_u64(&reader, &kite_id)) {
                goto err;
            }
            if (!tkbc_message_read_bool(&reader, &is_ghost_kite)) {
                goto err;
            }
            if (tkbc_admin_should_remove_client_kite_by_click_force(env, kite_id, is_ghost_kite)) {
                if (!is_ghost_kite) {
                    if (kite_id == (uint64_t) client->kite_id) {
                        goto err;
                    } else {
                        Client *c = tkbc_get_client_by_kite_id(kite_id);
                        if (c) {
                            // Defer shutdown: this handler runs while iterating
                            // clients, and shutdown mutates the clients array.
                            tkbc_server_defer_client_shutdown(c->socket_id);
                        }
                    }
                }
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "ADMIN: KITE_DELETION\n");
        } break;
        case MESSAGE_KITE_ARRAY_ORDER: {
            if (!tkbc_message_read_and_apply_kite_array_order(&reader, &env->kite_array)) {
                goto err;
            }
            // The server array is authoritative from here on: broadcast its
            // order (not the client's payload) so every client converges on
            // the same order and the same start-position selections.
            tkbc_server_broadcast_kite_array_order();

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "KITE_ARRAY_ORDER\n");
        } break;
        case MESSAGE_KITES_POSITIONS_RESET: {
            // All parsing is already done above.
            tkbc_kite_array_start_position(env, &env->kite_array, env->window_width, env->window_height, true);

            // A hard reset is a full snapshot, not a delta. Send every known
            // kite (including inactive ones) so the client also clears stale
            // active flags for kites that are no longer part of the script.
            // Sending only active kites leaves those stale kites visible.
            tkbc_message_clientkites_write_to_all_send_msg_buffers(true);

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "KITES_POSITIONS_RESET\n");
        } break;
        case MESSAGE_SCRIPT: {
            bool script_alleady_there_parsing_skip = false;
            if (!tkbc_messages_script(env, &reader, client, &script_alleady_there_parsing_skip)) {
                if (!script_alleady_there_parsing_skip) {
                    goto err;
                }
                // The script is already known on this side, so the rest of the
                // frame was fast forwarded and never has to be read.
            }
        } break;
        case MESSAGE_SCRIPT_AMOUNT: {
            if (!tkbc_messages_script_amount(client, &reader)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SCRIPT_AMOUNT\n");
        } break;
        case MESSAGE_SCRIPT_PARSED: {
            // This is irrelevant on the server side.
            env->scripts_parsed = true;
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SCRIPT_PARSED\n");
        } break;
        case MESSAGE_SCRIPT_TOGGLE: {
            // The script associated kites don't have to be toggled in visibility,
            // because you want to be able to pause the script. An empty
            // payload toggles every execution together; a uuid toggles just
            // that one.
            UUID toggle_script_id = tkbc_uuid_nil();
            bool toggle_one = false;
            if (reader.i < reader.count) {
                if (!tkbc_message_read_uuid(&reader, &toggle_script_id)) {
                    goto err;
                }
                toggle_one = !tkbc_uuid_is_nil(toggle_script_id);
            }

            if (toggle_one) {
                tkbc_toggle_script_execution_by_id(env, toggle_script_id);
            } else {
                tkbc_toggle_all_script_executions(env);
            }

            // Broadcast so all clients (including sender) update local UI state.
            {
                if (toggle_one) {
                    tkbc_message_append_script_toggle_for(&t_message, space_get_tspace(), toggle_script_id);
                } else {
                    tkbc_message_append_script_toggle(&t_message, space_get_tspace());
                }
                tkbc_write_to_all_send_msg_buffers(t_message);
                tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
            }
            // Also broadcast the authoritative play/pause state per execution.
            if (toggle_one) {
                Script_Execution *execution = tkbc_find_script_execution(env, toggle_script_id);
                if (execution) {
                    tkbc_message_script_meta_data_write_to_all_send_msg_buffers_for_execution(execution);
                }
            } else {
                for (size_t i = 0; i < env->script_executions.count; ++i) {
                    tkbc_message_script_meta_data_write_to_all_send_msg_buffers_for_execution(
                        &env->script_executions.elements[i]);
                }
                if (env->script_executions.count == 0 && env->script && env->frames) {
                    tkbc_message_script_meta_data_write_to_all_send_msg_buffers(
                        env->script->id, env->script->count, env->frames->frames_index, env->script_finished);
                }
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SCRIPT_TOGGLE\n");
        } break;
        case MESSAGE_SCRIPT_NEXT: {
            if (!tkbc_messages_script_next(&reader)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SCRIPT_NEXT\n");
        } break;
        case MESSAGE_SCRIPT_SCRUB: {
            if (!tkbc_messages_script_scrub(&reader)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SCRIPT_SCRUB\n");
        } break;
        case MESSAGE_SCRIPT_DELETE: {
            if (!tkbc_messages_script_delete(env, &reader, client)) {
                goto err;
            }
        } break;
        case MESSAGE_MUSIC_LOAD: {
            UUID track_id;
            if (!tkbc_message_read_uuid(&reader, &track_id)) goto err;
            char *name = NULL;
            size_t name_len = 0;
            if (!tkbc_message_read_c_string(&reader, space_get_tspace(), &name, &name_len)) {
                space_reset_tspace();
                goto err;
            }
            uint64_t data_size = 0;
            if (!tkbc_message_read_u64(&reader, &data_size) || data_size == 0 ||
                data_size > (64ULL * 1024ULL * 1024ULL)) {
                space_reset_tspace();
                goto err;
            }
            // Receive the bytes straight into the replacement track's own
            // space: one exact-size planet holds the audio and (after the
            // upsert below) the name. The previous server copy stays intact
            // until the new bytes have been read completely.
            Space fresh_space = {0};
            size_t stored_name_len = name ? name_len + 1 : strlen("music.mp3") + 1;
            size_t planet_size = space_align(8, (size_t) data_size) + space_align(8, stored_name_len);
            if (!space_init_capacity(&fresh_space, planet_size)) {
                space_reset_tspace();
                goto err;
            }
            unsigned char *data = (unsigned char *) space_malloc(&fresh_space, (size_t) data_size);
            if (!data || !tkbc_message_read_bytes(&reader, data, (size_t) data_size)) {
                space_free_space(&fresh_space);
                space_reset_tspace();
                goto err;
            }

            // Store the authoritative copy on the server. A second load with
            // the same id replaces the previous bytes and resets its state;
            // the upsert frees the old per-track space and the fresh space
            // installed here releases everything in one call on removal.
            Music_Track *track = tkbc_server_music_track_upsert(env, track_id);
            track->space = fresh_space;
            track->data = data;
            track->data_size = (size_t) data_size;
            track->file_name = space_strdup(&track->space, name ? name : "music.mp3");
            track->position = 0;
            track->is_playing = false;
            // No authoritative position until a real play/pause/seek arrives.
            // Prevents sync replies from resetting clients to start.
            track->server_time = 0;

            // Broadcast to all other clients.
            size_t off = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_MUSIC_LOAD);
            tkbc_message_write_uuid(&t_message, space_get_tspace(), track->id);
            tkbc_message_write_c_string(&t_message, space_get_tspace(),
                                        track->file_name ? track->file_name : "music.mp3");
            tkbc_message_write_u64(&t_message, space_get_tspace(), (uint64_t) track->data_size);
            tkbc_message_write_bytes(&t_message, space_get_tspace(), track->data, track->data_size);
            tkbc_message_write_end(&t_message, off);
            tkbc_write_to_all_send_msg_buffers_except(t_message, client->socket_id);
            tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);

            // A re-upload resets the authoritative volume. Tell every client
            // (including the uploader) so the per-track slider stays in sync.
            off = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_MUSIC_VOLUME);
            tkbc_message_write_uuid(&t_message, space_get_tspace(), track->id);
            tkbc_message_write_f32(&t_message, space_get_tspace(), track->volume);
            tkbc_message_write_end(&t_message, off);
            tkbc_write_to_all_send_msg_buffers(t_message);
            tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
            // Free the tspace instead of just resetting it: the broadcast
            // staging buffer copied the whole track (and stranded growth
            // copies in the arena), which a reset would keep allocated for
            // the lifetime of the server process.
            space_free_tspace();
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_LOAD\n");
        } break;
        case MESSAGE_MUSIC_PLAY: {
            UUID track_id;
            float pos = 0;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_f32(&reader, &pos)) goto err;
            Music_Track *track = tkbc_server_music_track_find(env, track_id);
            if (track) {
                track->position = pos;
                track->is_playing = true;
                track->server_time = tkbc_get_time();
                size_t off = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_MUSIC_PLAY);
                tkbc_message_write_uuid(&t_message, space_get_tspace(), track->id);
                tkbc_message_write_f32(&t_message, space_get_tspace(), pos);
                tkbc_message_write_end(&t_message, off);
                tkbc_write_to_all_send_msg_buffers_except(t_message, client->socket_id);
                tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_PLAY\n");
        } break;
        case MESSAGE_MUSIC_PAUSE: {
            UUID track_id;
            float pos = 0;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_f32(&reader, &pos)) goto err;
            Music_Track *track = tkbc_server_music_track_find(env, track_id);
            if (track) {
                track->position = pos;
                track->is_playing = false;
                track->server_time = tkbc_get_time();
                size_t off = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_MUSIC_PAUSE);
                tkbc_message_write_uuid(&t_message, space_get_tspace(), track->id);
                tkbc_message_write_f32(&t_message, space_get_tspace(), pos);
                tkbc_message_write_end(&t_message, off);
                tkbc_write_to_all_send_msg_buffers_except(t_message, client->socket_id);
                tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_PAUSE\n");
        } break;
        case MESSAGE_MUSIC_SEEK: {
            UUID track_id;
            float pos = 0;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_f32(&reader, &pos)) goto err;
            Music_Track *track = tkbc_server_music_track_find(env, track_id);
            if (track) {
                track->position = pos;
                track->server_time = tkbc_get_time();
                size_t off = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_MUSIC_SEEK);
                tkbc_message_write_uuid(&t_message, space_get_tspace(), track->id);
                tkbc_message_write_f32(&t_message, space_get_tspace(), pos);
                tkbc_message_write_end(&t_message, off);
                tkbc_write_to_all_send_msg_buffers_except(t_message, client->socket_id);
                tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_SEEK\n");
        } break;
        case MESSAGE_MUSIC_VOLUME: {
            UUID track_id;
            float volume = 1.0f;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_f32(&reader, &volume)) goto err;
            if (volume < 0.0f) volume = 0.0f;
            if (volume > 1.0f) volume = 1.0f;
            Music_Track *track = tkbc_server_music_track_find(env, track_id);
            if (track) {
                track->volume = volume;
                size_t off = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_MUSIC_VOLUME);
                tkbc_message_write_uuid(&t_message, space_get_tspace(), track->id);
                tkbc_message_write_f32(&t_message, space_get_tspace(), volume);
                tkbc_message_write_end(&t_message, off);
                tkbc_write_to_all_send_msg_buffers_except(t_message, client->socket_id);
                tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_VOLUME\n");
        } break;
        case MESSAGE_MUSIC_SYNC_REQUEST: {
            UUID track_id;
            uint64_t token = 0;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_u64(&reader, &token)) goto err;
            // Reply with the current authoritative state/position of the
            // addressed track (no broadcast). The id and token are echoed so
            // the client can match the reply to its request.
            Music_Track *track = tkbc_server_music_track_find(env, track_id);
            if (track && track->data && track->data_size > 0 && track->server_time > 0) {
                float sync_pos = track->position;
                if (track->is_playing) {
                    double now = tkbc_get_time();
                    double elapsed = now - track->server_time;
                    if (elapsed > 0) sync_pos += (float) elapsed;
                }
                if (sync_pos < 0) sync_pos = 0;
                size_t off = tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space,
                                                      MESSAGE_MUSIC_SYNC_STATE);
                tkbc_message_write_uuid(&client->send_msg_buffer, &client->send_msg_buffer_space, track->id);
                tkbc_message_write_u64(&client->send_msg_buffer, &client->send_msg_buffer_space, token);
                tkbc_message_write_f32(&client->send_msg_buffer, &client->send_msg_buffer_space, sync_pos);
                tkbc_message_write_bool(&client->send_msg_buffer, &client->send_msg_buffer_space, track->is_playing);
                tkbc_message_write_end(&client->send_msg_buffer, off);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_SYNC_REQUEST\n");
        } break;
        case MESSAGE_MUSIC_DELETE: {
            // The addressed track was removed manually or could not be loaded.
            // Forget the authoritative copy and tell every other client.
            UUID track_id;
            if (!tkbc_message_read_uuid(&reader, &track_id)) goto err;
            tkbc_server_music_track_remove(env, track_id);

            size_t off = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_MUSIC_DELETE);
            tkbc_message_write_uuid(&t_message, space_get_tspace(), track_id);
            tkbc_message_write_end(&t_message, off);
            tkbc_write_to_all_send_msg_buffers_except(t_message, client->socket_id);
            tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_DELETE\n");
        } break;
        case MESSAGE_MUSIC_TIMELINE_VISIBLE: {
            UUID track_id;
            bool timeline_visible = false;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_bool(&reader, &timeline_visible)) {
                goto err;
            }
            Music_Track *track = tkbc_server_music_track_find(env, track_id);
            if (track) {
                // Directly, like the volume case above: the server binary
                // does not link tkbc-sound-handler.c.
                track->timeline_visible = timeline_visible;
                size_t off = tkbc_message_write_begin(&t_message, space_get_tspace(), MESSAGE_MUSIC_TIMELINE_VISIBLE);
                tkbc_message_write_uuid(&t_message, space_get_tspace(), track->id);
                tkbc_message_write_bool(&t_message, space_get_tspace(), timeline_visible);
                tkbc_message_write_end(&t_message, off);
                tkbc_write_to_all_send_msg_buffers_except(t_message, client->socket_id);
                tkbc_reset_space_and_null_message(space_get_tspace(), &t_message);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_TIMELINE_VISIBLE\n");
        } break;
        default: tkbc_fprintf(stderr, "ERROR", "Unknown KIND: %d\n", kind); goto err;
        }

        pos += tkbc_get_complete_singe_message_size(message, pos);
        continue;

    err:
        ok = false;
        break;
    }

    // Drop everything that has been handled and keep an incomplete frame that
    // might get completed with the next recv().
    tkbc_compact_message(message, pos);

    // Release a drained oversized receive buffer right away instead of
    // waiting for the next read: an idle client that uploaded a large track
    // would otherwise keep the buffer (plus every copy stranded in its space
    // while it grew) allocated for as long as it stays connected.
    if (ok && message->count == 0 && message->capacity > MAX_BUFFER_CAPACITY) {
        tkbc_fprintf(stderr, "INFO", "freed recv_buffer space: old capacity: %zu\n", message->capacity);
        space_free_space(&client->recv_msg_buffer_space);
        message->elements = NULL;
        message->capacity = 0;
    }

    return ok;
}

/**
 * @brief The function is the handler for the registered termination signals
 * and terminates the program immediately on a signal.
 *
 * @param signal The signal number that was received.
 */
void signalhandler(int signal) {
    (void) signal;
    abort();
}

/**
 * @brief The entry point sets up the event loop checks for socket connections
 * and computes different positions up on the messages.
 *
 * @param argc The commandline argument count.
 * @param argv The arguments form the commandline.
 * @return The exit code of program that is always 0 or the execution is kill
 * before with code 1.
 */
int main(int argc, char *argv[]) {
#ifndef _WIN32
    struct sigaction sig_action = {0};
    sig_action.sa_handler = SIG_IGN;
    sigaction(SIGPIPE, &sig_action, NULL);

    signal(SIGABRT, signalhandler);
    signal(SIGINT, signalhandler);
    signal(SIGTERM, signalhandler);
#endif  // _WIN32
    tkbc_fprintf(stderr, "INFO", "%s\n", "The server has started.");

    char *program_name = tkbc_shift_args(&argc, &argv);
    uint16_t port = 8080;
    char host_buffer[256];
    const char *host = NULL;  // NULL means all available IPv4 and IPv6 interfaces.

    if (tkbc_server_commandline_check(argc, program_name)) {
        const char *first = tkbc_shift_args(&argc, &argv);
        if (argc > 0) {
            host = tkbc_host_without_brackets(first, host_buffer, sizeof(host_buffer));
            port = tkbc_port_parsing(tkbc_shift_args(&argc, &argv));
        } else if (tkbc_is_port_string(first)) {
            port = tkbc_port_parsing(first);
        } else {
            host = tkbc_host_without_brackets(first, host_buffer, sizeof(host_buffer));
        }
    }

    if (!tkbc_server_socket_creation(host, port, &server_sockets)) {
        return 1;
    }

    append_assets();
    srand(time(NULL));
    env = tkbc_init_env();
    if (!env) {
        return 1;
    }
    env->window_width = 1920;
    env->window_height = 1080;

    // Every address family gets its own listening socket in the poll set.
    for (size_t i = 0; i < server_sockets.count; ++i) {
        struct pollfd server_fd = {
            .fd = server_sockets.elements[i],
            .events = POLLRDNORM,
            .revents = 0,
        };
        tkbc_dap(&fds, server_fd);
    }

    for (;;) {
        //
        // Set the TARGET_DT to 0 is to fast for the clients the amount of CLIENTKITES messages is allot so even
        // though it is correct it is not needed to get a smooth enough execution.
        //
        // The client will batch all the incoming CLIENTKITES messages but the amount is to hight so just setting it
        // to TARGET_DT is sufficient. The execution know is as fast as in an offline client.
        //
        // Marvin Frohwitter 02.11.2026
        tkbc_make_frame_time(TARGET_DT);

        if (clients.count > SERVER_CONNETCTIONS) {
            tkbc_fprintf(stderr, "INFO", "There are more concurrent connections than allowed!\n");
            break;
        }

        int timeout = -1;  // Infinite
        if (tkbc_any_script_execution_playing(env)) {
            timeout = 0;
        }
        int poll_err = tkbc_poll(timeout);
        if (poll_err == -1) {
            break;
        }

        if (poll_err > 0) {
            tkbc_socket_handling();

            //
            // The second call of socket handling is related to the fact that the
            // base execution can set a POLLWRNORM for clients so a send call has to
            // be called and then poll can wait for reading events.
            //
            // Do not skip the rest of the loop when this second poll has no events:
            // tkbc_make_frame_time() has already consumed this iteration's time
            // slice, so skipping tkbc_base_execution() would throw that time away
            // and make scripts run slower than wall-clock time.
            {
                timeout = 0;  // immediately return
                int write_poll_err = tkbc_poll(timeout);
                if (write_poll_err == -1) {
                    break;
                }
                if (write_poll_err > 0 && tkbc_any_script_execution_playing(env)) {
                    tkbc_socket_handling();
                }
            }
        }

        // Handle messages
        for (size_t i = 0; i < clients.count;) {
            int cur_fd = clients.elements[i].socket_id;

            // Disconnect clients that never completed the handshake in time.
            if (!clients.elements[i].handshake_passed) {
                double now = tkbc_get_time();
                if (now - clients.elements[i].connected_time > HANDSHAKE_TIMEOUT_SECONDS) {
                    tkbc_fprintf(stderr, "INFO", "CLIENT: " CLIENT_FMT " handshake timeout, disconnecting.\n",
                                 CLIENT_ARG(clients.elements[i]));
                    tkbc_server_shutdown_client(clients.elements[i], false);
                    continue;  // swap-remove placed the next candidate at i
                }
            }

            if (!tkbc_received_message_handler(&clients.elements[i])) {
                Client *cur = tkbc_get_client_by_fd(cur_fd);
                if (cur) {
                    if (cur->recv_msg_buffer.count) {
                        // The buffer is binary, so only the amount of unparsed bytes
                        // is reported here.
                        tkbc_fprintf(stderr, "MESSAGE", "Parsing error, unparsed bytes: %zu\n",
                                     cur->recv_msg_buffer.count);
                    }
                    tkbc_server_shutdown_client(*cur, false);
                }
            }

            // A message handler may request other clients' shutdown (e.g. an
            // admin kite deletion). Doing it here keeps client iteration safe.
            for (size_t p = 0; p < pending_shutdown_client_fds_count; ++p) {
                Client *pending = tkbc_get_client_by_fd(pending_shutdown_client_fds[p]);
                if (pending) {
                    tkbc_server_shutdown_client(*pending, false);
                }
            }
            pending_shutdown_client_fds_count = 0;

            // If the current client was removed (parse error or deferred
            // shutdown), the swap-remove already placed the next candidate at i.
            ssize_t cur_index = -1;
            for (size_t j = 0; j < clients.count; ++j) {
                if (clients.elements[j].socket_id == cur_fd) {
                    cur_index = (ssize_t) j;
                    break;
                }
            }
            if (cur_index < 0) {
                continue;
            }
            i = (size_t) cur_index + 1;
        }

        tkbc_base_execution();
    }

    exit_handler();
    return 0;
}

/**
 * @brief The function wraps the poll/WSAPoll system call for monitoring
 * socket file descriptors for I/O events.
 *
 * @param timeout The timeout in milliseconds for the poll operation.
 * @return The number of file descriptors with events, 0 on timeout, or -1 on
 * error.
 */
int tkbc_poll(int timeout) {

#ifdef _WIN32
    int poll_err = WSAPoll(fds.elements, fds.count, timeout);
    if (poll_err == -1) {
        tkbc_fprintf(stderr, "ERROR", "The poll has failed:%d\n", WSAGetLastError());
    }
#else
    int poll_err = poll(fds.elements, fds.count, timeout);
    if (poll_err == -1) {
        tkbc_fprintf(stderr, "ERROR", "The poll has failed:%s\n", strerror(errno));
    }
#endif  // _WIN32

    return poll_err;
}

/**
 * @brief The function encapsulates the script handling and possible other
 * base execution of the server.
 *
 * @return True if the base execution and script handling succeeded, otherwise
 * false.
 */
bool tkbc_base_execution(void) {
    if (env->scripts.count <= 0) {
        return false;
    }

    // Advance every playing execution by this tick. Each execution whose
    // timeline index (or finished flag) changed announces its new meta
    // data; one CLIENTKITES snapshot then carries all executing kites.
    bool ticked_any = false;
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        Script_Execution *execution = &env->script_executions.elements[i];
        if (execution->finished) {
            continue;
        }
        ticked_any = true;
        if (tkbc_tick_script_execution(env, execution)) {
            tkbc_message_script_meta_data_write_to_all_send_msg_buffers_for_execution(execution);
            if (execution->finished) {
                // Natural end of this script: stay paused in script mode on
                // its final frame (video-like), like before. Termination is
                // explicit only via removing the execution. No FINISHED
                // broadcast, no visibility change; the other executions
                // keep playing.
                tkbc_fprintf(stderr, "INFO", "A script has finished successfully. Staying in script mode.\n");
            }
        }
    }

    if (ticked_any) {
        tkbc_sync_legacy_view_to_focused_execution(env);
        tkbc_message_clientkites_write_to_all_send_msg_buffers(false);
        return true;
    }

    // Legacy single loaded script without an execution entry.
    if (!tkbc_script_finished(env) && env->script != NULL && env->frames != NULL) {
        size_t bindex = env->frames->frames_index;
        tkbc_script_update_frames(env);

        if (env->frames->frames_index != bindex) {
            bindex = env->frames->frames_index;
            tkbc_message_script_meta_data_write_to_all_send_msg_buffers(env->script->id, env->script->count, bindex,
                                                                        env->script_finished);
        }

        tkbc_message_clientkites_write_to_all_send_msg_buffers(false);
        return true;
    }

    return false;
}

/**
 * @brief The function represents the closing handler of the server. It can be
 * called if the server should be shutdown.
 */
void exit_handler() {
    tkbc_fprintf(stderr, "INFO", "Closing...\n");

    while (clients.count > 0) {
        tkbc_server_shutdown_client(clients.elements[0], true);
    }

    for (size_t i = 0; i < server_sockets.count; ++i) {
        shutdown(server_sockets.elements[i], SHUT_RDWR);
        tkbc_close(server_sockets.elements[i]);
    }
    free(server_sockets.elements);
#ifdef _WIN32
    WSACleanup();
#endif  // _WIN32

    free(clients.elements);
    free(fds.elements);
    free(last_clientkites_broadcast[0].elements);
    free(last_clientkites_broadcast[1].elements);
    last_clientkites_broadcast[0].elements = NULL;
    last_clientkites_broadcast[1].elements = NULL;
    space_free_tspace();

    tkbc_destroy_env(env);
    tkbc_assets_destroy();
    space_free_space(&assets.space);
    exit(EXIT_SUCCESS);
}
