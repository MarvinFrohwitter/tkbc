#ifndef TKBC_INTERFACE_H
#define TKBC_INTERFACE_H

#include "../tkbc-message.h"

// Image encodings used by the wire "image" block.
#define TKBC_IMAGE_ENCODING_PNG 1

// What a MESSAGE_SCRIPT_NEXT asks the server to do with its execution list.
// Several scripts execute at the same time; ADD appends (or restarts) one
// execution without touching the others, REMOVE stops one, CLEAR stops all.
typedef enum {
    SCRIPT_EXECUTION_ADD = 0,
    SCRIPT_EXECUTION_REMOVE = 1,
    SCRIPT_EXECUTION_CLEAR = 2,
} Script_Execution_Action;

// name -> payload, see the PROTOCOL section below for the wire format.
typedef enum {
    MESSAGE_ZERO = 0,
    MESSAGE_HELLO,
    MESSAGE_HELLO_PASSED,

    MESSAGE_SINGLE_KITE_ADD,     // When a kite is added because a new client has
                                 // connected to the server
    MESSAGE_SINGLE_KITE_UPDATE,  // Update from the client to the server -> the
                                 // server broadcasts the information except to the
                                 // client where it's coming from.

    MESSAGE_CLIENT_DISCONNECT,

    MESSAGE_CLIENTKITES,  // From server to client in the beginning to inform the
                          // client about all kites and when a script is running.
    MESSAGE_KITES_POSITIONS_RESET,

    MESSAGE_SCRIPT,
    MESSAGE_SCRIPT_AMOUNT,
    MESSAGE_SCRIPT_PARSED,
    MESSAGE_SCRIPT_META_DATA,
    MESSAGE_SCRIPT_TOGGLE,
    MESSAGE_SCRIPT_NEXT,
    MESSAGE_SCRIPT_SCRUB,
    MESSAGE_SCRIPT_FINISHED,
    MESSAGE_SCRIPT_DELETE,

    MESSAGE_GET_TEXTURE_ID,
    MESSAGE_SEND_TEXTURE_ID,

    MESSAGE_GET_TEXTURE,
    MESSAGE_SEND_TEXTURE,

    MESSAGE_KITE_SELECTION,  // Client -> server: the client selected or
                             // deselected a kite it wants to control. Server ->
                             // all: the authenticated selection change together
                             // with the resulting controller count.
    MESSAGE_ADMIN_KITE_DELETION,

    MESSAGE_MUSIC_LOAD,   // Client -> server: upload a music file. Server -> clients: distribute it.
    MESSAGE_MUSIC_PLAY,   // Play the addressed track from the given position.
    MESSAGE_MUSIC_PAUSE,  // Pause the addressed track at the given position.
    MESSAGE_MUSIC_SEEK,   // Seek the addressed track to the given position.
    MESSAGE_MUSIC_VOLUME, // Set the per-track playback/mix volume.
    MESSAGE_MUSIC_SYNC_REQUEST, // Client -> server: request one track's current position/state.
    MESSAGE_MUSIC_SYNC_STATE,   // Server -> client: authoritative reply to a sync request.
    MESSAGE_MUSIC_DELETE,       // Client -> server: remove the addressed track. Server -> clients: remove it.

    MESSAGE_KITE_ARRAY_ORDER,  // Client -> server: the client's kite array order together with the
                               // per-kite start-position selection and visibility (is_active).
                               // Server -> all: the authoritative order after applying it (also
                               // sent to a joining client).

    MESSAGE_MUSIC_TIMELINE_VISIBLE, // Show (confirm/double click) or hide (NO AUDIO) the addressed
                                    // track's timeline bar on every client.

    MESSAGE_COUNT,
} Message_Kind;  // Messages that are supported in the current PROTOCOL_VERSION.

// MESSAGE_COUNT: The toatal amount of message types.
// MESSAGE_ZERO: A reserved Message that could be used to disable messages.

