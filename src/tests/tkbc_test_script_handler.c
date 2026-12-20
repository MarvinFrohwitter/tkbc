#include "../../external/cassert/cassert.h"

#include "../choreographer/tkbc-script-api.h"
#include "../choreographer/tkbc-script-converter.h"
#include "../choreographer/tkbc-script-handler.h"
#include "../choreographer/tkbc.h"
#include "../network/messages/tkbc-messages.h"
#include "../network/tkbc-network-common.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../../external/space/space.h"
#include "../global/tkbc-utils.h"

Test init_frame(void) {
    Test test = cassert_init_test("tkbc_init_frame()");

    uintptr_t stack = 0;
    Frame *frame = NULL;
    cassert_ptr_neq(&frame, &stack + 0);
    cassert_set_last_cassert_description(&test, "A stack variable and the next one should not have the same stack "
                                                "address.");

    void *frame_before = frame;
    cassert_ptr_eq(frame, frame_before);

    Space space = {.alloc_method = SPACE_METHOD_MALLOC};
    frame = tkbc_init_frame(&space);
    cassert_ptr_neq(frame, NULL);  // To ensure the allocation is valid, otherwise
                                   // the next test is pointless.
    cassert_ptr_neq(frame, frame_before);
    cassert_set_last_cassert_description(&test, "Frame before and after should not be the same.");

    free(frame);
    frame = NULL;

    space_free_space_internals_without_freeing_data(&space);
    return test;
}

Test get_kite_by_id(void) {
    Test test = cassert_init_test("tkbc_get_kite_by_id()");
    Env *env = tkbc_init_env();
    Kite_State kite_state0 = tkbc_init_kite();
    kite_state0.kite_id = 0;
    Kite_State kite_state1 = tkbc_init_kite();
    kite_state1.kite_id = 1;
    Kite_State kite_state2 = tkbc_init_kite();
    kite_state2.kite_id = 2;
    tkbc_dap(&env->kite_array, kite_state0);
    tkbc_dap(&env->kite_array, kite_state1);
    tkbc_dap(&env->kite_array, kite_state2);
    cassert_size_t_eq(env->kite_array.count, (size_t) 3);

    Kite *kite = tkbc_get_kite_by_id(env, 0);
    cassert_ptr_eq(kite_state0.kite, kite);

    kite = tkbc_get_kite_by_id(env, kite_state0.kite_id);
    cassert_ptr_eq(kite_state0.kite, kite);
    kite = tkbc_get_kite_by_id(env, kite_state1.kite_id);
    cassert_ptr_eq(kite_state1.kite, kite);
    kite = tkbc_get_kite_by_id(env, kite_state2.kite_id);
    cassert_ptr_eq(kite_state2.kite, kite);

    kite = tkbc_get_kite_by_id(env, kite_state0.kite_id + 100);
    cassert_ptr_eq(NULL, kite);

    tkbc_destroy_env(env);
    return test;
}

Test get_kite_state_by_id(void) {
    Test test = cassert_init_test("tkbc_get_kite_state_by_id()");
    Env *env = tkbc_init_env();
    Kite_State kite_state0 = tkbc_init_kite();
    kite_state0.kite_id = 0;
    Kite_State kite_state1 = tkbc_init_kite();
    kite_state1.kite_id = 1;
    Kite_State kite_state2 = tkbc_init_kite();
    kite_state2.kite_id = 2;
    tkbc_dap(&env->kite_array, kite_state0);
    tkbc_dap(&env->kite_array, kite_state1);
    tkbc_dap(&env->kite_array, kite_state2);
    cassert_size_t_eq(env->kite_array.count, (size_t) 3);

    Kite_State *ret_kite_state = tkbc_get_kite_state_by_id(env, 0);
    cassert_ptr_neq(&kite_state0, ret_kite_state);
    cassert_ptr_eq(kite_state0.kite, ret_kite_state->kite);
    cassert_size_t_eq(kite_state0.kite_id, ret_kite_state->kite_id);

    ret_kite_state = tkbc_get_kite_state_by_id(env, kite_state0.kite_id);
    cassert_ptr_neq(&kite_state0, ret_kite_state);
    cassert_ptr_eq(kite_state0.kite, ret_kite_state->kite);
    cassert_size_t_eq(kite_state0.kite_id, ret_kite_state->kite_id);

    ret_kite_state = tkbc_get_kite_state_by_id(env, kite_state1.kite_id);
    cassert_ptr_neq(&kite_state1, ret_kite_state);
    cassert_ptr_eq(kite_state1.kite, ret_kite_state->kite);
    cassert_size_t_eq(kite_state1.kite_id, ret_kite_state->kite_id);

    ret_kite_state = tkbc_get_kite_state_by_id(env, kite_state2.kite_id);
    cassert_ptr_neq(&kite_state2, ret_kite_state);
    cassert_ptr_eq(kite_state2.kite, ret_kite_state->kite);
    cassert_size_t_eq(kite_state2.kite_id, ret_kite_state->kite_id);

    ret_kite_state = tkbc_get_kite_state_by_id(env, kite_state0.kite_id + 100);
    cassert_ptr_eq(NULL, ret_kite_state);

    tkbc_destroy_env(env);
    return test;
}

Test contains_id(void) {
    Test test = cassert_init_test("tkbc_contains_id()");
    Kite_Ids kite_ids = tkbc_indexs_range(4, 13);
    cassert_size_t_eq(kite_ids.count, (size_t) 9);

    bool contains = tkbc_contains_id(kite_ids, 12);
    cassert_bool_eq(contains, true);
    contains = tkbc_contains_id(kite_ids, 13);
    cassert_bool_neq(contains, true);
    contains = tkbc_contains_id(kite_ids, 0);
    cassert_bool_neq(contains, true);
    contains = tkbc_contains_id(kite_ids, 1);
    cassert_bool_neq(contains, true);
    contains = tkbc_contains_id(kite_ids, 2);
    cassert_bool_neq(contains, true);
    contains = tkbc_contains_id(kite_ids, 3);
    cassert_bool_neq(contains, true);

    contains = tkbc_contains_id(kite_ids, 4);
    cassert_bool_eq(contains, true);
    contains = tkbc_contains_id(kite_ids, 8);
    cassert_bool_eq(contains, true);
    contains = tkbc_contains_id(kite_ids, 9);
    cassert_bool_eq(contains, true);

    free(kite_ids.elements);
    return test;
}

Test deep_copy_frame(void) {
    Test test = cassert_init_test("tkbc_deep_copy_frame()");
    Space space = {.alloc_method = SPACE_METHOD_MALLOC};
    Frame *frame = tkbc_init_frame(&space);
    frame->kind = ACTION_KITE_WAIT;
    Kite_Ids kite_ids = tkbc_indexs_range(0, 8);
    tkbc_dapc(&frame->kite_id_array, kite_ids.elements, kite_ids.count);
    Frame frame_copy = tkbc_deep_copy_frame(&space, frame);
    cassert_size_t_eq(frame->kite_id_array.count, (size_t) 8);

    cassert_ptr_neq(frame, &frame_copy);
    cassert_ptr_neq(frame->kite_id_array.elements, &frame_copy.kite_id_array.elements);

    cassert_bool_eq(frame->finished, frame_copy.finished);
    cassert_int_eq(frame->kind, frame_copy.kind);
    cassert_float_eq(frame->duration, frame_copy.duration);
    cassert_float_eq(frame->original_duration, frame_copy.original_duration);
    cassert_size_t_eq(frame->index, frame_copy.index);

    free(kite_ids.elements);
    kite_ids.elements = NULL;

    free(frame_copy.kite_id_array.elements);
    frame_copy.kite_id_array.elements = NULL;

    free(frame->kite_id_array.elements);
    frame->kite_id_array.elements = NULL;

    free(frame);
    frame = NULL;

    space_free_space_internals_without_freeing_data(&space);
    return test;
}

Test deep_copy_frames(void) {
    Test test = cassert_init_test("tkbc_deep_copy_frames()");

    Frames *frames = malloc(sizeof(*frames));
    if (frames == NULL) {
        tkbc_fprintf(stderr, "ERROR", "No more memory can be allocated.\n");
        abort();
    }
    memset(frames, 0, sizeof(*frames));
    Frame *frame = malloc(sizeof(*frame));
    if (frame == NULL) {
        tkbc_fprintf(stderr, "ERROR", "No more memory can be allocated.\n");
        abort();
    }
    memset(frame, 0, sizeof(*frame));

    frame->kite_id_array = tkbc_indexs_range(1, 3);
    frame->kind = ACTION_KITE_MOVE;
    frame->action.as_move.position = (Vector2){.x = 300, .y = 400};
    cassert_dap(frames, tkbc_frame_element_from_frame(*frame));
    cassert_dap(&frames->kite_frame_positions,
                ((Kite_Position){.kite_id = 1, .position.x = 100, .position.y = 200, .angle = 90}));
    cassert_dap(&frames->kite_frame_positions,
                ((Kite_Position){.kite_id = 2, .position.x = 150, .position.y = 250, .angle = 180}));

    Space space = {.alloc_method = SPACE_METHOD_MALLOC};
    Frames new_frames = tkbc_deep_copy_frames(&space, frames);

    cassert_ptr_neq(frames, &new_frames);
    cassert_int_eq(frames->count, new_frames.count);
    cassert_int_eq(frames->capacity, new_frames.capacity);
    cassert_int_eq(frames->frames_index, new_frames.frames_index);
    cassert_ptr_neq(&frames->kite_frame_positions, &new_frames.kite_frame_positions);

    cassert_ptr_neq(frames->kite_frame_positions.elements, new_frames.kite_frame_positions.elements);
    cassert_int_eq(frames->kite_frame_positions.elements->kite_id, new_frames.kite_frame_positions.elements->kite_id);
    cassert_float_eq(frames->kite_frame_positions.elements->position.x,
                     new_frames.kite_frame_positions.elements->position.x);
    cassert_float_eq(frames->kite_frame_positions.elements->position.y,
                     new_frames.kite_frame_positions.elements->position.y);
    cassert_float_eq(frames->kite_frame_positions.elements->angle, new_frames.kite_frame_positions.elements->angle);

    cassert_ptr_neq(frames->elements, new_frames.elements);
    cassert_ptr_neq(&frames->elements[0].as.frame.kite_id_array, &new_frames.elements[0].as.frame.kite_id_array);
    cassert_ptr_neq(frames->elements[0].as.frame.kite_id_array.elements, new_frames.elements[0].as.frame.kite_id_array.elements);

    cassert_int_eq(frames->elements[0].as.frame.kite_id_array.count, new_frames.elements[0].as.frame.kite_id_array.count);
    cassert_int_eq(frames->elements[0].as.frame.kite_id_array.capacity, new_frames.elements[0].as.frame.kite_id_array.capacity);

    cassert_bool_eq(frames->elements[0].as.frame.finished, new_frames.elements[0].as.frame.finished);
    cassert_int_eq(frames->elements->index, new_frames.elements->index);
    cassert_int_eq(frames->elements[0].as.frame.kind, new_frames.elements[0].as.frame.kind);
    cassert_float_eq(frames->elements[0].as.frame.duration, new_frames.elements[0].as.frame.duration);
    cassert_float_eq(frames->elements[0].as.frame.action.as_move.position.x, new_frames.elements[0].as.frame.action.as_move.position.x);
    cassert_float_eq(frames->elements[0].as.frame.action.as_move.position.y, new_frames.elements[0].as.frame.action.as_move.position.y);

    free(frame);

    free(frames->elements[0].as.frame.kite_id_array.elements);
    free(frames->elements);
    free(frames->kite_frame_positions.elements);
    free(frames);

    free(new_frames.elements[0].as.frame.kite_id_array.elements);
    free(new_frames.elements);
    free(new_frames.kite_frame_positions.elements);
    space_free_space_internals_without_freeing_data(&space);
    return test;
}

Test deep_copy_script(void) {
    Test test = cassert_init_test("deep_copy_script()");
    Script script = {0};
    Frames frames = {0};
    Frame frame = {0};

    frame.kite_id_array = tkbc_indexs_range(0, 3);
    frame.kind = ACTION_KITE_MOVE;
    frame.action.as_move.position = (Vector2){.x = 300, .y = 400};
    cassert_dap(&frames, tkbc_frame_element_from_frame(frame));

    cassert_dap(&frames.kite_frame_positions,
                ((Kite_Position){.kite_id = 1, .position.x = 100, .position.y = 200, .angle = 90}));
    cassert_dap(&frames.kite_frame_positions,
                ((Kite_Position){.kite_id = 2, .position.x = 150, .position.y = 250, .angle = 180}));

    cassert_dap(&script, frames);

    Space space = {.alloc_method = SPACE_METHOD_MALLOC};
    Space upscale_space = {.alloc_method = SPACE_METHOD_MALLOC};
    Script new_script = tkbc_deep_copy_script(&space, &upscale_space, &script);
    cassert_ptr_neq(&script, &new_script);
    cassert_int_eq(script.count, new_script.count);
    cassert_int_eq(script.capacity, new_script.capacity);
    cassert_bool_eq(script.was_send, new_script.was_send);

    cassert_type_compare_function(ANY_ALLOCED_EQ, script.id, new_script.id, tkbc_uuid_equals);

    cassert_struct_eq(script.name_input, new_script.name_input);

    // The name buffer is deep copied: same content, different allocation.
    // The name is stored only in name_input.text; deep copy owns its own allocation.
    cassert_size_t_eq(script.name_input.text.count, new_script.name_input.text.count);
    cassert_size_t_eq(script.name_input.max_char, new_script.name_input.max_char);

    if (script.name_input.text.elements && new_script.name_input.text.elements) {
        cassert_ptr_neq(script.name_input.text.elements, new_script.name_input.text.elements);
        cassert_string_eq(script.name_input.text.elements, new_script.name_input.text.elements);
    } else if (script.name_input.text.elements == NULL && new_script.name_input.text.elements == NULL) {
        cassert_ptr_eq(script.name_input.text.elements, new_script.name_input.text.elements);
    } else {
        cassert_ptr_neq(script.name_input.text.elements, new_script.name_input.text.elements);
        cassert_string_neq(script.name_input.text.elements, new_script.name_input.text.elements);
    }

    cassert_ptr_neq(&script.elements, &new_script.elements);

    cassert_ptr_neq(script.elements, new_script.elements);

    for (size_t i = 0; i < script.count; ++i) {
        tkbc_destroy_frames_internal_data(&script.elements[i]);
    }
    for (size_t i = 0; i < new_script.count; ++i) {
        tkbc_destroy_frames_internal_data(&new_script.elements[i]);
    }
    free(script.elements);
    free(new_script.elements);
    script.elements = NULL;
    new_script.elements = NULL;
    cassert_ptr_eq(script.elements, NULL);
    cassert_ptr_eq(new_script.elements, NULL);

    space_free_space_internals_without_freeing_data(&space);
    space_free_space_internals_without_freeing_data(&upscale_space);
    return test;
}

