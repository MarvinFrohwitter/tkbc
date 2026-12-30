#include "tkbc-network-common.h"
#include "../choreographer/tkbc-asset-handler.h"
#include "../choreographer/tkbc-script-api.h"
#include "../choreographer/tkbc-script-handler.h"
#include "../choreographer/tkbc.h"
#include "../global/tkbc-utils.h"
#include "tkbc-servers-common.h"

#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern Env *env;
extern Assets assets;

/**
 * @brief The function resets the space and sets the elements ptr from the
 * message to NULL.
 *
 * @param space The arena style allocator.
 * @param message The dynamic arena of a message.
 */
void tkbc_reset_space_and_null_message(Space *space, Message *message) {
    memset(message, 0, sizeof(*message));
    space_reset_space(space);
}

/**
 * @brief The function assigns the given values to the passed state.
 *
 * @param state The kite_state that should be updated.
 * @param x The new x value of the kite center.
 * @param y The new y value of the kite center.
 * @param angle The new angle of the kite.
 * @param color The new color of the kite.
 * @param texture_id The uuid of the asset that should be used to display the
 * kite.
 * @param is_reversed If the kite should fly reverse by default.
 * @param is_active If the kite should be displayed on the screen.
 * @param is_script_kite Indicates if the kite is part of a script.
 */
void tkbc_assign_values_to_kitestate(Kite_State *state, float x, float y, float angle, Color color, UUID texture_id,
                                     bool is_reversed, bool is_active, bool is_script_kite) {
    tkbc_assign_values_to_kitestate_from_source(state, x, y, angle, color, texture_id, is_reversed, is_active,
                                                is_script_kite, -1, 0, tkbc_uuid_nil());
}

/**
 * @brief Returns a representative executing script id (the focused one).
 *
 * Several scripts can execute at once; the full membership test is
 * tkbc_script_id_is_executing(). This helper only tags ownerless snapshot
 * kites and reports whether any script view is active, so the focused
 * execution (falling back to the legacy single views) is enough.
 */
static UUID tkbc_active_script_id(void) {
    if (!env) {
        return tkbc_uuid_nil();
    }
    Script_Execution *focused = tkbc_focused_script_execution(env);
    if (focused) {
        return focused->script_id;
    }
    if (!tkbc_uuid_is_nil(env->server_script_id)) {
        return env->server_script_id;
    }
    if (env->script) {
        return env->script->id;
    }
    return tkbc_uuid_nil();
}

/**
 * @brief The function assigns the given values to the passed state and routes
 * direct remote edits of script kites into ghost kites.
 *
 * @param state The kite_state that should be updated.
 * @param x The new x value of the kite center.
 * @param y The new y value of the kite center.
 * @param angle The new angle of the kite.
 * @param color The new color of the kite.
 * @param texture_id The uuid of the asset that should be used to display the
 * kite.
 * @param is_reversed If the kite should fly reverse by default.
 * @param is_active If the kite should be displayed on the screen.
 * @param is_script_kite Indicates if the kite is part of a script.
 * @param source_kite_id The kite id of the remote client that produced the
 * update, or -1 if the update has no remote source.
 * @param controller_count The amount of clients that control the script kite
 * at the time the update was produced. A value of 2 or more turns a direct
 * remote edit into a ghost, because the original kite then belongs to another
 * local controller.
 * @param owner_script_id The owner script uuid carried by the wire kite
 *                        value, or the nil uuid when the sender supplied
 *                        none. A non-nil value is authoritative for the
 *                        stale-edit check: kite ids are per-side, so with
 *                        several scripts executing the owner often cannot
 *                        be derived from the local scripts/focused script.
 */