////////////////////////////////////////////////////////////////////////////////
// PROTOCOL
//
// Every message is framed as:
//
//   [uint32 payload_size][uint8 message_kind][payload_bytes]
//
// payload_size covers the message_kind byte plus the payload, so the total
// wire size of a message is 4 + payload_size. All values are native byte
// order. Messages can be concatenated freely in a stream: a receiver walks
// the buffer with tkbc_is_message_complete() and tkbc_message_reader() and
// skips over a message with tkbc_get_complete_singe_message_size().
//
// PRIMITIVES
//
//   u8/u16/u32/u64/s8/s16/s32/s64  fixed width integers
//   f32/f64                         IEEE-754 floating point
//   bool                            one byte, 0 == false, anything else true
//   string                          uint32 length + length raw bytes
//                                  (no null terminator)
//   uuid                            the 16 raw bytes of the UUID, no quotes and
//                                  no textual representation on the wire
//   image                           uuid id, s32 width, s32 height,
//                                  s32 encoding, s32 data_size,
//                                  then data_size bytes of encoded image data
//                                  (currently PNG only)
//
// SHARED BLOCKS
//
// A "kite value" is the state of one kite:
//
//   uint64 kite_id
//   f32    x
//   f32    y
//   f32    angle
//   uint32 color
//   -- the next two parts are mutually exclusive --
//   uuid   texture_id       points at a kite design in the global assets
//   image  inline_image     carries the pixels inline, only used when
//                           texture_id is the nil uuid
//   bool   is_reversed
//   bool   is_active
//   bool   is_script_kite
//   uuid   owner_script_id   the script that generated this kite (nil for
//                              free-fly kites). Kite ids are per-side, so the
//                              owner cannot be derived from local scripts on
//                              the receiving side; it travels with the kite
//                              value so stale-edit/ghost checks stay correct
//                              with several scripts executing at once.
//
// A "frames node" is one collection of the original (non-upscaled)
// script timeline. Nodes nest: a parallel (SET) node may contain frame
// leaves and nested nodes, a sequential node is a bezier/team chain whose
// segments run one after another.
//
//   uint64  frames_index
//   uint8   mode             0 = parallel (SET), 1 = sequential chain
//   uint64  element_count
//   element[element_count]   tagged union entries, see below:
//
//   element:
//     uint8   tag            1 = frame leaf, 2 = nested frames node
//     -- tag 1: <frame> (layout below)
//     -- tag 2: <frames node> (recursive, same header)
//
// A "frame" is the leaf payload of a tag-1 element:
//
//   uint64  index
//   bool    finished
//   uint8   kind             the Action_Kind, selects the action layout
//   <action>                 see below, its layout is derived from kind
//   f32     duration         in seconds
//   uint64  kite_ids_count   always written for every kind, even when 0
//   uint64  kite_ids[kite_ids_count]
//
//   action for ACTION_KITE_MOVE / ACTION_KITE_MOVE_ADD:
//     f32 x, f32 y
//   action for ACTION_KITE_ROTATION / ACTION_KITE_ROTATION_ADD:
//     f32 angle
//   action for ACTION_KITE_TIP_ROTATION / ACTION_KITE_TIP_ROTATION_ADD:
//     s32 tip, f32 angle
//   action for ACTION_KITE_WAIT / ACTION_KITE_QUIT:
//     nothing
//
// PROTOCOL NOTE: Every texture_id and asset id in the protocol is a UUID that
// is serialized as the 16 raw bytes of its binary form.
//
// The nil uuid "00000000-0000-0000-0000-000000000000" marks that the pixel
// data is transferred inline. That is the case for a kite design that was just
// created and that the other sides cannot know yet. The inlined image block
// then carries the uuid the originator assigned to the design, so the receiver
// stores the image under that very uuid instead of registering it a second time
// under a fresh one.
//
// The baked in base assets share one deterministic uuid across all sides, since
// they are built in the exact same order everywhere. Assets created at runtime
// (e.g. a colorizer result) get a random uuid, so designs of different users
// never collide.
////////////////////////////////////////////////////////////////////////////////