Test destroy_frames_internal_data(void) {
    Test test = cassert_init_test("tkbc_destroy_frames_internal_data()");
    Frames frames = {0};
    Frame frame = {0};

    frame.kite_id_array = tkbc_indexs_range(0, 3);
    frame.kind = ACTION_KITE_MOVE;
    frame.action.as_move.position = (Vector2){.x = 300, .y = 400};
    cassert_dap(&frames, tkbc_frame_element_from_frame(frame));

    cassert_dap(&frames.kite_frame_positions,
                ((Kite_Position){.kite_id = 1, .position.x = 100, .position.y = 200, .angle = 90}));
    cassert_dap(&frames.kite_frame_positions,
                ((Kite_Position){.kite_id = 2, .position.x = 150, .position.y = 250, .angle = 180}));

    cassert_ptr_neq(frames.elements, NULL);
    cassert_size_t_neq(frames.count, (size_t) 0);
    cassert_size_t_neq(frames.capacity, (size_t) 0);
    cassert_ptr_neq(frames.kite_frame_positions.elements, NULL);
    cassert_size_t_neq(frames.kite_frame_positions.count, (size_t) 0);
    cassert_size_t_neq(frames.kite_frame_positions.capacity, (size_t) 0);

    Kite_Ids *ids = &frames.elements[0].as.frame.kite_id_array;

    cassert_ptr_neq(frames.elements[0].as.frame.kite_id_array.elements, NULL);
    cassert_size_t_neq(frames.elements[0].as.frame.kite_id_array.count, (size_t) 0);
    cassert_size_t_neq(frames.elements[0].as.frame.kite_id_array.capacity, (size_t) 0);

    tkbc_destroy_frames_internal_data(&frames);

    {
        // This data is not guaranteed to be the expected values. Use after free.
        // cassert_ptr_eq(ids->elements, NULL);

        cassert_ptr_neq(ids, NULL);
        // cassert_size_t_neq(ids->count, 3);
        // cassert_size_t_eq(ids->capacity, 0);
    }

    cassert_ptr_eq(frames.elements, NULL);
    cassert_size_t_eq(frames.count, (size_t) 0);
    cassert_size_t_eq(frames.capacity, (size_t) 0);

    cassert_ptr_eq(frames.kite_frame_positions.elements, NULL);
    cassert_size_t_eq(frames.kite_frame_positions.count, (size_t) 0);
    cassert_size_t_eq(frames.kite_frame_positions.capacity, (size_t) 0);

    return test;
}

Test reset_frames_internal_data(void) {
    Test test = cassert_init_test("tkbc_reset_frames_internal_data()");
    Frames frames = {0};
    Frame frame = {0};

    frame.kite_id_array = tkbc_indexs_range(0, 3);
    frame.kind = ACTION_KITE_MOVE;
    frame.action.as_move.position = (Vector2){.x = 300, .y = 400};
    cassert_dap(&frames, tkbc_frame_element_from_frame(frame));

    cassert_dap(&frames.kite_frame_positions,
                ((Kite_Position){.kite_id = 1, .position.x = 100, .position.y = 200, .angle = 90}));
    cassert_dap(&frames.kite_frame_positions,
                ((Kite_Position){.kite_id = 2, .position.x = 150, .position.y = 250, .angle = 180}));

    cassert_ptr_neq(frames.elements, NULL);
    cassert_size_t_neq(frames.count, (size_t) 0);
    cassert_size_t_neq(frames.capacity, (size_t) 0);
    cassert_ptr_neq(frames.kite_frame_positions.elements, NULL);
    cassert_size_t_neq(frames.kite_frame_positions.count, (size_t) 0);
    cassert_size_t_neq(frames.kite_frame_positions.capacity, (size_t) 0);
    Kite_Ids *ids = &frames.elements[0].as.frame.kite_id_array;

    cassert_ptr_neq(frames.elements[0].as.frame.kite_id_array.elements, NULL);
    cassert_size_t_neq(frames.elements[0].as.frame.kite_id_array.count, (size_t) 0);
    cassert_size_t_neq(frames.elements[0].as.frame.kite_id_array.capacity, (size_t) 0);

    size_t hack_tracking_count_number_for_memory_managment = frames.count;
    tkbc_reset_frames_internal_data(&frames);

    cassert_ptr_neq(ids, NULL);
    cassert_ptr_neq(ids->elements, NULL);
    cassert_size_t_neq(ids->count, (size_t) 3);
    cassert_size_t_eq(ids->count, (size_t) 0);
    cassert_size_t_eq(ids->capacity, (size_t) 0);

    cassert_ptr_neq(frames.elements, NULL);
    cassert_size_t_eq(frames.count, (size_t) 0);
    cassert_size_t_neq(frames.capacity, (size_t) 0);

    cassert_ptr_neq(frames.kite_frame_positions.elements, NULL);
    cassert_size_t_eq(frames.kite_frame_positions.count, (size_t) 0);
    cassert_size_t_neq(frames.kite_frame_positions.capacity, (size_t) 0);

    frames.count = hack_tracking_count_number_for_memory_managment;
    tkbc_destroy_frames_internal_data(&frames);
    return test;
}

/**
 * @brief Creates a temp space that upscale can use for scratch allocations.
 */
static Space upscale_test_temp_space(void) {
    Space tspace = {0};
    space_init_capacity(&tspace, 128);
    return tspace;
}

static void upscale_test_build_script(Script *script, Id kite_id, Action_Kind kind, Action action, float duration,
                                      Vector2 start_pos, float start_angle) {
    memset(script, 0, sizeof(*script));
    space_init_capacity(&script->space, 64);
    Frames block = {0};
    Frame f = {0};
    f.kind = kind;
    f.action = action;
    f.duration = duration;
    f.original_duration = duration;
    f.finished = false;
    f.index = 0;
    if (kind != ACTION_KITE_WAIT && kind != ACTION_KITE_QUIT) {
        space_dap(&script->space, &f.kite_id_array, kite_id);
    }
    space_dap(&script->space, &block, tkbc_frame_element_from_frame(f));
    block.frames_index = 0;
    if (kind != ACTION_KITE_WAIT && kind != ACTION_KITE_QUIT) {
        Kite_Position kp = {.kite_id = kite_id, .position = start_pos, .angle = start_angle};
        space_dap(&script->space, &block.kite_frame_positions, kp);
    }
    space_dap(&script->space, script, block);
}