void tkbc_assign_values_to_kitestate_from_source(Kite_State *state, float x, float y, float angle, Color color,
                                                 UUID texture_id, bool is_reversed, bool is_active, bool is_script_kite,
                                                 ssize_t source_kite_id, size_t controller_count,
                                                 UUID owner_script_id) {
    // There should not be a single missing texture in here.
    // The nil uuid is reserved for the state where the pixel data is still
    // transferred inline, so it must never end up stored on a kite.
    assert(!tkbc_uuid_is_nil(texture_id));

    assert(state);

    // A direct remote edit of a script kite with more than one controller (a
    // SINGLE_KITE_UPDATE with a source client) never moves the local original
    // kite. The original is the kite this client displays and controls itself,
    // while the remote edit is shown as a ghost on every client except the one
    // that produced it (the server never echoes an update back to its sender).
    // This way every controlling client keeps its own original and sees all
    // other controlling clients as ghosts.
    //
    // With only one controller no ghost exists: every client applies the
    // update to the original kite as before. Free-fly kites are not shared
    // between clients either, so those updates also keep moving the original.
    //
    // A per-tick CLIENTKITES snapshot has no source client and keeps driving
    // the original kite, but it must never steal the local authority of a kite
    // this client controls. It does not create or clear ghosts, so a ghost
    // stays at the remote client's last position until it is explicitly
    // cleared (remote deselect, remote disconnect or script change/unload).
    //
    // A remote deactivation is still applied, which also releases the local
    // control below and removes the stale ghosts of that kite.
    //
    // Marvin Frohwitter 30.10.2026
    //
    // A direct remote edit is the only message that can revive a kite through
    // its is_active flag. Only kites of the view that is currently active are
    // allowed to become visible: script kites while a script is loaded,
    // free-fly kites after NO SCRIPT. This mirrors the server side guard and
    // also protects clients that are still draining updates sent before the
    // unload. env->script is the local source when a script was loaded here,
    // server_script_id covers scripts that arrived from the server.
    UUID active_script_id = tkbc_active_script_id();
    bool script_active = !tkbc_uuid_is_nil(active_script_id);

    // Kites created from a snapshot have no explicit owner yet. The wire
    // owner (when sent) is authoritative: kite ids are per-side, so local
    // membership usually cannot identify the owner of a snapshot kite, and
    // falling back to the focused script tags it wrongly whenever several
    // scripts execute at once. Only without a wire owner fall back to local
    // membership, then to the focused executing script.
    if (is_script_kite) {
        if (!tkbc_uuid_is_nil(owner_script_id)) {
            state->owner_script_id = owner_script_id;
        } else if (tkbc_uuid_is_nil(state->owner_script_id)) {
            UUID owner = tkbc_find_script_owner_for_kite(env, state->kite_id);
            state->owner_script_id = tkbc_uuid_is_nil(owner) ? active_script_id : owner;
        }
    }

    // A ghost keeps remote SINGLE_KITE_UPDATE messages in flight. When the
    // owning script stops executing those messages can still arrive and
    // would otherwise reactivate a kite of the removed script. Reject them
    // using the ownership recorded when the kite was generated: the edit is
    // stale exactly when its owner is not in the execution list anymore.
    // Snapshot (CLIENTKITES) assigns carry a wire owner too and are
    // rejected the same way: snapshots generated before a removal can
    // still be in flight when the local client already removed the script
    // (X button), and must not revive its kites.
    bool stale_script_edit = is_script_kite && !tkbc_uuid_is_nil(state->owner_script_id) &&
                             !tkbc_script_id_is_executing(env, state->owner_script_id) &&
                             (source_kite_id >= 0 || !tkbc_uuid_is_nil(owner_script_id));
    if (stale_script_edit) {
        // Record the script-kite flag even on this rejection path: a freshly
        // registered snapshot kite of a not-yet-executing script lands here,
        // and leaving the flag false would make the free-fly visibility
        // (tkbc_change_visibility_to_non_script_kites) treat it as a client
        // kite and show it after NO SCRIPT / last-timeline removal. The stale
        // check above already required the wire flag to be true.
        state->is_script_kite = true;
        state->is_active = false;
        state->is_kite_input_handler_active = false;
        tkbc_clear_ghost_kites_for_target(env, state->kite_id);
        return;
    }

    if (source_kite_id >= 0 && is_script_kite != script_active) {
        is_active = false;
    }

    bool has_local_authority = is_script_kite && state->is_script_kite && state->is_kite_input_handler_active;
    // While this script is being recorded into, a remote edit must not
    // spawn a new (ghost) kite: pressing keys to fly the kite records the
    // existing kite, so the edit is applied to that kite directly and it
    // is the one that lands in the final script.
    bool recording_this_script = env->kite_recorder.active && is_script_kite && state->is_script_kite &&
                                 (tkbc_uuid_equals(state->owner_script_id, env->kite_recorder.script_id) ||
                                  tkbc_uuid_equals(tkbc_find_script_owner_for_kite(env, state->kite_id),
                                                   env->kite_recorder.script_id));
    if (!recording_this_script && is_script_kite && source_kite_id >= 0 && controller_count >= 2 && is_active &&
        state->is_active) {
        if (is_active) {
            Kite_State *ghost = tkbc_update_or_create_ghost_kite(env, state, (int64_t) source_kite_id, x, y, angle);
            if (ghost) {
                // Mirror the appearance of the remote edit as well.
                ghost->kite->body_color = color;
                tkbc_set_kite_texture_id(ghost->kite, texture_id);
                ghost->is_kite_reversed = is_reversed;
            }
        }
        // The original stays at the position this client knows. The remote
        // edit is represented by the ghost above.
        x = state->kite->center.x;
        y = state->kite->center.y;
        angle = state->kite->angle;
    } else if (has_local_authority) {
        // A snapshot or a stale direct update must not overwrite a kite this
        // client currently controls locally.
        x = state->kite->center.x;
        y = state->kite->center.y;
        angle = state->kite->angle;
    }

    state->kite->center.x = x;
    state->kite->center.y = y;
    state->kite->angle = angle;
    state->kite->body_color = color;
    tkbc_set_kite_texture_id(state->kite, texture_id);
    state->is_kite_reversed = is_reversed;

    state->is_active = is_active;
    state->is_script_kite = is_script_kite;

    if (!is_active) {
        state->is_kite_input_handler_active = false;
        tkbc_clear_ghost_kites_for_target(env, state->kite_id);
    }

    tkbc_kite_update_internal(state->kite);
}

