#ifndef TKBC_TYPES_H_
#define TKBC_TYPES_H_

#define TKBC_LOGGING
#define TKBC_LOGGING_ERROR
#define TKBC_LOGGING_INFO
#define TKBC_LOGGING_WARNING

#include "../../external/orbit/orbit.h"
#include "../../external/space/space.h"
#include "../choreographer/tkbc-asset-handler.h"
#include "raylib.h"
#include "tkbc-uuid.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __TINYC__
#define static_assert(expr, message) _Static_assert((expr), message)
#endif

// ===========================================================================
// ========================== TKBC KITE TYPES ================================
// ===========================================================================

typedef size_t Index;  // NOTE: Check for clang compiler issue in project.
typedef size_t Id;     // NOTE: Check for clang compiler issue in project.

typedef enum {
    SINGLE_PIXEL,
    SELECT_COLOR,
    SELECT_PANEL,
} Colorizer_Mode;

typedef enum {
    KEY = (1 << 0),
    MOD_KEY = (1 << 1),
    SELECTION_KEY = (1 << 2),

    KEY_MODE_STORAGE_OPTION_COUNT = 3,
} Key_Mode_Storage_Option;
static_assert(KEY_MODE_STORAGE_OPTION_COUNT == 3, "Amount has changed");

typedef enum {
    MODE_NULL = 0,
    MODE_DOWN,
    MODE_PRESSED,
    MODE_UP,
    MODE_RELEASED,
    MODE_PRESSED_REPEAT,
} Key_Mode;

typedef struct {
    Key_Mode key;
    Key_Mode mod_key;
    Key_Mode selection_key;

    bool is_or;
} Key_Map_Check_Config;

typedef struct {
    const char *description;
    const char *mod_key_str;
    const char *selection_key_str;
    const char *key_str;
    int mod_key;
    int selection_key;
    int key;
    int hash;

    int search_distance;
    bool hide;
    bool search_excluded;
} Key_Map;

typedef struct KeyMaps {
    Key_Map *elements;
    size_t count;
    size_t capacity;
} Key_Maps;

typedef struct {
    char *elements;
    size_t count;
    size_t capacity;
} Text_Buffer;

typedef struct Text_Input Text_Input;
struct Text_Input {
    Rectangle box;
    Text_Buffer text;  // The buffer is grown with tkbc_text_input_reserve(),
                       // the owning Space is passed explicitly to each helper
                       // so no allocator pointer is stored here.

    const char *shadow_text;

    Font font;
    Color text_color;
    int font_size;
    int spacing;
    size_t cursor_pos;
    size_t selection_start;  // The anchor of the selection. SIZE_MAX when none.
    size_t max_char;         // Guard how many chars can be part of the text via user input. 0 = unlimited.
                             // Independent from the reallocation: the buffer still grows via space_realloc,
                             // the guard only limits what typing/paste may insert.
    float scroll_offset;     // Horizontal scroll offset of the text that does not fit the box.
    bool (*char_allowed)(int codepoint);

    bool (*activate)(Text_Input *text_input, void *user_data);
    void *user_data;
    bool is_active;
};

typedef enum {
    KMH_CHANGE_KEY_MAPPINGS = 1000,
    KMH_QUIT_PROGRAM,
    KMH_TAKE_SCREENSHOT,
    KMH_BEGIN_RECORDING,
    KMH_END_RECORDING,

    KMH_SET_KITES_TO_START_POSITION,
    KMH_ROTATE_KITES_ANGLE_ZERO,

    KMH_ROTATE_KITES_CENTER_CLOCKWISE,
    KMH_ROTATE_KITES_CENTER_ANTICLOCKWISE,

    KMH_ROTATE_KITES_LEFT_TIP_CLOCKWISE,
    KMH_ROTATE_KITES_RIGHT_TIP_CLOCKWISE,

    KMH_ROTATE_KITES_LEFT_TIP_ANTICLOCKWISE,
    KMH_ROTATE_KITES_RIGHT_TIP_ANTICLOCKWISE,

    // KMH_ROTATE_KITES_CIRCLE_CLOCKWISE,
    // KMH_ROTATE_KITES_CIRCLE_ANTICLOCKWISE,

    KMH_TOGGLE_FIXED,

    KMH_MOVES_KITES_LEFT,
    KMH_MOVES_KITES_DOWN,
    KMH_MOVES_KITES_UP,
    KMH_MOVES_KITES_RIGHT,

    KMH_INCREASE_FLY_SPEED,
    KMH_REDUCE_FLY_SPEED,
    KMH_INCREASE_TURN_SPEED,
    KMH_REDUCE_TURN_SPEED,

    KMH_TOGGLE_SCRIPT_EXECUTION,
    KMH_SWITCHES_NEXT_SCRIPT,

    KMH_PLAY_PAUSES_SOUND,
    KMH_RESUMES_SOUND,

    KMH_SWITCH_MOUSE_CONTOL_MOVEMENT,
    KMH_LOCK_KITE_TIP,
    KMH_LOCK_KITE_ANGLE,
    KMH_SNAP_KITE_ANGLE,

    KMH_MOVES_KITES_TOWARDS_MOUSE,
    KMH_MOVES_KITES_AWAY_MOUSE,
    KMH_MOVES_KITES_LEFT_AROUND_MOUSE,
    KMH_MOVES_KITES_RIGHT_AROUND_MOUSE,

    KMH_KEY_KP_8,
    KMH_KEY_KP_9,
    KMH_KEY_KP_6,
    KMH_KEY_KP_3,
    KMH_KEY_KP_2,
    KMH_KEY_KP_7,
    KMH_KEY_KP_4,
    KMH_KEY_KP_1,

    KMH_KEY_KP_5,

    KMH_KEY_REVERS_MOUSE_FOLLOW,

    KMH_SHOW_GRID_LINES,
    KMH_SHOW_KITE_INFORMATION,

    KMH_SCRUB_FRAME_BACKWARD,
    KMH_SCRUB_FRAME_FORWARD,

    KMH_TOGGLE_COMBINED_TIMELINES,

    // Appended at the end so existing hashes in saved keymap files keep
    // their meaning.
    KMH_SHOW_ORIGINAL_VIEW,

    KMH_COUNT,
} Key_Map_Hash;

typedef enum {
    BOX_INVALID = -1,

    // The order of the items correspond to the display in the key maps menu.
    BOX_MOD_KEY = 0,
    BOX_SELECTION_KEY = 1,
    BOX_KEY = 2,
} Key_Box;

typedef enum {  // The underlying data type for the protocol is only a u8.
    LEFT_TIP = 1 << 0,
    RIGHT_TIP = 1 << 1,
} TIP;  // The left and right tip of the leading edge.

typedef struct {  // A representation for an internal kite geometric.
    Vector2 v1;
    Vector2 v2;
    Vector2 v3;
} Triangle;

