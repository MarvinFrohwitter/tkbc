#include "../../../external/space/space.h"
#include "../../choreographer/tkbc-script-api.h"
#include "../../choreographer/tkbc-script-handler.h"
#include "../../global/tkbc-types.h"
#include "../poll-server.h"
#include "../tkbc-servers-common.h"
#include "tkbc-messages.h"

#include <stdbool.h>

/**
 * @brief Handles a SCRIPT_NEXT message by changing the server's execution
 * list: ADD starts (or restarts) the named script alongside the already
 * executing ones, REMOVE stops just the named one and CLEAR stops all of
 * them. The affected execution is announced to every client with
 * SCRIPT_META_DATA (executing true/false, nil for CLEAR) followed by a
 * CLIENTKITES snapshot, so all sides show exactly the executing scripts'
 * timelines and kites.
 *
 * @param reader The Message that is scoped to the payload of one received
 * message.
 * @return True if the change was handled, otherwise false.
 */
bool tkbc_messages_script_next(Message *reader) {
    uint8_t action = SCRIPT_EXECUTION_ADD;
    UUID script_id;

    // Older senders wrote only the uuid (meaning ADD); the action byte is
    // present whenever the payload is longer than a bare uuid.
    if (reader->count - reader->i > sizeof(script_id.bytes)) {
        if (!tkbc_message_read_u8(reader, &action)) {
            return false;
        }
    }
    if (!tkbc_message_read_uuid(reader, &script_id)) {
        return false;
    }

    switch (action) {
    case SCRIPT_EXECUTION_ADD: {
        if (tkbc_uuid_is_nil(script_id)) {
            return true;
        }
        if (!tkbc_find_script_by_id(env, script_id)) {
            char script_id_cstr[37];
            tkbc_uuid_to_string(script_id, script_id_cstr);
            tkbc_fprintf(stderr, "WARNING", "Could not execute script: %s not found!\n", script_id_cstr);
            return true;
        }

#ifdef TKBC_SERVER
        // Release local control of this script's kites: they are about to
        // jump to their fresh start positions. Selections of the other
        // executing scripts stay intact.
        tkbc_server_clear_kite_selections_for_script(script_id);
#endif
        // NOTE: Partially played scripts should not restore their old
        // state, because more than one player could interact with the same
        // script controlling and it could get very wired. A fresh load
        // (like the former single-script NEXT) is the defined behavior.
        if (!tkbc_add_script_execution(env, script_id, true)) {
            char script_id_cstr[37];
            tkbc_uuid_to_string(script_id, script_id_cstr);
            tkbc_fprintf(stderr, "WARNING", "Could not load script: %s\n", script_id_cstr);
            return true;
        }

#ifdef TKBC_SERVER
        {
            Script_Execution *execution = tkbc_find_script_execution(env, script_id);
            if (execution) {
                tkbc_message_script_meta_data_write_to_all_send_msg_buffers_for_execution(execution);
            }
        }
        tkbc_message_clientkites_write_to_all_send_msg_buffers(false);
#endif
        return true;
    }
    case SCRIPT_EXECUTION_REMOVE: {
#ifdef TKBC_SERVER
        if (tkbc_uuid_is_nil(script_id)) {
            // REMOVE with a nil id is the old NO SCRIPT: stop everything.
            tkbc_server_clear_all_kite_selections(true, -1);
            tkbc_clear_script_executions(env);
            tkbc_message_script_meta_data_write_to_all_send_msg_buffers(tkbc_uuid_nil(), 0, 0, true);
            tkbc_message_clientkites_write_to_all_send_msg_buffers(false);
            return true;
        }
        tkbc_server_clear_kite_selections_for_script(script_id);
        if (tkbc_remove_script_execution(env, script_id)) {
            tkbc_message_script_meta_data_write_to_all_send_msg_buffers_for_removed(script_id);
            tkbc_message_clientkites_write_to_all_send_msg_buffers(false);
        }
#else
        tkbc_remove_script_execution(env, script_id);
#endif
        return true;
    }
    case SCRIPT_EXECUTION_CLEAR: {
#ifdef TKBC_SERVER
        tkbc_server_clear_all_kite_selections(true, -1);
#endif
        tkbc_clear_script_executions(env);
#ifdef TKBC_SERVER
        tkbc_message_script_meta_data_write_to_all_send_msg_buffers(tkbc_uuid_nil(), 0, 0, true);
        tkbc_message_clientkites_write_to_all_send_msg_buffers(false);
#endif
        return true;
    }
    default:
        tkbc_fprintf(stderr, "ERROR", "Unknown SCRIPT_NEXT action: %u\n", action);
        return false;
    }
}
