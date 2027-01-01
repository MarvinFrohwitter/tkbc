#define WINDOW_SCALE 120
#define SCREEN_WIDTH 16 * WINDOW_SCALE
#define SCREEN_HEIGHT 9 * WINDOW_SCALE
#define MAX_BUFFER_CAPACITY 1024 * 1024
#define BUFFER_CAPACITY 1024 * 1024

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

#include "tkbc-client.h"
#include "tkbc-network-common.h"

#include "messages/tkbc-messages.h"

#include "raylib.h"
#include "raymath.h"

#include "../choreographer/tkbc-asset-handler.h"
#include "../choreographer/tkbc-ffmpeg.h"
#include "../choreographer/tkbc-input-handler.h"
#include "../choreographer/tkbc-keymaps.h"
#include "../choreographer/tkbc-kite-recorder.h"
#include "../choreographer/tkbc-mic-recorder.h"
#include "../choreographer/tkbc-script-api.h"
#include "../choreographer/tkbc-script-handler.h"
#include "../choreographer/tkbc-sound-handler.h"
#include "../choreographer/tkbc-ui.h"
#include "../choreographer/tkbc.h"
#define PROFILER_IMPLEMENTATION
#include "../../external/profiler/profiler.h"
#undef PROFILER_IMPLEMENTATION
#include "../global/tkbc-popup.h"

#include "../../tkbc_scripts/first.c"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define _WINUSER_
#define _WINGDI_
#define _IMM_
#define _WINCON_
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#else

#include <netdb.h>
#include <sys/types.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <sys/socket.h>
#endif

#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

Assets assets = {0};
Env *env = {0};
Client client = {0};
Kite client_kite;

static Popup connection = {0};
static Popup loading = {0};
static Popup disconnect = {0};
bool offline_mode = false;
static bool received_hello = false;

static Space connection_input_space = {0};
static Text_Input connection_host_input = {
    .shadow_text = "localhost",
    .char_allowed = tkbc_is_domain_name_codepoint,
    .max_char = 255,
    .selection_start = SIZE_MAX,
    .is_active = true,
    .spacing = 4,
};
static Text_Input connection_port_input = {
    .shadow_text = "8080",
    .char_allowed = tkbc_is_port_number_codepoint,
    .max_char = 6,
    .selection_start = SIZE_MAX,
    .is_active = true,
    .spacing = 4,
};

/**
 * @brief The function prints the way the program should be called.
 *
 * @param program_name The name of the program that is currently executing.
 */
void tkbc_client_usage(const char *program_name) {
    tkbc_fprintf(stderr, "INFO", "Usage:\n");
    tkbc_fprintf(stderr, "INFO", "      %s [HOST] [PORT] \n", program_name);
    tkbc_fprintf(stderr, "INFO", " HOST  IPv4 address, IPv6 address or hostname (default localhost).\n");
    tkbc_fprintf(stderr, "INFO", " PORT  Server port (default 8080).\n");
}

/**
 * @brief The function checks if host and port is given to that program
 * execution.
 *
 * @param argc The command line argument count.
 * @param program_name The name of the program that is currently executing.
 * @return True if there are enough arguments, otherwise false.
 */
bool tkbc_client_commandline_check(int argc, const char *program_name) {
    if (argc > 2) {
        tkbc_fprintf(stderr, "ERROR", "Too may arguments.\n");
        tkbc_client_usage(program_name);
        exit(1);
    }
    if (argc == 0) {
        tkbc_fprintf(stderr, "ERROR", "No arguments were provided.\n");
        tkbc_fprintf(stderr, "INFO", "The default localhost and port 8080 is used.\n");
        return false;
    }
    return true;
}

/**
 * @brief This function can be used to create a new client socket and connect it
 * to the server.
 *
 * @param host The address of the server the client should connect to.
 * @param port The port where the server is available.
 * @return The client socket if the creation and connection has succeeded,
 * otherwise -1;
 */
int tkbc_client_socket_creation(const char *host, const char *port) {
#ifdef _WIN32
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        assert(0 && "ERROR: WSAStartup()");
    } else {
        tkbc_fprintf(stderr, "INFO", "Initialization of WSAStartup() succeed.\n");
    }
#endif

    // Accept bracketed IPv6 literals like "[::1]" as well as plain "::1".
    char host_buffer[256];
    host = tkbc_host_without_brackets(host, host_buffer, sizeof(host_buffer));

    struct addrinfo hints, *servinfo, *rp;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;      // Use IPv4 or IPv6
    hints.ai_socktype = SOCK_STREAM;  // TCP

    // Get address info
    int gai = getaddrinfo(host, port, &hints, &servinfo);
    if (gai != 0) {
        tkbc_fprintf(stderr, "ERROR", "getaddrinfo: %s\n", gai_strerror(gai));
#ifdef _WIN32
        WSACleanup();
#endif
        return -1;
    }

    //
    // Loop through all results and connect to the first we can
    int client_socket = -1;
    for (rp = servinfo; rp != NULL; rp = rp->ai_next) {
        client_socket = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (client_socket == -1) {
#ifdef _WIN32
            tkbc_fprintf(stderr, "ERROR", "%ld\n", WSAGetLastError());
#else
            tkbc_fprintf(stderr, "ERROR", "%s\n", strerror(errno));
#endif
            continue;
        }

        //
        // Set SO_REUSEADDR
        int option = 1;
        int sso = setsockopt(client_socket, SOL_SOCKET, SO_REUSEADDR, (char *) &option, sizeof(option));
        if (sso == -1) {
#ifdef _WIN32
            tkbc_fprintf(stderr, "ERROR", "%ld\n", WSAGetLastError());
#else
            tkbc_fprintf(stderr, "ERROR", "%s\n", strerror(errno));
#endif
        }

        //
        // Set TCP_NODELAY
        int nodelay = 1;
        sso = setsockopt(client_socket, IPPROTO_TCP, TCP_NODELAY, (char *) &nodelay, sizeof(nodelay));
        if (sso == -1) {
#ifdef _WIN32
            tkbc_fprintf(stderr, "ERROR", "%ld\n", WSAGetLastError());
#else
            tkbc_fprintf(stderr, "ERROR", "%s\n", strerror(errno));
#endif
        }

        //
        // Connecting to the possible address.
        int connection_status = connect(client_socket, rp->ai_addr, rp->ai_addrlen);
        if (connection_status == -1) {
#ifdef _WIN32
            tkbc_fprintf(stderr, "ERROR", "%ld\n", WSAGetLastError());
            if (closesocket(client_socket) == -1) {
                tkbc_fprintf(stderr, "ERROR", "Could not close socket: %d\n", WSAGetLastError());
            }
#else
            tkbc_fprintf(stderr, "ERROR", "%s\n", strerror(errno));
            if (close(client_socket) == -1) {
                tkbc_fprintf(stderr, "ERROR", "Could not close socket: %s\n", strerror(errno));
            }
#endif
            continue;
        }

        break;  // Successfully connected
    }

    freeaddrinfo(servinfo);  // Free the linked list

    // ==============================================================
    if (rp == NULL) {
        tkbc_fprintf(stderr, "ERROR", "Failed to connect to %s:%s\n", host, port);
#ifdef _WIN32
        WSACleanup();
#endif
        return -1;
    }
    // ==============================================================

    //
    // Set the socket to non-blocking
#ifdef _WIN32
    u_long mode = 1;  // 1 to enable non-blocking socket
    if (ioctlsocket(client_socket, FIONBIO, &mode) != 0) {
        tkbc_fprintf(stderr, "ERROR", "ioctlsocket(): %d\n", WSAGetLastError());
        closesocket(client_socket);
        WSACleanup();
        return -1;
    }
#else
    int flags = fcntl(client_socket, F_GETFL, 0);
    if (flags == -1) {
        tkbc_fprintf(stderr, "ERROR", "Could not get socket flags: %s\n", strerror(errno));
        close(client_socket);
        return -1;
    }
    flags = fcntl(client_socket, F_SETFL, flags | O_NONBLOCK);
    if (flags == -1) {
        tkbc_fprintf(stderr, "ERROR", "Could not set the non-blocking: %s\n", strerror(errno));
        close(client_socket);
        return -1;
    }
#endif

    tkbc_fprintf(stderr, "INFO", "Connected to server: %s:%s\n", host, port);
    return client_socket;
}

/**
 * @brief The function registers a new kite out of the given values and sets
 * default for every other part.
 *
 * @param kite_id The new kite id the kite gets.
 * @param x The new positional x value of the center of the kite.
 * @param y The new positional y value of the center of the kite.
 * @param angle The new rotation angle of the kite.
 * @param color The new body color of the kite.
 * @param texture_id The uuid of the texture asset that should be used to
 * display the kite.
 * @param is_reversed If the kite should fly reverse by default.
 * @param is_active If the kite should be displayed on the screen.
 */
void tkbc_register_kite_from_values(size_t kite_id, float x, float y, float angle, Color color, UUID texture_id,
                                    bool is_reversed, bool is_active, bool is_script_kite, UUID owner_script_id) {
    Kite_State state = tkbc_init_kite();
    state.kite_id = kite_id;
    // Go through the from-source assign with the wire owner so a snapshot
    // kite of an already removed script is registered hidden (stale)
    // instead of being revived by its is_active flag.
    tkbc_assign_values_to_kitestate_from_source(&state, x, y, angle, color, texture_id, is_reversed, is_active,
                                                is_script_kite, -1, 0, owner_script_id);

    tkbc_kite_array_append(&env->kite_array, state);
}

/**
 * @brief The function prepares the sending of the default scripts that are
 * compiled into the client and pushes them into the send_message_queue.
 */
void sending_script_handler(void) {
    if (!env->script_setup) {
        return;
    }
    if (client.socket_id != -1 && !client.handshake_passed) {
        // Handshake not done yet: only HELLO may be sent. Defer without
        // consuming script_setup so the send is retried after HELLO_PASSED.
        return;
    }
    size_t prev_kite_array_count = env->kite_array.count;
    // For detection if the begin and end is called correctly.
    env->script_setup = false;
    env->default_scripts_setup = true;
    env->default_scripts_seq = 0;
    tkbc__script_input(env);
    env->default_scripts_setup = false;
    env->default_scripts_amount = env->default_scripts_seq;

#ifndef RELEASE
    tkbc_debug_print_and_export_all_scripts(NULL, env, env->tkbc_dir);
#endif  // RELEASE
    tkbc_message_script(&client, false);

    if (prev_kite_array_count != env->kite_array.count) {
        // Remove kites that are just generated for sending a script.
        assert(env->kite_array.count > prev_kite_array_count);
        for (size_t i = prev_kite_array_count; i < env->kite_array.count; ++i) {
            free(env->kite_array.elements[i].kite);
            env->kite_array.elements[i].kite = NULL;
        }
        tkbc_kite_array_truncate(&env->kite_array, prev_kite_array_count);
    }
}