/**
 *
 * MESSAGE_HELLO:
 *
 *****
 * MESSAGE_HELLO -> string "Hello client from server!" PROTOCOL_VERSION
 * MESSAGE_HELLO -> string "Hello server from client!" PROTOCOL_VERSION
 *****
 */

/**
 *
 * MESSAGE_HELLO_PASSED:
 *
 *****
 * MESSAGE_HELLO_PASSED -> (empty payload)
 *****
 */

/**
 *
 * MESSAGE_SINGLE_KITE_ADD: Server notifies all clients about a new kite.
 * When texture_id is the nil uuid, inline image data is included.
 *
 *****
 * MESSAGE_SINGLE_KITE_ADD -> <kite value>
 *****
 */

/**
 *
 * MESSAGE_CLIENT_DISCONNECT:
 *
 *****
 * MESSAGE_CLIENT_DISCONNECT -> uint64 kite_id
 *****
 */

/**
 *
 * MESSAGE_CLIENTKITES: From server to client in the beginning to inform the
 * client about all kites and when a script is running. When texture_id is the
 * nil uuid, inline image data is included.
 *
 *****
 * MESSAGE_CLIENTKITES -> uint64 amount -> [ <kite value> ] ^ * amount
 *****
 */

/**
 *
 * MESSAGE_KITES_POSITIONS_RESET:
 *
 *****
 * MESSAGE_KITES_POSITIONS_RESET -> (empty payload)
 *****
 */

/**
 *
 * MESSAGE_SINGLE_KITE_UPDATE: Client sends kite position update to server.
 * Server broadcasts to all other clients. When texture_id is the nil uuid,
 * inline image data is included.
 *
 * The source client kite id is the id the sending client uses for itself. The
 * server replaces it with the authenticated id of the connection before the
 * update is rebroadcast, so every client can keep one ghost per remote source.
 *
 * The controller count tells the receivers whether the update belongs to the
 * original kite (<= 1 client controls it) or has to be shown as a ghost (>= 2
 * clients control the same script kite).
 *
 *****
 * MESSAGE_SINGLE_KITE_UPDATE -> <kite value> -> uint64 source_client_kite_id
 *                            -> uint64 controller_count
 *****
 */

/**
 *
 * MESSAGE_KITE_SELECTION: Reports that a client selected or deselected a kite
 * for local control.
 *
 * The client only sends the kite id and the new selection state. The server
 * ignores client supplied identities, applies the change to the authenticated
 * connection and broadcasts the selection to everybody together with the
 * resulting controller count.
 *
 *****
 * MESSAGE_KITE_SELECTION -> uint64 kite_id -> bool selected
 * MESSAGE_KITE_SELECTION -> uint64 kite_id -> uint64 source_client_kite_id
 *                        -> bool selected -> uint64 controller_count
 *****
 */

/**
 *
 * MESSAGE_SCRIPT: always carries the original non-upscaled blocks. Each side
 * upscales and bakes locally, so the receiver can still save the original
 * form and per-tick slices never hit the wire.
 *
 *****
 * MESSAGE_SCRIPT -> uuid script_id -> string name -> uint64 script_count ->
 * [ uint64 frames_index -> uint64 frames_count ->
 *   [ <frame> ] ^ * frames_count ] ^ * script_count
 *****
 */

/**
 *
 * MESSAGE_SCRIPT_AMOUNT:
 *
 *****
 * MESSAGE_SCRIPT_AMOUNT -> uint64 script_count
 *****
 */

/**
 *
 * MESSAGE_SCRIPT_PARSED:
 *
 *****
 * MESSAGE_SCRIPT_PARSED -> (empty payload)
 *****
 */

