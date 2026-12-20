#include "../../external/cassert/cassert.h"

#include "../choreographer/tkbc-kite-recorder.h"
#include "../choreographer/tkbc-script-handler.h"
#include "../choreographer/tkbc.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include <math.h>
#include <string.h>

#include "../../external/space/space.h"

// Builds an env with one empty live script (a single WAIT 0 block), one
// active kite and a paused execution for the script, ready to record into.
static Env *kite_rec_test_env(UUID *script_id_out, Id kite_id) {
    Env *env = tkbc_init_env();
    UUID script_id = tkbc_create_live_script(env);
    Script *script = tkbc_find_script_by_id(env, script_id);
    script->is_live = false;
    script->was_send = true;

    Kite_State state = tkbc_init_kite();
    state.kite_id = kite_id;
    state.is_active = true;
    state.kite->center = (Vector2){100, 100};
    state.kite->angle = 350;
    tkbc_dap(&env->kite_array, state);

    Script_Execution execution = {0};
    execution.script_id = script_id;
    execution.finished = true;  // paused
    execution.frames_count = 1;
    execution.frames_index = 0;
    tkbc_dap(&env->script_executions, execution);

    *script_id_out = script_id;
    return env;
}

static bool kite_rec_uuids_contains(UUIDs *queue, UUID script_id) {
    for (size_t i = 0; i < queue->count; ++i) {
        if (tkbc_uuid_equals(queue->elements[i], script_id)) {
            return true;
        }
    }
    return false;
}

static Test kite_record_pause_resume_stop_splices_into_empty_script(void) {
    Test test = cassert_init_test("kite recording captures ticks, honors pause and splices on stop");
    UUID script_id = tkbc_uuid_nil();
    Env *env = kite_rec_test_env(&script_id, 42);
    Kite *kite = tkbc_get_kite_by_id(env, 42);

    tkbc_kite_start_recording(env, script_id);
    cassert_bool_eq(env->kite_recorder.active, true);
    cassert_int_eq(env->kite_recorder.state, KITE_REC_RECORDING);

    // Tick 1: move + rotate across the 360 boundary (350 -> 10 unwraps to 370).
    kite->center = (Vector2){150, 120};
    kite->angle = 10;
    tkbc_kite_recorder_update_dt(env, 1.0 / 60.0);
    cassert_size_t_eq(env->kite_recorder.ticks_count, 1);
    cassert_size_t_eq(env->kite_recorder.ticks[0].count, 1);
    cassert_bool_eq(env->kite_recorder.ticks[0].samples[0].has_move, true);
    cassert_bool_eq(env->kite_recorder.ticks[0].samples[0].has_rotation, true);
    cassert_float_eq(env->kite_recorder.ticks[0].samples[0].angle, 370.0f);

    // Tick 2: nothing moved -> an empty (WAIT) tick keeps the timing.
    tkbc_kite_recorder_update_dt(env, 1.0 / 60.0);
    cassert_size_t_eq(env->kite_recorder.ticks_count, 2);
    cassert_size_t_eq(env->kite_recorder.ticks[1].count, 0);

    // Paused: movement and time are discarded.
    tkbc_kite_toggle_recording_pause(env, script_id);
    cassert_int_eq(env->kite_recorder.state, KITE_REC_PAUSED);
    kite->center = (Vector2){999, 999};
    tkbc_kite_recorder_update_dt(env, 1.0);
    cassert_size_t_eq(env->kite_recorder.ticks_count, 2);

    // Resumed: two more ticks, the first carrying the new pose.
    tkbc_kite_toggle_recording_pause(env, script_id);
    kite->center = (Vector2){160, 120};
    tkbc_kite_recorder_update_dt(env, 2.0 / 60.0);
    cassert_size_t_eq(env->kite_recorder.ticks_count, 4);

    tkbc_kite_stop_recording(env, script_id);
    cassert_bool_eq(env->kite_recorder.active, false);
    cassert_int_eq(env->kite_recorder.state, KITE_REC_READY);

    Script *script = tkbc_find_script_by_id(env, script_id);
    cassert_ptr_neq(script, NULL);
    // The empty WAIT 0 block is replaced by the four recorded ticks.
    cassert_size_t_eq(script->original_count, 4);
    Frames *first = &script->original_elements[0];
    cassert_size_t_eq(first->elements[0].as.frame.kind, ACTION_KITE_MOVE);
    cassert_float_eq(first->elements[0].as.frame.action.as_move.position.x, 150.0f);
    cassert_float_eq(first->elements[0].as.frame.action.as_move.position.y, 120.0f);
    cassert_size_t_eq(first->elements[1].as.frame.kind, ACTION_KITE_ROTATION);
    cassert_float_eq(first->elements[1].as.frame.action.as_rotation.angle, 370.0f);
    cassert_size_t_eq(script->original_elements[1].elements[0].as.frame.kind, ACTION_KITE_WAIT);
    cassert_float_eq(script->original_elements[2].elements[0].as.frame.action.as_move.position.x, 160.0f);

    // The captured kite became owned, the script is queued for re-send.
    cassert_bool_eq(tkbc_contains_id(script->owned_kite_ids, 42), true);
    cassert_bool_eq(script->was_send, false);
    cassert_bool_eq(kite_rec_uuids_contains(&env->pending_script_updates, script_id), true);
    cassert_bool_eq(kite_rec_uuids_contains(&env->pending_script_deletes, script_id), true);
    // The execution is re-queued behind the resend so the new version is
    // loaded again on every client instead of losing its timeline.
    cassert_bool_eq(kite_rec_uuids_contains(&env->pending_script_execution_adds, script_id), true);

    // The execution survived the splice, still paused.
    Script_Execution *execution = tkbc_find_script_execution(env, script_id);
    cassert_ptr_neq(execution, NULL);
    cassert_bool_eq(execution->finished, true);

    tkbc_kite_recorder_shutdown(env);
    tkbc_destroy_env(env);
    return test;
}