typedef struct {
    Id kite_id;        // The universal id that is associated with exactly one kite.
    Color body_color;  // The color that is set for the kite body.
    Color top_color;   // The color that is set for the leading edge.
} Kite_Config;         // A structure that can bundle some kite configuration options.

typedef struct {
    Id kite_id;        // The universal id that is associated with one kite.
    Vector2 position;  // The position that is located at the center of the top
                       // leading edge.
    float angle;       // The rotation is in degrees around the center position.
} Kite_Position;       // The combined position and rotation angle.

typedef struct {
    UUID texture_id;  // The uuid that identifies the kite texture asset
                      // (Asset.id). The nil uuid represents the state
                      // where the texture is newly created and still has
                      // to be transferred to the other sides.

    bool is_texture_new;  // Indicates if the texture is currently newly created.
    bool is_dual_line;    // Indicates if the kite is a dual_line kite.

    float old_angle;     // The rotation angle before the frame interpolation has
                         // stated.
    Vector2 old_center;  // The old position before the frame interpolation has stated.

    // -------------------------------------------------------------------------

    float angle;     // The rotation is in degrees around the center position.
    Vector2 center;  // The center position that is located at the center of
                     // the top leading edge.

    Color body_color;  // The color that is set for the kite body.
    Triangle left;     // The left Triangle that forms the kite body.
    Triangle right;    // The right Triangle that forms the kite body.

    float overlap;      // The overlap between the center position and the inner
                        // triangle tip.
    float inner_space;  // The distance between the bottom two tips. Calculated as
                        // the length of the center position and the corresponding
                        // tip.

    Color top_color;  // The color that is set for the leading edge.
    Rectangle rec;    // The leading edge.
    float spread;     // The overlap of the top leading edge to the side.

    float width;   // The width is dependent on the scale.
    float height;  // The height is dependent on the scale.
    float scale;   // The scale is recommended to set between 0 and 10.

    float fly_speed;   // Kite movement speed set from 0 to 100.
    float turn_speed;  // Kite turn speed set from 0 to 100.
} Kite;                // The kite internal geometric design.

typedef struct {
    Kite *kite;      // The kite that holds its geometric and positioning stats.
    size_t kite_id;  // The unique universal identifier for the kite.

    bool is_script_kite;
    UUID owner_script_id;  // The script that generated this kite. Nil for free-fly kites.
                           // Remote edits from a script that is no longer active must not
                           // revive the kite after a script change.

    bool is_active;                     // If the kite should be drawn.
    bool is_start_position_selected;    // If the kite is respected by
                                        // tkbc_kite_array_start_position() (ENTER).
                                        // Set via the checkbox in the kite order
                                        // popup; defaults to true in tkbc_init_kite().
    bool is_record_enabled;             // If the kite should be tracked by kite
                                        // script recording while it is visible.
                                        // Toggled in the kite order popup (left
                                        // of the visibility eye); defaults to
                                        // true in tkbc_init_kite().
    bool is_kite_input_handler_active;  // Representation of a manual user control
                                        // selection.

    float fly_velocity;          // The base fly speed that holds the current combined
                                 // value with the delta time and the variable fly_speed
                                 // that is stored in the kite itself.
    float turn_velocity;         // The base turn speed that holds the current combined
                                 // value with the delta time and the variable turn_speed
                                 // that is stored in the kite itself.
    int selected_tips;           // It represents if the kite leading edge angle can be
                                 // freely mode with the rotation.
    bool is_fixed_rotation;      // The representation of the turn variant smooth or in
                                 // fixed angle steps.
    bool is_center_rotation;     // The representation of the active center rotation
                                 // variant.
    bool interrupt_movement;     // The ability of the kite to move in user control.
    bool interrupt_smoothness;   // The ability if the kite to turn smooth in user
                                 // control.
    bool is_mouse_control;       // The indication if the kite follows the mouse
                                 // position.
    bool is_mouse_in_dead_zone;  // A space between the mouse and the kite that is
                                 // not reachable by moving forward with the kite.
    bool is_snapping_to_angle;   // Represents if the kite snaps to the nearest 45
                                 // degrees angle.
    bool is_angle_locked;        // It represents if the kite leading edge angle is
                                 // calculated by the mouse position or it holds the
                                 // current angle, (in mouse control mode).
    bool is_tip_locked;          // It represents if the kite leading edge angle can be
                                 // freely mode with the rotation.
    bool is_rotating;            // Indicates if the kite currently rotates around
                                 // the center.
    bool is_kite_reversed;       // indicates if the kite faces away from the mouse.

    bool is_ghost;                 // Marks a client side ghost kite that mirrors a
                                   // remote client's edit of a script kite.
    size_t ghost_target_kite_id;   // The kite id this ghost belongs to.
    int64_t ghost_source_kite_id;  // The client kite id that produced the remote edit.
} Kite_State;                      // The current parametrized state of one kite.

typedef struct {
    Id id;
    Kite kite;
} Upscale_Kite;

typedef struct {
    Upscale_Kite *elements;
    size_t count;
    size_t capacity;
} Upscale_Kites;

typedef struct {
    Kite_State *elements;  // The dynamic array collection for all generated kites.
    size_t count;          // The amount of elements in the array.
    size_t capacity;       // The complete allocated space for the array represented as
                           // the number of collection elements of the array type.
    // O(1) kite_id -> elements[] slot index. Maintained by the kite array
    // helpers in tkbc.c; disabled for auxiliary arrays (e.g. ghost_kites),
    // where lookups are by target/source rather than by kite_id.
    Orbit_HT(Id, size_t) id_index;
    bool id_index_enabled;
} Kite_States;             // The dynamic array that can hold kites and its corresponding
                           // state.

typedef struct {
    float angle;        // The rotation angle the tip turn should have.
    TIP tip;            // The tip of the leading edge.
} Tip_Rotation_Action;  // The action that is responsible for rotating the kite
                        // on one of the tips.

typedef struct {
    float angle;    // The rotation angle the center turn should have.
} Rotation_Action;  // The action that is responsible for rotating the kite at
                    // the center.

typedef struct {
    Vector2 position;  // The new position the move action should have.
} Move_Action;         // The action that is responsible for positioning the kite.

typedef struct {
} Wait_Action;  // The action that is responsible for blocking a certain time.

typedef Tip_Rotation_Action Tip_Rotation_Add_Action;  // The action that performs a addition to the
                                                      // current angle of the tip rotation.
typedef Rotation_Action Rotation_Add_Action;          // The action that adds an angle to
                                                      // the current rotation angle.
typedef Move_Action Move_Add_Action;                  // The action that adds a vector to the current position.
typedef Wait_Action Quit_Action;                      // The action that is responsible for force
                                                      // quitting a frame after the specified time.