/**
 * @brief Removes queued messages that are not part of the handshake protocol
 * while the handshake has not passed yet.
 *
 * This is the last line of defense before bytes hit the wire: it drops fully
 * unsent frames whose kind is not MESSAGE_HELLO. Already (partially) sent
 * bytes are left untouched so the stream stays parseable. With the producer
 * guards below this should normally find nothing to drop.
 */
static void tkbc_client_prune_send_buffer_for_handshake(void) {
    if (client.handshake_passed) {
        return;
    }
    Message *buffer = &client.send_msg_buffer;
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
        if (tkbc_client_message_kind_allowed_before_handshake(kind)) {
            pos += total;
        } else {
#ifdef TKBC_LOGGING_WARNING
            tkbc_fprintf(stderr, "WARNING", "Dropped queued %u before handshake.\n", kind);
#endif
            memmove(buffer->elements + pos, buffer->elements + pos + total, buffer->count - (pos + total));
            buffer->count -= total;
        }
    }
}

/**
 * @brief The function sends all the messages in the send_message_queue to the
 * server.
 *
 * The socket is non-blocking, so a large script or image transfer regularly
 * makes send() accept fewer bytes than requested or return EAGAIN while the
 * kernel send buffer drains. That is not a disconnect: the unsent bytes stay
 * in client.send_msg_buffer (i marks how much was already handed to the
 * kernel) and are retried on the next call. Only a real socket error means
 * the connection is gone.
 *
 * @return True while the client should stay online, false on a real socket
 * error or when there is no connection.
 */
bool send_message_send_handler() {
    bool ok = true;
    if (client.socket_id == -1) {
        return false;
    }
    tkbc_client_prune_send_buffer_for_handshake();
    if (client.send_msg_buffer.count == 0 || client.send_msg_buffer.count <= client.send_msg_buffer.i) {
        check_return(true);
    }

    size_t length = BUFFER_CAPACITY;
    size_t diff = (client.send_msg_buffer.count - client.send_msg_buffer.i);
    size_t amount = diff < length ? diff : length;

    ssize_t n = send(client.socket_id, client.send_msg_buffer.elements + client.send_msg_buffer.i, amount, 0);

    if (n < 0) {
#ifdef _WIN32
        int err_errno = WSAGetLastError();
        if (err_errno == WSAEWOULDBLOCK) {
            // Send buffer is full, try the remaining bytes next frame.
            check_return(true);
        }
        tkbc_fprintf(stderr, "ERROR", "Could not broadcast message, unsent bytes: %zu\n", diff);
        tkbc_fprintf(stderr, "ERROR", "Write: %d\n", err_errno);
        check_return(false);
#else
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            // Send buffer is full, try the remaining bytes next frame.
            check_return(true);
        }
        tkbc_fprintf(stderr, "ERROR", "Could not broadcast message, unsent bytes: %zu\n", diff);
        tkbc_fprintf(stderr, "ERROR", "%s\n", strerror(errno));
        check_return(false);
#endif  // _WIN32
    }

    if (n == 0) {
        // No progress on a non-blocking socket is not a failed transfer. Keep
        // the bytes queued so they are retried instead of going offline.
        check_return(true);
    }

    assert(n != -1);
    if ((size_t) n == client.send_msg_buffer.count - client.send_msg_buffer.i) {
        client.send_msg_buffer.count = 0;
        client.send_msg_buffer.i = 0;
    } else {
        client.send_msg_buffer.i += n;
    }

    if (client.send_msg_buffer.count == 0 && client.send_msg_buffer.capacity > MAX_BUFFER_CAPACITY) {
        tkbc_fprintf(stderr, "INFO", "freed send_msg_buffer space: old capacity: %zu\n",
                     client.send_msg_buffer.capacity);

        // Free the whole buffer space, not just the planet holding the current
        // elements: space_realloc() strands a copy of the buffer in the arena
        // at every growth step (e.g. while a track is queued for upload), and
        // freeing only the current planet would keep all of those copies
        // allocated until the connection ends.
        space_free_space(&client.send_msg_buffer_space);

        client.send_msg_buffer.elements = NULL;
        client.send_msg_buffer.capacity = 0;
    }

check:
    return ok;
}

static bool tkbc_client_send_single_kite_update(Kite_State *kite_state);

/**
 * @brief The function parses the incoming messages from the server and handles
 * the resulting behavior.
 *
 * A message is only handed to the handlers after its whole frame (length
 * header + payload) has arrived. If a message is invalid the remaining frames
 * of the buffer are dropped and the parser stops there as recovery.
 *
 * @param message The message to parse and handle.
 * @return True if the parsing was successful an all resulting actions could be
 * handled, otherwise false and a parsing error has occurred.
 */