/**
 * @brief The function extracts the values that should belong to a kite out of
 * a received message payload.
 *
 * @param reader The Message that is scoped to the payload of one received
 * message.
 * @param kite_id -1 if the parsed kite values should be updated, if the values
 * should not be updated pass the kite_id.
 * @param parsed_id The kite_id that is parsed out.
 * @param source_kite_id The kite id of the remote client that produced the
 * update, or -1 if the payload did not carry one.
 * @param controller_count The amount of clients that controlled the kite when
 * the update was produced.
 * @return 1 if the kite values can be parsed out of the payload and is
 * updated, 2 every thing like 1 but the assigned texture is KITE_COLORIZER
 * because the parsed texture was not available, if the kite values are parsed
 * not updated -3 is returned,-2 is returned if a new kite is created with it's texture set to KITE_COLORIZER, -1 is
 * returned when a new kite is created out of the parsed_id with it's texture set to KITE_COLORIZER and 0 is returned if
 * the parsing has failed and no updates were made.
 */
int tkbc_parse_single_kite_value(Message *reader, ssize_t kite_id, size_t *parsed_id, ssize_t *source_kite_id,
                                 size_t *controller_count) {
    int ok = 1;

    float x, y, angle;
    Color color;
    bool is_reversed, is_active, is_script_kite, is_dual_line;

    UUID texture_id;
    UUID inline_texture_id;
    UUID parsed_owner_script_id = tkbc_uuid_nil();
    int texture_width, texture_height, texture_format, texture_data_size = 0;
    Space *data_space = space_get_tspace();
    unsigned char *texture_data = NULL;
    uint64_t parsed_source_kite_id = 0;
    uint64_t parsed_controller_count = 0;

    if (!tkbc_parse_message_kite_value(reader, parsed_id, &x, &y, &angle, &color, &texture_id, &texture_width,
                                       &texture_height, &texture_format, data_space, &texture_data, &texture_data_size,
                                       &inline_texture_id, &is_reversed, &is_active, &is_script_kite, &is_dual_line,
                                       &parsed_owner_script_id)) {

        check_return(0);
    }

    if (!tkbc_message_read_u64(reader, &parsed_source_kite_id)) {
        check_return(0);
    }

    if (!tkbc_message_read_u64(reader, &parsed_controller_count)) {
        check_return(0);
    }

    if (source_kite_id) {
        *source_kite_id = (ssize_t) parsed_source_kite_id;
    }
    if (controller_count) {
        *controller_count = (size_t) parsed_controller_count;
    }

    if (kite_id >= 0) {
        if ((size_t) kite_id == *parsed_id) {
            check_return(-3);
        }
    }

    // Append it under the uuid the originator assigned to it. Registering it
    // under a fresh uuid here would make this side believe the design is
    // unknown and add it a second time.
    if (tkbc_uuid_is_nil(texture_id)) {
        texture_id = tkbc_append_kite_image_and_kite_texture_with_id(texture_data, texture_data_size, texture_width,
                                                                     texture_height, texture_format, inline_texture_id,
                                                                     is_dual_line);
    }

    Asset *found = tkbc_find_asset_from_id(texture_id);
    if (!found) {
        texture_id = tkbc_get_colorizer_asset(is_dual_line)->id;
        ok = 2;
    }

    Kite_State *state = tkbc_get_kite_state_by_id(env, *parsed_id);
    if (state) {
        tkbc_assign_values_to_kitestate_from_source(state, x, y, angle, color, texture_id, is_reversed, is_active,
                                                    is_script_kite, (ssize_t) parsed_source_kite_id,
                                                    (size_t) parsed_controller_count, parsed_owner_script_id);
    } else {
        // In the client the missing kite should be handled because the server expects the client to have it so the
        // client lost it or hasn't registered one jet.
        // So for the client a new kite is registered.

        // This should never happen and is just for safety outer calling code relays on that handling.
        Kite_State state = tkbc_init_kite();
        if (kite_id == -1) {
            state.kite_id = env->kite_id_counter++;
            ok = -2;
        } else {
            state.kite_id = *parsed_id;
            ok = -1;
        }
        // This is the SINGLE_KITE_UPDATE path. A script kite that is unknown
        // here can only come from a stale edit (e.g. after a script change), so
        // never let such an edit bring a kite of the old view back to life.
        if (is_script_kite) {
            is_active = false;
        }
        tkbc_assign_values_to_kitestate(&state, x, y, angle, color, texture_id, is_reversed, is_active, is_script_kite);
        if (!tkbc_uuid_is_nil(parsed_owner_script_id)) {
            state.owner_script_id = parsed_owner_script_id;
        }
        tkbc_kite_array_append(&env->kite_array, state);
    }

check:
    space_reset_tspace();
    return ok;
}

