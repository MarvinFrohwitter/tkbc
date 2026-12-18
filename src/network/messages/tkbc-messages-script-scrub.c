#include "../../../external/space/space.h"
#include "../../choreographer/tkbc-script-handler.h"
#include "../../global/tkbc-types.h"
#include "../poll-server.h"
#include "../tkbc-servers-common.h"
#include "tkbc-messages.h"

#include <stdbool.h>
#include <stdlib.h>

/**
 * @brief Handles a SCRIPT_SCRUB message by jumping one execution's timeline
 * to an absolute frame index.
 *
 * The client maps its timeline mouse position (of the one bar being
 * dragged) onto the upscaled per-tick timeline and sends the script id
 * together with the target frames_index, so scrubbing works continuously
 * even inside the animation between script keyframes, independently for
 * every executing script. A bare index (older senders) targets the
 * focused execution.
 *
 * @param reader The Message that is scoped to the payload of one received
 * message.
 * @return True if the scrub was executed (or safely ignored), otherwise false.
 */
bool tkbc_messages_script_scrub(Message *reader) {
    UUID script_id = tkbc_uuid_nil();
    uint64_t target_index = 0;

    size_t remaining = reader->count - reader->i;
    if (remaining > sizeof(uint64_t)) {
        if (!tkbc_message_read_uuid(reader, &script_id)) {
            return false;
        }
    }
    if (!tkbc_message_read_u64(reader, &target_index)) {
        return false;
    }

    if (tkbc_uuid_is_nil(script_id)) {
        Script_Execution *focused = tkbc_focused_script_execution(env);
        if (focused) {
            script_id = focused->script_id;
        } else if (env->script) {
            script_id = env->script->id;
        }
    }

    Script_Execution *execution = tkbc_find_script_execution(env, script_id);
    Script *script = tkbc_find_script_by_id(env, script_id);
    if (!execution || !script || script->count == 0) {
        // No (longer) executing script addressed: nothing to scrub.
        return true;
    }

    // Scrubbing operates on the legacy views, so focus the addressed
    // execution first; tkbc_scrub_to_index captures the result back.
    tkbc_focus_script_execution(env, script_id);
    tkbc_scrub_to_index(env, (size_t) target_index);
    execution = tkbc_find_script_execution(env, script_id);

    // This parsing function is just used in the server but liked in the client as
    // well so just a simple guard for compilation.
#ifdef TKBC_SERVER
    if (execution) {
        tkbc_message_script_meta_data_write_to_all_send_msg_buffers_for_execution(execution);
    }
    // The scrub pauses execution (finished), so no regular per-tick kite
    // broadcast follows. Push the jumped positions explicitly, otherwise
    // clients would move the slider but keep stale kite positions.
    tkbc_message_clientkites_write_to_all_send_msg_buffers(false);
#endif

    return true;
}