typedef union {  // The collection of all the possible actions that can be used
                 // in a script.
    Tip_Rotation_Action as_tip_rotation;
    Rotation_Action as_rotation;
    Move_Action as_move;

    Tip_Rotation_Add_Action as_tip_rotation_add;
    Rotation_Add_Action as_rotation_add;
    Move_Add_Action as_move_add;

    Wait_Action as_wait;
    Quit_Action as_quit;
} Action;

typedef enum {  // The underlying data type for the protocol is only a u8.
    ACTION_KIND_NULL,
    ACTION_KITE_QUIT,
    ACTION_KITE_WAIT,
    ACTION_KITE_MOVE,
    ACTION_KITE_MOVE_ADD,
    ACTION_KITE_ROTATION,
    ACTION_KITE_ROTATION_ADD,
    ACTION_KITE_TIP_ROTATION,
    ACTION_KITE_TIP_ROTATION_ADD,

    ACTION_KIND_COUNT,
} Action_Kind;  // A named listing of all the available action kinds.

// Sentinels and wire values are not valid runtime tags. Keep the checks next to
// the enums so every script boundary uses the same definition of validity.
static inline bool tkbc_is_valid_action_kind(Action_Kind kind) {
    return kind > ACTION_KIND_NULL && kind < ACTION_KIND_COUNT;
}

static inline bool tkbc_is_valid_tip(TIP tip) {
    return tip == LEFT_TIP || tip == RIGHT_TIP;
}

typedef struct {
    Id *elements;     // The dynamic array collection for all kite indices.
    size_t count;     // The amount of elements in the array.
    size_t capacity;  // The complete allocated space for the array represented as
                      // the number of collection elements of the array type.

    bool script_id_append;  // Checks if the ids are heap allocated by the
                            // tkbc__indexs_append() method.
} Kite_Ids;                 // A dynamic array that can hold kite_ids.

// Tag shared by Frame and Frames so variadic registration (SET) can dispatch
// on a void* argument: FRAME_NODE_FRAME is the zero value, so a zeroed Frame
// is a valid leaf without any initialization.
typedef enum {
    FRAME_NODE_FRAME = 0,   // A single action (leaf of a Frames collection).
    FRAME_NODE_FRAMES = 1,  // A nested Frames collection inside another Frames.
} Frame_Node_Kind;

// How the elements of a Frames collection relate in time. PARALLEL is the
// classic SET block (all elements start together, duration is the maximum).
// SEQUENTIAL is a chain (Bezier/team expansion): elements run one after
// another (duration is the sum) while the chain as a whole still runs in
// parallel with its siblings in the enclosing collection.
typedef enum {
    FRAMES_PARALLEL = 0,
    FRAMES_SEQUENTIAL = 1,
} Frames_Mode;

typedef struct Frame_Element Frame_Element;  // Defined after Frames below.

typedef struct {
    Frame_Node_Kind node_kind;  // Always FRAME_NODE_FRAME; first field so SET dispatch can read the tag.
    Kite_Ids kite_id_array;     // The collection of kite_ids that should be
                                // part of the performed action.
    Index index;                // The index of the current frame in the
    float duration;             // The time in seconds it should take to perform an
                                // action. This field is decremented during playback.
    float original_duration;  // The unmodified duration, used to restore
                              // duration on rewind/scrub.
    Action action;            // The action the frame should be responsible for.
    Action_Kind kind;         // A representation of the kind of the action pointer.
    bool finished;            // Represents the state of the currently handled frame.
    bool anchored;            // Playback state: kite old_* anchors were taken for this leaf.
} Frame;                      // Combined action for the kites that are listed in the
                              // kite_id_array.

typedef struct {
    Kite_Position *elements;  // The dynamic array collection for all kite positions.
    size_t count;             // The amount of elements in the array.
    size_t capacity;          // The complete allocated space for the array represented as
                              // the number of collection elements of the array type.
} Kite_Positions;             // The dynamic array of kite positions.

typedef struct Frames {
    Frame_Node_Kind node_kind;            // Always FRAME_NODE_FRAMES; first field so SET dispatch can read the tag.
    Frame_Element *elements;              // The dynamic array collection for all elements in the script
                                          // block. An element is either a Frame leaf or a nested Frames.
    size_t count;                         // The amount of elements in the array.
    size_t capacity;                      // The complete allocated space for the array represented as
                                          // the number of collection elements of the array type.
    Index frames_index;                   // The index in the script array after registration.
    bool is_upscaled;                     // True for blocks generated by upscaling
                                          // (per-tick slices), false for authored
                                          // original blocks.
    Kite_Positions kite_frame_positions;  // The start position of the kite in the
                                          // current frame.
    Frames_Mode mode;                     // PARALLEL (SET block) or SEQUENTIAL (bezier/team chain).
    bool finished;                        // Playback state: every element finished.
    bool started;                         // Playback state: kite old_* anchors were taken for this node.
    size_t active_child;                  // SEQUENTIAL playback cursor: the element currently running.
} Frames;  // A dynamic array collection that holds Frame leaves and nested Frames collections.

/**
 * @brief One entry of a Frames collection: either a Frame leaf or a nested
 * Frames collection, discriminated by kind (mirrored in the payload's own
 * node_kind tag). The index is the element position inside its parent.
 */
struct Frame_Element {
    Frame_Node_Kind kind;  // FRAME_NODE_FRAME or FRAME_NODE_FRAMES.
    union {
        Frame frame;
        Frames *frames;
    } as;
    Index index;  // The element index inside the parent collection.
};

typedef struct {
    Frames *elements;           // The dynamic array collection for all combined frames as a
                                // script. After upscaling these are the per-tick slices
                                // used for playback and scrubbing.
    size_t count;               // The amount of elements in the array.
    size_t capacity;            // The complete allocated space for the array represented as
                                // the number of collection elements of the array type.
    Frames *original_elements;  // The pre-upscale blocks in stripped form: actions,
                                // durations and kite ids only, without positions
                                // (re-derived at load by patch + bake, never
                                // exported/sent). NULL when the script was never
                                // expanded. Disk export and network send use
                                // these so the original non-upscaled script is
                                // preserved at minimal footprint.
    size_t original_count;      // The amount of elements in original_elements.
    size_t original_capacity;   // The allocated space of original_elements.
    UUID id;                    // The unique uuid of the script. The nil uuid represents
                                // the state where no script is loaded.
    Space space;                // Owner of all authored frames data and the name_input text.
    Space upscale_space;        // Owner of the upscaled timeline blocks. Can be reset in one
                                // step when an editor change invalidates the upscaled version.

    Text_Input name_input;  // Holds the script name in name_input.text, the single
                            // place the name is stored. The buffer is owned by
                            // the containing Script.space, which callers pass
                            // explicitly to the text helpers.

    Kite_Ids owned_kite_ids;  // Kites generated for this script. Authoritative ownership set used for activation,
                              // serialization and deletion. Positions are only geometry, never ownership.

    float *timeline_prefix;              // Cached per-block start-time prefix sums for
                                         // tkbc_script_timeline_times(), owned by space.
                                         // Valid only for timeline_prefix_elements/count.
    Frames *timeline_prefix_elements;    // The elements array the prefix sums were built from.
    size_t timeline_prefix_count;        // The block count the prefix sums were built from.

    bool internal_redirect;  // Indicates if the original_elements are currently pointing at elements. This can be the
                             // case if no upscaling has happened jet.
    bool was_send;           // Indicates if this script was already send to a server.
    bool selected;           // UI only: The script is marked in the script menu (ctrl/shift click) and gets deleted
                             // together with all other marked scripts. tkbc_deep_copy_script does not copy it, so
                             // every registered script starts unmarked.
    bool is_live;            // UI only: The script is still being assembled in the live editor. Such scripts are never
                             // executed directly from the script menu; they have to be finalized first.
} Script;                    // A dynamic array collection that combined multiple frames to a
                             // single kite draw representation.