/**
 * @brief Writes one MESSAGE_KITE_ARRAY_ORDER message carrying the given kite
 * array order and, per kite, its is_start_position_selected and is_active
 * (visibility) flags.
 *
 * @param message The message buffer that should receive the message.
 * @param space The allocator used to grow the message buffer.
 * @param kite_array The kite array whose order should be sent.
 */
void tkbc_message_write_kite_array_order(Message *message, Space *space, const Kite_States *kite_array) {
    size_t offset = tkbc_message_write_begin(message, space, MESSAGE_KITE_ARRAY_ORDER);
    tkbc_message_write_u64(message, space, (uint64_t) (kite_array ? kite_array->count : 0));
    if (kite_array) {
        for (size_t i = 0; i < kite_array->count; ++i) {
            tkbc_message_write_u64(message, space, (uint64_t) kite_array->elements[i].kite_id);
            tkbc_message_write_bool(message, space, kite_array->elements[i].is_start_position_selected);
            tkbc_message_write_bool(message, space, kite_array->elements[i].is_active);
        }
    }
    tkbc_message_write_end(message, offset);
}

/**
 * @brief Reads one MESSAGE_KITE_ARRAY_ORDER payload and applies it to the
 * given kite array (see tkbc_kite_array_apply_order()). The array stays
 * unchanged when the payload cannot be parsed completely.
 *
 * @param reader The message reader scoped to the order message.
 * @param kite_array The kite array that should receive the order.
 * @return True if the order was read and applied, otherwise false.
 */