static Test kite_record_without_movement_is_discarded(void) {
    Test test = cassert_init_test("kite recording without movement is discarded on stop");
    UUID script_id = tkbc_uuid_nil();
    Env *env = kite_rec_test_env(&script_id, 43);

    tkbc_kite_start_recording(env, script_id);
    tkbc_kite_recorder_update_dt(env, 3.0 / 60.0);
    tkbc_kite_stop_recording(env, script_id);

    Script *script = tkbc_find_script_by_id(env, script_id);
    cassert_ptr_neq(script, NULL);
    cassert_size_t_eq(script->original_elements ? script->original_count : script->count, 1);  // still just the empty WAIT 0
    cassert_bool_eq(script->was_send, true);
    cassert_bool_eq(env->kite_recorder.active, false);
    cassert_string_eq(env->kite_recorder.status, "Recording too short");

    tkbc_kite_recorder_shutdown(env);
    tkbc_destroy_env(env);
    return test;
}

// Builds an env holding one hand-made script with a 2s MOVE_ADD block and a
// 4s WAIT block, for the insertion/splice tests.
static Env *kite_rec_test_env_two_blocks(UUID *script_id_out) {
    Env *env = tkbc_init_env();
    Kite_State state = tkbc_init_kite();
    state.kite_id = 7;
    state.kite->center = (Vector2){0, 0};
    tkbc_dap(&env->kite_array, state);

    Script script = {0};
    script.id = tkbc_uuid_from_number(777);
    assert(space_init_capacity(&script.space, 4096));  // no Test object in this helper

    Frames *move_block = tkbc_frames_node_alloc(&script.space, FRAMES_PARALLEL);
    Frame move = {0};
    move.node_kind = FRAME_NODE_FRAME;
    move.kind = ACTION_KITE_MOVE_ADD;
    move.duration = 2.0f;
    move.original_duration = 2.0f;
    move.action.as_move_add.position = (Vector2){50, 0};
    move.kite_id_array.elements = space_malloc(&script.space, sizeof(Id));
    move.kite_id_array.elements[0] = 7;
    move.kite_id_array.count = 1;
    move.kite_id_array.capacity = 1;
    tkbc_frames_node_push_frame(&script.space, move_block, move);

    Frames *wait_block = tkbc_frames_node_alloc(&script.space, FRAMES_PARALLEL);
    Frame wait = {0};
    wait.node_kind = FRAME_NODE_FRAME;
    wait.kind = ACTION_KITE_WAIT;
    wait.duration = 4.0f;
    wait.original_duration = 4.0f;
    tkbc_frames_node_push_frame(&script.space, wait_block, wait);

    Frames *blocks = space_malloc(&script.space, 2 * sizeof(*blocks));
    blocks[0] = *move_block;
    blocks[1] = *wait_block;
    script.elements = blocks;
    script.original_elements = blocks;
    script.count = 2;
    script.original_count = 2;
    script.capacity = 2;
    script.original_capacity = 2;
    script.internal_redirect = true;
    space_dap(&env->_scripts_space, &env->scripts, script);

    *script_id_out = script.id;
    return env;
}