/**
 *
 * MESSAGE_SCRIPT_META_DATA:
 *
 *****
 * MESSAGE_SCRIPT_META_DATA -> uuid script_id -> uint64 script_count -> uint64 frames_index
 *                          -> bool script_finished
 *                          -> [ f32 script_elapsed -> f32 script_duration ]
 *                          -> bool executing
 *
 * One message describes one execution of the server's execution list.
 * Several scripts execute at the same time, each with its own meta data
 * (and its own timeline bar on the clients). executing tells whether the
 * named script is executing after this message: true upserts its timeline,
 * false removes just that one timeline. The nil uuid clears the whole
 * list. The trailing bool is optional for older senders and defaults to
 * "executing" for a non-nil id.
 *
 * The bracketed timestamps are optional trailing fields (seconds at
 * frames_index and in total, derived by the server from the executing
 * script's frame durations) and are only sent while the server executes the
 * named script. Readers accept their absence, for older senders and for the
 * nil-script broadcasts, and derive the times locally instead.
 *****
 */

/**
 *
 * MESSAGE_SCRIPT_TOGGLE:
 * Toggles play/pause of one execution, or of every execution when the
 * payload is empty (the combined transport / toggle key).
 *
 *****
 * MESSAGE_SCRIPT_TOGGLE -> (empty payload)
 * MESSAGE_SCRIPT_TOGGLE -> uuid script_id
 *****
 */

/**
 *
 * MESSAGE_SCRIPT_NEXT:
 * Changes the server's execution list without replacing it: ADD starts (or
 * restarts) the named script alongside the already executing ones, REMOVE
 * stops just the named one, CLEAR stops all of them (script_id nil). A
 * payload of only a uuid (older senders) means ADD.
 *
 *****
 * MESSAGE_SCRIPT_NEXT -> uint8 action -> uuid script_id
 *****
 */

/**
 *
 * MESSAGE_SCRIPT_SCRUB: absolute timeline jump for continuous scrubbing.
 *
 * The client maps its mouse X onto the (upscaled, per-tick) timeline of the
 * one execution whose bar is dragged and sends that script's id together
 * with the target frames_index. The server jumps that execution via
 * tkbc_scrub_to_index, so every animation tick in between keyframes is
 * reachable like in a video. A payload of only the index (older senders)
 * targets the focused execution.
 *
 *****
 * MESSAGE_SCRIPT_SCRUB -> uuid script_id -> uint64 target_frames_index
 *****
 */

/**
 *
 * MESSAGE_SCRIPT_FINISHED: no longer sent on natural end (kept for protocol
 * compatibility). A finished script stays paused in script mode; only an
 * explicit removal (SCRIPT_NEXT REMOVE/CLEAR) terminates its execution.
 *
 *****
 * MESSAGE_SCRIPT_FINISHED -> (empty payload)
 *****
 */

/**
 *
 * MESSAGE_SCRIPT_DELETE:
 *
 *****
 * MESSAGE_SCRIPT_DELETE -> uuid script_id
 *****
 */

/**
 *
 * MESSAGE_GET_TEXTURE_ID:
 *
 *****
 * MESSAGE_GET_TEXTURE_ID -> uint64 kite_id
 *****
 */

/**
 *
 * MESSAGE_SEND_TEXTURE_ID:
 *
 *****
 * MESSAGE_SEND_TEXTURE_ID -> uint64 kite_id -> uuid texture_id
 *****
 */

/**
 *
 * MESSAGE_GET_TEXTURE:
 * The uuid of the requested texture asset.
 *
 *****
 * MESSAGE_GET_TEXTURE -> uuid texture_id
 *****
 */

/**
 *
 * MESSAGE_SEND_TEXTURE: The id is the uuid the originator assigned to the
 * design, so the receiver stores the image under the very same uuid.
 *
 * The receiver ignores the design if it already knows that uuid.
 *
 * The server also sends this unsolicited for every kite design it knows to a
 * client that just joined, right behind the MESSAGE_HELLO_PASSED and before the
 * scripts and kites that reference those designs. Only the designs that were
 * created at runtime are send, the baked in base designs are already known to
 * every side.
 *
 *****
 * MESSAGE_SEND_TEXTURE -> <image>
 *****
 */


/**
 *
 * MESSAGE_MUSIC_LOAD:
 * Carries a music file so every client can play the same track. The track id
 * identifies the file in all following play/pause/seek/delete messages. The
 * same id may be sent again to replace the stored bytes.
 *
 *****
 * MESSAGE_MUSIC_LOAD -> uuid track_id -> string file_name -> uint64 data_size -> bytes[data_size]
 *****
 */