bool tkbc_message_read_and_apply_kite_array_order(Message *reader, Kite_States *kite_array) {
    bool ok = true;
    size_t count = 0;
    if (!tkbc_message_read_u64(reader, &count)) {
        return false;
    }

    size_t *kite_ids = NULL;
    bool *is_start_position_selected = NULL;
    bool *is_active = NULL;
    if (count > 0) {
        kite_ids = malloc(count * sizeof(*kite_ids));
        is_start_position_selected = malloc(count * sizeof(*is_start_position_selected));
        is_active = malloc(count * sizeof(*is_active));
        if (kite_ids == NULL || is_start_position_selected == NULL || is_active == NULL) {
            check_return(false);
        }
    }

    for (size_t i = 0; i < count; ++i) {
        size_t kite_id = 0;
        if (!tkbc_message_read_u64(reader, &kite_id) ||
            !tkbc_message_read_bool(reader, &is_start_position_selected[i]) ||
            !tkbc_message_read_bool(reader, &is_active[i])) {
            check_return(false);
        }
        kite_ids[i] = kite_id;
    }

    tkbc_kite_array_apply_order(kite_array, kite_ids, is_start_position_selected, is_active, count);
check:
    free(kite_ids);
    free(is_start_position_selected);
    free(is_active);
    return ok;
}

/**
 * @brief The function can be used to construct the message script out of the
 * currently registered scripts. The result is directly written to the
 * send_message_queue ready to be send to the server.
 *
 * @param client The client where the message should be appended into the send buffer.
 * @param overwrite_was_send When true ignore the was_send flag in the Script type that indicates if the script was
 * already send once. This can be useful for sending all scripts that are currently registered.
 * @return True if the message script could be constructed, otherwise false.
 */
bool tkbc_message_script(Client *client, bool overwrite_was_send) {
    bool ok = true;

    // Scripts are never part of the handshake protocol. Defer them until the
    // handshake has passed (server: client answered HELLO and HELLO_PASSED
    // was queued; client: HELLO_PASSED was received), without consuming the
    // was_send flags so the send can still happen afterwards.
    if (!client->handshake_passed) {
        return true;
    }

    size_t total_amount_to_send = 0;
    size_t saved_count = client->send_msg_buffer.count;

    if (overwrite_was_send) {
        total_amount_to_send = env->scripts.count;
    } else {
        for (size_t i = 0; i < env->scripts.count; ++i) {
            if (env->scripts.elements[i].was_send) continue;
            // Live-editor scripts are still being assembled: sending them
            // now would register this id on the server with a half-edited
            // version, and every later (final) version would be skipped
            // there as already known. They are sent when finalized
            // (tkbc_live_editor_finalize queues the update) or by an
            // explicit menu re-send, which uses the pending queues.
            if (env->scripts.elements[i].is_live) continue;
            total_amount_to_send += 1;
        }
    }

    if (total_amount_to_send == 0) {
        check_return(true);
    }

    {
        size_t payload_offset =
            tkbc_message_write_begin(&client->send_msg_buffer, &client->send_msg_buffer_space, MESSAGE_SCRIPT_AMOUNT);
        tkbc_message_write_u64(&client->send_msg_buffer, &client->send_msg_buffer_space,
                               (uint64_t) total_amount_to_send);
        tkbc_message_write_end(&client->send_msg_buffer, payload_offset);
    }

    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (!overwrite_was_send) {
            if (env->scripts.elements[i].was_send || env->scripts.elements[i].is_live) continue;
        }
        if (!tkbc_message_append_script(&client->send_msg_buffer_space, &client->send_msg_buffer,
                                        env->scripts.elements[i].id)) {
            tkbc_fprintf(stderr, "ERROR", "The script could not be appended to the message.\n");
            check_return(false);
        }

        env->scripts.elements[i].was_send = true;
    }
check:
    if (!ok) {
        // Abort the complete sending of all scripts.
        client->send_msg_buffer.count = saved_count;
    }
    return ok;
}