static Test kite_insertion_resolves_upscaled_index(void) {
    Test test = cassert_init_test("insertion resolves an upscaled index to its original block");
    UUID script_id = tkbc_uuid_nil();
    Env *env = kite_rec_test_env_two_blocks(&script_id);

    Script_Insertion insertion = {0};
    // 60fps: block 0 spans slices 0..119, block 1 slices 120..359.
    cassert_bool_eq(tkbc_script_insertion_at_index(env, script_id, 0, 60.0f, &insertion), true);
    cassert_size_t_eq(insertion.block_index, 0);
    cassert_float_eq(insertion.fraction, 0.0f);
    cassert_float_eq(insertion.elapsed, 0.0f);

    cassert_bool_eq(tkbc_script_insertion_at_index(env, script_id, 180, 60.0f, &insertion), true);
    cassert_size_t_eq(insertion.block_index, 1);
    cassert_float_eq(insertion.fraction, 0.25f);
    cassert_float_eq(insertion.elapsed, 3.0f);

    cassert_bool_eq(tkbc_script_insertion_at_index(env, script_id, 9999, 60.0f, &insertion), true);
    cassert_size_t_eq(insertion.block_index, 2);
    cassert_float_eq(insertion.elapsed, 6.0f);

    tkbc_destroy_env(env);
    return test;
}

static Test kite_splice_splits_block_at_fraction(void) {
    Test test = cassert_init_test("splice splits the insertion block at the fraction");
    UUID script_id = tkbc_uuid_nil();
    Env *env = kite_rec_test_env_two_blocks(&script_id);

    Space temp_space = {.alloc_method = SPACE_METHOD_MALLOC};
    Frames *recorded_node = tkbc_frames_node_alloc(&temp_space, FRAMES_PARALLEL);
    Frame wait = {0};
    wait.node_kind = FRAME_NODE_FRAME;
    wait.kind = ACTION_KITE_WAIT;
    wait.duration = 0.5f;
    wait.original_duration = 0.5f;
    tkbc_frames_node_push_frame(&temp_space, recorded_node, wait);
    Frames recorded = *recorded_node;

    Script_Insertion insertion = {.block_index = 0, .fraction = 0.5f, .elapsed = 1.0f};
    Id captured = 7;
    cassert_bool_eq(tkbc_script_splice_frames(env, script_id, &insertion, &recorded, 1, &captured, 1, 0.5f), true);

    Script *script = tkbc_find_script_by_id(env, script_id);
    cassert_ptr_neq(script, NULL);
    // head (half of 2s) + recorded (0.5s) + tail (half of 2s) + untouched WAIT (4s)
    cassert_size_t_eq(script->original_count, 4);
    cassert_float_eq(tkbc_original_duration_across_frames_collection(&script->original_elements[0]), 1.0f);
    cassert_float_eq(tkbc_original_duration_across_frames_collection(&script->original_elements[1]), 0.5f);
    cassert_float_eq(tkbc_original_duration_across_frames_collection(&script->original_elements[2]), 1.0f);
    cassert_float_eq(tkbc_original_duration_across_frames_collection(&script->original_elements[3]), 4.0f);
    cassert_bool_eq(tkbc_contains_id(script->owned_kite_ids, 7), true);

    space_free_space(&temp_space);
    tkbc_destroy_env(env);
    return test;
}

