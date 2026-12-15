#ifndef TKBC_SCRIPT_HANDLER_H_
#define TKBC_SCRIPT_HANDLER_H_

#include "../global/tkbc-types.h"

// ===========================================================================
// ========================== Script Handler =================================
// ===========================================================================

Frame *tkbc_init_frame(Space *space);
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
void tkbc_collect_script_orphan_kite_positions(Space *space, const Script *script, Kite_Positions *orphan_positions);
void tkbc_remap_script_kite_id_arrays_to_kite_ids(Script *script, Kite_Ids current_kite_ids, Kite_Ids kite_ids);

void tkbc_patch_script_kite_positions(Env *env, Script *script, Space *space);
void tkbc_patch_frames_kite_positions(Env *env, Frames *frames, Space *space);
bool tkbc_check_finished_frames(Env *env);
size_t tkbc_check_finished_frames_count(Env *env);

void tkbc_change_visibility_to_non_script_kites(Env *env);
void tkbc_change_visibility_to_script_kites(Env *env, Space *tspace, Script *script);

bool tkbc_load_script_id(Env *env, UUID script_id, bool fresh);
void tkbc_unload_script(Env *env);
int tkbc_unload_script_from_memory(Env *env, UUID script_id);
bool tkbc_delete_script(Env *env, UUID script_id);
void tkbc_download_all_selected_scripts(Env *env);

size_t tkbc_calculate_frame_byte_size(Frame frame);
size_t tkbc_calculate_frames_byte_size(Frames frames);
size_t tkbc_calculate_script_byte_size(Script script);

void tkbc_add_script(Env *env, Script script, bool evict_when_full);
void tkbc_reset_script_scratch_creation(Env *env);
void tkbc_input_handler_script(Env *env);

// -------Live script editing-------
Script *tkbc_find_script_by_id(Env *env, UUID script_id);
UUID tkbc_create_live_script(Env *env);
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