Test upscale_script_move_absolute(void) {
    Test test = cassert_init_test("tkbc_upscale_script(MOVE)");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    Vector2 start = {.x = 0, .y = 0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    Space tspace = upscale_test_temp_space();
    Action a = {0};
    a.as_move.position = (Vector2){.x = 60, .y = 0};
    Script script = {0};
    upscale_test_build_script(&script, 0, ACTION_KITE_MOVE, a, 1.0f, start, 0);

    tkbc_upscale_script(env, &tspace, &script, 60.0f);
    cassert_size_t_eq(script.count, (size_t) 60);
    // First slice moves 1/60th of the way, last slice reaches the target.
    cassert_float_eq(script.elements[0].elements[0].as.frame.action.as_move.position.x, 1.0f);
    cassert_float_eq(script.elements[script.count - 1].elements[0].as.frame.action.as_move.position.x, 60.0f);
    cassert_float_eq(script.elements[0].elements[0].as.frame.duration, 1.0f / 60.0f);
    // Scrub to the middle lands on the baked start of that slice.
    env->script = &script;
    env->frames = &script.elements[0];
    const size_t middle = script.count / 2;
    tkbc_scrub_to_index(env, middle);
    Kite *k = tkbc_get_kite_by_id(env, 0);
    cassert_float_eq(k->center.x, (float) middle);

    // Idempotent second pass keeps the count.
    tkbc_upscale_script(env, &tspace, &script, 60.0f);
    cassert_size_t_eq(script.count, (size_t) 60);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    space_free_space(&tspace);
    tkbc_destroy_env(env);
    return test;
}

Test upscale_script_move_add(void) {
    Test test = cassert_init_test("tkbc_upscale_script(MOVE_ADD)");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    Vector2 start = {.x = 0, .y = 0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    Space tspace = upscale_test_temp_space();
    Action a = {0};
    a.as_move_add.position = (Vector2){.x = 60, .y = 0};
    Script script = {0};
    upscale_test_build_script(&script, 0, ACTION_KITE_MOVE_ADD, a, 1.0f, start, 0);

    tkbc_upscale_script(env, &tspace, &script, 60.0f);
    cassert_size_t_eq(script.count, (size_t) 60);
    // Relative offsets stay start-independent: each slice adds (1,0).
    cassert_float_eq(script.elements[0].elements[0].as.frame.action.as_move_add.position.x, 1.0f);
    cassert_int_eq((int) script.elements[0].elements[0].as.frame.kind, ACTION_KITE_MOVE_ADD);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    space_free_space(&tspace);
    tkbc_destroy_env(env);
    return test;
}

Test upscale_script_rotation_add(void) {
    Test test = cassert_init_test("tkbc_upscale_script(ROTATION_ADD)");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    Vector2 start = {.x = 0, .y = 0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    Script script = {0};
    space_init_capacity(&script.space, 64);
    Frames block = {0};
    Frame f = {0};
    f.kind = ACTION_KITE_ROTATION_ADD;
    f.action.as_rotation_add.angle = 90.0f;
    f.duration = 1.0f;
    f.original_duration = 1.0f;
    f.index = 0;
    space_dap(&script.space, &f.kite_id_array, (Id) 0);
    space_dap(&script.space, &block, tkbc_frame_element_from_frame(f));
    block.frames_index = 0;
    Kite_Position kp = {.kite_id = 0, .position = start, .angle = 0};
    space_dap(&script.space, &block.kite_frame_positions, kp);
    space_dap(&script.space, &script, block);

    Space tspace = upscale_test_temp_space();
    tkbc_upscale_script(env, &tspace, &script, 60.0f);
    cassert_size_t_eq(script.count, (size_t) 60);
    cassert_bool_eq(fabsf(script.elements[0].elements[0].as.frame.action.as_rotation_add.angle - 1.5f) < 0.001f, true);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    space_free_space(&tspace);
    tkbc_destroy_env(env);
    return test;
}

static Env *scrub_test_setup_env(Script *script) {
    Space tspace = upscale_test_temp_space();
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    s0.is_script_kite = true;
    Vector2 start = {.x = 0, .y = 0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    Action a = {0};
    a.as_move.position = (Vector2){.x = 60, .y = 0};
    upscale_test_build_script(script, 0, ACTION_KITE_MOVE, a, 1.0f, start, 0);
    tkbc_upscale_script(env, &tspace, script, 60.0f);
    space_free_space(&tspace);

    env->script = script;
    env->frames = &script->elements[0];
    env->script_finished = false;
    return env;
}

Test scrub_to_index_stays_in_script_mode(void) {
    Test test = cassert_init_test("tkbc_scrub_to_index()");
    Script script = {0};
    Env *env = scrub_test_setup_env(&script);

    // Scrub to start, end, and past the end: the script must stay loaded,
    // paused, with script kites still presented (no unload, no visibility
    // flip to non-script kites).
    tkbc_scrub_to_index(env, 0);
    cassert_ptr_neq(env->script, NULL);
    cassert_ptr_neq(env->frames, NULL);
    cassert_size_t_eq(env->frames->frames_index, (size_t) 0);
    cassert_bool_eq(env->script_finished, true);
    cassert_bool_eq(env->kite_array.elements[0].is_active, true);

    tkbc_scrub_to_index(env, script.count - 1);
    cassert_ptr_neq(env->script, NULL);
    cassert_ptr_neq(env->frames, NULL);
    cassert_size_t_eq(env->frames->frames_index, script.count - 1);
    cassert_bool_eq(env->script_finished, true);
    cassert_bool_eq(env->kite_array.elements[0].is_active, true);
    cassert_bool_eq(fabsf(tkbc_get_kite_by_id(env, 0)->center.x - 59.0f) < 0.01f, true);

    // Past-the-end clamps into range instead of finishing/unloading.
    tkbc_scrub_to_index(env, script.count + 100);
    cassert_ptr_neq(env->script, NULL);
    cassert_ptr_neq(env->frames, NULL);
    cassert_size_t_eq(env->frames->frames_index, script.count - 1);
    cassert_bool_eq(env->kite_array.elements[0].is_active, true);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    tkbc_destroy_env(env);
    return test;
}

Test execute_scrub_slide_steps_one_block(void) {
    Test test = cassert_init_test("tkbc_execute_scrub_slide()");
    Script script = {0};
    Env *env = scrub_test_setup_env(&script);

    // Forward and backward move exactly one frame collection at a time.
    cassert_size_t_eq(env->frames->frames_index, (size_t) 0);
    tkbc_execute_scrub_slide(env, false);
    cassert_size_t_eq(env->frames->frames_index, (size_t) 1);
    tkbc_execute_scrub_slide(env, false);
    cassert_size_t_eq(env->frames->frames_index, (size_t) 2);
    tkbc_execute_scrub_slide(env, true);
    cassert_size_t_eq(env->frames->frames_index, (size_t) 1);
    tkbc_execute_scrub_slide(env, true);
    cassert_size_t_eq(env->frames->frames_index, (size_t) 0);

    // Stepping is clamped at both ends instead of wrapping around.
    tkbc_execute_scrub_slide(env, true);
    cassert_size_t_eq(env->frames->frames_index, (size_t) 0);
    tkbc_scrub_to_index(env, script.count - 1);
    tkbc_execute_scrub_slide(env, false);
    cassert_size_t_eq(env->frames->frames_index, script.count - 1);
    cassert_bool_eq(env->script_finished, true);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    tkbc_destroy_env(env);
    return test;
}

Test script_update_frames_stays_loaded(void) {
    Test test = cassert_init_test("tkbc_script_update_frames()");
    Script script = {0};
    Env *env = scrub_test_setup_env(&script);

    // Simulate all frames done on the final slice, then run the finish path.
    env->frames = &script.elements[script.count - 1];
    for (size_t j = 0; j < env->frames->count; ++j) {
        env->frames->elements[j].as.frame.finished = true;
    }
    env->script_finished = false;
    tkbc_script_update_frames(env);

    // Finished, but still loaded in script mode: only an explicit NO SCRIPT
    // (unload) may terminate execution.
    cassert_bool_eq(env->script_finished, true);
    cassert_ptr_neq(env->script, NULL);
    cassert_ptr_neq(env->frames, NULL);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    tkbc_destroy_env(env);
    return test;
}

Test toggle_script_execution_clamps_at_end(void) {
    Test test = cassert_init_test("tkbc_toggle_script_execution()");
    Script script = {0};
    Env *env = scrub_test_setup_env(&script);

    // Scrub-paused at the final slice, then toggle to play: resumes in place
    // at the end (clamped, no wrap-around to the start) and stays loaded.
    tkbc_scrub_to_index(env, script.count - 1);
    tkbc_toggle_script_execution(env);
    cassert_size_t_eq(env->frames->frames_index, script.count - 1);
    cassert_bool_eq(env->script_finished, false);
    cassert_ptr_neq(env->script, NULL);
    cassert_ptr_neq(env->frames, NULL);

    // Plain pause/resume in the middle is a simple flip.
    const size_t middle = script.count / 2;
    tkbc_scrub_to_index(env, middle);
    tkbc_toggle_script_execution(env);  // paused -> resume
    cassert_bool_eq(env->script_finished, false);
    cassert_size_t_eq(env->frames->frames_index, middle);
    tkbc_toggle_script_execution(env);  // playing -> pause
    cassert_bool_eq(env->script_finished, true);
    cassert_size_t_eq(env->frames->frames_index, middle);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    tkbc_destroy_env(env);
    return test;
}

static void bake_test_build_two_block_script(Script *script, Vector2 stale_start) {
    memset(script, 0, sizeof(*script));
    space_init_capacity(&script->space, 128);
    // Block 0: MOVE (0,0) -> (60,0) in 1s, correct stored start.
    {
        Frames block = {0};
        Frame f = {0};
        f.kind = ACTION_KITE_MOVE;
        f.action.as_move.position = (Vector2){.x = 60, .y = 0};
        f.duration = 1.0f;
        f.original_duration = 1.0f;
        f.index = 0;
        space_dap(&script->space, &f.kite_id_array, (Id) 0);
        space_dap(&script->space, &block, tkbc_frame_element_from_frame(f));
        block.frames_index = 0;
        Kite_Position kp = {.kite_id = 0, .position = {.x = 0, .y = 0}, .angle = 0};
        space_dap(&script->space, &block.kite_frame_positions, kp);
        space_dap(&script->space, script, block);
    }
    // Block 1: MOVE -> (120,0) in 1s, but with a STALE stored start as seen
    // before any play (e.g. patched from an unrelated kite position).
    {
        Frames block = {0};
        Frame f = {0};
        f.kind = ACTION_KITE_MOVE;
        f.action.as_move.position = (Vector2){.x = 120, .y = 0};
        f.duration = 1.0f;
        f.original_duration = 1.0f;
        f.index = 0;
        space_dap(&script->space, &f.kite_id_array, (Id) 0);
        space_dap(&script->space, &block, tkbc_frame_element_from_frame(f));
        block.frames_index = 1;
        Kite_Position kp = {.kite_id = 0, .position = stale_start, .angle = 0};
        space_dap(&script->space, &block.kite_frame_positions, kp);
        space_dap(&script->space, script, block);
    }
}

Test simulate_script_and_bake_positions_fixes_stale_starts(void) {
    Test test = cassert_init_test("tkbc_simulate_script_and_bake_positions(FIXES_STALE_STARTS)");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    s0.is_script_kite = true;
    Vector2 start = {.x = 0, .y = 0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    Script script = {0};
    bake_test_build_two_block_script(&script, (Vector2){.x = 999, .y = 0});

    // No play happened: block 1 still claims a stale start. The eager bake
    // (server after receive / offline client at load) must compute the true
    // chain end of block 0 instead.
    tkbc_simulate_script_and_bake_positions(env, &script.space, &script);
    cassert_bool_eq(fabsf(script.elements[0].kite_frame_positions.elements[0].position.x - 0.0f) < 0.01f, true);
    cassert_bool_eq(fabsf(script.elements[1].kite_frame_positions.elements[0].position.x - 60.0f) < 0.01f, true);

    // The env kites and the script runtime state are untouched by baking.
    cassert_float_eq(tkbc_get_kite_by_id(env, 0)->center.x, 0.0f);
    cassert_bool_eq(script.elements[0].elements[0].as.frame.finished, false);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    tkbc_destroy_env(env);
    return test;
}

Test simulate_script_and_bake_positions_repairs_slice_chain(void) {
    Test test = cassert_init_test("tkbc_simulate_script_and_bake_positions(REPAIRS_SLICE_CHAIN)");
    Script script = {0};
    Env *env = scrub_test_setup_env(&script);

    // Corrupt one slice start in the middle, then bake: the deterministic
    // simulation must restore the continuous chain without any play.
    const size_t corrupted = script.count / 2;
    script.elements[corrupted].kite_frame_positions.elements[0].position.x = 999.0f;
    tkbc_simulate_script_and_bake_positions(env, &script.space, &script);
    // The stored start of slice i is the position at the beginning of that
    // slice, so slice i starts at x == i and targets x == i + 1.
    cassert_bool_eq(fabsf(script.elements[corrupted].kite_frame_positions.elements[0].position.x - (float) corrupted) <
                        0.01f,
                    true);
    cassert_bool_eq(fabsf(script.elements[script.count - 1].kite_frame_positions.elements[0].position.x -
                          (float) (script.count - 1)) < 0.01f,
                    true);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    tkbc_destroy_env(env);
    return test;
}

static void quit_test_build_script(Script *script) {
    // One block: MOVE (0,0) -> (12,0) in 0.2s plus QUIT 0.5s. The QUIT is
    // timing-irrelevant next to motion (it finishes alongside it), so the
    // block must upscale from the MOVE duration only.
    memset(script, 0, sizeof(*script));
    space_init_capacity(&script->space, 128);
    Frames block = {0};
    Frame move = {0};
    move.kind = ACTION_KITE_MOVE;
    move.action.as_move.position = (Vector2){.x = 12, .y = 0};
    move.duration = 0.2f;
    move.original_duration = 0.2f;
    move.index = 0;
    space_dap(&script->space, &move.kite_id_array, (Id) 0);
    space_dap(&script->space, &block, tkbc_frame_element_from_frame(move));
    Frame quit = {0};
    quit.kind = ACTION_KITE_QUIT;
    quit.duration = 0.5f;
    quit.original_duration = 0.5f;
    quit.index = 1;
    space_dap(&script->space, &block, tkbc_frame_element_from_frame(quit));
    block.frames_index = 0;
    Kite_Position kp = {.kite_id = 0, .position = {.x = 0, .y = 0}, .angle = 0};
    space_dap(&script->space, &block.kite_frame_positions, kp);
    space_dap(&script->space, script, block);
}

static bool slice_contains_quit(const Frames *slice) {
    for (size_t i = 0; i < slice->count; ++i) {
        if (slice->elements[i].as.frame.kind == ACTION_KITE_QUIT) {
            return true;
        }
    }
    return false;
}

Test upscale_script_quit_mixed_block(void) {
    Test test = cassert_init_test("tkbc_upscale_script(QUIT_MIXED_BLOCK)");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    s0.is_script_kite = true;
    Vector2 start = {.x = 0, .y = 0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    Script script = {0};
    quit_test_build_script(&script);
    Space tspace = upscale_test_temp_space();
    tkbc_upscale_script(env, &tspace, &script, 60.0f);
    space_free_space(&tspace);

    // 0.2s of motion, not 0.5s of QUIT: 12 slices, none a lone QUIT that
    // would share and exhaust the global quit countdown.
    cassert_size_t_eq(script.count, (size_t) 12);
    for (size_t i = 0; i < script.count; ++i) {
        cassert_bool_eq(slice_contains_quit(&script.elements[i]), false);
    }

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    tkbc_destroy_env(env);
    return test;
}

Test upscale_script_quit_alone_acts_global(void) {
    Test test = cassert_init_test("tkbc_upscale_script(QUIT_ALONE_ACTS_GLOBAL)");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    s0.is_script_kite = true;
    Vector2 start = {.x = 0, .y = 0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    // Block 0: lone QUIT 0.3s arms the global timer. Blocks 1+2: long MOVEs.
    // The global timer must cut the script short mid-flight (index 1, never
    // reaching the natural end), while everything stays loaded.
    Script script = {0};
    space_init_capacity(&script.space, 128);
    {
        Frames block = {0};
        Frame quit = {0};
        quit.kind = ACTION_KITE_QUIT;
        quit.duration = 0.3f;
        quit.original_duration = 0.3f;
        quit.index = 0;
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(quit));
        block.frames_index = 0;
        space_dap(&script.space, &script, block);
    }
    for (int b = 1; b <= 2; ++b) {
        Frames block = {0};
        Frame move = {0};
        move.kind = ACTION_KITE_MOVE;
        move.action.as_move.position = (Vector2){.x = (float) (b * 1000), .y = 0};
        move.duration = 5.0f;
        move.original_duration = 5.0f;
        move.index = 0;
        space_dap(&script.space, &move.kite_id_array, (Id) 0);
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(move));
        block.frames_index = (size_t) b;
        Kite_Position kp = {.kite_id = 0, .position = start, .angle = 0};
        space_dap(&script.space, &block.kite_frame_positions, kp);
        space_dap(&script.space, &script, block);
    }
    Space tspace = upscale_test_temp_space();
    tkbc_upscale_script(env, &tspace, &script, 60.0f);
    space_free_space(&tspace);

    // The lone QUIT block itself is kept as-is (global semantics preserved).
    cassert_int_eq((int) script.elements[0].elements[0].as.frame.kind, ACTION_KITE_QUIT);

    env->script = &script;
    env->frames = &script.elements[0];
    env->script_finished = false;
    for (int i = 0; i < 80 && !tkbc_script_finished(env); ++i) {
        tkbc_make_frame_time(TARGET_DT);
        tkbc_script_update_frames(env);
    }
    // Cut short by the global timer mid-flight: finished, parked well
    // before the natural end, and still loaded.
    cassert_bool_eq(tkbc_script_finished(env), true);
    cassert_bool_eq(env->frames->frames_index == script.count - 1, false);
    cassert_ptr_neq(env->script, NULL);
    cassert_ptr_neq(env->frames, NULL);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    tkbc_destroy_env(env);
    return test;
}

Test render_frame_duration_guard_finishes_fighting_moves(void) {
    Test test = cassert_init_test("tkbc_render_frame_with_dt(DURATION_GUARD)");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    s0.is_script_kite = true;
    Vector2 start = {.x = 0, .y = 0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    Script script = {0};
    space_init_capacity(&script.space, 64);
    Frames block = {0};
    // An absolute move towards 100 and a relative move towards -100 fight
    // over the same kite, so neither frame can ever report target reached.
    {
        Frame move = {0};
        move.kind = ACTION_KITE_MOVE;
        move.action.as_move.position = (Vector2){.x = 100.0f, .y = 0.0f};
        move.duration = 1.0f;
        move.original_duration = 1.0f;
        move.index = 0;
        space_dap(&script.space, &move.kite_id_array, (Id) 0);
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(move));
    }
    {
        Frame add = {0};
        add.kind = ACTION_KITE_MOVE_ADD;
        add.action.as_move_add.position = (Vector2){.x = -100.0f, .y = 0.0f};
        add.duration = 1.0f;
        add.original_duration = 1.0f;
        add.index = 1;
        space_dap(&script.space, &add.kite_id_array, (Id) 0);
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(add));
    }
    block.frames_index = 0;
    Kite_Position kp = {.kite_id = 0, .position = start, .angle = 0};
    space_dap(&script.space, &block.kite_frame_positions, kp);
    space_dap(&script.space, &script, block);

    env->script = &script;
    env->frames = &script.elements[0];

    // Three quarters of the duration: still running, because no target is
    // reached.
    for (int i = 0; i < 3; ++i) {
        tkbc_render_frame_with_dt(env, &env->frames->elements[0].as.frame, 0.25f);
        tkbc_render_frame_with_dt(env, &env->frames->elements[1].as.frame, 0.25f);
    }
    cassert_bool_eq(env->frames->elements[0].as.frame.finished, false);
    cassert_bool_eq(env->frames->elements[1].as.frame.finished, false);

    // At the full duration both frames must finish, even though the kite is
    // not at either target.
    tkbc_render_frame_with_dt(env, &env->frames->elements[0].as.frame, 0.25f);
    tkbc_render_frame_with_dt(env, &env->frames->elements[1].as.frame, 0.25f);
    cassert_bool_eq(env->frames->elements[0].as.frame.finished, true);
    cassert_bool_eq(env->frames->elements[1].as.frame.finished, true);
    cassert_float_eq(env->frames->elements[0].as.frame.duration, 0.0f);
    cassert_float_eq(env->frames->elements[1].as.frame.duration, 0.0f);
    Kite *kite = tkbc_get_kite_by_id(env, 0);
    cassert_bool_eq(fabsf(kite->center.x - 100.0f) < 0.01f, false);
    cassert_bool_eq(fabsf(kite->center.x + 100.0f) < 0.01f, false);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    tkbc_destroy_env(env);
    return test;
}

static size_t count_occurrences(const char *haystack, const char *needle) {
    size_t n = 0;
    size_t len = strlen(needle);
    if (len == 0) {
        return 0;
    }
    const char *p = haystack;
    while ((p = strstr(p, needle)) != NULL) {
        ++n;
        p += len;
    }
    return n;
}

Test export_script_to_dot_kite_file_from_mem_writes_original(void) {
    Test test = cassert_init_test("tkbc_export_script_to_dot_kite_file_from_mem()");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    s0.is_script_kite = true;
    Vector2 start = {.x = 0, .y = 0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    Script script = {0};
    quit_test_build_script(&script);
    Space tspace = upscale_test_temp_space();
    tkbc_upscale_script(env, &tspace, &script, 60.0f);
    space_free_space(&tspace);

    // Live timeline is upscaled, but the originals indicator keeps the
    // authored single block (stripped: actions only, no positions).
    cassert_size_t_eq(script.count, (size_t) 12);
    cassert_size_t_eq(script.original_count, (size_t) 1);
    cassert_size_t_eq(script.original_elements[0].kite_frame_positions.count, (size_t) 1);
    cassert_bool_eq(script.original_elements[0].is_upscaled, false);
    for (size_t i = 0; i < script.count; ++i) {
        cassert_bool_eq(script.elements[i].is_upscaled, true);
    }
    // Download the upscaled script: the file must contain the single
    // authored MOVE + QUIT, not twelve slice MOVEs.
    const char *path = "build/export_original_test.kite";
    Space export_space = upscale_test_temp_space();
    cassert_int_eq(tkbc_export_script_to_dot_kite_file_from_mem(&export_space, &script, path), 0);
    space_free_space(&export_space);
    FILE *exported = fopen(path, "rb");
    cassert_ptr_neq(exported, NULL);
    if (exported) {
        fseek(exported, 0, SEEK_END);
        long export_size = ftell(exported);
        cassert_bool_eq(export_size > 0, true);
        fseek(exported, 0, SEEK_SET);
        char *export_text = malloc((size_t) export_size + 1);
        cassert_ptr_neq(export_text, NULL);
        if (export_text) {
            size_t export_read = fread(export_text, 1, (size_t) export_size, exported);
            cassert_size_t_eq(export_read, (size_t) export_size);
            export_text[export_size] = '\0';
            cassert_size_t_eq(count_occurrences(export_text, "MOVE ("), (size_t) 1);
            cassert_size_t_eq(count_occurrences(export_text, "MOVE (0)"), (size_t) 1);
            cassert_size_t_eq(count_occurrences(export_text, "KITES 1\n"), (size_t) 1);
            cassert_size_t_eq(count_occurrences(export_text, "KITES 0"), (size_t) 0);
            cassert_size_t_eq(count_occurrences(export_text, "QUIT"), (size_t) 1);
            free(export_text);
        }
        fclose(exported);
    }

    // Deep copies carry the originals along.
    Space copy_space = {0};
    Space copy_upscale_space = {0};
    space_init_capacity(&copy_space, 64);
    Script copy = tkbc_deep_copy_script(&copy_space, &copy_upscale_space, &script);
    cassert_size_t_eq(copy.original_count, (size_t) 1);
    cassert_size_t_eq(copy.count, (size_t) 12);
    space_free_space(&copy_space);
    space_free_space(&copy_upscale_space);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    tkbc_destroy_env(env);
    return test;
}

Test export_script_maps_kite_ids_to_file_indices(void) {
    Test test = cassert_init_test("tkbc_export_script_to_dot_kite_file_from_mem(kite id remap)");

    Script script = {0};
    space_init_capacity(&script.space, 64);

    Frames block = {0};
    block.frames_index = 0;

    Frame move = {0};
    move.kind = ACTION_KITE_MOVE;
    move.action.as_move.position = (Vector2){.x = 10, .y = 20};
    move.duration = 1.0f;
    move.original_duration = 1.0f;
    move.index = 0;
    space_dap(&script.space, &move.kite_id_array, (Id) 7);
    space_dap(&script.space, &move.kite_id_array, (Id) 42);
    space_dap(&script.space, &block, tkbc_frame_element_from_frame(move));

    Frame move_add = {0};
    move_add.kind = ACTION_KITE_MOVE_ADD;
    move_add.action.as_move_add.position = (Vector2){.x = 5, .y = -5};
    move_add.duration = 2.0f;
    move_add.original_duration = 2.0f;
    move_add.index = 1;
    space_dap(&script.space, &move_add.kite_id_array, (Id) 42);
    space_dap(&script.space, &block, tkbc_frame_element_from_frame(move_add));

    space_dap(&script.space, &script, block);

    const char *path = "build/export_id_remap_test.kite";
    Space export_space = upscale_test_temp_space();
    cassert_int_eq(tkbc_export_script_to_dot_kite_file_from_mem(&export_space, &script, path), 0);
    space_free_space(&export_space);

    FILE *exported = fopen(path, "rb");
    cassert_ptr_neq(exported, NULL);
    if (exported) {
        fseek(exported, 0, SEEK_END);
        long export_size = ftell(exported);
        cassert_bool_eq(export_size > 0, true);
        fseek(exported, 0, SEEK_SET);
        char *export_text = malloc((size_t) export_size + 1);
        cassert_ptr_neq(export_text, NULL);
        if (export_text) {
            size_t export_read = fread(export_text, 1, (size_t) export_size, exported);
            cassert_size_t_eq(export_read, (size_t) export_size);
            export_text[export_size] = '\0';
            cassert_size_t_eq(count_occurrences(export_text, "KITES 2\n"), (size_t) 1);
            cassert_size_t_eq(count_occurrences(export_text, "MOVE (0 1)"), (size_t) 1);
            cassert_size_t_eq(count_occurrences(export_text, "MOVE_ADD (1)"), (size_t) 1);
            free(export_text);
        }
        fclose(exported);
    }

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    return test;
}

Test remap_frames_kite_ids_overlapping_ranges(void) {
    Test test = cassert_init_test("tkbc_remap_frames_kite_ids(overlapping ids)");

    Frames frames = {0};
    Frame frame = {0};
    frame.kind = ACTION_KITE_MOVE;
    for (Id id = 0; id < 4; ++id) {
        tkbc_dap(&frame.kite_id_array, id);
    }
    tkbc_dap(&frames, tkbc_frame_element_from_frame(frame));
    for (Id id = 0; id < 4; ++id) {
        tkbc_dap(&frames.kite_frame_positions, ((Kite_Position){.kite_id = id}));
    }

    Kite_Ids current = {0};
    Kite_Ids replacement = {0};
    for (Id id = 0; id < 4; ++id) {
        tkbc_dap(&current, id);
        tkbc_dap(&replacement, (Id) (id + 2));
    }

    // An in-place walk would cascade here: 0->2 followed by 2->4 would also
    // rewrite the value just produced for id 0.
    tkbc_remap_frames_kite_ids(&frames, current, replacement);

    for (size_t i = 0; i < 4; ++i) {
        cassert_size_t_eq(frames.elements[0].as.frame.kite_id_array.elements[i], (size_t) (i + 2));
        cassert_size_t_eq(frames.kite_frame_positions.elements[i].kite_id, (size_t) (i + 2));
    }

    free(current.elements);
    free(replacement.elements);
    free(frames.elements[0].as.frame.kite_id_array.elements);
    free(frames.elements);
    free(frames.kite_frame_positions.elements);
    return test;
}

static Kite_Position *find_kite_position(Frames *frames, Id kite_id) {
    for (size_t i = 0; i < frames->kite_frame_positions.count; ++i) {
        if (frames->kite_frame_positions.elements[i].kite_id == kite_id) {
            return &frames->kite_frame_positions.elements[i];
        }
    }
    return NULL;
}

Test fresh_load_clears_previous_kite_positions(void) {
    Test test = cassert_init_test("tkbc_load_script_id(fresh clears previous kites)");

    Env *env = tkbc_init_env();

    Kite_State action_kite = tkbc_init_kite();
    action_kite.kite_id = 0;
    action_kite.is_active = true;
    action_kite.is_script_kite = true;
    Vector2 live_action = {.x = 777.0f, .y = 0};
    tkbc_center_rotation(action_kite.kite, &live_action, 0);
    action_kite.kite->old_center = action_kite.kite->center;
    action_kite.kite->old_angle = action_kite.kite->angle;
    tkbc_dap(&env->kite_array, action_kite);

    Kite_State orphan_kite = tkbc_init_kite();
    orphan_kite.kite_id = 1;
    orphan_kite.is_active = true;
    orphan_kite.is_script_kite = true;
    Vector2 live_orphan = {.x = 888.0f, .y = 0};
    tkbc_center_rotation(orphan_kite.kite, &live_orphan, 0);
    tkbc_dap(&env->kite_array, orphan_kite);

    // One action kite (0) and one orphan (1). Both are owned by this script.
    Script *scratch = &env->scratch_buf_script;
    scratch->id = tkbc_uuid_from_number(1);
    space_dap(&scratch->space, &scratch->owned_kite_ids, (Id) 0);
    space_dap(&scratch->space, &scratch->owned_kite_ids, (Id) 1);

    Frames block = {0};
    Frame move = {0};
    move.kind = ACTION_KITE_MOVE;
    move.action.as_move.position = (Vector2){.x = 10.0f, .y = 0};
    move.duration = 0.2f;
    move.original_duration = 0.2f;
    move.index = 0;
    space_dap(&scratch->space, &move.kite_id_array, (Id) 0);
    space_dap(&scratch->space, &block, tkbc_frame_element_from_frame(move));
    space_dap(&scratch->space, &block.kite_frame_positions,
              ((Kite_Position){.kite_id = 0, .position = {.x = 0.0f, .y = 0}, .angle = 0}));
    space_dap(&scratch->space, &block.kite_frame_positions,
              ((Kite_Position){.kite_id = 1, .position = {.x = 100.0f, .y = 0}, .angle = 0}));
    block.frames_index = 0;
    space_dap(&scratch->space, scratch, block);

    tkbc_add_script(env, *scratch, false);
    cassert_size_t_eq(env->scripts.count, (size_t) 1);

    UUID script_id = env->scripts.elements[0].id;
    bool loaded = tkbc_load_script_id(env, script_id, true);
    cassert_bool_eq(loaded, true);
    cassert_ptr_neq(env->script, NULL);
    cassert_ptr_neq(env->frames, NULL);

    // A CONFIRM load is fresh: the action kite is re-anchored to its current
    // live position instead of keeping the stale baked start, while the orphan
    // is restored from its stored start (it has no action to re-anchor to).
    Kite *action = tkbc_get_kite_by_id(env, 0);
    Kite *orphan = tkbc_get_kite_by_id(env, 1);
    cassert_bool_eq(fabsf(action->center.x - live_action.x) < 0.01f, true);
    cassert_bool_eq(fabsf(orphan->center.x - 100.0f) < 0.01f, true);

    Kite_Position *first_action = find_kite_position(env->frames, 0);
    Kite_Position *first_orphan = find_kite_position(env->frames, 1);
    cassert_ptr_neq(first_action, NULL);
    cassert_ptr_neq(first_orphan, NULL);
    cassert_bool_eq(fabsf(first_action->position.x - live_action.x) < 0.01f, true);
    cassert_bool_eq(fabsf(first_orphan->position.x - 100.0f) < 0.01f, true);

    tkbc_destroy_env(env);
    return test;
}

Test load_script_id_recreates_missing_script_kites(void) {
    Test test = cassert_init_test("tkbc_load_script_id(recreates missing script kites)");

    Env *env = tkbc_init_env();

    // Simulate a failed reconnect that fell back to offline mode: the kite
    // array only holds the offline base kite, but the scripts (and the kite
    // ids/positions they reference) were retained from the online session.
    Kite_State base_kite = tkbc_init_kite();
    base_kite.kite_id = CLIENT_BASE_ID;
    base_kite.is_active = true;
    tkbc_dap(&env->kite_array, base_kite);

    // One action kite (0) and one orphan (1), both owned by this script.
    // Neither kite exists in the kite array.
    Script *scratch = &env->scratch_buf_script;
    scratch->id = tkbc_uuid_from_number(1);
    space_dap(&scratch->space, &scratch->owned_kite_ids, (Id) 0);
    space_dap(&scratch->space, &scratch->owned_kite_ids, (Id) 1);

    Frames block = {0};
    Frame move = {0};
    move.kind = ACTION_KITE_MOVE;
    move.action.as_move.position = (Vector2){.x = 10.0f, .y = 0};
    move.duration = 0.2f;
    move.original_duration = 0.2f;
    move.index = 0;
    space_dap(&scratch->space, &move.kite_id_array, (Id) 0);
    space_dap(&scratch->space, &block, tkbc_frame_element_from_frame(move));
    space_dap(&scratch->space, &block.kite_frame_positions,
              ((Kite_Position){.kite_id = 0, .position = {.x = 0.0f, .y = 0}, .angle = 0}));
    space_dap(&scratch->space, &block.kite_frame_positions,
              ((Kite_Position){.kite_id = 1, .position = {.x = 100.0f, .y = 0}, .angle = 0}));
    block.frames_index = 0;
    space_dap(&scratch->space, scratch, block);

    tkbc_add_script(env, *scratch, false);
    cassert_size_t_eq(env->scripts.count, (size_t) 1);
    cassert_ptr_eq(tkbc_get_kite_by_id(env, 0), NULL);
    cassert_ptr_eq(tkbc_get_kite_by_id(env, 1), NULL);

    // Executing the retained script must recreate its kites instead of
    // dereferencing the missing ones.
    UUID script_id = env->scripts.elements[0].id;
    bool loaded = tkbc_load_script_id(env, script_id, true);
    cassert_bool_eq(loaded, true);
    cassert_ptr_neq(env->script, NULL);
    cassert_ptr_neq(env->frames, NULL);

    Kite *action = tkbc_get_kite_by_id(env, 0);
    Kite *orphan = tkbc_get_kite_by_id(env, 1);
    cassert_ptr_neq(action, NULL);
    cassert_ptr_neq(orphan, NULL);
    cassert_bool_eq(fabsf(action->center.x - 0.0f) < 0.01f, true);
    cassert_bool_eq(fabsf(orphan->center.x - 100.0f) < 0.01f, true);

    env->script_finished = false;
    tkbc_script_update_frames(env);
    cassert_ptr_neq(tkbc_get_kite_by_id(env, 0), NULL);

    tkbc_destroy_env(env);
    return test;
}

Test script_kite_ownership_is_not_position_based(void) {
    Test test = cassert_init_test("script kite ownership(isolated orphans)");

    Script script = {0};
    script.owned_kite_ids = tkbc_indexs_range(0, 2);  // This script owns 0 and 1.

    Frames frames = {0};
    Frame frame = {0};
    frame.kind = ACTION_KITE_MOVE;
    frame.kite_id_array = tkbc_indexs_range(0, 1);  // Only kite 0 is used.
    tkbc_dap(&frames, tkbc_frame_element_from_frame(frame));

    // Position 100 belongs to another script and must never be collected.
    tkbc_dap(&frames.kite_frame_positions, ((Kite_Position){.kite_id = 0}));
    tkbc_dap(&frames.kite_frame_positions, ((Kite_Position){.kite_id = 1}));
    tkbc_dap(&frames.kite_frame_positions, ((Kite_Position){.kite_id = 100}));
    tkbc_dap(&script, frames);

    Space space = {.alloc_method = SPACE_METHOD_MALLOC};
    Kite_Ids ids = {0};
    tkbc_collect_script_kite_ids(&space, &script, &ids);
    cassert_size_t_eq(ids.count, (size_t) 2);
    cassert_bool_eq(tkbc_contains_id(ids, 0), true);
    cassert_bool_eq(tkbc_contains_id(ids, 1), true);
    cassert_bool_eq(tkbc_contains_id(ids, 100), false);

    Kite_Positions orphans = {0};
    tkbc_collect_script_orphan_kite_positions(&space, &script, &orphans);
    cassert_size_t_eq(orphans.count, (size_t) 1);
    cassert_size_t_eq(orphans.elements[0].kite_id, (size_t) 1);

    free(ids.elements);
    free(orphans.elements);
    free(script.owned_kite_ids.elements);
    free(script.elements);
    free(frames.elements[0].as.frame.kite_id_array.elements);
    free(frames.elements);
    free(frames.kite_frame_positions.elements);
    space_free_space_internals_without_freeing_data(&space);
    return test;
}

Test live_editor_apply_keeps_running_script_loaded(void) {
    Test test = cassert_init_test("tkbc_live_editor_apply_actions(keeps running script)");
    Env *env = tkbc_init_env();

    Kite_State kite = tkbc_init_kite();
    kite.kite_id = 0;
    kite.is_active = true;
    kite.is_script_kite = true;
    Vector2 start = {0};
    tkbc_center_rotation(kite.kite, &start, 0);
    kite.kite->old_center = kite.kite->center;
    kite.kite->old_angle = kite.kite->angle;
    tkbc_dap(&env->kite_array, kite);

    Script *scratch = &env->scratch_buf_script;
    scratch->id = tkbc_uuid_from_number(1);
    Action move = {0};
    move.as_move.position = (Vector2){.x = 60.0f, .y = 0};
    upscale_test_build_script(scratch, 0, ACTION_KITE_MOVE, move, 1.0f, start, 0);
    space_dap(&scratch->space, &scratch->owned_kite_ids, (Id) 0);
    tkbc_add_script(env, *scratch, false);

    UUID script_id = env->scripts.elements[0].id;
    cassert_bool_eq(tkbc_load_script_id(env, script_id, false), true);
    size_t loaded_frames_count = env->script->count;
    env->script_finished = false;
    env->server_script_id = script_id;
    env->server_script_frames_count = loaded_frames_count;
    env->server_script_frames_index = 0;

    // An edit that leaves no authored actions still rebuilds the script. The
    // loaded script must stay active instead of falling into "no script".
    Live_Editor *editor = &env->live_editor;
    editor->script_id = script_id;
    editor->actions_loaded = true;
    editor->actions_changed = true;
    tkbc_live_editor_apply_actions(env);

    cassert_ptr_neq(env->script, NULL);
    cassert_ptr_neq(env->frames, NULL);
    cassert_bool_eq(tkbc_uuid_equals(env->script->id, script_id), true);
    cassert_bool_eq(env->script_finished, false);
    cassert_bool_eq(tkbc_uuid_equals(env->server_script_id, script_id), true);
    cassert_size_t_eq(env->server_script_frames_count, loaded_frames_count);
    cassert_size_t_eq(env->server_script_frames_index, (size_t) 0);
    cassert_bool_eq(env->kite_array.elements[0].is_active, true);

    tkbc_destroy_env(env);
    return test;
}

Test live_editor_kite_toggle_updates_marked_actions(void) {
    Test test = cassert_init_test("tkbc_live_editor_toggle_kite_selection(marked actions)");
    Env *env = tkbc_init_env();

    // The rebuild prunes ids that have no kite, so register kites 0, 1 and 2.
    for (Id id = 0; id < 3; ++id) {
        Kite_State kite = tkbc_init_kite();
        kite.kite_id = id;
        kite.is_active = true;
        kite.is_script_kite = true;
        Vector2 start = {0};
        tkbc_center_rotation(kite.kite, &start, 0);
        kite.kite->old_center = kite.kite->center;
        kite.kite->old_angle = kite.kite->angle;
        tkbc_dap(&env->kite_array, kite);
    }

    UUID script_id = tkbc_create_live_script(env);
    Live_Editor *editor = &env->live_editor;
    editor->script_id = script_id;
    editor->actions_loaded = true;

    Live_Action first = {.kind = ACTION_KITE_MOVE, .duration = 1.0f, .selected = true};
    Live_Action second = {.kind = ACTION_KITE_MOVE, .duration = 1.0f, .selected = true};
    Id first_ids[] = {0};
    Id second_ids[] = {1, 0};
    Kite_Ids source = {.elements = first_ids, .count = 1, .capacity = 1, .script_id_append = false};
    tkbc_live_editor_copy_kite_ids(&editor->actions_space, &source, &first.kite_ids);
    source.elements = second_ids;
    source.count = 2;
    source.capacity = 2;
    tkbc_live_editor_copy_kite_ids(&editor->actions_space, &source, &second.kite_ids);
    space_dap(&editor->actions_space, &editor->actions, first);
    space_dap(&editor->actions_space, &editor->actions, second);
    editor->selected_action = 0;
    tkbc_live_editor_copy_kite_ids(&editor->actions_space, &first.kite_ids, &editor->kite_selection);

    // Checking one of two marked kites checks the whole kite selection and
    // adds both kites to every marked action without losing their own targets.
    tkbc_live_editor_set_kite_mark(env, 1, true);
    tkbc_live_editor_set_kite_mark(env, 2, true);
    tkbc_live_editor_toggle_marked_kite_selection(env, 1);
    cassert_bool_eq(tkbc_contains_id(editor->kite_selection, 2), true);
    cassert_bool_eq(tkbc_contains_id(editor->actions.elements[0].kite_ids, 1), true);
    cassert_bool_eq(tkbc_contains_id(editor->actions.elements[0].kite_ids, 2), true);
    cassert_size_t_eq(editor->actions.elements[1].kite_ids.count, (size_t) 3);
    cassert_bool_eq(tkbc_contains_id(editor->actions.elements[1].kite_ids, 1), true);
    cassert_bool_eq(tkbc_contains_id(editor->actions.elements[1].kite_ids, 2), true);

    // Unchecking it removes both kites from every marked action again while
    // kites that were not part of the batch stay intact.
    tkbc_live_editor_toggle_marked_kite_selection(env, 1);
    cassert_bool_eq(tkbc_contains_id(editor->kite_selection, 2), false);
    cassert_size_t_eq(editor->actions.elements[0].kite_ids.count, (size_t) 1);
    cassert_size_t_eq(editor->actions.elements[1].kite_ids.count, (size_t) 1);
    cassert_bool_eq(tkbc_contains_id(editor->actions.elements[1].kite_ids, 0), true);

    // A plain checkbox click applies the single kite to the whole action
    // selection as well.
    tkbc_live_editor_toggle_kite_selection(env, 2);
    cassert_bool_eq(tkbc_contains_id(editor->actions.elements[0].kite_ids, 2), true);
    cassert_size_t_eq(editor->actions.elements[1].kite_ids.count, (size_t) 2);
    cassert_bool_eq(tkbc_contains_id(editor->actions.elements[1].kite_ids, 2), true);

    // The active row is still updated when it is not part of the multi
    // selection.
    editor->actions.elements[0].selected = false;
    editor->actions.elements[1].selected = false;
    editor->selected_action = 1;
    tkbc_live_editor_toggle_kite_selection(env, 1);
    cassert_bool_eq(tkbc_contains_id(editor->actions.elements[1].kite_ids, 1), true);

    // Removing the last kites of every marked action still rebuilds the script.
    editor->actions.elements[0].selected = true;
    editor->actions.elements[1].selected = true;
    tkbc_live_editor_set_kite_mark(env, 0, true);
    tkbc_live_editor_toggle_marked_kite_selection(env, 0);
    cassert_size_t_eq(editor->actions.elements[0].kite_ids.count, (size_t) 0);
    cassert_size_t_eq(editor->actions.elements[1].kite_ids.count, (size_t) 0);

    tkbc_destroy_env(env);
    return test;
}

static Frame timeline_test_frame(Action_Kind kind, float duration) {
    Frame frame = {0};
    frame.kind = kind;
    frame.duration = duration;
    frame.original_duration = duration;
    return frame;
}

Test script_timeline_times_sums_block_durations(void) {
    Test test = cassert_init_test("tkbc_script_timeline_times()");
    Script script = {0};
    space_init_capacity(&script.space, 128);

    // Block 0: parallel frames take the longest duration; a QUIT mixed into
    // the block must not stretch it.
    {
        Frames block = {0};
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_MOVE, 2.0f)));
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_WAIT, 1.0f)));
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_QUIT, 9.0f)));
        block.frames_index = 0;
        space_dap(&script.space, &script, block);
    }
    // Block 1: the 3s frame gates the block, not the 0.5s one.
    {
        Frames block = {0};
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_MOVE_ADD, 3.0f)));
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_ROTATION, 0.5f)));
        block.frames_index = 1;
        space_dap(&script.space, &script, block);
    }
    // Block 2: a lone QUIT drives the global quit timer and takes no block
    // time of its own.
    {
        Frames block = {0};
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_QUIT, 5.0f)));
        block.frames_index = 2;
        space_dap(&script.space, &script, block);
    }
    // Block 3: plain wait.
    {
        Frames block = {0};
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_WAIT, 0.5f)));
        block.frames_index = 3;
        space_dap(&script.space, &script, block);
    }

    // Playback counts frame->duration down; the timestamps must be taken
    // from the original durations and stay put while a block is playing.
    script.elements[0].elements[0].as.frame.duration = 0.25f;

    float elapsed = -1.0f;
    float duration = -1.0f;

    tkbc_script_timeline_times(&script, 0, &elapsed, &duration);
    cassert_bool_eq(fabsf(elapsed - 0.0f) < 0.01f, true);
    cassert_bool_eq(fabsf(duration - 5.5f) < 0.01f, true);

    tkbc_script_timeline_times(&script, 1, &elapsed, &duration);
    cassert_bool_eq(fabsf(elapsed - 2.0f) < 0.01f, true);

    tkbc_script_timeline_times(&script, 2, &elapsed, &duration);
    cassert_bool_eq(fabsf(elapsed - 5.0f) < 0.01f, true);

    // The lone QUIT block adds nothing, so block 3 starts at the same time.
    tkbc_script_timeline_times(&script, 3, &elapsed, &duration);
    cassert_bool_eq(fabsf(elapsed - 5.0f) < 0.01f, true);

    tkbc_script_timeline_times(&script, 4, &elapsed, &duration);
    cassert_bool_eq(fabsf(elapsed - 5.5f) < 0.01f, true);

    // Past the end clamps to the total instead of running ahead of it.
    tkbc_script_timeline_times(&script, 99, &elapsed, &duration);
    cassert_bool_eq(fabsf(elapsed - 5.5f) < 0.01f, true);
    cassert_bool_eq(fabsf(duration - 5.5f) < 0.01f, true);

    tkbc_script_timeline_times(NULL, 3, &elapsed, &duration);
    cassert_bool_eq(fabsf(elapsed) < 0.01f, true);
    cassert_bool_eq(fabsf(duration) < 0.01f, true);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    return test;
}