typedef struct {
    Script *elements;  // The dynamic array collection for all combined scripts.
    size_t count;      // The amount of elements in the array.
    size_t capacity;   // The complete allocated space for the array represented as
                       // the number of collection elements of the array type.
} Scripts;             // A dynamic array collection that combined multiple scripts.

typedef struct {
    UUID *elements;   // The dynamic array collection for all pending script ids.
    size_t count;     // The amount of elements in the array.
    size_t capacity;  // The complete allocated space for the array represented as
                      // the number of collection elements of the array type.
} UUIDs;              // A dynamic array collection that holds script ids (UUIDs).

/**
 * @brief One currently executing script (or, on an online client, the mirror
 * of one the server executes). Several executions run at the same time, each
 * with its own playback state and its own timeline bar, like the music
 * tracks. There is at most one entry per script id: confirming an already
 * executing script restarts it instead of adding a second entry. An entry
 * being present also means its timeline bar is shown on every client.
 */
typedef struct {
    UUID script_id;      // The script this execution runs.
    bool finished;       // Paused/at the final frame (the per-script script_finished).
    size_t frames_index; // Current timeline block index of this execution.
    size_t frames_count; // Total timeline blocks of this execution.
    bool mirror_only;    // True on an online client: the server executes this
                         // script and only mirrors index/times here. False
                         // where this side executes it (server, offline).

    float elapsed;       // Script seconds at frames_index (server mirror).
    float duration;      // Total script seconds (server mirror).
    bool times_valid;    // True when elapsed/duration came from the server.

    double quit_duration;  // Per-execution QUIT countdown (mirrors global_quit).
    bool quit_active;

    bool pending_toggle;     // UI requested a play/pause toggle of this execution.
    bool bar_interaction;    // The user is scrubbing this execution's timeline.
    Rectangle bar_base;      // This execution's timeline bar rectangle.
    Rectangle bar_front;     // The played part of this execution's bar.
    Rectangle bar_seek;      // Seekable sub-rectangle of bar_base (bar minus the
                             // right-hand recording-controls area). Scrubbing
                             // maps the mouse over this, never over bar_base.
} Script_Execution;

typedef struct {
    Script_Execution *elements;  // The dynamic array of executing scripts, in start order.
    size_t count;
    size_t capacity;
} Script_Executions;

/**
 * @brief Microphone recording state of a placeholder mic track.
 *
 * A mic placeholder is a Music_Track created by the audio menu's plus button
 * (after picking a microphone in the mic popup) that has no audio yet. It
 * occupies a normal bottom timeline whose transport button stays disabled
 * until the recording is stopped and finalized; only then does the track
 * become a regular playable track (see tkbc-mic-recorder.c).
 */
typedef enum {
    MIC_REC_READY = 0,    // Created, no recording started yet (Start is enabled).
    MIC_REC_RECORDING,    // Actively capturing from the microphone.
    MIC_REC_PAUSED,       // Capturing paused; captured samples are kept.
} Mic_Rec_State;

/**
 * @brief One loaded sound file together with its playback and UI state.
 *
 * Every dropped sound file becomes its own track with a stable id. The id is
 * what the network protocol uses to address play, pause, seek and delete
 * actions, so multiple tracks can be controlled independently.
 */
typedef struct {
    UUID id;              // Stable identity shared with the server and other clients.
    Music music;          // The loaded audio stream (clients/choreographer only).
    char *file_name;      // Display name of the track, centered in its timeline.
    char *file_path;      // Original local path (NULL for tracks received over the network).
    unsigned char *data;  // Raw encoded audio bytes.
    size_t data_size;     // Size of data in bytes.
    Space space;          // Per-track arena that owns data, file_name and file_path. The three
                          // buffers are packed into a single exact-size planet when the track
                          // is loaded, so removing a track releases everything it owns with
                          // one space_free_space() call and no per-buffer free.

    Text_Input name_input;  // Editable copy of the track name for the audio menu's
                            // right-click rename, mirroring Script.name_input. Its text
                            // buffer aliases file_name on first use (see
                            // tkbc_music_track_init_name_input) and file_name is synced
                            // back after every edit, so all existing file_name readers
                            // (timeline label, network load, download) see the new name.
    bool selected;          // UI only: The track is marked in the audio menu (ctrl/shift
                            // click) and gets deleted/downloaded/loaded into a timeline
                            // together with all other marked tracks.
    bool timeline_visible;  // UI only: The track stays loaded (and keeps playing/syncing)
                            // but its bottom timeline bar is drawn.
                            // The audio menu's CONFIRM only ever clears this flag for
                            // the selected tracks (adding timelines, never unloading
                            // others); the NO AUDIO button sets it on every track.

    bool is_playing;     // Shared playback state (authoritative on the server for sync).
    float position;      // Last known playback position in seconds.
    double server_time;  // Server monotonic time when position was sampled.

    float volume;  // Playback and recording volume in [0, 1] (1 is the original level).

    bool pending_upload;            // Newly loaded locally and needs to be sent to server.
    bool pending_play;              // Locally requested play that still has to be announced.
    float pending_play_pos;         // Position for the pending play action.
    bool pending_pause;             // Locally requested pause that still has to be announced.
    float pending_pause_pos;        // Position for the pending pause action.
    bool seek_commit;               // A seek finished and still has to be announced.
    float seek_commit_pos;          // Position for the pending seek action.
    bool pending_volume;            // Locally changed volume still has to be announced.
    float pending_volume_value;     // Volume for the pending announcement.
    bool pending_timeline_visible;  // Locally changed timeline visibility still has to be announced.
    bool pending_timeline_value;    // Timeline visibility for the pending announcement
                                    // (true == shown, timeline_visible).

    double last_local_action_time;  // Suppress stale sync replies right after a local action.
    uint64_t sync_token;            // Last sync request token handed out.
    uint64_t sync_pending_token;    // Token of the newest unanswered sync request.
    double sync_pending_time;       // Local time when the newest sync request was sent.

    bool bar_interaction;  // The seek bar is currently being dragged.
    Rectangle bar_base;    // The rectangle that is below the seek slider.
    Rectangle bar_front;   // The rectangle that represents the played part.

    bool volume_interaction;  // The volume slider is currently being dragged.
    Rectangle volume_bar;     // The rectangle of the per-track volume slider.

    // Microphone recording placeholder fields (tkbc-mic-recorder.c). They are
    // only meaningful while is_mic_recording_track is true, i.e. from the
    // moment the audio menu's plus button created the track until stopping
    // the recording replaces it with a regular loaded track (same id). The
    // device is stored by its miniaudio enumeration name and re-resolved
    // against a fresh enumeration when recording starts, so no miniaudio
    // types (and no device ids tied to one ma_context) live in this header.
    bool is_mic_recording_track;     // Placeholder without audio, awaiting/finishing a recording.
    Mic_Rec_State mic_rec_state;     // READY, RECORDING or PAUSED.
    char mic_device_name[256];       // Miniaudio name of the selected microphone.
    float mic_level;                 // Recent input peak in [0, 1] while recording (meter).
    double mic_recorded_seconds;     // Captured audio so far (paused time excluded).
    char mic_status[96];             // Last recording error/status shown on the timeline.
} Music_Track;