static bool tkbc_write_frames_node(Space *space, Message *message, const Frames *frames) {
    tkbc_message_write_u64(message, space, (uint64_t) frames->frames_index);
    tkbc_message_write_u8(message, space, (uint8_t) frames->mode);
    tkbc_message_write_u64(message, space, (uint64_t) frames->count);

    for (size_t k = 0; k < frames->count; ++k) {
        const Frame_Element *element = &frames->elements[k];
        if (element->kind == FRAME_NODE_FRAMES) {
            tkbc_message_write_u8(message, space, 2);
            if (!tkbc_write_frames_node(space, message, element->as.frames)) {
                return false;
            }
            continue;
        }

        tkbc_message_write_u8(message, space, 1);
        const Frame *frame = &element->as.frame;
        tkbc_message_write_u64(message, space, (uint64_t) frame->index);
        tkbc_message_write_bool(message, space, frame->finished);
        tkbc_message_write_u8(message, space, (uint8_t) frame->kind);

        static_assert(ACTION_KIND_COUNT == 9, "NOT ALL THE Action_Kinds ARE IMPLEMENTED");
        switch (frame->kind) {
        case ACTION_KITE_QUIT:
        case ACTION_KITE_WAIT: {
        } break;
        case ACTION_KITE_MOVE:
        case ACTION_KITE_MOVE_ADD: {
            Move_Action action = frame->action.as_move;
            tkbc_message_write_f32(message, space, action.position.x);
            tkbc_message_write_f32(message, space, action.position.y);
        } break;
        case ACTION_KITE_ROTATION:
        case ACTION_KITE_ROTATION_ADD: {
            Rotation_Action action = frame->action.as_rotation;
            tkbc_message_write_f32(message, space, action.angle);
        } break;
        case ACTION_KITE_TIP_ROTATION:
        case ACTION_KITE_TIP_ROTATION_ADD: {
            Tip_Rotation_Action action = frame->action.as_tip_rotation;
            if (!tkbc_is_valid_tip(action.tip)) {
                assert(0 && "INVALID TIP in tkbc_message_append_script()");
                return false;
            }
            tkbc_message_write_u8(message, space, (uint8_t) action.tip);
            tkbc_message_write_f32(message, space, action.angle);
        } break;
        default: {
            assert(0 && "UNREACHABLE tkbc_message_append_script()");
            return false;
        }
        }

        tkbc_message_write_f32(message, space, frame->duration);

        // The kite ids count is always written, even when it is 0, so
        // the receiver never has to guess whether the list is there.
        const Kite_Ids *kite_ids = &frame->kite_id_array;
        tkbc_message_write_u64(message, space, (uint64_t) kite_ids->count);
        for (size_t id = 0; id < kite_ids->count; ++id) {
            tkbc_message_write_u64(message, space, (uint64_t) kite_ids->elements[id]);
        }
    }
    return true;
}

/**
 * @brief The function appends the script found from the given script_id in
 * the scripts to the given message structure.
 *
 * @param space The arena style allocator.
 * @param message The message structure where the data should be appended in.
 * @param script_id The script number the should be appended.
 * @return True if the script was found and is correctly appended, otherwise
 * false.
 */
bool tkbc_message_append_script(Space *space, Message *message, UUID script_id) {
    size_t payload_offset = tkbc_message_write_begin(message, space, MESSAGE_SCRIPT);

    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (!tkbc_uuid_equals(env->scripts.elements[i].id, script_id)) {
            continue;
        }
        Script *script = &env->scripts.elements[i];

        tkbc_message_write_uuid(message, space, script_id);

        const char *script_name = tkbc_script_name(script);
        tkbc_message_write_c_string(message, space, script_name);

        // The original non-upscaled script: the receiver upscales and
        // bakes locally, so it can still be saved in its original form and
        // the message stays small no matter how many per-tick slices the
        // live timeline holds.

        tkbc_redirect_script_elements(script);
        tkbc_message_write_u64(message, space, (uint64_t) script->original_count);
        for (size_t j = 0; j < script->original_count; ++j) {
            if (!tkbc_write_frames_node(space, message, &script->original_elements[j])) {
                tkbc_remove_redirect_script_elements(script);
                message->count = payload_offset;
                return false;
            }
        }

        tkbc_remove_redirect_script_elements(script);

        // Orphan kites: generated for this script but never referenced by a
        // frame action. They are not part of any frame's kite_id_array, so the
        // receiver would never generate them from the frames alone. Transmit
        // them explicitly (id + start position) so every side creates them,
        // shows them with the loaded script and deletes them with it.
        Space orphan_space = {0};
        Kite_Positions orphan_positions = {0};
        tkbc_collect_script_orphan_kite_positions(&orphan_space, script, &orphan_positions);
        tkbc_message_write_u64(message, space, (uint64_t) orphan_positions.count);
        for (size_t oi = 0; oi < orphan_positions.count; ++oi) {
            const Kite_Position *kp = &orphan_positions.elements[oi];
            tkbc_message_write_u64(message, space, (uint64_t) kp->kite_id);
            tkbc_message_write_f32(message, space, kp->position.x);
            tkbc_message_write_f32(message, space, kp->position.y);
            tkbc_message_write_f32(message, space, kp->angle);
        }
        space_free_space(&orphan_space);

        tkbc_message_write_end(message, payload_offset);
        return true;
    }

    // Rewind the partially written message so the caller can abort cleanly.
    message->count = payload_offset;
    return false;
}