Test script_upscaled_timeline_times_maps_server_index(void) {
    Test test = cassert_init_test("tkbc_script_upscaled_timeline_times()");
    Script script = {0};
    space_init_capacity(&script.space, 128);

    // At 60fps: 2s -> 120 slices, an instant block -> 1 slice, and a 1s block
    // (the 0.5s frame runs inside it) -> 60 slices. 181 slices in total.
    {
        Frames block = {0};
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_MOVE, 2.0f)));
        block.frames_index = 0;
        space_dap(&script.space, &script, block);
    }
    {
        Frames block = {0};
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_MOVE, 0.0f)));
        block.frames_index = 1;
        space_dap(&script.space, &script, block);
    }
    {
        Frames block = {0};
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_WAIT, 1.0f)));
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_MOVE, 0.5f)));
        block.frames_index = 2;
        space_dap(&script.space, &script, block);
    }

    float elapsed = -1.0f;
    float duration = -1.0f;

    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 0, 181, 60.0f, &elapsed, &duration), true);
    cassert_bool_eq(fabsf(elapsed - 0.0f) < 0.01f, true);
    cassert_bool_eq(fabsf(duration - 3.0f) < 0.01f, true);

    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 60, 181, 60.0f, &elapsed, &duration), true);
    cassert_bool_eq(fabsf(elapsed - 1.0f) < 0.01f, true);

    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 119, 181, 60.0f, &elapsed, &duration), true);
    cassert_bool_eq(fabsf(elapsed - 119.0f / 60.0f) < 0.01f, true);

    // The instant block is a single slice starting at 2s and adds no time.
    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 120, 181, 60.0f, &elapsed, &duration), true);
    cassert_bool_eq(fabsf(elapsed - 2.0f) < 0.01f, true);
    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 122, 181, 60.0f, &elapsed, &duration), true);
    cassert_bool_eq(fabsf(elapsed - (2.0f + 1.0f / 60.0f)) < 0.01f, true);

    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 180, 181, 60.0f, &elapsed, &duration), true);
    cassert_bool_eq(fabsf(elapsed - (2.0f + 59.0f / 60.0f)) < 0.01f, true);

    // The index past the last slice is the end of the script.
    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 181, 181, 60.0f, &elapsed, &duration), true);
    cassert_bool_eq(fabsf(elapsed - 3.0f) < 0.01f, true);

    // A slice count the authored blocks cannot reproduce is reported as a
    // mismatch, but the authored total is still handed out for fallbacks.
    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 60, 182, 60.0f, &elapsed, &duration), false);
    cassert_bool_eq(fabsf(duration - 3.0f) < 0.01f, true);

    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 60, 181, 0.0f, &elapsed, &duration), false);
    cassert_bool_eq(tkbc_script_upscaled_timeline_times(NULL, 60, 181, 60.0f, &elapsed, &duration), false);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    return test;
}