typedef struct {
    Music_Track *elements;  // The dynamic array collection for all loaded tracks.
    size_t count;           // The amount of elements in the array.
    size_t capacity;        // The complete allocated space for the array represented as
                            // the number of collection elements of the array type.
    Space space;            // Arena that owns the elements array (grown with space_dap(), which
                            // starts at its default capacity of 64 tracks). Each track's own
                            // buffers live in that track's Music_Track.space instead.
} Music_Tracks;             // A dynamic array collection that holds music tracks.

typedef struct {
    Rectangle base;             // The base of the scrollbar..
    Rectangle inner_scrollbar;  // The indicator inside the scrollbar.
    bool interaction;           // Checks if the scrollbar is currently
                                // moved.
} Scrollbar;

typedef enum {
    LIVE_BEZIER_NONE,
    LIVE_BEZIER_QUADRATIC,
    LIVE_BEZIER_CUBIC,
    LIVE_BEZIER_QUADRATIC_ADD,
    LIVE_BEZIER_CUBIC_ADD,
} Live_Bezier_Kind;

/**
 * @brief One authored action of a script that is currently edited in the live
 * editor. The values are kept in plain fields so they can be changed through
 * text inputs before they are turned into an actual Frame.
 */
typedef struct {
    Action_Kind kind;              // The BASIC API action this entry represents.
    Live_Bezier_Kind bezier_kind;  // Set for curve actions, otherwise LIVE_BEZIER_NONE.
    bool same_set_as_previous;     // True when this action runs in the same SET block as the previous one.
    int nesting_depth;             // Parallel-group nesting: 0 = own top-level block, 1 = outermost SET
                                   // group, 2+ = subgroup inside a SET group.
    int sequence_group;            // Non-zero when this row is a segment leaf of a loaded SEQUENTIAL chain
                                   // (e.g. an authored bezier-in-SET); rows sharing an id rebuild one chain.
    int sequence_depth;            // Parallel-group depth at which the sequence_group chain is inserted
                                   // into its parent (only meaningful on the chain's first row).
    bool selected;                 // True when this row is part of the current action multi selection.
    Kite_Ids kite_ids;             // Kites this action is applied to.
    float duration;                // Seconds the action takes (move duration for curves).
    float x;                       // Move target x (MOVE / MOVE_ADD).
    float y;                       // Move target y (MOVE / MOVE_ADD).
    float angle;                   // Rotation angle (all rotation kinds and curves).
    float rotation_duration;       // Rotation duration of curve actions.
    Vector2 p1;                    // First control point (absolute curves).
    Vector2 p2;                    // Second control point.
    Vector2 p3;                    // Third control point / end point.
    Vector2 p4;                    // End point of cubic curves.
    TIP tip;                       // The tip that gets rotated (tip rotation kinds).
} Live_Action;

typedef struct {
    Live_Action *elements;
    size_t count;
    size_t capacity;
} Live_Actions;

typedef struct {
    bool active;                         // The live editor window is currently open.
    bool initialized;                    // The text inputs have been set up with the current font.
    bool actions_loaded;                 // The editable actions belong to script_id.
    bool actions_changed;                // An edit changed the actions; applying them drops the upscaled timeline.
    UUID script_id;                      // The script that is being edited. Nil when the editor is closed.
    Live_Actions actions;                // All actions currently in the edited script.
    Action_Kind kind;                    // The action kind selected in the palette.
    Live_Bezier_Kind bezier_kind;        // The curve kind selected in the palette.
    bool join_set;                       // The next action is added to the current SET block.
    Kite_Ids kite_selection;             // Kites enabled for the action currently being edited.
    Kite_Ids marked_kites;               // UI only: kites marked in the kite list (ctrl/shift click).
    ssize_t kite_mark_anchor;            // Row of the kite list that starts a shift range, -1 when unset.
    bool kite_list_focused;              // Last list clicked; decides what Delete/Backspace removes.
    TIP tip;                             // The tip selected for tip rotations.
    ssize_t selected_action;             // Row of the action list that gets edited, -1 for a new action.
    ssize_t selection_anchor;            // Origin of the current shift-click range, -1 when unset.
    ssize_t last_clicked_kind;           // Palette entry of the last click, used for double click add.
    size_t top_action;                   // First visible row of the action list.
    Scrollbar scrollbar;                 // Scrollbar of the action list.
    size_t top_kite;                     // First visible row of the added kites list.
    Scrollbar kite_scrollbar;            // Scrollbar of the added kites list.
    size_t middle_top;                   // First visible row of the middle column (palette/values/buttons).
    Scrollbar middle_scrollbar;          // Scrollbar of the middle column.
    Rectangle middle_viewport;           // Viewport the middle column is clipped to while drawn; zero-sized outside it.
    ssize_t drag_action_index;           // Action held for reordering, -1 when no drag is in progress.
    bool action_drag_active;             // The held action moved far enough to count as a drag.
    ssize_t drag_target_index;           // Action currently hovered as a drop target, -1 when none.
    bool drag_group_target;              // Drop target joins the hovered action into a SET group.
    bool drag_insert_before;             // Reorder drop is placed before the hovered row.
    Vector2 drag_start;                  // Mouse position where the current drag started.
    Text_Input duration_input;           // Text field for the action duration.
    Text_Input x_input;                  // Text field for the move x value.
    Text_Input y_input;                  // Text field for the move y value.
    Text_Input angle_input;              // Text field for the rotation angle.
    Text_Input rotation_duration_input;  // Text field for curve rotation duration.
    Text_Input p1x_input;                // Text field for the first curve point x.
    Text_Input p1y_input;                // Text field for the first curve point y.
    Text_Input p2x_input;                // Text field for the second curve point x.
    Text_Input p2y_input;                // Text field for the second curve point y.
    Text_Input p3x_input;                // Text field for the third curve point x.
    Text_Input p3y_input;                // Text field for the third curve point y.
    Text_Input p4x_input;                // Text field for the fourth curve point x.
    Text_Input p4y_input;                // Text field for the fourth curve point y.
    Space input_space;                   // Arena that owns all text field buffers.
    Space actions_space;                 // Arena that owns the editable actions and their kite id lists.
    Space ui_space;                      // Arena for per-frame scratch lists; reset on every draw.
} Live_Editor;

