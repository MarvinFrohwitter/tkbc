#ifndef TKBC_SCRIPT_HANDLER_H_
#define TKBC_SCRIPT_HANDLER_H_

#include "../global/tkbc-types.h"

// ===========================================================================
// ========================== Script Handler =================================
// ===========================================================================

Frame *tkbc_init_frame(Space *space);
Frame_Element tkbc_frame_element_from_frame(Frame frame);
Frame_Element tkbc_frame_element_from_frames(Frames *frames);
Frames *tkbc_frames_node_alloc(Space *space, Frames_Mode mode);
Frames *tkbc_deep_copy_frames_node(Space *space, Frames *frames);
void tkbc_frames_node_push_frame(Space *space, Frames *node, Frame frame);
void tkbc_frames_node_push_frames(Space *space, Frames *node, Frames *child);
void tkbc_reset_frames_state_recursive(Frames *frames);
size_t tkbc_frames_leaf_count(const Frames *frames);
bool tkbc_frames_contains_collection(const Frames *frames);
Frames *tkbc_frames_capture_begin(Env *env, Frames_Mode mode);
Frames *tkbc_frames_capture_end(Env *env);
void tkbc_emit_frames_chain_as_blocks(Env *env, Frames *chain);
void tkbc_render_frames_with_dt(Env *env, Frames *frames, float dt);
Kite_State *tkbc_get_kite_state_by_id(Env *env, size_t id);
Kite *tkbc_get_kite_by_id(Env *env, size_t id);
Kite *tkbc_get_kite_by_id_unwrap(Env *env, size_t id);
bool tkbc_scripts_contains_id(Scripts scripts, UUID script_id);
bool tkbc_contains_id(Kite_Ids kite_ids, size_t id);
bool tkbc_find_first_active_script_kite(Env *env, Id *id);
size_t tkbc_get_active_kite_count(Kite_States *kite_states);
void tkbc_redirect_script_elements(Script *script);
void tkbc_remove_redirect_script_elements(Script *script);

Frame tkbc_deep_copy_frame(Space *space, Frame *frame);
Frames tkbc_deep_copy_frames(Space *space, Frames *frames);
Script tkbc_deep_copy_script(Space *space, Space *upscale_space, Script *script);
void tkbc_destroy_frames_internal_data(Frames *frames);
void tkbc_reset_frames_internal_data(Frames *frames);
void tkbc_render_frame(Env *env, Frame *frame);

void tkbc_remap_frames_kite_ids(Frames *frames, Kite_Ids current_kite_ids, Kite_Ids kite_ids);
void tkbc_collect_script_kite_ids(Space *space, const Script *script, Kite_Ids *current_kite_ids);
void tkbc_collect_frames_kite_ids(Space *space, const Frames *frames, Kite_Ids *current_kite_ids);
void tkbc_collect_frames_leaf_kite_ids(Space *space, const Frames *frames, Kite_Ids *current_kite_ids);
void tkbc_collect_script_orphan_kite_positions(Space *space, const Script *script, Kite_Positions *orphan_positions);
void tkbc_remap_script_kite_id_arrays_to_kite_ids(Script *script, Kite_Ids current_kite_ids, Kite_Ids kite_ids);

void tkbc_patch_script_kite_positions(Env *env, Script *script, Space *space);
void tkbc_patch_frames_kite_positions(Env *env, Frames *frames, Space *space);
bool tkbc_check_finished_frames(Env *env);
size_t tkbc_check_finished_frames_count(Env *env);

void tkbc_change_visibility_to_non_script_kites(Env *env);
void tkbc_change_visibility_to_script_kites(Env *env, Space *tspace, Script *script);

bool tkbc_load_script_id(Env *env, UUID script_id, bool fresh);
void tkbc_change_visibility_to_script_executions(Env *env, Space *tspace, UUID changed_script_id);

Script_Execution *tkbc_find_script_execution(Env *env, UUID script_id);
Script_Execution *tkbc_focused_script_execution(Env *env);
bool tkbc_script_id_is_executing(Env *env, UUID script_id);
bool tkbc_has_active_script_execution(Env *env);
bool tkbc_any_script_execution_playing(Env *env);
// True while kite input must stay disabled: any script is playing.
bool tkbc_timeline_input_inhibited(Env *env);
// True while a timeline UI element is being interacted with (script/music
// bar scrub or volume drag). During interaction the input handler flag must
// not switch at all: no disabling and no re-activation happens then.
bool tkbc_timeline_interaction_active(Env *env);
// Edge-based sync of the belonging Live Script kite's input handler: clears
// it while inhibited (continuously, no toggling) and re-activates it once
// when inhibition ends. Returns the current inhibition state.
bool tkbc_sync_timeline_input_handlers(Env *env, size_t own_kite_id, bool has_own_kite_id);
UUID tkbc_find_script_owner_for_kite(Env *env, size_t kite_id);
bool tkbc_add_script_execution(Env *env, UUID script_id, bool fresh);
bool tkbc_remove_script_execution(Env *env, UUID script_id);
void tkbc_clear_script_executions(Env *env);
void tkbc_focus_script_execution(Env *env, UUID script_id);
void tkbc_sync_legacy_view_to_focused_execution(Env *env);
void tkbc_capture_legacy_view_to_execution(Env *env);
bool tkbc_toggle_script_execution_by_id(Env *env, UUID script_id);
void tkbc_toggle_all_script_executions(Env *env);
bool tkbc_tick_script_execution(Env *env, Script_Execution *execution);
void tkbc_update_all_script_executions(Env *env);
void tkbc_queue_script_execution_add(Env *env, UUID script_id);
void tkbc_queue_script_execution_remove(Env *env, UUID script_id);
void tkbc_queue_script_execution_clear(Env *env);
void tkbc_clear_pending_script_executions(Env *env);
void tkbc_unload_script(Env *env);
int tkbc_unload_script_from_memory(Env *env, UUID script_id);
bool tkbc_delete_script(Env *env, UUID script_id);
void tkbc_download_all_selected_scripts(Env *env, Script_Download_Format format);