Test script_upscaled_timeline_times_caps_block_steps(void) {
    Test test = cassert_init_test("tkbc_script_upscaled_timeline_times(cap)");
    Script script = {0};
    space_init_capacity(&script.space, 128);

    // 200s at 60fps would be 12000 slices; upscaling caps one block at 10000
    // slices of 0.02s, and the mapping must reproduce exactly that cap.
    {
        Frames block = {0};
        space_dap(&script.space, &block, tkbc_frame_element_from_frame(timeline_test_frame(ACTION_KITE_WAIT, 200.0f)));
        block.frames_index = 0;
        space_dap(&script.space, &script, block);
    }

    float elapsed = -1.0f;
    float duration = -1.0f;

    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 5000, 10000, 60.0f, &elapsed, &duration), true);
    cassert_bool_eq(fabsf(elapsed - 100.0f) < 0.01f, true);
    cassert_bool_eq(fabsf(duration - 200.0f) < 0.01f, true);

    cassert_bool_eq(tkbc_script_upscaled_timeline_times(&script, 5000, 12000, 60.0f, &elapsed, &duration), false);
    cassert_bool_eq(fabsf(duration - 200.0f) < 0.01f, true);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    return test;
}

Test delete_script_deletes_locally_and_queues_for_server(void) {
    Test test = cassert_init_test("tkbc_delete_script()");

    // Running script: loaded locally and executed by the server at once, so
    // the delete must unload both views, queue the server deletion and ask
    // for the switch to the non-script view.
    {
        Env env = {0};
        Script script = {0};
        script.id = tkbc_uuid_from_number(77);
        tkbc_dap(&env.scripts, script);
        env.script = &env.scripts.elements[0];
        env.server_script_id = script.id;
        env.server_script_frames_count = 180;
        env.server_script_frames_index = 5;
        env.server_script_elapsed = 0.5f;
        env.server_script_duration = 3.0f;
        env.server_script_times_valid = true;

        cassert_bool_eq(tkbc_delete_script(&env, script.id), true);
        cassert_size_t_eq(env.scripts.count, (size_t) 0);
        cassert_bool_eq(env.script == NULL, true);
        cassert_bool_eq(tkbc_uuid_is_nil(env.server_script_id), true);
        cassert_size_t_eq(env.server_script_frames_count, (size_t) 0);
        cassert_size_t_eq(env.server_script_frames_index, (size_t) 0);
        cassert_bool_eq(env.server_script_times_valid, false);
        cassert_bool_eq(env.new_script_selected, true);
        cassert_size_t_eq(env.pending_script_deletes.count, (size_t) 1);
        cassert_bool_eq(tkbc_uuid_equals(env.pending_script_deletes.elements[0], script.id), true);

        free(env.scripts.elements);
        free(env.pending_script_deletes.elements);
    }

    // Script that is not running: deleted and queued the same way, but the
    // current view must not be switched.
    {
        Env env = {0};
        Script running = {0};
        running.id = tkbc_uuid_from_number(77);
        tkbc_dap(&env.scripts, running);
        Script other = {0};
        other.id = tkbc_uuid_from_number(78);
        tkbc_dap(&env.scripts, other);

        cassert_bool_eq(tkbc_delete_script(&env, other.id), true);
        cassert_size_t_eq(env.scripts.count, (size_t) 1);
        cassert_bool_eq(tkbc_uuid_equals(env.scripts.elements[0].id, running.id), true);
        cassert_bool_eq(env.script == NULL, true);
        cassert_bool_eq(env.new_script_selected, false);
        cassert_size_t_eq(env.pending_script_deletes.count, (size_t) 1);
        cassert_bool_eq(tkbc_uuid_equals(env.pending_script_deletes.elements[0], other.id), true);

        free(env.scripts.elements);
        free(env.pending_script_deletes.elements);
    }

    // A nil id deletes nothing and queues nothing.
    {
        Env env = {0};
        env.new_script_selected = true;

        cassert_bool_eq(tkbc_delete_script(&env, tkbc_uuid_nil()), false);
        cassert_size_t_eq(env.pending_script_deletes.count, (size_t) 0);
        cassert_bool_eq(env.new_script_selected, true);

        free(env.pending_script_deletes.elements);
    }

    return test;
}

/**
 * @brief Run all script handler unit tests.
 *
 * @param tests Pointer to the Tests struct to register results in.
 */