/**
 * @brief State of the kite order popup (ALT + right click on a kite). The
 * popup lists every kite of env->kite_array in array order: rows can be
 * dragged to reorder the array, each row's checkbox decides whether its
 * kite is respected by tkbc_kite_array_start_position() (ENTER) and each
 * row's eye toggles its kite's visibility (is_active). The list is
 * scrollable like the other UI lists.
 */
typedef struct {
    bool active;                // The popup is currently displayed (modal).
    Rectangle base;             // Popup rectangle, recomputed (window-clamped) every frame.
    size_t anchor_kite_id;      // Highlighted kite: the one clicked to open the popup, moved to
                                // whichever row is clicked inside the popup; its row stays highlighted.
    size_t top;                 // First visible row of the kite list.
    Scrollbar scrollbar;        // Scrollbar of the kite list.
    ssize_t drag_index;         // Row held for reordering, -1 when no drag is in progress.
    bool drag_active;           // The held row moved far enough to count as a drag.
    ssize_t drag_target_index;  // Row currently hovered as drop target, -1 when none.
    bool drag_insert_before;    // Drop is placed before the hovered row.
    Vector2 drag_start;         // Mouse position where the current drag started.
    float drag_scroll_time;     // Time spent dragging at a list edge; drives edge auto-scroll.
} Kite_Order_Popup;

/**
 * @brief One capture (microphone) device found by miniaudio enumeration.
 *
 * Only the display name (and the default flag) is kept: the miniaudio device
 * id is re-resolved by name against a fresh enumeration of the recorder's
 * ma_context when a recording starts.
 */
typedef struct {
    char name[256];       // Miniaudio device name, also its identity for re-resolution.
    bool is_default;      // The system default capture device.
} Mic_Device;

typedef struct {
    Mic_Device *elements;  // Heap array (malloc/realloc, freed on popup close/shutdown).
    size_t count;
    size_t capacity;
} Mic_Devices;

/**
 * @brief State of the microphone selection popup, opened by the audio menu's
 * plus button. It lists every capture device miniaudio enumerates; picking
 * one creates a new mic placeholder track (a timeline ready to record).
 */
typedef struct {
    bool active;                // The popup is currently displayed (modal).
    Rectangle base;             // Popup rectangle, anchored at the opening click, clamped per frame.
    Mic_Devices devices;        // Enumerated microphones (refreshed on open/REFRESH).
    size_t top;                 // First visible row of the device list.
    Scrollbar scrollbar;        // Scrollbar of the device list.
    char status[128];           // Enumeration result text ("No microphone found", ...).
} Mic_Popup;

/**
 * @brief The file format a script download writes. The script menu's
 * DOWNLOAD button opens a popup to pick between the two; every selected
 * script is then written in the chosen format.
 */
typedef enum {
    SCRIPT_DOWNLOAD_DOT_KITE = 0,  // .kite script (tkbc_export_script_to_dot_kite_file_from_mem).
    SCRIPT_DOWNLOAD_DOT_C,         // .c script using the script C API (tkbc_export_script_to_dot_c_file_from_mem).
} Script_Download_Format;

/**
 * @brief State of the script download format popup, opened by the script
 * menu's DOWNLOAD button. Picking a format downloads every selected
 * script in that format; ESC, the close button or a click outside
 * cancels without downloading anything.
 */
typedef struct {
    bool active;         // The popup is currently displayed (modal).
    Rectangle base;      // Popup rectangle, anchored at the opening click, clamped per frame.
} Script_Download_Popup;

typedef struct Mic_Process Mic_Process;  // Recorder device + ring buffer (tkbc-mic-recorder.c).

/**
 * @brief The single in-progress microphone recording, if any.
 *
 * The miniaudio device and its callback ring buffer live in the opaque
 * Mic_Process; the samples drained from the ring into plain memory (the
 * future WAV payload) are owned here. At most one session can be active:
 * starting another placeholder's recording first has to finish this one.
 */
typedef struct {
    Mic_Process *process;       // NULL when no recording session is active.
    UUID track_id;              // Placeholder track this session records into.
    unsigned char *samples;     // Captured s16 mono PCM drained from the ring.
    size_t samples_count;
    size_t samples_capacity;
} Mic_Rec_Session;

/**
 * @brief Kite recording state of the single active kite recording session.
 *
 * Mirrors Mic_Rec_State: there is no per-script placeholder state, the
 * session itself is READY while inactive (retaining its last status for the
 * timeline), RECORDING while poses are sampled per tick, or PAUSED (sampled
 * poses are kept, paused time is not recorded).
 */
typedef enum {
    KITE_REC_READY = 0,    // No session running (Start is enabled on every script timeline).
    KITE_REC_RECORDING,    // Actively sampling the poses of all active kites.
    KITE_REC_PAUSED,       // Sampling paused; captured ticks are kept.
} Kite_Rec_State;

/**
 * @brief One kite pose captured at one recording tick.
 *
 * Only the aspects that changed beyond the recording epsilon since the last
 * emitted pose are flagged, so finalizing emits a KITE_MOVE and/or a
 * KITE_ROTATION leaf only for those aspects. The angle is unwrapped against
 * the previous emitted angle so a rotation never snaps backwards across
 * the 360/0 boundary during playback interpolation.
 */
typedef struct {
    Id kite_id;          // The kite this pose belongs to.
    Vector2 center;      // Absolute center position at this tick.
    float angle;         // Absolute (unwrapped) rotation in degrees at this tick.
    bool has_move;       // The position changed since the last emitted pose.
    bool has_rotation;   // The angle changed since the last emitted pose.
} Kite_Rec_Sample;

/**
 * @brief All kite poses captured at one recording tick (1/TARGET_FPS).
 *
 * A tick with no samples means nothing moved during that tick; finalizing
 * turns it into a KITE_WAIT leaf so the recorded timing is preserved.
 */
typedef struct {
    Kite_Rec_Sample *samples;  // malloc'ed poses of the kites that moved this tick.
    size_t count;
    float duration;            // Seconds this tick spans (one tick, or the final partial tick).
} Kite_Rec_Tick;