/**
 *
 * MESSAGE_MUSIC_PLAY:
 * Start/resume playback of the addressed track at the given position (seconds).
 *
 *****
 * MESSAGE_MUSIC_PLAY -> uuid track_id -> f32 position
 *****
 */

/**
 *
 * MESSAGE_MUSIC_PAUSE:
 * Pause playback of the addressed track at the given position (seconds).
 *
 *****
 * MESSAGE_MUSIC_PAUSE -> uuid track_id -> f32 position
 *****
 */

/**
 *
 * MESSAGE_MUSIC_SEEK:
 * Seek the addressed track to the given position (seconds). Keeps the current
 * play/pause state.
 *
 *****
 * MESSAGE_MUSIC_SEEK -> uuid track_id -> f32 position
 *****
 */

/**
 *
 * MESSAGE_MUSIC_VOLUME:
 * Set the per-track volume used for playback and for mixing into a recording.
 * The value is clamped to [0, 1] by the receiver, where 1 is the original
 * level. The server stores the value and rebroadcasts it to every other client
 * so all clients hear the same mix.
 *
 *****
 * MESSAGE_MUSIC_VOLUME -> uuid track_id -> f32 volume
 *****
 */

/**
 *
 * MESSAGE_MUSIC_SYNC_REQUEST:
 * Ask the server for the authoritative playback state of one track.
 *
 *****
 * MESSAGE_MUSIC_SYNC_REQUEST -> uuid track_id -> u64 token
 *****
 */

/**
 *
 * MESSAGE_MUSIC_SYNC_STATE:
 * Authoritative reply to MESSAGE_MUSIC_SYNC_REQUEST. The track id and token
 * are echoed from the request so a late reply can be dropped instead of
 * moving playback back.
 *
 *****
 * MESSAGE_MUSIC_SYNC_STATE -> uuid track_id -> u64 token -> f32 position -> bool playing
 *****
 */

/**
 *
 * MESSAGE_MUSIC_DELETE:
 * Remove the addressed track on every client. Sent by a client whose local
 * track was deleted manually or could not be loaded, and rebroadcast by the
 * server to all other clients.
 *
 *****
 * MESSAGE_MUSIC_DELETE -> uuid track_id
 *****
 */

/**
 *
 * MESSAGE_MUSIC_TIMELINE_VISIBLE:
 * Show or hide the addressed track's timeline bar. A client sends it when
 * the user confirms/double-clicks the track in the audio menu (visible) or
 * presses NO AUDIO (hidden). The server stores it as the authoritative
 * per-track state, rebroadcasts it to every other client so all sides draw
 * the same set of timelines, and sends it to a joining client right behind
 * the track's MUSIC_LOAD/VOLUME sync. A freshly loaded track defaults to
 * visible on every side.
 *
 *****
 * MESSAGE_MUSIC_TIMELINE_VISIBLE -> uuid track_id -> bool timeline_visible
 *****
 */

/**
 *
 * MESSAGE_KITE_ARRAY_ORDER: The order of the kites in the internal kite
 * array plus, per kite, whether tkbc_kite_array_start_position() (ENTER)
 * respects it and whether the kite is visible (is_active). A client sends
 * its full local order after the user reordered the array or toggled a
 * start-position checkbox or the visibility eye in the kite order popup.
 * The server applies the order to its own array and broadcasts its
 * authoritative order to every client, so all sides space their start
 * positions over exactly the same kites in exactly the same order and show
 * exactly the same kites. The server also sends it to a joining client
 * right after MESSAGE_CLIENTKITES so the newcomer learns the current
 * selections and visibilities.
 *
 *****
 * MESSAGE_KITE_ARRAY_ORDER -> uint64 count
 *                          -> [ uint64 kite_id -> bool is_start_position_selected
 *                                             -> bool is_active ] ^ * count
 *****
 */
#endif  // TKBC_INTERFACE_H