/**
 * @brief The function parses an image block out of a message payload.
 *
 * The wire always carries a compressed PNG. Both sides keep those bytes: the
 * server only forwards them, and the client decodes them temporarily when it
 * creates the GPU texture. Keeping them compressed avoids a full RGBA buffer
 * (~84 MB per CE_NG design) for every received design.
 *
 * @param reader The Message that is scoped to the payload of one received
 * message.
 * @param data_space The space for allocating image data.
 * @param data Pointer to store the parsed image data.
 * @param data_size Pointer to store the byte count of data.
 * @param width Pointer to store the image width.
 * @param height Pointer to store the image height.
 * @param format Pointer to store the resulting pixel format.
 * @param texture_id Pointer to store the uuid the originator assigned to the
 * design.
 * @return True if the image was parsed successfully, otherwise false.
 */
bool tkbc_parse_image(Message *reader, Space *data_space, unsigned char **data, int *data_size, int *width, int *height,
                      int *format, UUID *texture_id, bool *is_dual_line) {
    if (!tkbc_message_read_uuid(reader, texture_id)) {
        return false;
    }

    if (!tkbc_message_read_bool(reader, is_dual_line)) {
        return false;
    }

    if (!tkbc_message_read_s32(reader, width)) {
        return false;
    }
    if (!tkbc_message_read_s32(reader, height)) {
        return false;
    }

    int encoding = 0;
    if (!tkbc_message_read_s32(reader, &encoding) || encoding != TKBC_IMAGE_ENCODING_PNG) {
        return false;
    }
    if (!tkbc_message_read_s32(reader, data_size)) {
        return false;
    }

    if (*width <= 0 || *height <= 0 || *data_size <= 0 || *data_size > (64 * 1024 * 1024)) {
        return false;
    }
    uint64_t pixels = (uint64_t) (uint32_t) *width * (uint32_t) *height;
    if (pixels > (uint64_t) INT_MAX / 4) {
        return false;
    }

    *data = space_malloc(data_space, (size_t) *data_size);
    if (!*data) {
        return false;
    }
    if (!tkbc_message_read_bytes(reader, *data, (size_t) *data_size)) {
        return false;
    }

    *format = TKBC_IMAGE_FORMAT_COMPRESSED_PNG;
    return true;
}

/**
 * @brief The function parses all values of a single kite value block out of a
 * message payload.
 *
 * @param reader The Message that is scoped to the payload of one received
 * message.
 * @param kite_id The id the corresponding parsed value is assigned to.
 * @param x The x position the corresponding parsed value is assigned to.
 * @param y The y position the corresponding parsed value is assigned to.
 * @param angle The angle the corresponding parsed value is assigned to.
 * @param color The color the corresponding parsed value is assigned to.
 * @param texture_id The uuid that identifies the texture asset in the global
 * assets. The nil uuid means the pixel data is transferred inline and still
 * has to be appended by the caller via
 * tkbc_append_kite_image_and_kite_texture_with_id.
 * @param texture_width The width of the texture.
 * @param texture_height The height of the texture.
 * @param texture_format The format of the texture.
 * @param data_space The space for allocating texture data.
 * @param texture_data Pointer to store the texture data.
 * @param texture_data_size Pointer to store the byte count of texture_data.
 * @param inline_texture_id Pointer to store the uuid that the originator
 * assigned to the inlined image. It is only meaningful when texture_id came
 * back as the nil uuid, so the caller can store the image under that very uuid
 * instead of registering it as a new asset.
 * @param is_reversed If the kite should fly reverse by default.
 * @param is_active If the kite should be displayed on the screen.
 * @param is_script_kite If the kite is part of a script.
 * @param owner_script_id Receives the owner script uuid carried by the wire
 *                        value (nil for free-fly kites).
 * @return True if all values have been parsed correctly and are assigned,
 * otherwise false.
 */