static Test kite_record_mirror_snapshot_id_maps_to_local_script_id(void) {
    Test test = cassert_init_test("kite recording maps mirror snapshot ids to the script's local ids");
    Env *env = tkbc_init_env();
    UUID script_id = tkbc_create_live_script(env);
    Script *script = tkbc_find_script_by_id(env, script_id);
    script->is_live = false;

    // The script's local generated kite (owned, hidden on a mirror client)...
    space_dap(&script->space, &script->owned_kite_ids, (Id) 100);
    Kite_State local = tkbc_init_kite();
    local.kite_id = 100;
    local.owner_script_id = script_id;
    local.is_script_kite = true;
    tkbc_dap(&env->kite_array, local);

    // ...and the snapshot kite with its server id, which is the visible,
    // flyable one on a mirror client while recording.
    Kite_State snapshot = tkbc_init_kite();
    snapshot.kite_id = 555;
    snapshot.owner_script_id = script_id;
    snapshot.is_script_kite = true;
    snapshot.is_active = true;
    snapshot.kite->center = (Vector2){100, 100};
    tkbc_dap(&env->kite_array, snapshot);

    Script_Execution execution = {0};
    execution.script_id = script_id;
    execution.finished = true;
    execution.frames_count = 1;
    execution.frames_index = 0;
    tkbc_dap(&env->script_executions, execution);

    tkbc_kite_start_recording(env, script_id);
    Kite_State *flown = tkbc_get_kite_state_by_id(env, 555);
    flown->kite->center = (Vector2){180, 140};
    tkbc_kite_recorder_update_dt(env, 1.0 / 60.0);
    tkbc_kite_stop_recording(env, script_id);

    script = tkbc_find_script_by_id(env, script_id);
    cassert_ptr_neq(script, NULL);
    cassert_size_t_eq(script->original_count, 1);
    Frame *move = &script->original_elements[0].elements[0].as.frame;
    cassert_size_t_eq(move->kite_id_array.count, 1);
    // The recorded frame references the local id, not the snapshot id, so
    // the script keeps exactly one kite per recorded kite.
    cassert_size_t_eq(move->kite_id_array.elements[0], 100);
    cassert_bool_eq(tkbc_contains_id(script->owned_kite_ids, 100), true);
    cassert_bool_eq(tkbc_contains_id(script->owned_kite_ids, 555), false);
    cassert_size_t_eq(script->owned_kite_ids.count, 1);

    tkbc_kite_recorder_shutdown(env);
    tkbc_destroy_env(env);
    return test;
}