/**
 * @brief The single in-progress kite recording, if any.
 *
 * Like the microphone session there is at most one recording at a time: it
 * targets one script (by id) with a frozen insertion point (the original
 * block under the playhead plus the fraction of it that had already
 * elapsed when recording started). Stopping splices the captured ticks
 * into that script at the insertion point, splitting the block there.
 * The buffers are plain malloc/realloc memory, freed on stop/abort.
 */
typedef struct {
    bool active;                 // A recording/paused session exists for script_id.
    UUID script_id;              // Script the recording will be spliced into.
    Kite_Rec_State state;        // READY (inactive), RECORDING or PAUSED.
    double accumulator;          // Unsampled recorded time carried towards the next tick.
    double recorded_seconds;     // Captured seconds so far (paused time excluded).
    size_t insert_block_index;   // Original block the recording splits (source_count appends at the end).
    float split_fraction;        // Fraction of that block already elapsed at record start, in [0, 1].
    float insert_elapsed;        // Script seconds before the split point at record start.
    Kite_Rec_Tick *ticks;        // Captured ticks, in order.
    size_t ticks_count;
    size_t ticks_capacity;
    Kite_Rec_Sample *previous;   // Last emitted pose per kite (epsilon + unwrap reference).
    size_t previous_count;
    size_t previous_capacity;

    Id *captured_kite_ids;       // Every kite captured at least once (becomes owned by the script).
    size_t captured_count;
    size_t captured_capacity;
    char status[96];             // Last recording status/error shown on the script timeline.
} Kite_Rec_Session;

typedef struct Process Process;

typedef struct {
    Color *elements;  // The dynamic array collection for Colors.
    size_t count;     // The amount of elements in the array.
    size_t capacity;  // The complete allocated space for the array represented as
                      // the number of collection elements of the array type.
} Colors;             // A dynamic array collection that holds the type Color.