Test nested_frames_duration_and_deep_copy(void) {
    Test test = cassert_init_test("nested Frames duration/deep copy");
    Space space = {0};
    space_init_capacity(&space, 128);

    Frames *root = tkbc_frames_node_alloc(&space, FRAMES_PARALLEL);
    cassert_ptr_neq(root, NULL);
    tkbc_frames_node_push_frame(&space, root, timeline_test_frame(ACTION_KITE_MOVE, 2.0f));

    Frames *chain = tkbc_frames_node_alloc(&space, FRAMES_SEQUENTIAL);
    tkbc_frames_node_push_frame(&space, chain, timeline_test_frame(ACTION_KITE_MOVE_ADD, 1.0f));
    tkbc_frames_node_push_frame(&space, chain, timeline_test_frame(ACTION_KITE_MOVE_ADD, 3.0f));
    tkbc_frames_node_push_frames(&space, root, chain);

    tkbc_frames_node_push_frame(&space, root, timeline_test_frame(ACTION_KITE_QUIT, 9.0f));

    // Parallel: max(2, sequential sum 1+3) = 4; the QUIT never sizes a block.
    cassert_float_eq(tkbc_original_duration_across_frames_collection(root), 4.0f);
    cassert_size_t_eq(tkbc_frames_leaf_count(root), (size_t) 4);
    cassert_bool_eq(tkbc_frames_contains_collection(root), true);

    Frames *copy = tkbc_deep_copy_frames_node(&space, root);
    cassert_ptr_neq(copy, NULL);
    cassert_ptr_neq(copy, root);
    cassert_int_eq((int) copy->mode, FRAMES_PARALLEL);
    cassert_size_t_eq(copy->count, (size_t) 3);
    cassert_int_eq((int) copy->elements[1].kind, FRAME_NODE_FRAMES);
    cassert_int_eq((int) copy->elements[1].as.frames->mode, FRAMES_SEQUENTIAL);
    cassert_ptr_neq(copy->elements[1].as.frames, chain);
    cassert_float_eq(tkbc_original_duration_across_frames_collection(copy), 4.0f);

    space_free_space(&space);
    return test;
}