bool received_message_handler(Message *message) {
    bool ok = true;
    if (message->count == 0) {
        return ok;
    }

    size_t pos = 0;
    while (tkbc_is_message_complete(message, pos)) {
        Message reader = tkbc_message_reader(message, pos);
        uint8_t kind;
        if (!tkbc_message_read_u8(&reader, &kind)) {
            goto err;
        }

        if (!client.handshake_passed) {
            if (!(kind == MESSAGE_HELLO_PASSED || kind == MESSAGE_HELLO)) {
                goto err;
            }

            if (kind == MESSAGE_HELLO_PASSED && !received_hello) {
                goto err;
            }
        }

        static_assert(MESSAGE_COUNT == 33, "NEW MESSAGE_COUNT WAS INTRODUCED");
        switch (kind) {
        case MESSAGE_HELLO: {
            if (!tkbc_messages_hello_verification(&reader, "Hello client from server!" PROTOCOL_VERSION)) {
                goto err;
            }

            size_t offset =
                tkbc_message_write_begin(&client.send_msg_buffer, &client.send_msg_buffer_space, MESSAGE_HELLO);
            tkbc_message_write_c_string(&client.send_msg_buffer, &client.send_msg_buffer_space,
                                        "Hello server from client!" PROTOCOL_VERSION);
            tkbc_message_write_end(&client.send_msg_buffer, offset);

            received_hello = true;
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "HELLO\n");
        } break;
        case MESSAGE_GET_TEXTURE: {
            if (!tkbc_messages_get_texture(&reader, &client)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "GET_TEXTURE\n");
        } break;
        case MESSAGE_SEND_TEXTURE: {
            if (!tkbc_messages_send_texture(&reader)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SEND_TEXTURE\n");
        } break;
        case MESSAGE_SEND_TEXTURE_ID: {
            if (!tkbc_messages_send_texture_id(env, &reader, &client)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SEND_TEXTURE_ID\n");
        } break;
        case MESSAGE_HELLO_PASSED: {
            loading.active = false;
            client.handshake_passed = true;
            if (env->scripts.count > 0) {
                tkbc_message_script(&client, true);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "HELLO_PASSED\n");
        } break;
        case MESSAGE_SINGLE_KITE_ADD: {
            if (!tkbc_messages_single_kite_add(env, &reader, &client, &client_kite)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SINGLE_KITE_ADD\n");
        } break;
        case MESSAGE_SINGLE_KITE_UPDATE: {

            size_t parsed_id;
            ssize_t source_kite_id = -1;
            size_t controller_count = 0;
            // Don't update my self the client is already more up to date than the
            // server sends. It is local and therefore faster. During reconnect,
            // our own kite id may not be known yet when other clients' updates
            // arrive after the handshake.
            int value_ok =
                tkbc_parse_single_kite_value(&reader, client.kite_id, &parsed_id, &source_kite_id, &controller_count);
            if (!value_ok) {
                goto err;
            }

            // If the kite is invalid it is handled and registered inside the
            // tkbc_parse_single_kite_value()
            Kite *kite = tkbc_get_kite_by_id(env, parsed_id);
            if (kite) {
                // The texture request for the kite.
                if (value_ok == 2) {
                    size_t text_offset = tkbc_message_write_begin(&client.send_msg_buffer,
                                                                  &client.send_msg_buffer_space, MESSAGE_GET_TEXTURE);
                    tkbc_message_write_uuid(&client.send_msg_buffer, &client.send_msg_buffer_space, kite->texture_id);
                    tkbc_message_write_end(&client.send_msg_buffer, text_offset);
                    size_t texture_id_offset = tkbc_message_write_begin(
                        &client.send_msg_buffer, &client.send_msg_buffer_space, MESSAGE_GET_TEXTURE_ID);
                    tkbc_message_write_u64(&client.send_msg_buffer, &client.send_msg_buffer_space,
                                           (uint64_t) parsed_id);
                    tkbc_message_write_end(&client.send_msg_buffer, texture_id_offset);
                }
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SINGLE_KITE_UPDATE\n");
        } break;
        case MESSAGE_SCRIPT_META_DATA: {
            if (!tkbc_messages_script_meta_data(&reader)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SCRIPT_META_DATA\n");
        } break;
        case MESSAGE_CLIENTKITES: {
            uint64_t amount;
            if (!tkbc_message_read_u64(&reader, &amount)) {
                goto err;
            }

            for (uint64_t i = 0; i < amount; ++i) {
                size_t kite_id;
                float x, y, angle;
                Color color;
                bool is_reversed, is_active, is_script_kite, is_dual_line;

                UUID texture_id;
                UUID inline_texture_id;
                UUID owner_script_id;
                int texture_width, texture_height, texture_format, texture_data_size = 0;
                Space *data_space = space_get_tspace();
                unsigned char *texture_data = NULL;

                if (!tkbc_parse_message_kite_value(&reader, &kite_id, &x, &y, &angle, &color, &texture_id,
                                                   &texture_width, &texture_height, &texture_format, data_space,
                                                   &texture_data, &texture_data_size, &inline_texture_id, &is_reversed,
                                                   &is_active, &is_script_kite, &is_dual_line, &owner_script_id)) {
                    space_reset_tspace();
                    goto err;
                }

                Asset *found = tkbc_find_asset_from_id(texture_id);
                if (!found && !tkbc_uuid_is_nil(texture_id)) {
                    size_t texture_offset = tkbc_message_write_begin(
                        &client.send_msg_buffer, &client.send_msg_buffer_space, MESSAGE_GET_TEXTURE);
                    tkbc_message_write_uuid(&client.send_msg_buffer, &client.send_msg_buffer_space, texture_id);
                    tkbc_message_write_end(&client.send_msg_buffer, texture_offset);

                    // requested texture id
                    size_t texture_id_offset = tkbc_message_write_begin(
                        &client.send_msg_buffer, &client.send_msg_buffer_space, MESSAGE_GET_TEXTURE_ID);
                    tkbc_message_write_u64(&client.send_msg_buffer, &client.send_msg_buffer_space, (uint64_t) kite_id);
                    tkbc_message_write_end(&client.send_msg_buffer, texture_id_offset);

                    texture_id = tkbc_get_colorizer_asset(is_dual_line)->id;
                }

                if (tkbc_uuid_is_nil(texture_id) && texture_data) {
                    texture_id = tkbc_append_kite_image_and_kite_texture_with_id(
                        texture_data, texture_data_size, texture_width, texture_height, texture_format,
                        inline_texture_id, is_dual_line);
                }

                space_reset_tspace();

                Kite_State *state = tkbc_get_kite_state_by_id(env, kite_id);
                if (state == NULL) {
                    // If the kite_id is not registered.
                    tkbc_register_kite_from_values(kite_id, x, y, angle, color, texture_id, is_reversed, is_active,
                                                   is_script_kite, owner_script_id);
                } else {
                    // Kite ids are per-side: the wire owner is the only
                    // reliable attribution for snapshot kites (local scripts
                    // reference this side's own generated ids). Passing it
                    // into the assign applies it before the stale check, so
                    // a snapshot generated before a removal cannot revive
                    // the removed script's kites.
                    tkbc_assign_values_to_kitestate_from_source(state, x, y, angle, color, texture_id, is_reversed,
                                                                is_active, is_script_kite, -1, 0, owner_script_id);
                }

                // A snapshot kite of an executing "Live Script" that belongs
                // to this client gets its input handler activated directly
                // (the assign above clears it on inactive snapshots, so this
                // also covers kites that arrive after the execution did).
                if (client.kite_id >= 0) {
                    Kite_State *assigned = tkbc_get_kite_state_by_id(env, kite_id);
                    if (assigned && !tkbc_uuid_is_nil(assigned->owner_script_id)) {
                        tkbc_activate_client_live_script_kite(env, assigned->owner_script_id, (size_t) client.kite_id);
                    }
                }
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "CLIENTKITES\n");
        } break;
        case MESSAGE_SCRIPT: {
            bool script_alleady_there_parsing_skip = false;
            if (!tkbc_messages_script(env, &reader, &client, &script_alleady_there_parsing_skip)) {
                if (!script_alleady_there_parsing_skip) {
                    goto err;
                }
                // The script is already known on this side, so the rest of the
                // frame was fast forwarded and never has to be read.
            }

        } break;
        case MESSAGE_SCRIPT_AMOUNT: {
            if (!tkbc_messages_script_amount(&client, &reader)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MESSAGE_SCRIPT_AMOUNT\n");
        } break;
        case MESSAGE_SCRIPT_PARSED: {
            env->scripts_parsed = true;
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SCRIPT_PARSED\n");
        } break;
        case MESSAGE_SCRIPT_FINISHED: {
            // Natural end no longer terminates: stay paused in script mode on
            // the final frame. Termination is explicit only via removing the
            // execution (SCRIPT_NEXT REMOVE/CLEAR). Kept for protocol
            // compatibility; current servers no longer send this.
            Script_Execution *focused = tkbc_focused_script_execution(env);
            if (focused) {
                focused->finished = true;
            }
            env->script_finished = true;

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SCRIPT_FINISHED\n");
        } break;
        case MESSAGE_SCRIPT_TOGGLE: {
            // Server broadcasts toggle so all clients reflect play/pause
            // state: one execution when it names a script, every execution
            // (set-all semantics) when the payload is empty. The following
            // META_DATA carries the authoritative state anyway.
            if (reader.i < reader.count) {
                UUID toggle_script_id;
                if (!tkbc_message_read_uuid(&reader, &toggle_script_id)) {
                    goto err;
                }
                if (tkbc_uuid_is_nil(toggle_script_id)) {
                    tkbc_toggle_all_script_executions(env);
                } else {
                    tkbc_toggle_script_execution_by_id(env, toggle_script_id);
                }
            } else {
                tkbc_toggle_all_script_executions(env);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "SCRIPT_TOGGLE\n");
        } break;
        case MESSAGE_SCRIPT_DELETE: {
            if (!tkbc_messages_script_delete(env, &reader, &client)) {
                goto err;
            }
        } break;
        case MESSAGE_KITE_SELECTION: {
            uint64_t kite_id;
            uint64_t source_kite_id;
            uint64_t controller_count;
            bool selected;

            if (!tkbc_message_read_u64(&reader, &kite_id) || !tkbc_message_read_u64(&reader, &source_kite_id) ||
                !tkbc_message_read_bool(&reader, &selected) || !tkbc_message_read_u64(&reader, &controller_count)) {
                goto err;
            }

            // The server echoes the selection back to its source. The source
            // never has a ghost of itself, so only the other clients have to
            // remove the exact source ghost.
            if ((ssize_t) source_kite_id != client.kite_id && !selected) {
                // The remote client stopped controlling this kite, its ghost
                // is stale.
                tkbc_clear_ghost_kites_for_target_and_source(env, (size_t) kite_id, (int64_t) source_kite_id);
            }

            // A deselection that names this client was forced by the server
            // (script change/unload). Drop local authority immediately instead
            // of waiting for SCRIPT_META_DATA; otherwise the still-active input
            // handler can push one last update for the old script.
            if (!selected && ((ssize_t) source_kite_id == client.kite_id || controller_count == 0)) {
                Kite_State *deselected = tkbc_get_kite_state_by_id(env, (size_t) kite_id);
                if (deselected) {
                    deselected->is_kite_input_handler_active = false;
                }
            }

            // This cleanup has to run for the source client as well: when it
            // deselects, its own ghosts of the remaining controllers become
            // stale as soon as only one controller is left.
            if (controller_count <= 1) {
                // At most one controller is left: the original kite follows
                // the live updates again and no ghost may linger.
                tkbc_clear_ghost_kites_for_target(env, (size_t) kite_id);

                // Only a single remaining controller is authoritative. With
                // zero controllers the kite was just unloaded/deleted, so
                // pushing its last position would send a stale update for a
                // kite that the server may already have removed.
                if (controller_count == 1) {
                    Kite_State *remaining = tkbc_get_kite_state_by_id(env, (size_t) kite_id);
                    if (remaining && remaining->is_kite_input_handler_active && remaining->is_active) {
                        tkbc_client_send_single_kite_update(remaining);
                    }
                }
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "KITE_SELECTION\n");
        } break;
        case MESSAGE_KITE_ARRAY_ORDER: {
            // Authoritative order from the server (after another client -
            // or this client - reordered its array in the kite order popup).
            // Applying it here never sets kite_array_order_pending, so the
            // rebroadcast cannot bounce back to the server as a new order.
            if (!tkbc_message_read_and_apply_kite_array_order(&reader, &env->kite_array)) {
                goto err;
            }

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "KITE_ARRAY_ORDER\n");
        } break;
        case MESSAGE_CLIENT_DISCONNECT: {
            uint64_t kite_id;
            if (!tkbc_message_read_u64(&reader, &kite_id)) {
                goto err;
            }

            tkbc_remove_unordered_kite_from_list(&env->kite_array, (size_t) kite_id);
            tkbc_clear_ghost_kites_for_source(env, (int64_t) kite_id);

            tkbc_fprintf(stderr, "MESSAGEHANDLER", "CLIENT_DISCONNET\n");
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
            if (!tkbc_message_read_u64(&reader, &data_size) || data_size == 0) {
                space_reset_tspace();
                goto err;
            }
            // Staging buffer only: load_from_memory copies the bytes into the
            // track's own space. A plain malloc/free (not the tspace, which
            // would retain the planet for reuse) so a large track's staging
            // buffer is returned to the OS right after the copy.
            unsigned char *data = (unsigned char *) malloc((size_t) data_size);
            if (!data) {
                space_reset_tspace();
                goto err;
            }
            if (!tkbc_message_read_bytes(&reader, data, (size_t) data_size)) {
                free(data);
                space_reset_tspace();
                goto err;
            }
            tkbc_music_load_from_memory(env, track_id, name ? name : "music.mp3", data, (size_t) data_size);
            free(data);
            space_reset_tspace();
            // Ask server for the current compensated position after load finishes.
            Music_Track *track = tkbc_music_track_find(env, track_id);
            if (track && IsMusicValid(track->music)) {
                tkbc_client_music_send_sync_request(&client, track);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_LOAD\n");
        } break;
        case MESSAGE_MUSIC_PLAY: {
            UUID track_id;
            float pos = 0;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_f32(&reader, &pos)) goto err;
            Music_Track *track = tkbc_music_track_find(env, track_id);
            if (track) {
                tkbc_music_apply_play(track, pos);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_PLAY\n");
        } break;
        case MESSAGE_MUSIC_PAUSE: {
            UUID track_id;
            float pos = 0;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_f32(&reader, &pos)) goto err;
            Music_Track *track = tkbc_music_track_find(env, track_id);
            if (track) {
                tkbc_music_apply_pause(track, pos);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_PAUSE\n");
        } break;
        case MESSAGE_MUSIC_SEEK: {
            UUID track_id;
            float pos = 0;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_f32(&reader, &pos)) goto err;
            Music_Track *track = tkbc_music_track_find(env, track_id);
            if (track) {
                tkbc_music_apply_seek(track, pos);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_SEEK\n");
        } break;
        case MESSAGE_MUSIC_VOLUME: {
            UUID track_id;
            float volume = 1.0f;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_f32(&reader, &volume)) goto err;
            Music_Track *track = tkbc_music_track_find(env, track_id);
            if (track) {
                tkbc_music_set_volume(track, volume, false);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_VOLUME\n");
        } break;
        case MESSAGE_MUSIC_TIMELINE_VISIBLE: {
            UUID track_id;
            bool timeline_visible = false;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_bool(&reader, &timeline_visible)) {
                goto err;
            }
            Music_Track *track = tkbc_music_track_find(env, track_id);
            if (track) {
                tkbc_music_set_timeline_visible(track, timeline_visible, false);
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_TIMELINE_VISIBLE\n");
        } break;
        case MESSAGE_MUSIC_SYNC_STATE: {
            UUID track_id;
            uint64_t token = 0;
            float pos = 0;
            bool playing = false;
            if (!tkbc_message_read_uuid(&reader, &track_id) || !tkbc_message_read_u64(&reader, &token) ||
                !tkbc_message_read_f32(&reader, &pos) || !tkbc_message_read_bool(&reader, &playing)) {
                goto err;
            }
            Music_Track *track = tkbc_music_track_find(env, track_id);
            // Only apply the reply to the newest request, and only when that
            // request was sent after the last local action. A reply to an
            // older request still carries the position from before the user
            // seeked/pressed play, so applying it would jump the timeline back.
            if (track) {
                bool is_newest = token == track->sync_pending_token;
                bool is_fresh = track->sync_pending_time >= track->last_local_action_time;
                if (is_newest && is_fresh) {
                    track->sync_pending_token = 0;
                    if (playing) {
                        tkbc_music_apply_play(track, pos);
                    } else {
                        tkbc_music_apply_pause(track, pos);
                    }
                }
            }
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_SYNC_STATE\n");
        } break;
        case MESSAGE_MUSIC_DELETE: {
            // A track was removed by another client (or by an invalid load).
            // Remove it locally without queueing another broadcast.
            UUID track_id;
            if (!tkbc_message_read_uuid(&reader, &track_id)) goto err;
            tkbc_music_remove(env, track_id, false);
            tkbc_fprintf(stderr, "MESSAGEHANDLER", "MUSIC_DELETE\n");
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

    return ok;
}

/**
 * @brief The function handles the incoming messages from the server.
 *
 * @return True if the reading and parsing of the received messages from the
 * server was successful, otherwise false.
 */
bool message_queue_handler(bool *eof) {
    *eof = false;
    if (client.recv_msg_buffer.count == 0 && client.recv_msg_buffer.capacity > MAX_BUFFER_CAPACITY) {
        tkbc_fprintf(stderr, "INFO", "freed message space: old capacity: %zu\n", client.recv_msg_buffer.capacity);

        // Free the whole buffer space, not just the planet holding the current
        // elements: space_realloc() strands a copy of the buffer in the arena
        // at every growth step, and freeing only the current planet would
        // keep all of those copies allocated until the connection ends.
        space_free_space(&client.recv_msg_buffer_space);

        client.recv_msg_buffer.elements = NULL;
        client.recv_msg_buffer.capacity = 0;
    }

    size_t length = BUFFER_CAPACITY;
    if (client.recv_msg_buffer.capacity < client.recv_msg_buffer.count + length) {
        size_t old_capacity = client.recv_msg_buffer.capacity;
        if (client.recv_msg_buffer.capacity == 0) {
            client.recv_msg_buffer.capacity = length;
        }

        // Grow by doubling instead of one BUFFER_CAPACITY step at a time: each
        // step strands the previous buffer copy in the arena, so linear
        // growth retains 1+2+...+N MB for an N MB message while doubling
        // retains only ~N MB in total.
        while (client.recv_msg_buffer.capacity < client.recv_msg_buffer.count + length) {
            client.recv_msg_buffer.capacity *= 2;
        }

        client.recv_msg_buffer.elements =
            space_realloc(&client.recv_msg_buffer_space, client.recv_msg_buffer.elements,
                          sizeof(*client.recv_msg_buffer.elements) * old_capacity,
                          sizeof(*client.recv_msg_buffer.elements) * client.recv_msg_buffer.capacity);

        if (client.recv_msg_buffer.elements == NULL) {
            fprintf(stderr, "The allocation for the dynamic array has failed in: %s: %d\n", __FILE__, __LINE__);
            abort();
        }
    }

    int n = recv(client.socket_id, client.recv_msg_buffer.elements + client.recv_msg_buffer.count, length, 0);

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
        *eof = true;
        return false;
    }

    client.recv_msg_buffer.count += n;

    if (!received_message_handler(&client.recv_msg_buffer)) {
        if (n > 0) {
            // The buffer is binary, so only the amount of unparsed bytes is
            // reported here.
            tkbc_fprintf(stderr, "WARNING", "Parsing error, unparsed bytes: %zu\n", client.recv_msg_buffer.count);
        }
        return false;
    }

    // Release a drained oversized receive buffer right away instead of
    // waiting for the next read: a large track received from the server
    // would otherwise keep the buffer (plus every copy stranded in its space
    // while it grew) allocated for as long as the connection lasts.
    if (client.recv_msg_buffer.count == 0 && client.recv_msg_buffer.capacity > MAX_BUFFER_CAPACITY) {
        tkbc_fprintf(stderr, "INFO", "freed message space: old capacity: %zu\n", client.recv_msg_buffer.capacity);
        space_free_space(&client.recv_msg_buffer_space);
        client.recv_msg_buffer.elements = NULL;
        client.recv_msg_buffer.capacity = 0;
    }
    return true;
}

/**
 * @brief Informs the server that this client selected or deselected a kite for
 * local control. The server rebroadcasts the authenticated selection together
 * with the resulting controller count so the other clients can create or clear
 * their ghosts.
 *
 * @param kite_id The id of the kite whose selection changed.
 * @param selected True when the kite is now controlled locally.
 */
void tkbc_client_send_kite_selection(size_t kite_id, bool selected) {
    if (offline_mode || client.socket_id == -1 || !client.handshake_passed) {
        return;
    }

    size_t offset =
        tkbc_message_write_begin(&client.send_msg_buffer, &client.send_msg_buffer_space, MESSAGE_KITE_SELECTION);
    tkbc_message_write_u64(&client.send_msg_buffer, &client.send_msg_buffer_space, (uint64_t) kite_id);
    tkbc_message_write_bool(&client.send_msg_buffer, &client.send_msg_buffer_space, selected);
    tkbc_message_write_end(&client.send_msg_buffer, offset);
}

/**
 * @brief Sends the local kite array order (including the per-kite
 * start-position selections) to the server after the kite order popup
 * changed it. The server applies it as the authoritative order and
 * broadcasts it to all clients, so ENTER start positions agree everywhere.
 * In offline mode there is no server to inform and the flag is dropped.
 */
static void tkbc_client_send_kite_array_order(void) {
    if (!env->kite_array_order_pending) {
        return;
    }
    if (offline_mode) {
        // No server to inform; the local array already carries the change.
        env->kite_array_order_pending = false;
        return;
    }
    if (client.socket_id == -1 || !client.handshake_passed) {
        // Keep the flag set so the order goes out once the handshake passes.
        return;
    }
    env->kite_array_order_pending = false;

    tkbc_message_write_kite_array_order(&client.send_msg_buffer, &client.send_msg_buffer_space, &env->kite_array);
}

/**
 * @brief Queues a SINGLE_KITE_UPDATE for the given kite state.
 *
 * Unlike the input handling path this always sends, so callers can push an
 * already known authoritative position on purpose.
 *
 * @param kite_state The kite state that should be sent.
 * @return true if the message was queued, false if the client cannot send.
 */
static bool tkbc_client_send_single_kite_update(Kite_State *kite_state) {
    if (client.socket_id == -1 || !client.handshake_passed) {
        return false;
    }

    size_t offset =
        tkbc_message_write_begin(&client.send_msg_buffer, &client.send_msg_buffer_space, MESSAGE_SINGLE_KITE_UPDATE);
    tkbc_message_append_clientkite(kite_state->kite_id, &client.send_msg_buffer, &client.send_msg_buffer_space);
    // The receiving clients use this id to tell the remote ghosts apart.
    tkbc_message_write_u64(&client.send_msg_buffer, &client.send_msg_buffer_space, (uint64_t) client.kite_id);
    tkbc_message_write_end(&client.send_msg_buffer, offset);
    return true;
}

/**
 * @brief Processes input handling for a kite state and sends a
 * SINGLE_KITE_UPDATE message if the kite position or angle changed
 * significantly.
 *
 * @param kite_state The kite state to update.
 * @return true If an update message was sent.
 * @return false If no significant change occurred.
 */
static bool tkbc_update_kites_input_handling_for_message_single_kite_update(Kite_State *kite_state) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("kite input update");
    Vector2 pos = kite_state->kite->center;
    float angle = kite_state->kite->angle;
    tkbc_input_handler(env->keymaps, kite_state, &env->camera);
    if (client.socket_id == -1) {
        tkbc_profiler_end(prof);
        return true;
    }
    if (!client.handshake_passed) {
        // Handshake not done yet: only HELLO may be sent. Drop the update,
        // the next frame re-evaluates the position anyway.
        tkbc_profiler_end(prof);
        return false;
    }

    // NOTE:
    // Rate limiting / data throttling
    //
    // Do not completely remove this because fps will be the message count the
    // server has to handle from this client per second.
    //
    // Marvin Frohwitter 20.06.2026
    float eps = 0.0001;
    if (tkbc_float_equals_epsilon(angle, kite_state->kite->angle, eps) &&
        tkbc_vector2_equals_epsilon(pos, kite_state->kite->center, eps)) {
        tkbc_profiler_end(prof);
        return false;
    }

    bool sent = tkbc_client_send_single_kite_update(kite_state);
    tkbc_profiler_end(prof);
    return sent;
}

/**
 * @brief The function constructs a message SINGLE_KITE_UPDATE out of the kite
 * that is associated with this current client. The result is written to the
 * send_message_queue.
 */
void tkbc_client_input_handler_kite(void) {
    // Alt modifies the camera; don't toggle kite selections while panning.
    if (tkbc_alt_is_down()) {
        return;
    }

    // While a script plays, no kite input handler may be enabled by anyone.
    // The flight handling below is unchanged, it is simply not fed. The sync
    // keeps the belonging "Live Script" kite's handler continuously cleared
    // in that state and re-activates it once when playback stops.
    if (tkbc_sync_timeline_input_handlers(env, (size_t) client.kite_id, client.kite_id >= 0)) {
        return;
    }

    if (tkbc_has_active_script_execution(env)) {

        {  ///////////////////////////////////////////////////////////////////////
           // Kite_State *kite_state = tkbc_get_kite_state_by_id(env,
           // client.kite_id); if (!kite_state) {
           //   return;
           // }
           // kite_state->is_kite_input_handler_active = false;
        }  ///////////////////////////////////////////////////////////////////////

        int max_contolling = 9;
        for (size_t i = 0; max_contolling >= 0 && i < env->kite_array.count; ++i) {
            Kite_State *s = &env->kite_array.elements[i];
            if (!s->is_active) {
                continue;
            }

            // A "Live Script" kite can only be controlled by the client whose
            // connection kite it belongs to; every other client's kite of the
            // script is displayed but not selectable/controllable here.
            if (tkbc_is_client_live_script_kite(env, s) &&
                !tkbc_client_live_kite_belongs_to_client(env, s, (size_t) client.kite_id)) {
                continue;
            }

            if (IsKeyPressed(9 - --max_contolling + 48)) {
                s->is_kite_input_handler_active = !s->is_kite_input_handler_active;
                if (tkbc_is_client_live_script_kite(env, s)) {
                    // Manual toggle is the desired state across play/stop.
                    env->timeline_input_was_active = s->is_kite_input_handler_active;
                }
                // The server broadcast clears this client's ghost on the other
                // clients and keeps ghosts of still controlling clients alive.
                tkbc_client_send_kite_selection(s->kite_id, s->is_kite_input_handler_active);
            }
            if (!s->is_kite_input_handler_active) {
                continue;
            }
            if (!tkbc_update_kites_input_handling_for_message_single_kite_update(s)) {
                continue;
            }
        }
    } else {

        ///////////////////////////////////////////////////////////

        Kite_State *kite_state = tkbc_get_kite_state_by_id(env, client.kite_id);
        if (!kite_state) {
            return;
        }

        if (IsKeyPressed(KEY_ONE)) {
            kite_state->is_kite_input_handler_active = !kite_state->is_kite_input_handler_active;
            if (tkbc_is_client_live_script_kite(env, kite_state)) {
                env->timeline_input_was_active = kite_state->is_kite_input_handler_active;
            }
            // Free-fly kites are unique per client, but the server still tracks
            // the selection so its controller count stays consistent.
            tkbc_client_send_kite_selection(kite_state->kite_id, kite_state->is_kite_input_handler_active);
        }
        if (!kite_state->is_kite_input_handler_active) {
            return;
        }
        if (!tkbc_update_kites_input_handling_for_message_single_kite_update(kite_state)) {
            return;
        }

        if (env->script_finished && !tkbc_has_active_script_execution(env)) {
            client_kite = *kite_state->kite;
        }
    }
}

/**
 * @brief The function handles the files, that can be registered via drag and
 * drop, those can contain music and the scripts files that have a '.kite'
 * extension other files are ignored.
 */
void tkbc_client_file_handler(void) {
    size_t prev_kite_array_count = env->kite_array.count;

    tkbc_file_handler(env);
    if (offline_mode) {
        // Nobody else has to know about local uploads or deletions offline.
        tkbc_music_clear_pending_network(env);
        return;
    }
    // Share newly loaded music with the server (and thus all clients).
    tkbc_client_music_send_load(&client, env);
    tkbc_client_music_send_pending_deletes(&client, env);
    if (env->scripts.count > 0) {
        tkbc_message_script(&client, false);
    }

    if (prev_kite_array_count != env->kite_array.count) {
        // Remove kites that are just generated for sending a script.
        assert(env->kite_array.count > prev_kite_array_count);
        for (size_t i = prev_kite_array_count; i < env->kite_array.count; ++i) {
            free(env->kite_array.elements[i].kite);
            env->kite_array.elements[i].kite = NULL;
        }

        tkbc_kite_array_truncate(&env->kite_array, prev_kite_array_count);
    }
}

/**
 * @brief The function drains locally queued script deletions into
 * MESSAGE_SCRIPT_DELETE messages for the server.
 *
 * It is called unconditionally every frame (even while the script menu is
 * open) so that pressing the delete button in the script menu informs the
 * server immediately instead of waiting until the menu is closed.
 */
void tkbc_client_send_pending_script_deletes(void) {
    if (env->pending_script_deletes.count == 0) {
        return;
    }
    if (offline_mode) {
        // Offline: nobody to inform, the local deletion already happened.
        env->pending_script_deletes.count = 0;
        return;
    }
    if (!client.handshake_passed) {
        // Handshake not done yet: only HELLO may be sent. Keep the queue so
        // the deletions are sent after HELLO_PASSED.
        return;
    }
    for (size_t i = 0; i < env->pending_script_deletes.count; ++i) {
        size_t offset =
            tkbc_message_write_begin(&client.send_msg_buffer, &client.send_msg_buffer_space, MESSAGE_SCRIPT_DELETE);
        tkbc_message_write_uuid(&client.send_msg_buffer, &client.send_msg_buffer_space,
                                env->pending_script_deletes.elements[i]);
        tkbc_message_write_end(&client.send_msg_buffer, offset);
    }
    env->pending_script_deletes.count = 0;
}

/**
 * @brief Drains the scripts the user explicitly re-sent from the script menu.
 *
 * The deletions for scripts the server already knows are queued before this
 * function runs, so the server receives the MESSAGE_SCRIPT_DELETE frames first,
 * broadcasts them and then registers the same ids as brand new scripts. The
 * initial upload at connection start never uses this path, so known default
 * scripts are still skipped there.
 */
void tkbc_client_send_pending_script_updates(void) {
    if (env->pending_script_updates.count == 0) {
        return;
    }
    if (offline_mode) {
        // There is no server that could replace a script. Leaving the scripts
        // marked as unsent means they are uploaded on the next connection.
        env->pending_script_updates.count = 0;
        return;
    }
    if (!client.handshake_passed) {
        // Keep the queue until scripts are allowed over the wire again.
        return;
    }

    size_t amount = 0;
    for (size_t i = 0; i < env->pending_script_updates.count; ++i) {
        if (tkbc_find_script_by_id(env, env->pending_script_updates.elements[i])) {
            amount += 1;
        }
    }
    if (amount == 0) {
        env->pending_script_updates.count = 0;
        return;
    }

    size_t saved_count = client.send_msg_buffer.count;
    size_t offset =
        tkbc_message_write_begin(&client.send_msg_buffer, &client.send_msg_buffer_space, MESSAGE_SCRIPT_AMOUNT);
    tkbc_message_write_u64(&client.send_msg_buffer, &client.send_msg_buffer_space, (uint64_t) amount);
    tkbc_message_write_end(&client.send_msg_buffer, offset);

    bool ok = true;
    for (size_t i = 0; i < env->pending_script_updates.count; ++i) {
        UUID script_id = env->pending_script_updates.elements[i];
        Script *script = tkbc_find_script_by_id(env, script_id);
        if (!script) {
            continue;
        }
        if (!tkbc_message_append_script(&client.send_msg_buffer_space, &client.send_msg_buffer, script_id)) {
            tkbc_fprintf(stderr, "ERROR", "The updated script could not be appended to the message.\n");
            ok = false;
            break;
        }
        script->was_send = true;
    }
    if (!ok) {
        client.send_msg_buffer.count = saved_count;
        // Nothing reached the server, so leave every queued script eligible
        // for the next explicit send.
        for (size_t i = 0; i < env->pending_script_updates.count; ++i) {
            Script *script = tkbc_find_script_by_id(env, env->pending_script_updates.elements[i]);
            if (script) {
                script->was_send = false;
            }
        }
    }
    env->pending_script_updates.count = 0;
}

/**
 * @brief Sends the queued script execution changes to the server: every
 * queued addition (start/restart alongside the running scripts), removal
 * and the remove-all in the order they were queued.
 *
 * This is deliberately separate from the rest of the script input handling so
 * it can run while the script menu is still open. Deleting an executing
 * script queues no execution change (the server stops its execution with
 * the deletion itself); the flag alone just gets cleared here.
 */
void tkbc_client_send_selected_script(void) {
    if (offline_mode) {
        // Offline has no server to notify; the local deletion already switched
        // the view and the offline activation happens after the menu closes.
        return;
    }
    if (client.socket_id != -1 && !client.handshake_passed) {
        return;
    }
    if (!env->new_script_selected && env->pending_script_execution_adds.count == 0 &&
        env->pending_script_execution_removes.count == 0 && !env->pending_script_execution_clear) {
        return;
    }

    if (env->pending_script_execution_clear) {
        tkbc_message_append_script_next(&client.send_msg_buffer, &client.send_msg_buffer_space,
                                        (uint8_t) SCRIPT_EXECUTION_CLEAR, tkbc_uuid_nil());
    } else {
        for (size_t i = 0; i < env->pending_script_execution_removes.count; ++i) {
            tkbc_message_append_script_next(&client.send_msg_buffer, &client.send_msg_buffer_space,
                                            (uint8_t) SCRIPT_EXECUTION_REMOVE,
                                            env->pending_script_execution_removes.elements[i]);
        }
        for (size_t i = 0; i < env->pending_script_execution_adds.count; ++i) {
            tkbc_message_append_script_next(&client.send_msg_buffer, &client.send_msg_buffer_space,
                                            (uint8_t) SCRIPT_EXECUTION_ADD,
                                            env->pending_script_execution_adds.elements[i]);
        }
    }
    tkbc_clear_pending_script_executions(env);
}

/**
 * @brief Sends a SCRIPT_SCRUB message for one execution with an absolute
 * target frame index.
 *
 * @param script_id The execution whose timeline should jump.
 * @param target_index The frames_index the server timeline should jump to.
 */
static void tkbc_client_send_script_scrub(UUID script_id, size_t target_index) {
    size_t offset =
        tkbc_message_write_begin(&client.send_msg_buffer, &client.send_msg_buffer_space, MESSAGE_SCRIPT_SCRUB);
    tkbc_message_write_uuid(&client.send_msg_buffer, &client.send_msg_buffer_space, script_id);
    tkbc_message_write_u64(&client.send_msg_buffer, &client.send_msg_buffer_space, (uint64_t) target_index);
    tkbc_message_write_end(&client.send_msg_buffer, offset);
}

/**
 * @brief Handles the start-position reset key (default KEY_ENTER) at any
 * time, independently of any loaded script and of the menu/popup/text-input
 * interaction gate in the main loop.
 *
 * Offline the kites are reset locally. Online the reset is requested from
 * the server (which resets its authoritative kites and broadcasts the
 * result), so it can only be sent once the handshake passed; before that
 * there is no connection to reset through yet.
 */
static void tkbc_client_handle_start_position_key(void) {
    if (offline_mode) {
        tkbc_input_handler_start_position(env);
        return;
    }
    if (client.socket_id == -1 || !client.handshake_passed) {
        return;
    }
    // Hard reset to startposition angel 0
    // KEY_ENTER
    if (tkbc_check_keymaps_full(env->keymaps, KMH_SET_KITES_TO_START_POSITION, KEY_MAP_CHECK_KEY_PRESSED)) {
        size_t offset = tkbc_message_write_begin(&client.send_msg_buffer, &client.send_msg_buffer_space,
                                                 MESSAGE_KITES_POSITIONS_RESET);
        tkbc_message_write_end(&client.send_msg_buffer, offset);
    }
}

/**
 * @brief The function warps the user key inputs for script control into
 * messages that are send to the server.
 */
void tkbc_client_input_handler_script(void) {

    if (client.socket_id != -1 && !client.handshake_passed) {
        // Handshake not done yet: only HELLO may be sent. Defer without
        // consuming new_script_selected or scrub state.
        return;
    }

    // Start-position reset (default KEY_ENTER) works at any time: handle
    // it before every gate below, even with no script loaded or a menu,
    // popup or text input open. Online it is a no-op until the handshake
    // passed (see tkbc_client_handle_start_position_key).
    tkbc_client_handle_start_position_key();
    tkbc_client_send_pending_script_deletes();

    if (env->scripts.count <= 0) {
        return;
    }

    // KEY_SPACE
    if (tkbc_check_keymaps_full(env->keymaps, KMH_TOGGLE_SCRIPT_EXECUTION, KEY_MAP_CHECK_KEY_PRESSED)) {
        tkbc_message_append_script_toggle(&client.send_msg_buffer, &client.send_msg_buffer_space);
    }

    // KEY_COMMA / KEY_PERIOD: step exactly one frame collection backwards
    // or forwards in the focused execution. The client only knows the last
    // index broadcast by the server, so the target is clamped against that
    // snapshot.
    Script_Execution *focused = tkbc_focused_script_execution(env);
    if (focused && focused->frames_count > 0) {
        size_t current = focused->frames_index;
        if (current >= focused->frames_count) {
            current = focused->frames_count - 1;
        }
        if (tkbc_check_keymaps_full(env->keymaps, KMH_SCRUB_FRAME_BACKWARD, KEY_MAP_CHECK_KEY_PRESSED_REPEAT)) {
            if (current > 0) {
                tkbc_client_send_script_scrub(focused->script_id, current - 1);
            }
        } else if (tkbc_check_keymaps_full(env->keymaps, KMH_SCRUB_FRAME_FORWARD, KEY_MAP_CHECK_KEY_PRESSED_REPEAT)) {
            if (current + 1 < focused->frames_count) {
                tkbc_client_send_script_scrub(focused->script_id, current + 1);
            }
        }
    } else if (env->server_script_frames_count > 0) {
        // Legacy mirror without an execution entry.
        size_t current = env->server_script_frames_index;
        if (current >= env->server_script_frames_count) {
            current = env->server_script_frames_count - 1;
        }
        if (tkbc_check_keymaps_full(env->keymaps, KMH_SCRUB_FRAME_BACKWARD, KEY_MAP_CHECK_KEY_PRESSED_REPEAT)) {
            if (current > 0 && !tkbc_uuid_is_nil(env->server_script_id)) {
                tkbc_client_send_script_scrub(env->server_script_id, current - 1);
            }
        } else if (tkbc_check_keymaps_full(env->keymaps, KMH_SCRUB_FRAME_FORWARD, KEY_MAP_CHECK_KEY_PRESSED_REPEAT)) {
            if (current + 1 < env->server_script_frames_count && !tkbc_uuid_is_nil(env->server_script_id)) {
                tkbc_client_send_script_scrub(env->server_script_id, current + 1);
            }
        }
    }

    // The drag belongs to the one execution whose bar is interacted with.
    Script_Execution *dragged = NULL;
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (env->script_executions.elements[i].bar_interaction) {
            dragged = &env->script_executions.elements[i];
            break;
        }
    }

    static size_t last_sent_scrub_target = (size_t) -1;
    static UUID last_sent_scrub_script_id = {0};
    if (IsMouseButtonUp(MOUSE_BUTTON_LEFT)) {
        last_sent_scrub_target = (size_t) -1;
        last_sent_scrub_script_id = tkbc_uuid_nil();
    }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && dragged) {
        // Video-like absolute scrub of that execution's timeline: map the
        // mouse X onto its upscaled per-tick frame count and send the
        // target index. Only send on change to avoid spamming one message
        // per frame while holding still.
        float mouse_x = GetMouseX();
        // Map over the seekable part of the bar only (bar minus the
        // recording-controls area), matching the teal front and the
        // vertical scrub line the timeline draws from the same rectangle.
        Rectangle seek_bar = dragged->bar_seek.width > 0 ? dragged->bar_seek : dragged->bar_base;
        if (dragged->frames_count > 0 && seek_bar.width > 0) {
            float t = (mouse_x - seek_bar.x) / seek_bar.width;
            t = tkbc_clamp(t, 0, 1);
            size_t target = t * dragged->frames_count;
            if (target >= dragged->frames_count) {
                target = dragged->frames_count - 1;
            }
            bool changed =
                target != last_sent_scrub_target || !tkbc_uuid_equals(last_sent_scrub_script_id, dragged->script_id);
            if (changed) {
                last_sent_scrub_target = target;
                last_sent_scrub_script_id = dragged->script_id;
                tkbc_client_send_script_scrub(dragged->script_id, target);
            }
        } else {
            float slider = dragged->bar_front.x + dragged->bar_front.width;
            float c = mouse_x - slider;
            bool drag_left = c <= 0;

            // NOTE: The server reads the scrub payload as an absolute frame
            // index, so this fallback only ever jumps to frame 0 or 1. That is
            // the behavior of the previous text protocol too.
            tkbc_client_send_script_scrub(dragged->script_id, (size_t) drag_left);
        }
    }
}
void tkbc_message_admin_kite_deletion(Id kite_id, bool is_ghost_kite) {
    size_t offset =
        tkbc_message_write_begin(&client.send_msg_buffer, &client.send_msg_buffer_space, MESSAGE_ADMIN_KITE_DELETION);
    tkbc_message_write_u64(&client.send_msg_buffer, &client.send_msg_buffer_space, (uint64_t) kite_id);
    tkbc_message_write_bool(&client.send_msg_buffer, &client.send_msg_buffer_space, is_ghost_kite);
    tkbc_message_write_end(&client.send_msg_buffer, offset);
}

void tkbc_admin_remove_client_kite_by_click_force_ui(Env *env) {
    Vector2 mouse = tkbc_scene_mouse_position(&env->camera);
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *ks = &env->kite_array.elements[i];
        if (ks->is_script_kite) continue;
        if (tkbc_check_collision_point_kite(mouse, ks->kite, ks->is_kite_reversed)) {
            if (offline_mode) {
                // In offline mode there is no server to notify, so remove the
                // clicked client kite locally. Never remove the local kite.
                if (client.kite_id < 0 || ks->kite_id != (size_t) client.kite_id) {
                    tkbc_remove_unordered_kite_from_list(&env->kite_array, ks->kite_id);
                }
            } else {
                tkbc_message_admin_kite_deletion(ks->kite_id, false);
            }
            return;
        }
    }

    for (size_t i = 0; i < env->ghost_kites.count; ++i) {
        Kite_State *ks = &env->ghost_kites.elements[i];
        if (tkbc_check_collision_point_kite(mouse, ks->kite, ks->is_kite_reversed)) {
            if (offline_mode) {
                tkbc_remove_unordered_kite_from_list(&env->ghost_kites, ks->kite_id);
            } else {
                tkbc_message_admin_kite_deletion(ks->kite_id, true);
            }
            return;
        }
    }
}

/**
 * @brief The function is the entry point and sets up the client socket and
 * the connection to the server. The main event loop is created and managed.
 * In there message communication to server is handled as well as all the
 * input from the user.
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
#endif  // _WIN32

    client.kite_id = -1;

    // No host/port buffers are allocated here. The connection inputs own
    // their text directly in their spaces.
    const char *port = "8080";
    const char *host = "localhost";
    char *program_name = tkbc_shift_args(&argc, &argv);
    if (tkbc_client_commandline_check(argc, program_name)) {
        host = tkbc_shift_args(&argc, &argv);
        if (argc > 0) {
            port = tkbc_shift_args(&argc, &argv);
        }
    }

    const char *title = "Sky Step";
    SetTraceLogLevel(LOG_NONE);
#ifdef _WIN32
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
#else
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
    // SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
#endif
    InitWindow(SCREEN_WIDTH, SCREEN_HEIGHT, title);
    SetWindowMaxSize(SCREEN_WIDTH, SCREEN_HEIGHT);
    SetTargetFPS(TARGET_FPS);
    tkbc_load_assets();

    {

        // Standard Windows icon sizes: 256, 128, 96, 64, 48, 32, 24, 16
        Image images[] = {
            _tkbc_get_asset_image(_16X16_LOGO).as.image,   _tkbc_get_asset_image(_24X24_LOGO).as.image,
            _tkbc_get_asset_image(_32X32_LOGO).as.image,   _tkbc_get_asset_image(_48X48_LOGO).as.image,
            _tkbc_get_asset_image(_64X64_LOGO).as.image,   _tkbc_get_asset_image(_96X96_LOGO).as.image,
            _tkbc_get_asset_image(_128X128_LOGO).as.image, _tkbc_get_asset_image(_256X256_LOGO).as.image,
        };

        SetWindowIcons(images, ARRAY_LENGTH(images));
    }

    srand(time(NULL));
    env = tkbc_init_env();
    if (!env) {
        return 1;
    }
    // The font loading has to happen before creating Popup's.
    connection = tkbc_popup_message(env->font, NULL);
    connection.active = true;
    disconnect = tkbc_popup_message(env->font, "The server has disconnected!");
    disconnect.option1_text = "QUIT";
    disconnect.option2_text = "RECONNECT";
    loading = tkbc_popup_message(env->font, "Waiting for server.");
    loading.option1_text = "QUIT";

    if (tkbc_load_keymaps_from_file(&env->keymaps, env->tkbc_keymaps_path)) {
        tkbc_fprintf(stderr, "INFO", "No keympas are load from file.\n");
    }
    SetExitKey(tkbc_hash_to_key(env->keymaps, KMH_QUIT_PROGRAM));
    InitAudioDevice();

    while (!WindowShouldClose()) {
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("music update");
            tkbc_update_music_stream(env);
            tkbc_profiler_end(prof);
        }
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("mic recorder");
            tkbc_mic_recorder_update(env);
            tkbc_profiler_end(prof);
        }
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("kite recorder");
            tkbc_kite_recorder_update(env);
            tkbc_profiler_end(prof);
        }
        BeginDrawing();
        ClearBackground(TKBC_UI_SKYBLUE);

        // This is just so RELEASE builds on windows can not be debugged.
#ifndef _WIN32
        volatile Spaces *debug_array = space_get_debug_array();
        (void) debug_array;
#endif

        env->text_input_active = false;

        if (connection.active) {
            tkbc_popup_resize(&connection);
            tkbc_draw_popup(&connection);
            tkbc_connection_input(env, &connection, host, port);

            int ok = tkbc_check_popup_interaction(&connection);
            if (ok == -1) {
                break;
            } else if (ok == 1) {
                // input confirmed
                connection.active = false;
                tkbc_init_online_or_offline_state(env, tkbc_connection_host(), tkbc_connection_port());
            }

        } else {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("tkbc_run");
            bool run_ok = tkbc_run(env);
            tkbc_profiler_end(prof);
            if (!run_ok) {
                break;
            }
        }

        EndDrawing();

        if (connection.active || disconnect.active || loading.active || client.kite_id == -1) {
            continue;
        }
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("ui post");
            tkbc_ui_post_handler(env);
            tkbc_profiler_end(prof);
        }

        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("file handler");
            tkbc_client_file_handler();
            tkbc_profiler_end(prof);
        }
        // Outside of the interaction gate so that script deletions and
        // explicit re-sends from the script menu are announced to the server
        // immediately, while the menu is still open. Deletions are drained
        // first so every server replacement is preceded by its deletion.
        // The queued messages are flushed in the next tkbc_run().
        tkbc_client_send_pending_script_deletes();
        tkbc_client_send_pending_script_updates();
        // A kite order popup change is applied locally right away; inform
        // the server (which rebroadcasts the authoritative order) here,
        // outside of the interaction gate below, so it is sent even while
        // the popup is still open.
        tkbc_client_send_kite_array_order();
        // Deleting the running script sets new_script_selected while the menu
        // is still open. Send that selection now instead of waiting for the UI
        // to close, so the displayed kites switch to the non-script view.
        tkbc_client_send_selected_script();

        // Handle transport button toggles even when UI menus are open. The
        // global pending flag toggles every execution together; a timeline's
        // own button sets its execution's pending_toggle flag instead.
        if (offline_mode) {
            if (env->script_toggle_pending) {
                tkbc_toggle_all_script_executions(env);
                env->script_toggle_pending = false;
            }
        } else if (client.socket_id != -1 && client.handshake_passed) {
            if (env->script_toggle_pending) {
                tkbc_message_append_script_toggle(&client.send_msg_buffer, &client.send_msg_buffer_space);
                env->script_toggle_pending = false;
            }
            for (size_t i = 0; i < env->script_executions.count; ++i) {
                if (env->script_executions.elements[i].pending_toggle) {
                    env->script_executions.elements[i].pending_toggle = false;
                    tkbc_message_append_script_toggle_for(&client.send_msg_buffer, &client.send_msg_buffer_space,
                                                          env->script_executions.elements[i].script_id);
                }
            }
        }

        if (env->live_editor.active || env->menus_interaction || env->text_input_active || env->keymaps_interaction ||
            env->kite_order_popup.active || env->mic_popup.active || env->script_download_popup.active) {
            continue;
        }

        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("camera input");
            tkbc_input_handler_camera(env);
            tkbc_profiler_end(prof);
        }
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("music input");
            tkbc_input_music_handler(env);
            tkbc_profiler_end(prof);
        }
        // Broadcast local music control actions to server.
        if (!offline_mode) {
            tkbc_client_music_send_pending_actions(&client, env);

            // Periodic sync keeps late joiners / drifting clients aligned.
            static double last_music_sync = 0;
            double now = tkbc_get_time();
            if ((now - last_music_sync) > 2.0) {
                last_music_sync = now;
                for (size_t i = 0; i < env->music_tracks.count; ++i) {
                    Music_Track *track = &env->music_tracks.elements[i];
                    if (!IsMusicValid(track->music)) continue;
                    if ((now - track->last_local_action_time) <= 1.0) continue;
                    tkbc_client_music_send_sync_request(&client, track);
                }
            }
        } else {
            // Offline: flags were applied locally already.
            tkbc_music_clear_pending_network(env);
        }

        {
            bool admin = true;
            if (admin) {
                if (IsKeyDown(KEY_RIGHT_ALT) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    tkbc_admin_remove_client_kite_by_click_force_ui(env);
                }
            }
        }

        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("kite input");
            tkbc_client_input_handler_kite();
            tkbc_profiler_end(prof);
        }

        if (offline_mode) {
            // tkbc_input_handler_kite_array(env);
            // NO SCRIPT and removing the last timeline restore the free-fly
            // visibility but leave every input handler off. Hand control back
            // to this client's own kite only. Online the same is done by
            // tkbc_messages_script_meta_data() when the server broadcasts the
            // change. The falling edge is detected here because the UI applies
            // the change after this block, in the previous frame.
            static bool was_script_mode = false;
            bool script_mode = tkbc_has_active_script_execution(env);
            if (was_script_mode && !script_mode && client.kite_id >= 0) {
                Kite_State *own = tkbc_get_kite_state_by_id(env, (size_t) client.kite_id);
                if (own && own->is_active && !own->is_script_kite && !tkbc_timeline_input_inhibited(env) &&
                    !tkbc_timeline_interaction_active(env)) {
                    own->is_kite_input_handler_active = true;
                }
            }
            was_script_mode = script_mode;
            {
                Tkbc_Prof_Token prof = tkbc_profiler_begin("script input");
                tkbc_input_handler_script(env);
                tkbc_profiler_end(prof);
            }
        } else {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("script input");
            tkbc_client_input_handler_script();
            tkbc_profiler_end(prof);
        }

        // The end of the current frame has to be executed so ffmpeg gets the full
        // executed fame.
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("ffmpeg");
            tkbc_ffmpeg_handler(env);
            tkbc_profiler_end(prof);
        }
    };

    tkbc_fprintf(stderr, "INFO", "Exiting 3...2...1...\n");
    if (client.socket_id > 0) {
        space_free_space(&client.send_msg_buffer_space);
        space_free_space(&client.recv_msg_buffer_space);
        client.recv_msg_buffer.elements = NULL;
        client.send_msg_buffer.elements = NULL;

        shutdown(client.socket_id, SHUT_WR);
        char buf[1024] = {0};
        int n;
        do {
            n = read(client.socket_id, buf, sizeof(buf));
        } while (n > 0);

        if (n == 0) {
            tkbc_fprintf(stderr, "INFO", "Could not read any more data.\n");
        }
        if (n < 0) {
            tkbc_fprintf(stderr, "ERROR", "Reading failed: %s\n", strerror(errno));
        }

#ifdef _WIN32
        if (closesocket(client.socket_id) == -1) {

            tkbc_fprintf(stderr, "ERROR", "Could not close socket: %d\n", WSAGetLastError());
        }
        WSACleanup();
#else
        if (close(client.socket_id) == -1) {
            tkbc_fprintf(stderr, "ERROR", "Could not close socket: %s\n", strerror(errno));
        }
#endif
    }

    tkbc_mic_recorder_shutdown(env);
    tkbc_kite_recorder_shutdown(env);
    tkbc_music_destroy_all(env);
    if (env->rendering) {
        tkbc_ffmpeg_end(env, false);
    }
    tkbc_destroy_env(env);
    tkbc_assets_destroy();

    space_free_tspace();
    space_free_space(&assets.space);
    space_free_space(&connection_input_space);
    CloseWindow();
    tkbc_fprintf(stderr, "INFO", "EXITED SUCCESSFULLY.\n");
    return 0;
}

static void tkbc_close_client_socket(void) {
    if (client.socket_id <= 0) {
        return;
    }
#ifdef _WIN32
    shutdown(client.socket_id, SHUT_WR);
    closesocket(client.socket_id);
#else
    shutdown(client.socket_id, SHUT_WR);
    close(client.socket_id);
#endif
    client.socket_id = -1;
}

static void tkbc_client_reset_for_reconnect(Env *env) {
    tkbc_close_client_socket();

    space_free_space(&client.send_msg_buffer_space);
    space_free_space(&client.recv_msg_buffer_space);
    client.send_msg_buffer = (Message){0};
    client.recv_msg_buffer = (Message){0};
    client.send_msg_buffer_space = (Space){0};
    client.recv_msg_buffer_space = (Space){0};

    free(client.selected_kite_ids.elements);
    client.selected_kite_ids = (Kite_Ids){0};

    client.handshake_passed = false;
    client.script_amount = 0;
    client.kite_id = -1;
    received_hello = false;

    offline_mode = false;
    loading.active = false;
    disconnect.active = false;

    tkbc_clear_script_executions(env);
    tkbc_clear_ghost_kites(env);

    // Only drop the kites that belong to the old connection (the own kite and
    // other clients' kites, which a successful reconnect resends). Script
    // kites are kept: the scripts themselves are retained locally, and if
    // the reconnect fails and the client continues offline those scripts
    // still reference exactly these kite ids. Freeing them here left the
    // retained scripts executing against missing kites.
    {
        Space script_kite_space = {0};
        Kite_Ids script_kite_ids = {0};
        for (size_t i = 0; i < env->scripts.count; ++i) {
            Script *script = &env->scripts.elements[i];
            if (script->owned_kite_ids.count > 0) {
                space_dapc(&script_kite_space, &script_kite_ids, script->owned_kite_ids.elements,
                           script->owned_kite_ids.count);
            } else {
                // Legacy scripts without an ownership set: fall back to the
                // frame/position ids the collector derives for them.
                tkbc_collect_script_kite_ids(&script_kite_space, script, &script_kite_ids);
            }
        }

        Kite_Ids remove_kite_ids = {0};
        for (size_t i = 0; i < env->kite_array.count; ++i) {
            size_t kite_id = env->kite_array.elements[i].kite_id;
            if (!tkbc_contains_id(script_kite_ids, kite_id)) {
                tkbc_dap(&remove_kite_ids, kite_id);
            }
        }
        for (size_t i = 0; i < remove_kite_ids.count; ++i) {
            tkbc_remove_unordered_kite_from_list(&env->kite_array, remove_kite_ids.elements[i]);
        }

        free(remove_kite_ids.elements);
        space_free_space(&script_kite_space);
    }
}

/**
 * @brief Creates the local kite and state needed to run without a server
 * connection.
 *
 * @param env The global state of the application.
 */
static void offline_creation(Env *env) {
    // Generate a base kite that you can fly. The server doesn't provide you a
    // kite.
    Kite_State s = tkbc_init_kite();
    s.is_active = true;
    s.kite_id = CLIENT_BASE_ID;  // This is needed so that when parsing .kite files this id can not land in a script.
    client.kite_id = s.kite_id;
    s.is_kite_input_handler_active = true;
    client_kite = *s.kite;
    tkbc_kite_array_append(&env->kite_array, s);
    offline_mode = true;
    loading.active = false;
}

/**
 * @brief Runs one frame of the client by handling network messages, popups,
 * script playback and rendering. It represents the old pure offline application
 * that had no networking interface.
 *
 * @param env The global state of the application.
 * @return False when the application should close, otherwise true.
 */
bool tkbc_run(Env *env) {
    if (!offline_mode) {
        bool eof;
        bool queue_ok;
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("network messages");
            queue_ok = message_queue_handler(&eof);
            tkbc_profiler_end(prof);
        }
        if (!queue_ok) {
            if (client.kite_id == -1 && eof) {
                // Discard wrong messages before handshake at RELEASE time when assert is removed.
                // Currently that would be a bug in the server protocol implementation.
                assert(client.kite_id != -1);
                offline_creation(env);
            }
            if (eof) {
                disconnect.active = true;
                tkbc_remove_non_script_kites_except(&env->kite_array, (size_t) client.kite_id);
                tkbc_clear_script_executions(env);
                tkbc_clear_ghost_kites(env);
                Kite_State *local_kite_state = tkbc_get_kite_state_by_id(env, client.kite_id);
                if (local_kite_state) {
                    local_kite_state->is_kite_input_handler_active = true;
                }

                tkbc_close_client_socket();
            }
        }
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("send handler");
            bool sent = send_message_send_handler();
            tkbc_profiler_end(prof);
            offline_mode = !sent;
        }
    }

    if (tkbc_check_popup_interaction(&loading)) {
        return false;
    }

    int interaction = tkbc_check_popup_interaction(&disconnect);
    if (interaction == 1) {
        return false;
    } else if (interaction == -1) {
        disconnect.active = false;
        loading.active = false;
    } else if (interaction == 2) {
        tkbc_client_reset_for_reconnect(env);
        connection.active = true;
        return true;
    }

    if (loading.active) {
        tkbc_popup_resize(&loading);
        tkbc_draw_popup(&loading);
    } else {

        if (!offline_mode) {
            sending_script_handler();
        } else {
            // Offline Mode.
            if (env->script_setup) {
                // For detection if the begin and end is called correctly.
                env->script_setup = false;
                env->default_scripts_setup = true;
                env->default_scripts_seq = 0;
                tkbc__script_input(env);
                env->default_scripts_setup = false;
                env->default_scripts_amount = env->default_scripts_seq;

                env->scripts_parsed = true;

                // HACK disabling the default activeness just for offline is wrong.
                for (size_t k = 0; k < env->kite_array.count; ++k) {
                    if (env->kite_array.elements[k].kite_id == (size_t) client.kite_id) {
                        continue;
                    }
                    env->kite_array.elements[k].is_active = false;
                }

                tkbc_kite_array_start_position(env, &env->kite_array, env->window_width, env->window_height, false);

#ifndef RELEASE
                tkbc_debug_print_and_export_all_scripts(NULL, env, env->tkbc_dir);
#endif  // RELEASE
            }

            // Transport button toggle in offline mode (works even when menus are open).
            if (env->script_toggle_pending) {
                tkbc_toggle_all_script_executions(env);
                env->script_toggle_pending = false;
            }

            tkbc_update_all_script_executions(env);
        }

        tkbc_update_kites_for_resize_window(env);
        tkbc_camera_sync_viewport(&env->camera, tkbc_get_screen_width(), tkbc_get_screen_height());
        BeginMode2D(env->camera);
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("draw grid");
            tkbc_draw_grid_lines(env);
            tkbc_profiler_end(prof);
        }
        tkbc_draw_kite_array(env->kite_array, &env->camera);
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("draw ghost kites");
            tkbc_draw_ghost_kites(env);
            tkbc_profiler_end(prof);
        }
        EndMode2D();
        tkbc_draw_ui(env);
    }

    if (disconnect.active) {
        offline_mode = true;
        // Clearing for offline continuation.
        client.send_msg_buffer.count = 0;
        tkbc_popup_resize(&disconnect);
        tkbc_draw_popup(&disconnect);
    }
    return true;
}

