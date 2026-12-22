#include "../../../external/space/space.h"
#include "../../global/tkbc-types.h"
#include "../tkbc-servers-common.h"
#include "tkbc-messages.h"

#include "../../choreographer/tkbc-script-handler.h"
#include "../../choreographer/tkbc.h"

#include <stdbool.h>
extern Client client;

/**
 * @brief Hands this client's own connection kite back to the non-script
 * state: visible and with its input handler active. That covers the plain
 * free-fly kite and a connection kite that a "Live Script" had borrowed
 * (it is literally moved into that script while it executes; with no
 * execution left it must show in the non-script state again). A kite of a
 * regular script stays hidden.
 */
static void tkbc_restore_own_non_script_kite(void) {
    if (client.kite_id < 0) {
        return;
    }
    Kite_State *own = tkbc_get_kite_state_by_id(env, (size_t) client.kite_id);
    if (own && (!own->is_script_kite || tkbc_is_client_live_script_kite(env, own))) {
        own->is_script_kite = false;
        own->owner_script_id = tkbc_uuid_nil();
        own->is_active = true;
        // Stay false while a script plays or a timeline is interacted with;
        // the timeline sync re-activates the handler once that ends.
        own->is_kite_input_handler_active =
            !tkbc_timeline_input_inhibited(env) && !tkbc_timeline_interaction_active(env);
    }
}

/**
 * @brief The function parses the script meta data message that contains one
 * execution of the server: its script id, frames count and index, its
 * play/pause state, its optional timestamps and whether it is executing.
 * Executing entries are upserted into the mirrored execution list (one
 * timeline bar each); a non-executing entry removes just that script's
 * timeline; the nil id clears the whole list.
 *
 * @param reader The Message that is scoped to the payload of one received
 * message.
 * @return Returns true if the message was parsed successfully, otherwise false.
 */
bool tkbc_messages_script_meta_data(Message *reader) {
    UUID parsed_id;
    uint64_t parsed_count = 0;
    uint64_t parsed_index = 0;

    if (!tkbc_message_read_uuid(reader, &parsed_id)) {
        return false;
    }
    if (!tkbc_message_read_u64(reader, &parsed_count)) {
        return false;
    }
    if (!tkbc_message_read_u64(reader, &parsed_index)) {
        return false;
    }
    bool parsed_finished = true;
    // Optional for backward compatibility with older senders.
    if (reader->i < reader->count) {
        if (!tkbc_message_read_bool(reader, &parsed_finished)) {
            return false;
        }
    }

    // Optional trailing script timestamps (seconds at frames_index and in
    // total) sent by newer servers when they execute the script. Older
    // servers stop after the finished bool (or after the timestamps); then
    // the times stay invalid and the timeline derives them locally.
    float parsed_elapsed = 0.0f;
    float parsed_duration = 0.0f;
    bool parsed_times_valid = false;
    bool parsed_executing = !tkbc_uuid_is_nil(parsed_id);
    size_t remaining = reader->count - reader->i;
    if (remaining >= 9) {
        float elapsed_value = 0.0f;
        float duration_value = 0.0f;
        if (tkbc_message_read_f32(reader, &elapsed_value) && tkbc_message_read_f32(reader, &duration_value)) {
            // Reject negative and NaN values from a broken peer; a duration
            // behind the elapsed time is clamped up to it.
            if (elapsed_value >= 0.0f && duration_value >= 0.0f) {
                parsed_elapsed = elapsed_value;
                parsed_duration = duration_value < elapsed_value ? elapsed_value : duration_value;
                parsed_times_valid = true;
            }
        }
        if (reader->i < reader->count) {
            if (!tkbc_message_read_bool(reader, &parsed_executing)) {
                return false;
            }
        }
    } else if (remaining == 1) {
        if (!tkbc_message_read_bool(reader, &parsed_executing)) {
            return false;
        }
    }

    // The nil id clears every execution (the former NO SCRIPT broadcast):
    // drop the whole mirrored list and restore the free-fly view.
    if (tkbc_uuid_is_nil(parsed_id)) {
        tkbc_clear_script_executions(env);
        tkbc_clear_ghost_kites(env);
        // tkbc_clear_script_executions already restored the non-script
        // visibility. Keep the local client's own free-fly kite selected.
        tkbc_restore_own_non_script_kite();
        return true;
    }

    // A stopped execution removes only its own timeline; the other
    // executions keep running (their kites stay visible).
    if (!parsed_executing) {
        tkbc_remove_script_execution(env, parsed_id);
        if (env->script_executions.count == 0) {
            // No execution is left (this also covers the originating client,
            // which already removed its mirror entry on the X click): back
            // to the free-fly no-script view, like the nil broadcast above,
            // including re-selecting the local client's own kite.
            tkbc_clear_ghost_kites(env);
            tkbc_restore_own_non_script_kite();
        }
        return true;
    }

    bool was_empty = env->script_executions.count == 0;
    Script_Execution *execution = tkbc_find_script_execution(env, parsed_id);
    bool is_new = execution == NULL;
    if (is_new) {
        Script_Execution entry = {0};
        entry.script_id = parsed_id;
        entry.mirror_only = true;
        entry.finished = parsed_finished;
        entry.frames_count = (size_t) parsed_count;
        entry.frames_index = (size_t) parsed_index;
        entry.elapsed = parsed_elapsed;
        entry.duration = parsed_duration;
        entry.times_valid = parsed_times_valid;
        tkbc_dap(&env->script_executions, entry);
        // The newest execution becomes the focused one the legacy views
        // mirror (scrub keys, combined transport, kite input gating).
        env->focused_execution = env->script_executions.count - 1;
        execution = &env->script_executions.elements[env->focused_execution];

        // A newly mirrored "Live Script" starts with its kite input desired
        // (the activation at the end of this handler and the play/stop sync
        // honor this captured state from here on).
        if (tkbc_script_is_client_live_script(tkbc_find_script_by_id(env, parsed_id))) {
            env->timeline_input_was_active = true;
        }

        if (was_empty) {
            // The first executing script: from here visibility is
            // server-driven, the per-tick snapshots show exactly the
            // executing kites. Start blank so stale local script kites
            // (which use different per-side ids) cannot linger.
            tkbc_clear_ghost_kites(env);
            for (size_t i = 0; i < env->kite_array.count; ++i) {
                env->kite_array.elements[i].is_active = false;
                env->kite_array.elements[i].is_kite_input_handler_active = false;
            }
        }
    } else {
        execution->finished = parsed_finished;
        execution->frames_count = (size_t) parsed_count;
        execution->frames_index = (size_t) parsed_index;
        execution->elapsed = parsed_elapsed;
        execution->duration = parsed_duration;
        execution->times_valid = parsed_times_valid;
    }

    // The legacy server view mirrors the focused execution.
    if (tkbc_focused_script_execution(env) == execution) {
        env->server_script_id = execution->script_id;
        env->server_script_frames_count = execution->frames_count;
        env->server_script_frames_index = execution->frames_index;
        env->server_script_elapsed = execution->elapsed;
        env->server_script_duration = execution->duration;
        env->server_script_times_valid = execution->times_valid;
        env->script_finished = execution->finished;
    }

    // Directly activate this client's own kite of an executing "Live Script"
    // (the new-execution branch above cleared every input handler). Kites
    // that only arrive with the following snapshot are activated on receipt.
    if (client.kite_id >= 0) {
        tkbc_activate_client_live_script_kite(env, parsed_id, (size_t) client.kite_id);
    }

    return true;
}