Test upscale_script_nested_sequential_chain(void) {
    Test test = cassert_init_test("tkbc_upscale_script(nested sequential chain)");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    Vector2 start = {.x = 0, .y = 0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    Space tspace = upscale_test_temp_space();
    Script script = {0};
    space_init_capacity(&script.space, 128);

    // One authored block: a sequential chain of two MOVE_ADD segments in
    // parallel with a 2s WAIT. Block duration 2s -> 120 slices at 60fps.
    {
        Frames block = {0};
        Frames *chain = tkbc_frames_node_alloc(&script.space, FRAMES_SEQUENTIAL);
        for (size_t seg = 0; seg < 2; ++seg) {
            Frames *segment = tkbc_frames_node_alloc(&script.space, FRAMES_PARALLEL);
            Frame move_add = timeline_test_frame(ACTION_KITE_MOVE_ADD, 0.5f);
            move_add.action.as_move_add.position = (Vector2){.x = 10, .y = 0};
            space_dap(&script.space, &move_add.kite_id_array, (Id) 0);
            tkbc_frames_node_push_frame(&script.space, segment, move_add);
            tkbc_frames_node_push_frames(&script.space, chain, segment);
        }
        tkbc_frames_node_push_frames(&script.space, &block, chain);
        tkbc_frames_node_push_frame(&script.space, &block, timeline_test_frame(ACTION_KITE_WAIT, 2.0f));
        block.frames_index = 0;
        Kite_Position kp = {.kite_id = 0, .position = start, .angle = 0};
        space_dap(&script.space, &block.kite_frame_positions, kp);
        space_dap(&script.space, &script, block);
    }

    tkbc_upscale_script(env, &tspace, &script, 60.0f);
    cassert_size_t_eq(script.count, (size_t) 120);
    cassert_size_t_eq(script.original_count, (size_t) 1);
    cassert_int_eq((int) script.original_elements[0].elements[0].kind, FRAME_NODE_FRAMES);
    cassert_int_eq((int) script.original_elements[0].elements[0].as.frames->mode, FRAMES_SEQUENTIAL);

    // Slices are flat; the baked starts follow the sequential chain: after
    // the first second both segments finished, so x stays at 20 afterwards.
    cassert_float_eq(script.elements[30].kite_frame_positions.elements[0].position.x, 10.0f);
    cassert_float_eq(script.elements[60].kite_frame_positions.elements[0].position.x, 20.0f);
    cassert_float_eq(script.elements[119].kite_frame_positions.elements[0].position.x, 20.0f);

    space_free_space(&script.space);
    space_free_space(&script.upscale_space);
    space_free_space(&tspace);
    tkbc_destroy_env(env);
    return test;
}

static void test_set_global_env(Env *value) {
    env = value;
}

static bool test_read_u64(Message *reader, uint64_t expected) {
    uint64_t value = 0;
    return tkbc_message_read_u64(reader, &value) && value == expected;
}

static bool test_read_leaf_header(Message *reader, uint64_t expected_index, int expected_kind) {
    uint64_t index = 0;
    bool finished = false;
    uint8_t kind = 0;
    return tkbc_message_read_u64(reader, &index) && index == expected_index &&
           tkbc_message_read_bool(reader, &finished) && tkbc_message_read_u8(reader, &kind) &&
           kind == (uint8_t) expected_kind;
}

Test message_append_script_writes_nested_frames(void) {
    Test test = cassert_init_test("tkbc_message_append_script(nested frames wire format)");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    s0.is_script_kite = true;
    tkbc_dap(&env->kite_array, s0);
    Kite_Ids ids = tkbc_indexs_range(0, 1);

    tkbc__script_begin(env);
    Vector2 rel_p2 = {.x = 10, .y = 0};
    Vector2 rel_p3 = {.x = 20, .y = 0};
    SET(SET(KITE_MOVE(ids, 100, 0, 1)), KITE_SET_BEZIER_QUADRATIC_ADD(ids, rel_p2, rel_p3, 1.0f, 0.0f, 0.0f),
        KITE_WAIT(2));
    tkbc__script_end(env);
    cassert_size_t_eq(env->scripts.count, (size_t) 1);
    Script *script = &env->scripts.elements[0];

    Space space = {0};
    space_init_capacity(&space, 1024);
    Message message = {0};
    // tkbc_message_append_script reads the script from the global env.
    test_set_global_env(env);
    bool appended = tkbc_message_append_script(&space, &message, script->id);
    test_set_global_env(NULL);
    cassert_bool_eq(appended, true);

    Message reader = tkbc_message_reader(&message, 0);
    uint8_t kind = 0;
    cassert_bool_eq(tkbc_message_read_u8(&reader, &kind), true);
    cassert_int_eq(kind, MESSAGE_SCRIPT);
    UUID parsed_id = {0};
    cassert_bool_eq(tkbc_message_read_uuid(&reader, &parsed_id), true);
    cassert_bool_eq(tkbc_uuid_equals(parsed_id, script->id), true);
    char *name = NULL;
    size_t name_len = 0;
    cassert_bool_eq(tkbc_message_read_c_string(&reader, &space, &name, &name_len), true);

    uint64_t block_count = 0;
    cassert_bool_eq(tkbc_message_read_u64(&reader, &block_count), true);
    cassert_size_t_eq((size_t) block_count, (size_t) 2);

    // Block 0: the initial WAIT from script begin.
    cassert_bool_eq(test_read_u64(&reader, 0), true);
    uint8_t mode = 0xff;
    cassert_bool_eq(tkbc_message_read_u8(&reader, &mode), true);
    cassert_int_eq(mode, FRAMES_PARALLEL);
    cassert_bool_eq(test_read_u64(&reader, 1), true);
    uint8_t tag = 0;
    cassert_bool_eq(tkbc_message_read_u8(&reader, &tag) && tag == 1, true);
    cassert_bool_eq(test_read_leaf_header(&reader, 0, ACTION_KITE_WAIT), true);
    float duration = 0.0f;
    cassert_bool_eq(tkbc_message_read_f32(&reader, &duration), true);
    cassert_bool_eq(test_read_u64(&reader, 0), true);

    // Block 1: subgroup, bezier chain, WAIT in parallel.
    cassert_bool_eq(test_read_u64(&reader, 1), true);
    cassert_bool_eq(tkbc_message_read_u8(&reader, &mode) && mode == FRAMES_PARALLEL, true);
    cassert_bool_eq(test_read_u64(&reader, 3), true);

    cassert_bool_eq(tkbc_message_read_u8(&reader, &tag) && tag == 2, true);
    cassert_bool_eq(test_read_u64(&reader, 0), true);
    cassert_bool_eq(tkbc_message_read_u8(&reader, &mode) && mode == FRAMES_PARALLEL, true);
    cassert_bool_eq(test_read_u64(&reader, 1), true);
    cassert_bool_eq(tkbc_message_read_u8(&reader, &tag) && tag == 1, true);
    cassert_bool_eq(test_read_leaf_header(&reader, 0, ACTION_KITE_MOVE), true);
    float x = 0.0f, y = 0.0f;
    cassert_bool_eq(tkbc_message_read_f32(&reader, &x) && tkbc_message_read_f32(&reader, &y), true);
    cassert_float_eq(x, 100.0f);
    cassert_bool_eq(tkbc_message_read_f32(&reader, &duration), true);
    cassert_bool_eq(test_read_u64(&reader, 1), true);
    uint64_t kite_id = 0;
    cassert_bool_eq(tkbc_message_read_u64(&reader, &kite_id) && kite_id == 0, true);

    // The bezier chain: sequential mode, segment nodes inside.
    cassert_bool_eq(tkbc_message_read_u8(&reader, &tag) && tag == 2, true);
    cassert_bool_eq(test_read_u64(&reader, 0), true);
    cassert_bool_eq(tkbc_message_read_u8(&reader, &mode) && mode == FRAMES_SEQUENTIAL, true);
    uint64_t segment_count = 0;
    cassert_bool_eq(tkbc_message_read_u64(&reader, &segment_count) && segment_count > 0, true);
    for (uint64_t seg = 0; seg < segment_count; ++seg) {
        cassert_bool_eq(tkbc_message_read_u8(&reader, &tag) && tag == 2, true);
        cassert_bool_eq(test_read_u64(&reader, 0), true);
        cassert_bool_eq(tkbc_message_read_u8(&reader, &mode) && mode == FRAMES_PARALLEL, true);
        cassert_bool_eq(test_read_u64(&reader, 1), true);
        cassert_bool_eq(tkbc_message_read_u8(&reader, &tag) && tag == 1, true);
        cassert_bool_eq(test_read_leaf_header(&reader, 0, ACTION_KITE_MOVE_ADD), true);
        cassert_bool_eq(tkbc_message_read_f32(&reader, &x) && tkbc_message_read_f32(&reader, &y), true);
        cassert_bool_eq(tkbc_message_read_f32(&reader, &duration), true);
        cassert_bool_eq(test_read_u64(&reader, 1), true);
        cassert_bool_eq(tkbc_message_read_u64(&reader, &kite_id) && kite_id == 0, true);
    }

    // Trailing WAIT leaf of the outer block.
    cassert_bool_eq(tkbc_message_read_u8(&reader, &tag) && tag == 1, true);
    cassert_bool_eq(test_read_leaf_header(&reader, 2, ACTION_KITE_WAIT), true);
    cassert_bool_eq(tkbc_message_read_f32(&reader, &duration), true);
    cassert_float_eq(duration, 2.0f);
    cassert_bool_eq(test_read_u64(&reader, 0), true);

    // Orphan block follows (empty here).
    cassert_bool_eq(test_read_u64(&reader, 0), true);

    free(ids.elements);
    space_free_space(&space);
    tkbc_destroy_env(env);
    return test;
}

Test live_editor_roundtrip_preserves_nested_bezier_set(void) {
    Test test = cassert_init_test("live editor load/apply(nested bezier SET roundtrip)");
    Env *env = tkbc_init_env();
    Kite_State kite = tkbc_init_kite();
    kite.kite_id = 0;
    kite.is_active = true;
    kite.is_script_kite = true;
    Vector2 start = {0};
    tkbc_center_rotation(kite.kite, &start, 0);
    kite.kite->old_center = kite.kite->center;
    kite.kite->old_angle = kite.kite->angle;
    tkbc_dap(&env->kite_array, kite);
    Kite_Ids ids = tkbc_indexs_range(0, 1);

    Vector2 rel_p2 = {.x = 10, .y = 0};
    Vector2 rel_p3 = {.x = 20, .y = 0};
    tkbc__script_begin(env);
    SET(SET(KITE_MOVE(ids, 100, 0, 1)), KITE_SET_BEZIER_QUADRATIC_ADD(ids, rel_p2, rel_p3, 1.0f, 0.0f, 0.0f),
        KITE_WAIT(2));
    tkbc__script_end(env);
    cassert_size_t_eq(env->scripts.count, (size_t) 1);
    UUID script_id = env->scripts.elements[0].id;

    Live_Editor *editor = &env->live_editor;
    editor->script_id = script_id;
    tkbc_live_editor_load_actions(env);

    // WAIT(0) from script begin, the subgroup MOVE, one row per bezier
    // segment, and the trailing WAIT.
    cassert_bool_eq(editor->actions_loaded, true);
    bool saw_sequence = false;
    bool saw_deep_nesting = false;
    for (size_t i = 0; i < editor->actions.count; ++i) {
        if (editor->actions.elements[i].sequence_group != 0) {
            saw_sequence = true;
        }
        if (editor->actions.elements[i].nesting_depth >= 2) {
            saw_deep_nesting = true;
        }
    }
    cassert_bool_eq(saw_sequence, true);
    cassert_bool_eq(saw_deep_nesting, true);

    tkbc_live_editor_apply_actions(env);

    Script *script = tkbc_find_script_by_id(env, script_id);
    cassert_ptr_neq(script, NULL);
    cassert_size_t_eq(script->count, (size_t) 2);
    Frames *block = &script->elements[1];
    cassert_size_t_eq(block->count, (size_t) 3);
    cassert_int_eq((int) block->elements[0].kind, FRAME_NODE_FRAMES);
    cassert_int_eq((int) block->elements[1].kind, FRAME_NODE_FRAMES);
    cassert_int_eq((int) block->elements[1].as.frames->mode, FRAMES_SEQUENTIAL);
    cassert_size_t_neq(block->elements[1].as.frames->count, (size_t) 0);
    cassert_int_eq((int) block->elements[2].as.frame.kind, ACTION_KITE_WAIT);
    cassert_float_eq(tkbc_original_duration_across_frames_collection(block), 2.0f);

    free(ids.elements);
    tkbc_destroy_env(env);
    return test;
}

Test render_sequential_chain_advances_segments(void) {
    Test test = cassert_init_test("tkbc_render_frames_with_dt(SEQUENTIAL direct leaves)");
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    s0.is_script_kite = true;
    Vector2 start = {0};
    tkbc_center_rotation(s0.kite, &start, 0);
    s0.kite->old_center = s0.kite->center;
    s0.kite->old_angle = s0.kite->angle;
    tkbc_dap(&env->kite_array, s0);

    Space space = {0};
    space_init_capacity(&space, 128);
    Frames *chain = tkbc_frames_node_alloc(&space, FRAMES_SEQUENTIAL);
    Frame first = timeline_test_frame(ACTION_KITE_MOVE_ADD, 1.0f);
    first.action.as_move_add.position = (Vector2){10, 0};
    space_dap(&space, &first.kite_id_array, (Id) 0);
    Frame second = timeline_test_frame(ACTION_KITE_MOVE_ADD, 1.0f);
    second.action.as_move_add.position = (Vector2){0, 10};
    space_dap(&space, &second.kite_id_array, (Id) 0);
    tkbc_frames_node_push_frame(&space, chain, first);
    tkbc_frames_node_push_frame(&space, chain, second);
    env->frames = chain;

    // Each segment needs its full second: halfway through segment one the
    // second segment must not have started yet.
    for (int i = 0; i < 4; ++i) {
        tkbc_render_frames_with_dt(env, chain, 0.125f);
    }
    Kite *kite = tkbc_get_kite_by_id(env, 0);
    cassert_float_eq(kite->center.x, 5.0f);
    cassert_float_eq(kite->center.y, 0.0f);
    cassert_bool_eq(chain->finished, false);

    for (int i = 0; i < 12; ++i) {
        tkbc_render_frames_with_dt(env, chain, 0.125f);
    }
    cassert_bool_eq(chain->finished, true);
    cassert_float_eq(kite->center.x, 10.0f);
    cassert_float_eq(kite->center.y, 10.0f);

    space_free_space(&space);
    tkbc_destroy_env(env);
    return test;
}

static UUID executions_test_add_script(Env *env, Id kite_id, Vector2 target, unsigned seq) {
    Script *scratch = &env->scratch_buf_script;
    scratch->id = tkbc_uuid_from_number(seq);
    space_dap(&scratch->space, &scratch->owned_kite_ids, kite_id);

    Frames block = {0};
    Frame move = {0};
    move.kind = ACTION_KITE_MOVE;
    move.action.as_move.position = target;
    move.duration = 1.0f;
    move.original_duration = 1.0f;
    move.index = 0;
    space_dap(&scratch->space, &move.kite_id_array, kite_id);
    space_dap(&scratch->space, &block, tkbc_frame_element_from_frame(move));
    space_dap(&scratch->space, &block.kite_frame_positions,
              ((Kite_Position){.kite_id = kite_id, .position = {.x = 0.0f, .y = 0.0f}, .angle = 0}));
    block.frames_index = 0;
    space_dap(&scratch->space, scratch, block);

    tkbc_add_script(env, *scratch, false);
    return tkbc_uuid_from_number(seq);
}

static Env *executions_test_setup_env(UUID *script_a, UUID *script_b) {
    Env *env = tkbc_init_env();
    for (Id id = 0; id < 2; ++id) {
        Kite_State kite = tkbc_init_kite();
        kite.kite_id = id;
        kite.is_active = true;
        kite.is_script_kite = true;
        Vector2 start = {0};
        tkbc_center_rotation(kite.kite, &start, 0);
        kite.kite->old_center = kite.kite->center;
        kite.kite->old_angle = kite.kite->angle;
        tkbc_dap(&env->kite_array, kite);
    }
    *script_a = executions_test_add_script(env, 0, (Vector2){.x = 60.0f, .y = 0.0f}, 101);
    *script_b = executions_test_add_script(env, 1, (Vector2){.x = 0.0f, .y = 120.0f}, 102);
    return env;
}

Test multiple_script_executions_run_concurrently(void) {
    Test test = cassert_init_test("script executions(run concurrently, toggle/scrub/remove independently)");
    UUID id_a, id_b;
    Env *env = executions_test_setup_env(&id_a, &id_b);

    // Adding a second script while the first executes appends it to the
    // execution list instead of replacing the first.
    cassert_bool_eq(tkbc_add_script_execution(env, id_a, true), true);
    cassert_size_t_eq(env->script_executions.count, (size_t) 1);
    cassert_bool_eq(tkbc_add_script_execution(env, id_b, true), true);
    cassert_size_t_eq(env->script_executions.count, (size_t) 2);

    Script_Execution *exec_a = tkbc_find_script_execution(env, id_a);
    Script_Execution *exec_b = tkbc_find_script_execution(env, id_b);
    cassert_ptr_neq(exec_a, NULL);
    cassert_ptr_neq(exec_b, NULL);
    cassert_bool_eq(exec_a->finished, false);
    cassert_bool_eq(exec_b->finished, false);

    // Both kite groups stay visible (union visibility), the newest
    // execution is focused.
    cassert_bool_eq(tkbc_get_kite_state_by_id(env, 0)->is_active, true);
    cassert_bool_eq(tkbc_get_kite_state_by_id(env, 1)->is_active, true);
    cassert_ptr_eq(tkbc_focused_script_execution(env), exec_b);

    // Both advance together, each on its own kite.
    for (int i = 0; i < 30; ++i) {
        tkbc_make_frame_time(TARGET_DT);
        tkbc_update_all_script_executions(env);
    }
    cassert_bool_eq(tkbc_get_kite_by_id(env, 0)->center.x > 20.0f && tkbc_get_kite_by_id(env, 0)->center.x < 40.0f,
                    true);
    cassert_bool_eq(tkbc_get_kite_by_id(env, 1)->center.y > 40.0f && tkbc_get_kite_by_id(env, 1)->center.y < 80.0f,
                    true);
    cassert_bool_eq(exec_a->frames_index > 20 && exec_a->frames_index < 40, true);
    cassert_bool_eq(exec_b->frames_index > 20 && exec_b->frames_index < 40, true);
    cassert_bool_eq(env->script_finished, false);

    // Toggling one execution leaves the other playing.
    cassert_bool_eq(tkbc_toggle_script_execution_by_id(env, id_b), true);
    cassert_bool_eq(exec_b->finished, true);
    cassert_bool_eq(exec_a->finished, false);
    size_t b_index = exec_b->frames_index;
    float b_y = tkbc_get_kite_by_id(env, 1)->center.y;
    for (int i = 0; i < 10; ++i) {
        tkbc_make_frame_time(TARGET_DT);
        tkbc_update_all_script_executions(env);
    }
    cassert_size_t_eq(exec_b->frames_index, b_index);
    cassert_float_eq(tkbc_get_kite_by_id(env, 1)->center.y, b_y);
    cassert_bool_eq(exec_a->frames_index > b_index, true);

    // Toggle-all pauses everything when any execution plays, then resumes
    // everything.
    tkbc_toggle_all_script_executions(env);
    cassert_bool_eq(exec_a->finished, true);
    cassert_bool_eq(exec_b->finished, true);
    tkbc_toggle_all_script_executions(env);
    cassert_bool_eq(exec_a->finished, false);
    cassert_bool_eq(exec_b->finished, false);

    // Scrubbing one execution pauses and rewinds only that one.
    size_t b_index_before_scrub = exec_b->frames_index;
    tkbc_focus_script_execution(env, id_a);
    tkbc_scrub_to_index(env, 0);
    cassert_size_t_eq(exec_a->frames_index, (size_t) 0);
    cassert_bool_eq(exec_a->finished, true);
    cassert_float_eq(tkbc_get_kite_by_id(env, 0)->center.x, 0.0f);
    cassert_bool_eq(exec_b->finished, false);
    cassert_size_t_eq(exec_b->frames_index, b_index_before_scrub);

    // Removing one execution keeps the other visible/loaded; removing the
    // last one unloads the script view completely.
    cassert_bool_eq(tkbc_remove_script_execution(env, id_b), true);
    cassert_size_t_eq(env->script_executions.count, (size_t) 1);
    cassert_bool_eq(tkbc_get_kite_state_by_id(env, 1)->is_active, false);
    cassert_bool_eq(tkbc_get_kite_state_by_id(env, 0)->is_active, true);
    cassert_bool_eq(tkbc_uuid_equals(env->script->id, id_a), true);

    cassert_bool_eq(tkbc_remove_script_execution(env, id_a), true);
    cassert_size_t_eq(env->script_executions.count, (size_t) 0);
    cassert_ptr_eq(env->script, NULL);
    cassert_bool_eq(tkbc_get_kite_state_by_id(env, 0)->is_active, false);

    tkbc_destroy_env(env);
    return test;
}

Test delete_executing_script_keeps_other_execution(void) {
    Test test = cassert_init_test("tkbc_delete_script(executing script stops, other execution keeps running)");
    UUID id_a, id_b;
    Env *env = executions_test_setup_env(&id_a, &id_b);

    cassert_bool_eq(tkbc_add_script_execution(env, id_a, true), true);
    cassert_bool_eq(tkbc_add_script_execution(env, id_b, true), true);
    cassert_size_t_eq(env->script_executions.count, (size_t) 2);

    // The focused (newest) script gets deleted: its execution stops, the
    // other one keeps running and becomes the focused view.
    cassert_bool_eq(tkbc_delete_script(env, id_b), true);
    cassert_size_t_eq(env->scripts.count, (size_t) 1);
    cassert_size_t_eq(env->script_executions.count, (size_t) 1);
    cassert_ptr_neq(tkbc_find_script_execution(env, id_a), NULL);
    cassert_ptr_eq(tkbc_find_script_execution(env, id_b), NULL);
    cassert_ptr_neq(env->script, NULL);
    cassert_bool_eq(tkbc_uuid_equals(env->script->id, id_a), true);
    cassert_bool_eq(env->new_script_selected, true);
    cassert_size_t_eq(env->pending_script_deletes.count, (size_t) 1);
    cassert_bool_eq(tkbc_uuid_equals(env->pending_script_deletes.elements[0], id_b), true);

    tkbc_destroy_env(env);
    return test;
}

Test pending_script_execution_queue_dedupes_and_cancels(void) {
    Test test = cassert_init_test("pending script execution queue(add/remove/clear)");
    Env *env = tkbc_init_env();
    UUID id = tkbc_uuid_from_number(201);

    tkbc_queue_script_execution_add(env, id);
    tkbc_queue_script_execution_add(env, id);
    cassert_size_t_eq(env->pending_script_execution_adds.count, (size_t) 1);
    cassert_bool_eq(env->new_script_selected, true);

    // Add followed by remove cancels out to just the removal, and vice versa.
    tkbc_queue_script_execution_remove(env, id);
    cassert_size_t_eq(env->pending_script_execution_adds.count, (size_t) 0);
    cassert_size_t_eq(env->pending_script_execution_removes.count, (size_t) 1);
    tkbc_queue_script_execution_add(env, id);
    cassert_size_t_eq(env->pending_script_execution_removes.count, (size_t) 0);
    cassert_size_t_eq(env->pending_script_execution_adds.count, (size_t) 1);

    // Clear replaces everything queued so far.
    tkbc_queue_script_execution_clear(env);
    cassert_bool_eq(env->pending_script_execution_clear, true);
    cassert_size_t_eq(env->pending_script_execution_adds.count, (size_t) 0);
    cassert_size_t_eq(env->pending_script_execution_removes.count, (size_t) 0);

    tkbc_clear_pending_script_executions(env);
    cassert_bool_eq(env->pending_script_execution_clear, false);
    cassert_bool_eq(env->new_script_selected, false);

    tkbc_destroy_env(env);
    return test;
}

extern Client client;

static bool meta_mirror_test_send(UUID script_id, uint64_t count, uint64_t index, bool finished, bool executing) {
    Space space = {0};
    space_init_capacity(&space, 256);
    Message message = {0};
    size_t offset = tkbc_message_write_begin(&message, &space, MESSAGE_SCRIPT_META_DATA);
    tkbc_message_write_uuid(&message, &space, script_id);
    tkbc_message_write_u64(&message, &space, count);
    tkbc_message_write_u64(&message, &space, index);
    tkbc_message_write_bool(&message, &space, finished);
    tkbc_message_write_f32(&message, &space, (float) index * 0.5f);
    tkbc_message_write_f32(&message, &space, (float) count * 0.5f);
    tkbc_message_write_bool(&message, &space, executing);
    tkbc_message_write_end(&message, offset);

    Message reader = tkbc_message_reader(&message, 0);
    uint8_t kind = 0;
    bool ok = tkbc_message_read_u8(&reader, &kind) && kind == MESSAGE_SCRIPT_META_DATA &&
              tkbc_messages_script_meta_data(&reader);
    space_free_space(&space);
    return ok;
}

Test script_meta_data_mirrors_multiple_executions(void) {
    Test test = cassert_init_test("tkbc_messages_script_meta_data(multiple execution timelines)");
    Env *saved_env = env;
    Env test_env = {0};
    env = &test_env;

    UUID id_a = tkbc_uuid_from_number(301);
    UUID id_b = tkbc_uuid_from_number(302);
    // The local scripts own this side's generated ids (8 and 9), while the
    // visible snapshot kites below carry the server's ids (0 and 1). Mirror
    // visibility must key on the recorded wire owner, not on these local
    // owned sets — collecting them (the old union) hid the snapshot kites
    // and showed the local duplicates instead.
    Script script_a = {0};
    script_a.id = id_a;
    tkbc_dap(&script_a.owned_kite_ids, (Id) 8);
    tkbc_dap(&test_env.scripts, script_a);
    Script script_b = {0};
    script_b.id = id_b;
    tkbc_dap(&script_b.owned_kite_ids, (Id) 9);
    tkbc_dap(&test_env.scripts, script_b);

    for (Id id = 0; id < 2; ++id) {
        Kite_State kite = tkbc_init_kite();
        kite.kite_id = id;
        kite.is_active = true;
        kite.is_script_kite = true;
        // Snapshot-registered kites carry their wire owner (server ids).
        kite.owner_script_id = id == 0 ? id_a : id_b;
        tkbc_dap(&test_env.kite_array, kite);
    }
    // The hidden local duplicate of B's kite: generated on this side when
    // script B was received (local id 9, same owner). Mirror visibility
    // must never activate it — only the snapshot kite (id 1) is shown.
    {
        Kite_State local_copy = tkbc_init_kite();
        local_copy.kite_id = 9;
        local_copy.is_active = false;
        local_copy.is_script_kite = true;
        local_copy.owner_script_id = id_b;
        tkbc_dap(&test_env.kite_array, local_copy);
    }
    // The local client's own free-fly kite: removing the last execution
    // must hand control back to it (no-script mode).
    {
        Kite_State own_kite = tkbc_init_kite();
        own_kite.kite_id = 5;
        own_kite.is_active = false;
        own_kite.is_script_kite = false;
        tkbc_dap(&test_env.kite_array, own_kite);
    }
    ssize_t saved_client_kite_id = client.kite_id;
    client.kite_id = 5;

    // First execution: the view blanks and the legacy mirror follows it.
    cassert_bool_eq(meta_mirror_test_send(id_a, 60, 5, false, true), true);
    cassert_size_t_eq(test_env.script_executions.count, (size_t) 1);
    cassert_bool_eq(tkbc_uuid_equals(test_env.server_script_id, id_a), true);
    cassert_size_t_eq(test_env.server_script_frames_index, (size_t) 5);
    cassert_bool_eq(test_env.kite_array.elements[0].is_active, false);

    // Second execution alongside: both timelines exist now, the newest is
    // focused, nothing of the first execution is blanked.
    test_env.kite_array.elements[0].is_active = true;
    test_env.kite_array.elements[1].is_active = true;
    cassert_bool_eq(meta_mirror_test_send(id_b, 120, 7, true, true), true);
    cassert_size_t_eq(test_env.script_executions.count, (size_t) 2);
    cassert_bool_eq(tkbc_uuid_equals(test_env.server_script_id, id_b), true);
    cassert_bool_eq(test_env.script_finished, true);
    cassert_bool_eq(test_env.kite_array.elements[0].is_active, true);

    // Stopping one execution removes only its timeline and hides only its
    // kites; the focused other execution keeps the legacy mirror.
    cassert_bool_eq(meta_mirror_test_send(id_a, 0, 0, true, false), true);
    cassert_size_t_eq(test_env.script_executions.count, (size_t) 1);
    cassert_ptr_eq(tkbc_find_script_execution(&test_env, id_a), NULL);
    cassert_bool_eq(tkbc_uuid_equals(test_env.server_script_id, id_b), true);
    cassert_bool_eq(test_env.kite_array.elements[0].is_active, false);
    cassert_bool_eq(test_env.kite_array.elements[1].is_active, true);
    // B's hidden local duplicate must NOT have been activated by the
    // removal visibility recompute (mirror mode is snapshot-driven).
    cassert_bool_eq(test_env.kite_array.elements[2].is_active, false);

    // The originating client already removed its entry on the X click, so
    // the server's executing=false arrives for a script with no local
    // entry anymore. Tick snapshots generated before the removal may have
    // revived its kites in between; the removal meta must hide them again.
    test_env.kite_array.elements[0].is_active = true;
    cassert_bool_eq(meta_mirror_test_send(id_a, 0, 0, true, false), true);
    cassert_size_t_eq(test_env.script_executions.count, (size_t) 1);
    cassert_bool_eq(test_env.kite_array.elements[0].is_active, false);
    cassert_bool_eq(test_env.kite_array.elements[1].is_active, true);
    cassert_bool_eq(test_env.kite_array.elements[2].is_active, false);

    // Removing the last execution switches back to the free-fly no-script
    // view and re-selects the local client's own kite.
    cassert_bool_eq(meta_mirror_test_send(id_b, 0, 0, true, false), true);
    cassert_size_t_eq(test_env.script_executions.count, (size_t) 0);
    cassert_bool_eq(tkbc_uuid_is_nil(test_env.server_script_id), true);
    cassert_bool_eq(test_env.kite_array.elements[3].is_active, true);
    cassert_bool_eq(test_env.kite_array.elements[3].is_kite_input_handler_active, true);

    // The nil broadcast clears the whole execution list.
    cassert_bool_eq(meta_mirror_test_send(tkbc_uuid_nil(), 0, 0, true, true), true);
    cassert_size_t_eq(test_env.script_executions.count, (size_t) 0);
    cassert_bool_eq(tkbc_uuid_is_nil(test_env.server_script_id), true);

    free(test_env.scripts.elements[0].owned_kite_ids.elements);
    free(test_env.scripts.elements[1].owned_kite_ids.elements);
    free(test_env.scripts.elements);
    free(test_env.script_executions.elements);
    tkbc_destroy_kite_array(&test_env.kite_array);
    tkbc_destroy_kite_array(&test_env.ghost_kites);
    client.kite_id = saved_client_kite_id;
    env = saved_env;
    return test;
}

Test no_script_clear_shows_only_connected_client_kites(void) {
    Test test = cassert_init_test("no-script/last-removal shows only connected client kites");
    Env *saved_env = env;
    Env test_env = {0};
    env = &test_env;

    UUID id_a = tkbc_uuid_from_number(401);
    Script script_a = {0};
    script_a.id = id_a;
    tkbc_dap(&script_a.owned_kite_ids, (Id) 8);
    tkbc_dap(&test_env.scripts, script_a);
    // A second known script that never executes on this client. Its snapshot
    // kite (server id 1, local duplicate id 9) is registered fresh below and
    // must never show up in the free-fly view.
    UUID id_b = tkbc_uuid_from_number(402);
    Script script_b = {0};
    script_b.id = id_b;
    tkbc_dap(&script_b.owned_kite_ids, (Id) 9);
    tkbc_dap(&test_env.scripts, script_b);

    ssize_t saved_client_kite_id = client.kite_id;
    client.kite_id = 10000000;

    // Own + other connected client kites (free-fly).
    for (size_t ci = 0; ci < 2; ++ci) {
        Kite_State ck = tkbc_init_kite();
        ck.kite_id = 10000000 + ci;
        ck.is_active = false;
        ck.is_script_kite = false;
        tkbc_dap(&test_env.kite_array, ck);
    }
    // Local duplicate of A's kite (this side's generated id 8).
    {
        Kite_State local_copy = tkbc_init_kite();
        local_copy.kite_id = 8;
        local_copy.is_active = false;
        local_copy.is_script_kite = true;
        local_copy.owner_script_id = id_a;
        tkbc_dap(&test_env.kite_array, local_copy);
    }
    // Snapshot kite (server id 0) registered fresh while A is NOT executing,
    // like the generated-kite burst a client gets when the script arrives or
    // on join. Wire: is_script_kite=true, owner=A, is_active=false.
    {
        // tkbc_register_kite_from_values() body (client TU is not linked here).
        Kite_State state = tkbc_init_kite();
        state.kite_id = 0;
        tkbc_assign_values_to_kitestate_from_source(&state, 100.0f, 100.0f, 0.0f, (Color){255, 0, 0, 255},
                                                    tkbc_uuid_from_number(999), false, false, true, -1, 0, id_a);
        tkbc_dap(&test_env.kite_array, state);
    }
    // Same fresh registration for the never-executing script B (server id 1).
    {
        Kite_State state = tkbc_init_kite();
        state.kite_id = 1;
        tkbc_assign_values_to_kitestate_from_source(&state, 400.0f, 400.0f, 0.0f, (Color){0, 255, 0, 255},
                                                    tkbc_uuid_from_number(998), false, false, true, -1, 0, id_b);
        tkbc_dap(&test_env.kite_array, state);
    }
    cassert_size_t_eq(test_env.kite_array.count, (size_t) 5);
    cassert_set_last_cassert_description(&test, "fresh snapshot kite must be tagged as script kite");
    cassert_bool_eq(test_env.kite_array.elements[3].is_script_kite, true);
    cassert_bool_eq(test_env.kite_array.elements[3].is_active, false);
    cassert_bool_eq(test_env.kite_array.elements[4].is_script_kite, true);
    cassert_bool_eq(test_env.kite_array.elements[4].is_active, false);

    // A starts executing (mirror META), then a tick snapshot activates kite 0.
    cassert_bool_eq(meta_mirror_test_send(id_a, 60, 5, false, true), true);
    Kite_State *snap = tkbc_get_kite_state_by_id(&test_env, 0);
    cassert_ptr_neq(snap, NULL);
    tkbc_assign_values_to_kitestate_from_source(snap, 200.0f, 200.0f, 10.0f, snap->kite->body_color,
                                                snap->kite->texture_id, false, true, true, -1, 0, id_a);
    cassert_bool_eq(snap->is_active, true);
    cassert_bool_eq(snap->is_script_kite, true);

    // Removing the last timeline (META executing=false) -> only client kites.
    cassert_bool_eq(meta_mirror_test_send(id_a, 0, 0, true, false), true);
    cassert_size_t_eq(test_env.script_executions.count, (size_t) 0);
    snap = tkbc_get_kite_state_by_id(&test_env, 0);
    cassert_set_last_cassert_description(&test, "snapshot kite must be hidden after last removal");
    cassert_bool_eq(snap->is_active, false);
    cassert_bool_eq(test_env.kite_array.elements[2].is_active, false);
    cassert_set_last_cassert_description(&test, "never-executed script kite must stay hidden");
    cassert_bool_eq(test_env.kite_array.elements[4].is_active, false);
    cassert_bool_eq(test_env.kite_array.elements[0].is_active, true);
    cassert_bool_eq(test_env.kite_array.elements[1].is_active, true);
    cassert_set_last_cassert_description(&test, "only the local client kite must be controllable after last removal");
    cassert_bool_eq(test_env.kite_array.elements[0].is_kite_input_handler_active, true);
    cassert_bool_eq(test_env.kite_array.elements[1].is_kite_input_handler_active, false);

    // NO SCRIPT path (clear) after re-executing: only client kites again.
    cassert_bool_eq(meta_mirror_test_send(id_a, 60, 5, false, true), true);
    snap = tkbc_get_kite_state_by_id(&test_env, 0);
    tkbc_assign_values_to_kitestate_from_source(snap, 300.0f, 300.0f, 0.0f, snap->kite->body_color,
                                                snap->kite->texture_id, false, true, true, -1, 0, id_a);
    cassert_bool_eq(snap->is_active, true);
    cassert_bool_eq(meta_mirror_test_send(tkbc_uuid_nil(), 0, 0, true, true), true);
    snap = tkbc_get_kite_state_by_id(&test_env, 0);
    cassert_set_last_cassert_description(&test, "snapshot kite must be hidden after NO SCRIPT clear");
    cassert_bool_eq(snap->is_active, false);
    cassert_bool_eq(test_env.kite_array.elements[2].is_active, false);
    cassert_set_last_cassert_description(&test, "never-executed script kite must stay hidden after clear");
    cassert_bool_eq(test_env.kite_array.elements[4].is_active, false);
    cassert_bool_eq(test_env.kite_array.elements[0].is_active, true);
    cassert_bool_eq(test_env.kite_array.elements[1].is_active, true);
    cassert_set_last_cassert_description(&test, "only the local client kite must be controllable after NO SCRIPT");
    cassert_bool_eq(test_env.kite_array.elements[0].is_kite_input_handler_active, true);
    cassert_bool_eq(test_env.kite_array.elements[1].is_kite_input_handler_active, false);

    free(test_env.scripts.elements[0].owned_kite_ids.elements);
    free(test_env.scripts.elements[1].owned_kite_ids.elements);
    free(test_env.scripts.elements);
    free(test_env.script_executions.elements);
    tkbc_destroy_kite_array(&test_env.kite_array);
    tkbc_destroy_kite_array(&test_env.ghost_kites);
    client.kite_id = saved_client_kite_id;
    env = saved_env;
    return test;
}

static bool test_uuid_queue_contains(UUIDs *queue, UUID script_id) {
    for (size_t i = 0; i < queue->count; ++i) {
        if (tkbc_uuid_equals(queue->elements[i], script_id)) {
            return true;
        }
    }
    return false;
}

Test live_editor_finalize_queues_send_when_previously_sent(void) {
    Test test = cassert_init_test("tkbc_live_editor_finalize(queues delete+update when already sent)");
    Env *env = tkbc_init_env();
    UUID script_id = tkbc_create_live_script(env);
    env->live_editor.script_id = script_id;
    Script *script = tkbc_find_script_by_id(env, script_id);
    cassert_ptr_neq(script, NULL);
    // Simulate an earlier (mid-edit) send: the server already knows this
    // id, so finalizing must delete it there before re-sending, or the
    // server would skip the final version (and its orphan kites).
    script->was_send = true;

    tkbc_live_editor_finalize(env);

    script = tkbc_find_script_by_id(env, script_id);
    cassert_bool_eq(script->is_live, false);
    cassert_bool_eq(script->was_send, false);
    cassert_bool_eq(test_uuid_queue_contains(&env->pending_script_deletes, script_id), true);
    cassert_bool_eq(test_uuid_queue_contains(&env->pending_script_updates, script_id), true);

    tkbc_destroy_env(env);
    return test;
}

Test live_editor_finalize_queues_update_without_delete_when_never_sent(void) {
    Test test = cassert_init_test("tkbc_live_editor_finalize(queues only update when never sent)");
    Env *env = tkbc_init_env();
    UUID script_id = tkbc_create_live_script(env);
    env->live_editor.script_id = script_id;

    tkbc_live_editor_finalize(env);

    cassert_size_t_eq(env->pending_script_deletes.count, 0);
    cassert_bool_eq(test_uuid_queue_contains(&env->pending_script_updates, script_id), true);

    tkbc_destroy_env(env);
    return test;
}

Test message_script_skips_live_scripts_on_periodic_send(void) {
    Test test = cassert_init_test("tkbc_message_script(periodic send skips live scripts)");
    Env *env = tkbc_init_env();
    UUID script_id = tkbc_create_live_script(env);
    Script *script = tkbc_find_script_by_id(env, script_id);
    cassert_ptr_neq(script, NULL);
    cassert_bool_eq(script->is_live, true);
    cassert_bool_eq(script->was_send, false);

    Client client = {0};
    client.handshake_passed = true;
    space_init_capacity(&client.send_msg_buffer_space, 4096);
    test_set_global_env(env);

    // Periodic send: a live script must not be registered on the server
    // half-edited, or its final version would be skipped as already known.
    cassert_bool_eq(tkbc_message_script(&client, false), true);
    cassert_size_t_eq(client.send_msg_buffer.count, 0);
    cassert_bool_eq(script->was_send, false);

    // Finalized: the same periodic send now delivers it.
    script->is_live = false;
    cassert_bool_eq(tkbc_message_script(&client, false), true);
    cassert_bool_eq(client.send_msg_buffer.count > 0, true);
    cassert_bool_eq(script->was_send, true);

    test_set_global_env(NULL);
    space_free_space(&client.send_msg_buffer_space);
    tkbc_destroy_env(env);
    return test;
}

void tkbc_test_script_handler(Tests *tests) {
    cassert_dap(tests, init_frame());
    cassert_dap(tests, get_kite_by_id());
    cassert_dap(tests, get_kite_state_by_id());
    cassert_dap(tests, contains_id());
    cassert_dap(tests, deep_copy_frame());
    cassert_dap(tests, deep_copy_frames());
    cassert_dap(tests, remap_frames_kite_ids_overlapping_ranges());
    cassert_dap(tests, deep_copy_script());
    cassert_dap(tests, destroy_frames_internal_data());
    cassert_dap(tests, reset_frames_internal_data());
    cassert_dap(tests, upscale_script_move_absolute());
    cassert_dap(tests, upscale_script_move_add());
    cassert_dap(tests, upscale_script_rotation_add());
    cassert_dap(tests, scrub_to_index_stays_in_script_mode());
    cassert_dap(tests, execute_scrub_slide_steps_one_block());
    cassert_dap(tests, script_update_frames_stays_loaded());
    cassert_dap(tests, toggle_script_execution_clamps_at_end());
    cassert_dap(tests, simulate_script_and_bake_positions_fixes_stale_starts());
    cassert_dap(tests, simulate_script_and_bake_positions_repairs_slice_chain());
    cassert_dap(tests, upscale_script_quit_mixed_block());
    cassert_dap(tests, upscale_script_quit_alone_acts_global());
    cassert_dap(tests, render_frame_duration_guard_finishes_fighting_moves());
    cassert_dap(tests, export_script_to_dot_kite_file_from_mem_writes_original());
    cassert_dap(tests, export_script_maps_kite_ids_to_file_indices());
    cassert_dap(tests, script_kite_ownership_is_not_position_based());
    cassert_dap(tests, fresh_load_clears_previous_kite_positions());
    cassert_dap(tests, load_script_id_recreates_missing_script_kites());
    cassert_dap(tests, live_editor_apply_keeps_running_script_loaded());
    cassert_dap(tests, live_editor_kite_toggle_updates_marked_actions());
    cassert_dap(tests, script_timeline_times_sums_block_durations());
    cassert_dap(tests, script_upscaled_timeline_times_maps_server_index());
    cassert_dap(tests, script_upscaled_timeline_times_caps_block_steps());
    cassert_dap(tests, delete_script_deletes_locally_and_queues_for_server());
    cassert_dap(tests, multiple_script_executions_run_concurrently());
    cassert_dap(tests, delete_executing_script_keeps_other_execution());
    cassert_dap(tests, pending_script_execution_queue_dedupes_and_cancels());
    cassert_dap(tests, script_meta_data_mirrors_multiple_executions());
    cassert_dap(tests, no_script_clear_shows_only_connected_client_kites());
    cassert_dap(tests, nested_frames_duration_and_deep_copy());
    cassert_dap(tests, upscale_script_nested_sequential_chain());
    cassert_dap(tests, message_append_script_writes_nested_frames());
    cassert_dap(tests, live_editor_finalize_queues_send_when_previously_sent());
    cassert_dap(tests, live_editor_finalize_queues_update_without_delete_when_never_sent());
    cassert_dap(tests, message_script_skips_live_scripts_on_periodic_send());
    cassert_dap(tests, live_editor_roundtrip_preserves_nested_bezier_set());
    cassert_dap(tests, render_sequential_chain_advances_segments());
}