typedef struct {
    const char *tkbc_dir;           // The dir where all metadata is saved.
    const char *tkbc_keymaps_path;  // The file path where the keymaps are stored.
    Kite *vanilla_kite;             // A representation of all the default kite values.

    Kite_States kite_array;   // The kites that are generated for the current
                              // session of the application.
    Kite_States ghost_kites;  // Client side ghost kites that mirror remote edits
                              // of script kites.
    size_t kite_id_counter;   // The identifier counter for the kite.

    // NOTE: These views can be invalidated by pushing into scripts manually use
    //  tkbc_add_script() instead.
    Frames *frames;        // A view of the current active drawable frames.
    Script *script;        // A view of all the frames that should be
                           // executed in a script.
    Scripts scripts;       // The collection of all the parsed scripts.
    Space _scripts_space;  // The final allocation place for all scripts.

    char *script_file_name;  // The name of the script file '.kite'.

    size_t server_script_frames_index;  // Represents of the index of the frames
                                        // the server is currently executing.
    size_t server_script_frames_count;  // Representation of the amount of
                                        // frames in the current script.
    float server_script_elapsed;        // Script time in seconds at server_script_frames_index, as
                                        // reported by the server in MESSAGE_SCRIPT_META_DATA.
    float server_script_duration;       // Total script time in seconds reported by the server.
    bool server_script_times_valid;     // True when the server sent elapsed/duration times. False for
                                        // older servers; the UI then derives the times locally from
                                        // the frames of the script it received from the server.
    UUID server_script_id;              // Representation of the current script the server
                                        // executes. The nil uuid represents the state where
                                        // no script is loaded.
    bool scripts_parsed;                // If the server has parsed all send scripts.

    bool new_script_selected;      // Representation if a user has selected a new
                                   // script in the UI.
    Script_Executions script_executions;  // All scripts executing right now (authoritative on
                                          // the server/offline, mirror on an online client).
                                          // Presence also means: show this script's timeline.
    size_t focused_execution;             // Index into script_executions the legacy single-script
                                          // views (script/frames/server_script_*) mirror. Only
                                          // valid while < script_executions.count.
    UUIDs pending_script_execution_adds;     // Execution additions queued for the server.
    UUIDs pending_script_execution_removes;  // Execution removals queued for the server.
    bool pending_script_execution_clear;     // A remove-all execution change is queued.
    UUIDs pending_script_deletes;  // Scripts deleted locally whose deletion still has to be announced to the server via
                                   // MESSAGE_SCRIPT_DELETE.
    UUIDs pending_script_updates;  // Scripts the user explicitly re-sent from the script menu. The client deletes
                                   // already known versions on the server before sending these as new scripts.
    Live_Editor live_editor;       // State of the live script editing window.
    Kite_Order_Popup kite_order_popup;  // State of the ALT+right-click kite order popup.
    Mic_Popup mic_popup;           // State of the microphone selection popup (audio menu plus button).
    Script_Download_Popup script_download_popup;  // State of the script download format popup (script menu DOWNLOAD button).
    Mic_Rec_Session mic_recorder;  // The single active microphone recording session, if any.
    Kite_Rec_Session kite_recorder;  // The single active kite recording session, if any.
    bool kite_array_order_pending;      // The kite order popup changed the local kite array order, a
                                        // start-position checkbox or a visibility eye. The client sends
                                        // the authoritative order to the server (MESSAGE_KITE_ARRAY_ORDER) and clears this;
                                        // offline the flag is simply ignored.

    bool script_setup;              // The indication if the initial setup run is executed.
    bool script_interrupt;          // The indication if a script is currently going to be
                                    // loaded.
    size_t frames_collect_depth;    // SET collector nesting depth: >1 while the arguments of an outer
                                    // SET are evaluated, so inner SET/bezier calls return collection
                                    // nodes instead of registering script blocks.
    Frames *frames_capture_stack[16];  // Stack of SEQUENTIAL chain nodes currently capturing every
                                    // registered block (bezier/team builders, live-editor rebuilds).
    size_t frames_capture_count;    // Amount of entries in frames_capture_stack.
    bool script_finished;           // The indication a script has finished.
    bool default_scripts_setup;     // The indication the compiled in default scripts are
                                    // currently being built. Only they get a deterministic
                                    // uuid so that all clients share the same default uuids.
    size_t default_scripts_seq;     // Build-order sequence for deterministic default uuids.
                                    // Reset to 0 before each default build; incremented per
                                    // default script so ids stay stable even if scripts were
                                    // already received from the server.
    size_t default_scripts_amount;  // How many default scripts are compiled in. Gets set
                                    // once the default script input is finished.

    struct {
        bool is_script_quit;
        double script_quit_duration;
    } global_quit;

    bool script_loading;           // Indicates if the script is loaded that si needed to
                                   // functions like scrubbing when the user can not even
                                   // see the script.
    bool script_toggle_pending;    // UI requested script play/pause toggle.
    bool timeline_input_was_inhibited;  // Previous frame's timeline/playback
                                        // input inhibition (edge detection for
                                        // re-enabling Live Script kite input).
    bool timeline_input_was_active;     // The Live Script kite input state to
                                        // restore when playback stops: the state
                                        // captured when play started (or set by
                                        // creation/manual toggles), so a handler
                                        // disabled before play stays disabled.
    bool transport_linked;         // When true, one transport button controls music+script together.
    bool transport_audio_linked;   // Inner audio bracket: one button controls all music tracks together
                                   // (unless transport_linked already merges them with the script).
    bool transport_script_linked;  // Inner script bracket: all script timelines share one button
                                   // (unless transport_linked already merges them with the music).

    int fps;               // The fps of the application.
    size_t window_width;   // The window width of the application.
    size_t window_height;  // The window height of the application.

    Camera2D camera;      // The view onto the kite scene. Only the scene is
                          // transformed; the UI is drawn in screen coordinates.
    Vector2 grid_center;  // World position of the original scene center. The
                          // grid marks it with a red horizontal and a green
                          // vertical line so panning can be reoriented.
    Rectangle original_view;  // World rectangle visible in the original view
                              // (zoom 1, camera reset with F3): the whole
                              // window at startup. Fixed like grid_center, so
                              // it stays put when the window is resized.

    Space _id_space;            // A temporal allocation buffer for script ids.
    Frames scratch_buf_frames;  // A buffer that can be used to construct frames.
    Script scratch_buf_script;  // A buffer that can be used to
                                // construct a script.

    // -------FFMPEG-------
    Music_Tracks music_tracks;    // All sound files that are currently loaded.
    UUIDs pending_music_deletes;  // Track ids whose deletion still has to be announced.
    Process *ffmpeg;              // The pipe and pid of the ffmpeg subprocess.
    bool recording;               // The state if the recording of the window.
    bool rendering;               // The state of the rendering ffmpeg process

    // ------Font------
    Font font;             // The current font to use.
    bool needs_font_free;  // Indication if the font freeing has to be handled
                           // separately.

    // -------UI-------
    Scrollbar keymaps_scrollbar;
    bool keymaps_interaction;                // The status if the keymaps are currently edited.
    bool keymaps_mouse_interaction;          // Checks if a keymap was clicked.
    Key_Box keymaps_interaction_rec_number;  // Represents the box number by kind.

    size_t box_height;                     // The height of one box that contains a keymap description
    size_t screen_items;                   // The amount of keymaps that can currently be displayed.
    size_t keymaps_mouse_interaction_box;  // The id of the box the is clicked.
    size_t keymaps_top_interaction_box;    // The id the current first displayed box.
    Rectangle keymaps_base;                // The base bounding box of the keymaps settings.
    Key_Maps keymaps;                      // The current keymaps

    Text_Input keymaps_search_input;
    Space keymaps_search_input_space;
    bool case_insensitive_search;

    bool timeline_hoverover;        // The status if the mouse is currently on the
                                    // timeline.
    bool timeline_interaction;      // The status if the user controls the timeline.
    Rectangle timeline_base;        // The rectangle that is below the slider.
    Rectangle timeline_front;       // The rectangle that represents the slider.
    float timeline_segment_width;   // The width of a single frame in the timeline.
    float timeline_segments_width;  // The width of all the finished frames in the
                                    // timeline.
    size_t timeline_segments;       // The amount of frames that the timeline displays.

    double bottom_bars_visible_until;  // GetTime() deadline until the bottom bars stay visible after hover.

    bool colorizer;      // If the CE_NG colorizer was selected.
    bool colorizer_111;  // If the 111 (dual line) colorizer was selected.

    Rectangle color_picker_base;                // The base bounding box of the color selection menu.
    Text_Input color_picker_input;              // The hex color text field, owns its buffer
                                                // in color_picker_input_space, no extra allocation.
    Space color_picker_input_space;             // Allocator for the color picker input text.
    bool color_picker_interaction;              // The status if the color picker is currently
                                                // in use.
    bool color_picker_window_picking;           // Denotes if the color is picked from the
                                                // complete screen.
    bool color_picker_input_mouse_interaction;  // Checks if the input box is
                                                // clicked.
    bool color_picker_display_designs;          // If the color pallet or the designs are
                                                // displayed.
    Color last_selected_color;                  // The color that is displayed in the box below the
                                                // input.

    size_t max_favorite_colors;               // The maximum of favorite colors slots that are
                                              // generates in the color picker.
    size_t current_favorite_colors_index;     // The current next free slot of the
                                              // favorite_colors slots.
    Colors favorite_colors;                   // The current storage that holds the data for the
                                              // color_picker favorite color circles.
    Scrollbar color_picker_scrollbar;         // The scrollbar of the color_picker color pallet.
    size_t color_picker_top_interaction_box;  // The current first displayed row of the
                                              // scrollable color pallet.

    Scrollbar kite_designs_scrollbar;         // The scrollbar of the color_picker color pallet.
    size_t kite_designs_top_interaction_box;  // The current first displayed row of the
                                              // scrollable color pallet.
    bool kite_design_upload_mode;             // When true, the kite design list shows an upload drop zone.

    bool menus_interaction;                  // The single shared visibility status of the
                                             // script menu (left) and the audio menu (right):
                                             // they are treated as one thing. TAB toggles
                                             // both together, ESC hides both, and every
                                             // button that auto-hides its menu (NO SCRIPT,
                                             // NO AUDIO, CONFIRM, ...) clears this one flag
                                             // via tkbc_ui_close_menus(), so both hide. Any
                                             // future menu/button must do the same instead
                                             // of keeping a visibility flag of its own.
    Rectangle script_menu_base;              // The bounding box of the complete script menu portion.
    Scrollbar script_menu_scrollbar;         // The side scrollbar of the script menu.
    long script_menu_mouse_interaction_box;  // The id of the box it is clicked.
    size_t script_menu_top_interaction_box;  // The id the current first displayed
                                             // box.
    bool script_menu_mouse_interaction;      // Indicates if a box of the script menu
                                             // is activated.
    long script_menu_selection_anchor;       // The box the next shift click extends the multi selection of the
                                             // script menu from. -1 while there is no anchor.

    Rectangle audio_menu_base;              // The bounding box of the complete audio menu portion.
    Scrollbar audio_menu_scrollbar;         // The side scrollbar of the audio menu.
    long audio_menu_mouse_interaction_box;  // The id of the box it is clicked.
    size_t audio_menu_top_interaction_box;  // The id the current first displayed box.
    bool audio_menu_mouse_interaction;      // Indicates if a box of the audio menu is activated.
    long audio_menu_selection_anchor;       // The box the next shift click extends the multi selection of the
                                            // audio menu from. -1 while there is no anchor.
    bool show_grid_lines;                   // Indicates if the grid lines should be drawn.
    bool show_original_view;                // Indicates if the original view rectangle should be drawn.
    bool show_kite_information;             // Draws the information like kite speed.
    bool text_input_active;                 // The status if a text input field is
                                            // currently focused and all keys should
                                            // go to it.

} Env;  // The global state of the application.

#endif  // TKBC_TYPES_H_
