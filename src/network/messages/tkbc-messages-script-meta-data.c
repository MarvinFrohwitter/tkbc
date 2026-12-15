#include "../../../external/space/space.h"
#include "../../global/tkbc-types.h"
#include "../tkbc-servers-common.h"
#include "tkbc-messages.h"

#include "../../choreographer/tkbc-script-handler.h"
#include "../../choreographer/tkbc.h"

#include <stdbool.h>
extern Client client;

/**
 * @brief The function parses the script meta data message that contains the
 * script id, the frames count and the frames index and updates the server
 * script values in the environment.
 *
 * @param reader The Message that is scoped to the payload of one received
 * message.
 * @return Returns true if the message was parsed successfully, otherwise false.
 */
bool tkbc_messages_script_meta_data(Message *reader) {
    UUID previous_id = env->server_script_id;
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
    // servers stop after the finished bool; then the times stay invalid and
    // the timeline derives them locally from the received script frames.
    float parsed_elapsed = 0.0f;
    float parsed_duration = 0.0f;
    bool parsed_times_valid = false;
    if (reader->i < reader->count) {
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
    }

    // Reset through the shared helper so the local view, the frame cursor
    // and the finished flag are cleared in one place. Afterwards the parsed
    // server tracking is applied on the clean state.
    tkbc_unload_script(env);
    env->server_script_id = parsed_id;
    env->server_script_frames_count = parsed_count;
    env->server_script_frames_index = parsed_index;
    env->server_script_elapsed = parsed_elapsed;
    env->server_script_duration = parsed_duration;
    env->server_script_times_valid = parsed_times_valid;
    env->script_finished = parsed_finished;

    if (tkbc_uuid_is_nil(parsed_id)) {
        tkbc_clear_ghost_kites(env);
        // Restore non-script kite visibility, but do not grant input-handler
        // control to other clients' kites (only the local client may select its own).
        tkbc_change_visibility_to_non_script_kites(env);
        // Keep the local client's own free-fly kite selected after a script unload.
        if (client.kite_id >= 0) {
            Kite_State *own = tkbc_get_kite_state_by_id(env, (size_t) client.kite_id);
            if (own && !own->is_script_kite) {
                own->is_active = true;
                own->is_kite_input_handler_active = true;
            }
        }
    } else if (tkbc_uuid_is_nil(previous_id) || !tkbc_uuid_equals(previous_id, parsed_id)) {
        // The server started executing a (new) script: from here visibility
        // is server-driven, the per-tick snapshots show exactly the executing
        // kites. Start blank so stale local script kites (which use different
        // per-side ids) cannot linger next to them.
        tkbc_clear_ghost_kites(env);
        for (size_t i = 0; i < env->kite_array.count; ++i) {
            env->kite_array.elements[i].is_active = false;
            env->kite_array.elements[i].is_kite_input_handler_active = false;
        }
    }

    return true;
}