size_t tkbc_calculate_frame_byte_size(Frame frame);
size_t tkbc_calculate_frames_byte_size(Frames frames);
size_t tkbc_calculate_script_byte_size(Script script);

void tkbc_add_script(Env *env, Script script, bool evict_when_full);
void tkbc_reset_script_scratch_creation(Env *env);
void tkbc_input_handler_script(Env *env);
void tkbc_input_handler_start_position(Env *env);

// -------Live script editing-------
Script *tkbc_find_script_by_id(Env *env, UUID script_id);
Script *tkbc_find_script_by_name(Env *env, const char *name);
UUID tkbc_create_live_script(Env *env);
// Creates the "Live Script": a normal (non-live-editor) empty script owning
// every connection kite (ids >= CLIENT_BASE_ID), or one freshly generated
// default kite when there are none (offline). execute_locally starts the
// execution here (offline/standalone); otherwise the script update and the
// execution add are queued for the server. The script is identified by its
// exact name, which is transmitted with it, so no wire change is needed.
UUID tkbc_create_client_live_script(Env *env, bool execute_locally);
bool tkbc_script_is_client_live_script(const Script *script);
bool tkbc_is_client_live_script_kite(Env *env, const Kite_State *state);
bool tkbc_client_live_kite_belongs_to_client(Env *env, const Kite_State *state, size_t own_kite_id);
bool tkbc_activate_client_live_script_kite(Env *env, UUID script_id, size_t own_kite_id);
void tkbc_live_editor_copy_kite_ids(Space *space, const Kite_Ids *source, Kite_Ids *target);
void tkbc_live_editor_toggle_kite_selection(Env *env, Id kite_id);
void tkbc_live_editor_clear_kite_marks(Env *env);
void tkbc_live_editor_set_kite_mark(Env *env, Id kite_id, bool marked);
void tkbc_live_editor_toggle_marked_kite_selection(Env *env, Id kite_id);
size_t tkbc_live_editor_delete_marked_kites(Env *env);
void tkbc_live_editor_clear_actions(Env *env);
void tkbc_live_editor_load_actions(Env *env);
void tkbc_live_editor_normalize_set_flags(Live_Editor *editor);
void tkbc_live_editor_apply_actions(Env *env);
void tkbc_live_editor_add_kite(Env *env);
void tkbc_live_editor_remove_kite(Env *env, Id kite_id);
void tkbc_live_editor_finalize(Env *env);
void tkbc_set_kite_positions_from_kite_frames_positions(Env *env);
void tkbc_execute_scrub_slide(Env *env, bool drag_left);
void tkbc_scrub_to_index(Env *env, size_t target_index);
void tkbc_toggle_script_execution(Env *env);
void tkbc_restore_script_frame_states(Env *env);
void tkbc_scrub_frames(Env *env);

// Where in a script's original (non-upscaled) blocks a recorded sequence
// is spliced in: the block at block_index is split so its first `fraction`
// stays before the recorded blocks and the remainder follows them.
typedef struct {
    size_t block_index;  // Original block to split; the authored block count appends at the end.
    float fraction;      // Fraction of that block already elapsed, in [0, 1].
    float elapsed;       // Script seconds before the split point.
} Script_Insertion;

// Resolves an upscaled timeline index (an execution's frames_index) to the
// original block containing it, replicating the upscale slicing per block.
bool tkbc_script_insertion_at_index(Env *env, UUID script_id, size_t upscaled_index, float fps,
                                    Script_Insertion *out);

// Splices recorded blocks into a script's originals at the insertion point,
// splitting the block there, invalidates the upscaled timeline and (unless
// the execution is a server mirror) reloads the script scrubbed to the end
// of the recording with its previous play/pause state restored. Kites in
// captured_ids become owned by the script.
bool tkbc_script_splice_frames(Env *env, UUID script_id, const Script_Insertion *insertion, Frames *recorded,
                               size_t recorded_count, const Id *captured_ids, size_t captured_count,
                               float recorded_duration);

float tkbc_original_duration_across_frames_collection(const Frames *frames);
void tkbc_script_timeline_times(const Script *script, size_t frames_index, float *elapsed, float *duration);
bool tkbc_script_upscaled_timeline_times(const Script *script, size_t frames_index, size_t frames_count, float fps,
                                         float *elapsed, float *duration);
size_t tkbc_upscale_step_count(float duration, float fps);
void tkbc_upscale_script(Env *env, Space *tspace, Script *script, float fps);
void tkbc_simulate_script_and_bake_positions(Env *env, Space *tspace, Script *script);

// ===========================================================================
// ========================== SCRIPT HANDLER INTERNAL ========================
// ===========================================================================

Vector2 tkbc_script_move_with_dt(Kite *kite, Vector2 position, float duration, float dt);
float tkbc_script_rotate_with_dt(Kite *kite, float angle, float duration, bool adding, float dt);
float tkbc_script_rotate_tip_with_dt(Kite *kite, TIP tip, float angle, float duration, bool adding, float dt);
float tkbc_check_angle_zero(Kite *kite, Action_Kind kind, Action action, float duration);
void tkbc_render_frame_with_dt(Env *env, Frame *frame, float dt);

#endif  // TKBC_SCRIPT_HANDLER_H_