static Test kite_record_held_angle_is_recorded_absolute(void) {
    Test test = cassert_init_test("kite recording emits the held angle as absolute first-tick rotation");
    Env *env = tkbc_init_env();
    UUID script_id = tkbc_create_live_script(env);
    Script *script = tkbc_find_script_by_id(env, script_id);
    script->is_live = false;

    Kite_State state = tkbc_init_kite();
    state.kite_id = 42;
    state.is_active = true;
    state.kite->center = (Vector2){100, 100};
    state.kite->angle = 90;
    tkbc_dap(&env->kite_array, state);
    space_dap(&script->space, &script->owned_kite_ids, (Id) 42);

    // Load (upscale + bake) the empty script, then rewrite its baked start
    // angle to 0: the scripted angle at the splice differs from the
    // manually held 90 degrees, so only an absolute recorded rotation can
    // reproduce the flown angle on playback.
    cassert_bool_eq(tkbc_add_script_execution(env, script_id, true), true);
    script = tkbc_find_script_by_id(env, script_id);
    bool rewritten = false;
    for (size_t b = 0; b < script->count; ++b) {
        Frames *block = &script->elements[b];
        for (size_t p = 0; p < block->kite_frame_positions.count; ++p) {
            if (block->kite_frame_positions.elements[p].kite_id == 42) {
                block->kite_frame_positions.elements[p].angle = 0.0f;
                rewritten = true;
            }
        }
    }
    cassert_bool_eq(rewritten, true);

    tkbc_kite_start_recording(env, script_id);
    // Hold the angle at 90 the whole time; only the position changes. The
    // angle itself never changes, so the first tick must still emit it
    // absolutely or playback would keep the scripted 0 degrees.
    Kite *kite = tkbc_get_kite_by_id(env, 42);
    kite->center = (Vector2){200, 100};
    tkbc_kite_recorder_update_dt(env, 1.0 / 60.0);
    tkbc_kite_stop_recording(env, script_id);

    script = tkbc_find_script_by_id(env, script_id);
    cassert_ptr_neq(script, NULL);
    cassert_size_t_eq(script->original_count, 1);
    float rotation_angle = 0.0f;
    bool has_rotation = false;
    bool has_move = false;
    Frames *block = &script->original_elements[0];
    for (size_t i = 0; i < block->count; ++i) {
        Frame *leaf = &block->elements[i].as.frame;
        if (leaf->kind == ACTION_KITE_ROTATION) {
            has_rotation = true;
            rotation_angle = leaf->action.as_rotation.angle;
        }
        if (leaf->kind == ACTION_KITE_MOVE) {
            has_move = true;
        }
    }
    cassert_bool_eq(has_move, true);
    cassert_bool_eq(has_rotation, true);
    cassert_float_eq(rotation_angle, 90.0f);

    tkbc_kite_recorder_shutdown(env);
    tkbc_destroy_env(env);
    return test;
}

static Test absolute_rotation_travels_from_nonzero_old_angle(void) {
    Test test = cassert_init_test("tkbc_script_rotate_with_dt(absolute travels in sign(target) direction)");

    // From 350 to an absolute 10 (+20 wrapped travel, not +10): a tenth of
    // the duration must advance by a tenth of the 20 degree travel.
    Kite kite = {0};
    kite.old_angle = 350.0f;
    kite.angle = 350.0f;
    tkbc_script_rotate_with_dt(&kite, 10.0f, 1.0f, false, 0.1f);
    cassert_bool_eq(fabsf(kite.angle - 352.0f) < 0.1f, true);  // travel search tolerance

    // From 10 to an absolute 370 (same wrapped target 10): no travel.
    kite.old_angle = 10.0f;
    kite.angle = 10.0f;
    tkbc_script_rotate_with_dt(&kite, 370.0f, 1.0f, false, 0.1f);
    cassert_float_eq(kite.angle, 10.0f);

    // From 10 to an absolute -90: travel is -100 (direction of the sign),
    // a tenth advances by -10.
    kite.old_angle = 10.0f;
    kite.angle = 10.0f;
    tkbc_script_rotate_with_dt(&kite, -90.0f, 1.0f, false, 0.1f);
    cassert_bool_eq(fabsf(kite.angle) < 0.1f, true);

    return test;
}

void tkbc_test_kite_recorder(Tests *tests) {
    cassert_dap(tests, kite_record_pause_resume_stop_splices_into_empty_script());
    cassert_dap(tests, kite_record_without_movement_is_discarded());
    cassert_dap(tests, kite_insertion_resolves_upscaled_index());
    cassert_dap(tests, kite_splice_splits_block_at_fraction());
    cassert_dap(tests, kite_record_mirror_snapshot_id_maps_to_local_script_id());
    cassert_dap(tests, kite_record_held_angle_is_recorded_absolute());
    cassert_dap(tests, absolute_rotation_travels_from_nonzero_old_angle());
}