bool tkbc_parse_message_kite_value(Message *reader, size_t *kite_id, float *x, float *y, float *angle, Color *color,
                                   UUID *texture_id, int *texture_width, int *texture_height, int *texture_format,
                                   Space *data_space, unsigned char **texture_data, int *texture_data_size,
                                   UUID *inline_texture_id, bool *is_reversed, bool *is_active, bool *is_script_kite,
                                   bool *is_dual_line, UUID *owner_script_id) {
    uint64_t kid;
    if (!tkbc_message_read_u64(reader, &kid)) {
        return false;
    }
    *kite_id = kid;

    if (!tkbc_message_read_f32(reader, x)) {
        return false;
    }
    if (!tkbc_message_read_f32(reader, y)) {
        return false;
    }
    if (!tkbc_message_read_f32(reader, angle)) {
        return false;
    }

    uint32_t color_number;
    if (!tkbc_message_read_u32(reader, &color_number)) {
        return false;
    }
    *color = tkbc_uint32_t_to_color(color_number);

    if (!tkbc_message_read_uuid(reader, texture_id)) {
        return false;
    }

    if (tkbc_uuid_is_nil(*texture_id)) {
        // The inlined image block carries the uuid of the originator. It is
        // handed back separately so the caller can store the image under that
        // very uuid instead of appending it as a brand new asset.
        if (!tkbc_parse_image(reader, data_space, texture_data, texture_data_size, texture_width, texture_height,
                              texture_format, inline_texture_id, is_dual_line)) {
            return false;
        }
    } else {
        *inline_texture_id = tkbc_uuid_nil();
    }

    if (!tkbc_message_read_bool(reader, is_reversed)) {
        return false;
    }
    if (!tkbc_message_read_bool(reader, is_active)) {
        return false;
    }
    if (!tkbc_message_read_bool(reader, is_script_kite)) {
        return false;
    }
    UUID parsed_owner_script_id;
    if (!tkbc_message_read_uuid(reader, &parsed_owner_script_id)) {
        return false;
    }
    if (owner_script_id) {
        *owner_script_id = parsed_owner_script_id;
    }
    return true;
}

/**
 * @brief The function appends the MESSAGE_SCRIPT_TOGGLE
 */
void tkbc_message_append_script_toggle(Message *message_buffer, Space *space) {
    size_t offset = tkbc_message_write_begin(message_buffer, space, MESSAGE_SCRIPT_TOGGLE);
    tkbc_message_write_end(message_buffer, offset);
}

/**
 * @brief Appends a MESSAGE_SCRIPT_TOGGLE for one specific execution.
 */
void tkbc_message_append_script_toggle_for(Message *message_buffer, Space *space, UUID script_id) {
    size_t offset = tkbc_message_write_begin(message_buffer, space, MESSAGE_SCRIPT_TOGGLE);
    tkbc_message_write_uuid(message_buffer, space, script_id);
    tkbc_message_write_end(message_buffer, offset);
}

/**
 * @brief Appends a MESSAGE_SCRIPT_NEXT execution-list change (add, remove
 * or clear) for the server.
 */
void tkbc_message_append_script_next(Message *message_buffer, Space *space, uint8_t action, UUID script_id) {
    size_t offset = tkbc_message_write_begin(message_buffer, space, MESSAGE_SCRIPT_NEXT);
    tkbc_message_write_u8(message_buffer, space, action);
    tkbc_message_write_uuid(message_buffer, space, script_id);
    tkbc_message_write_end(message_buffer, offset);
}