/**
 * @brief Initializes the client either in online mode with a server connection
 * or in offline mode.
 *
 * @param env The global state of the application.
 * @param host The server host to connect to.
 * @param port The server port to connect to.
 */
void tkbc_init_online_or_offline_state(Env *env, const char *host, const char *port) {
    // This is deferred to allow window creation, asset loading and env init.
    client.socket_id = tkbc_client_socket_creation(host, port);
    if (client.socket_id == -1) {
        offline_mode = true;
    }

    if (offline_mode) {
        offline_creation(env);
    } else {
        loading.active = true;
        space_init_capacity(&client.send_msg_buffer_space, BUFFER_CAPACITY);
        space_init_capacity(&client.recv_msg_buffer_space, BUFFER_CAPACITY);
    }
}

/**
 * @brief Draws and handles the host and port text inputs of the connection
 * popup.
 *
 * @param env The global state of the application.
 * @param popup The connection popup that provides the layout and font.
 * @param host_default The initial host text.
 * @param port_default The initial port text.
 */
void tkbc_connection_input(Env *env, Popup *popup, const char *host_default, const char *port_default) {
    const int fields_count = 2;

    float box_width = popup->base.width / (fields_count + 1);
    float padding_width = box_width / (fields_count + 1);
    float adjust = box_width / 2;
    int segments = 20;
    float roundness = 0.1f;

    Rectangle host_input_box;
    {
        host_input_box.height = popup->base.height * 0.25;
        host_input_box.y = popup->base.y + popup->base.height / 2 - host_input_box.height / 2;
        host_input_box.width = box_width + adjust;
        host_input_box.x = popup->base.x + padding_width;
        DrawRectangleRounded(host_input_box, roundness, segments, TKBC_UI_LIGHTGRAY);
    }
    Text_Input *host_input = &connection_host_input;
    Text_Input *port_input = &connection_port_input;
    {
        static bool init = true;
        if (init) {
            init = false;
            tkbc_text_input_init(host_input, &connection_input_space, host_default);
            tkbc_text_input_init(port_input, &connection_input_space, port_default);
            host_input->cursor_pos = host_input->text.count;
        }

        host_input->box = host_input_box;
        host_input->font = popup->font;
        host_input->text_color = popup->text_color;
        host_input->font_size = popup->font_size;
    }

    Rectangle port_input_box;
    {
        port_input_box.height = popup->base.height * 0.25;
        port_input_box.y = popup->base.y + popup->base.height / 2 - port_input_box.height / 2;
        port_input_box.width = box_width - adjust;
        port_input_box.x = popup->base.x + popup->base.width - port_input_box.width - padding_width;
        DrawRectangleRounded(port_input_box, roundness, segments, TKBC_UI_LIGHTGRAY);
    }
    {
        port_input->box = port_input_box;
        port_input->font = popup->font;
        port_input->text_color = popup->text_color;
        port_input->font_size = popup->font_size;
    }

    // TAB (with or without SHIFT, there are only two fields) moves the
    // focus to the other input and selects its text, so typing right away
    // replaces the prefilled host/port instead of appending to it. The
    // global TAB keybind cannot fire while this popup is open because the
    // client loop skips the input handlers until it is answered.
    if (IsKeyPressed(KEY_TAB)) {
        Text_Input *next_input = host_input->is_active ? port_input : host_input;
        Text_Input *previous_input = host_input->is_active ? host_input : port_input;
        previous_input->is_active = false;
        previous_input->selection_start = SIZE_MAX;
        next_input->is_active = true;
        next_input->cursor_pos = next_input->text.count;
        next_input->selection_start = next_input->text.count > 0 ? 0 : SIZE_MAX;
    }

    tkbc_handle_text_input(host_input, &connection_input_space);
    port_input->is_active = !host_input->is_active;
    tkbc_handle_text_input(port_input, &connection_input_space);
    host_input->is_active = !port_input->is_active;
    env->text_input_active |= host_input->is_active || port_input->is_active;
}

/**
 * @brief Returns the host string, owned by the connection input's space.
 */
const char *tkbc_connection_host(void) {
    return tkbc_text_input_cstr(&connection_host_input);
}

/**
 * @brief Returns the port string, owned by the connection input's space.
 */
const char *tkbc_connection_port(void) {
    return tkbc_text_input_cstr(&connection_port_input);
}
