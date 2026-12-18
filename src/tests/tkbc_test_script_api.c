#include "../../external/cassert/cassert.h"

#include "../choreographer/tkbc-script-api.h"
#include "../choreographer/tkbc.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include <math.h>
#include <stdlib.h>

#include "../../external/space/space.h"

/**
 * @brief Sets up an env with a single kite and returns its id list.
 */
static Kite_Ids bezier_test_setup_env(Env **out_env) {
    Env *env = tkbc_init_env();
    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    s0.is_script_kite = true;
    tkbc_dap(&env->kite_array, s0);
    *out_env = env;
    return tkbc_indexs_range(0, 1);
}

Test bezier_quadratic_emits_move_and_rotation(void) {
    Test test = cassert_init_test("tkbc_kite_bezier_quadratic()");
    Env *env = NULL;
    Kite_Ids ids = bezier_test_setup_env(&env);

    Vector2 p1 = {.x = 0, .y = 0};
    Vector2 p2 = {.x = 50, .y = 100};
    Vector2 p3 = {.x = 100, .y = 0};
    tkbc_kite_bezier_quadratic(env, ids, p1, p2, p3, 1.0f, 90.0f, 2.0f);

    // Every segment is its own block holding a MOVE and a ROTATION_ADD that
    // run at the same time.
    cassert_size_t_neq(env->scratch_buf_script.count, (size_t) 0);
    for (size_t i = 0; i < env->scratch_buf_script.count; ++i) {
        Frames *block = &env->scratch_buf_script.elements[i];
        cassert_size_t_eq(block->count, (size_t) 2);
        cassert_int_eq((int) block->elements[0].as.frame.kind, ACTION_KITE_MOVE);
        cassert_int_eq((int) block->elements[1].as.frame.kind, ACTION_KITE_ROTATION_ADD);
    }

    // The last segment ends exactly on the curve end point.
    Frames *last = &env->scratch_buf_script.elements[env->scratch_buf_script.count - 1];
    cassert_float_eq(last->elements[0].as.frame.action.as_move.position.x, p3.x);
    cassert_float_eq(last->elements[0].as.frame.action.as_move.position.y, p3.y);

    // The rotation is split evenly across the segments and sums up to the full
    // requested angle.
    float angle_sum = 0.0f;
    for (size_t i = 0; i < env->scratch_buf_script.count; ++i) {
        angle_sum += env->scratch_buf_script.elements[i].elements[1].as.frame.action.as_rotation_add.angle;
    }
    cassert_bool_eq(fabsf(angle_sum - 90.0f) < 0.01f, true);

    free(ids.elements);
    tkbc_destroy_env(env);
    return test;
}

Test bezier_cubic_emits_move_and_rotation(void) {
    Test test = cassert_init_test("tkbc_kite_bezier_cubic()");
    Env *env = NULL;
    Kite_Ids ids = bezier_test_setup_env(&env);

    Vector2 p1 = {.x = 0, .y = 0};
    Vector2 p2 = {.x = 0, .y = 100};
    Vector2 p3 = {.x = 100, .y = 100};
    Vector2 p4 = {.x = 100, .y = 0};
    tkbc_kite_bezier_cubic(env, ids, p1, p2, p3, p4, 1.0f, -45.0f, 1.0f);

    cassert_size_t_neq(env->scratch_buf_script.count, (size_t) 0);
    for (size_t i = 0; i < env->scratch_buf_script.count; ++i) {
        Frames *block = &env->scratch_buf_script.elements[i];
        cassert_size_t_eq(block->count, (size_t) 2);
        cassert_int_eq((int) block->elements[0].as.frame.kind, ACTION_KITE_MOVE);
        cassert_int_eq((int) block->elements[1].as.frame.kind, ACTION_KITE_ROTATION_ADD);
    }

    Frames *last = &env->scratch_buf_script.elements[env->scratch_buf_script.count - 1];
    cassert_float_eq(last->elements[0].as.frame.action.as_move.position.x, p4.x);
    cassert_float_eq(last->elements[0].as.frame.action.as_move.position.y, p4.y);

    float angle_sum = 0.0f;
    for (size_t i = 0; i < env->scratch_buf_script.count; ++i) {
        angle_sum += env->scratch_buf_script.elements[i].elements[1].as.frame.action.as_rotation_add.angle;
    }
    cassert_bool_eq(fabsf(angle_sum - (-45.0f)) < 0.01f, true);

    free(ids.elements);
    tkbc_destroy_env(env);
    return test;
}

Test bezier_without_rotation_only_moves(void) {
    Test test = cassert_init_test("tkbc_kite_bezier_quadratic(no rotation)");
    Env *env = NULL;
    Kite_Ids ids = bezier_test_setup_env(&env);

    Vector2 p1 = {.x = 0, .y = 0};
    Vector2 p2 = {.x = 50, .y = 100};
    Vector2 p3 = {.x = 100, .y = 0};
    tkbc_kite_bezier_quadratic(env, ids, p1, p2, p3, 1.0f, 0.0f, 0.0f);

    cassert_size_t_neq(env->scratch_buf_script.count, (size_t) 0);
    for (size_t i = 0; i < env->scratch_buf_script.count; ++i) {
        Frames *block = &env->scratch_buf_script.elements[i];
        cassert_size_t_eq(block->count, (size_t) 1);
        cassert_int_eq((int) block->elements[0].as.frame.kind, ACTION_KITE_MOVE);
    }

    free(ids.elements);
    tkbc_destroy_env(env);
    return test;
}

Test bezier_quadratic_add_emits_relative_move(void) {
    Test test = cassert_init_test("tkbc_kite_bezier_quadratic_add()");
    Env *env = NULL;
    Kite_Ids ids = bezier_test_setup_env(&env);

    Vector2 p2 = {.x = 50, .y = 100};
    Vector2 p3 = {.x = 100, .y = 0};
    tkbc_kite_bezier_quadratic_add(env, ids, p2, p3, 1.0f, 90.0f, 2.0f);

    // Every segment is its own block holding a relative move and a rotation
    // that run at the same time.
    cassert_size_t_neq(env->scratch_buf_script.count, (size_t) 0);
    Vector2 displacement = {.x = 0, .y = 0};
    float angle_sum = 0.0f;
    for (size_t i = 0; i < env->scratch_buf_script.count; ++i) {
        Frames *block = &env->scratch_buf_script.elements[i];
        cassert_size_t_eq(block->count, (size_t) 2);
        cassert_int_eq((int) block->elements[0].as.frame.kind, ACTION_KITE_MOVE_ADD);
        cassert_int_eq((int) block->elements[1].as.frame.kind, ACTION_KITE_ROTATION_ADD);

        displacement.x += block->elements[0].as.frame.action.as_move_add.position.x;
        displacement.y += block->elements[0].as.frame.action.as_move_add.position.y;
        angle_sum += block->elements[1].as.frame.action.as_rotation_add.angle;
    }

    // The relative start point is the origin, so the segment deltas sum up to
    // the relative end point of the curve.
    cassert_float_eq(displacement.x, p3.x);
    cassert_float_eq(displacement.y, p3.y);
    cassert_bool_eq(fabsf(angle_sum - 90.0f) < 0.01f, true);

    free(ids.elements);
    tkbc_destroy_env(env);
    return test;
}

Test bezier_cubic_add_emits_relative_move(void) {
    Test test = cassert_init_test("tkbc_kite_bezier_cubic_add()");
    Env *env = NULL;
    Kite_Ids ids = bezier_test_setup_env(&env);

    Vector2 p2 = {.x = 0, .y = 100};
    Vector2 p3 = {.x = 100, .y = 100};
    Vector2 p4 = {.x = 100, .y = 0};
    tkbc_kite_bezier_cubic_add(env, ids, p2, p3, p4, 1.0f, -45.0f, 1.0f);

    cassert_size_t_neq(env->scratch_buf_script.count, (size_t) 0);
    Vector2 displacement = {.x = 0, .y = 0};
    float angle_sum = 0.0f;
    for (size_t i = 0; i < env->scratch_buf_script.count; ++i) {
        Frames *block = &env->scratch_buf_script.elements[i];
        cassert_size_t_eq(block->count, (size_t) 2);
        cassert_int_eq((int) block->elements[0].as.frame.kind, ACTION_KITE_MOVE_ADD);
        cassert_int_eq((int) block->elements[1].as.frame.kind, ACTION_KITE_ROTATION_ADD);

        displacement.x += block->elements[0].as.frame.action.as_move_add.position.x;
        displacement.y += block->elements[0].as.frame.action.as_move_add.position.y;
        angle_sum += block->elements[1].as.frame.action.as_rotation_add.angle;
    }

    // The relative start point is the origin, so the segment deltas sum up to
    // the relative end point of the curve.
    cassert_float_eq(displacement.x, p4.x);
    cassert_float_eq(displacement.y, p4.y);
    cassert_bool_eq(fabsf(angle_sum - (-45.0f)) < 0.01f, true);

    free(ids.elements);
    tkbc_destroy_env(env);
    return test;
}

Test nested_set_builds_parallel_tree(void) {
    Test test = cassert_init_test("SET(nested SET builds tree)");
    Env *env = NULL;
    Kite_Ids ids = bezier_test_setup_env(&env);

    size_t before = env->scratch_buf_script.count;
    SET(SET(KITE_TIP_ROTATION(ids, 180, RIGHT_TIP, 2)),
        SET(KITE_ROTATION(ids, 90, 1), KITE_MOVE(ids, 100, 50, 3)), KITE_MOVE_ADD(ids, 10, 10, 1), KITE_WAIT(0.5f));

    // Exactly one new top-level block, holding the nested groups as elements.
    cassert_size_t_eq(env->scratch_buf_script.count, before + 1);
    cassert_size_t_eq(env->frames_collect_depth, (size_t) 0);
    Frames *block = &env->scratch_buf_script.elements[env->scratch_buf_script.count - 1];
    cassert_int_eq((int) block->mode, FRAMES_PARALLEL);
    cassert_size_t_eq(block->count, (size_t) 4);
    cassert_int_eq((int) block->elements[0].kind, FRAME_NODE_FRAMES);
    cassert_size_t_eq(block->elements[0].as.frames->count, (size_t) 1);
    cassert_int_eq((int) block->elements[0].as.frames->elements[0].as.frame.kind, ACTION_KITE_TIP_ROTATION);
    cassert_int_eq((int) block->elements[1].kind, FRAME_NODE_FRAMES);
    cassert_size_t_eq(block->elements[1].as.frames->count, (size_t) 2);
    cassert_int_eq((int) block->elements[1].as.frames->elements[0].as.frame.kind, ACTION_KITE_ROTATION);
    cassert_int_eq((int) block->elements[1].as.frames->elements[1].as.frame.kind, ACTION_KITE_MOVE);
    cassert_int_eq((int) block->elements[2].kind, FRAME_NODE_FRAME);
    cassert_int_eq((int) block->elements[2].as.frame.kind, ACTION_KITE_MOVE_ADD);
    cassert_int_eq((int) block->elements[3].as.frame.kind, ACTION_KITE_WAIT);
    // Parallel duration is the longest leaf below the whole tree.
    cassert_float_eq(tkbc_original_duration_across_frames_collection(block), 3.0f);

    free(ids.elements);
    tkbc_destroy_env(env);
    return test;
}

Test two_bezier_curves_in_one_set(void) {
    Test test = cassert_init_test("SET(two beziers in one SET)");
    Env *env = NULL;
    Kite_Ids ids = bezier_test_setup_env(&env);

    Vector2 p1 = {.x = 0, .y = 0};
    Vector2 p2 = {.x = 50, .y = 100};
    Vector2 p3 = {.x = 100, .y = 0};

    size_t before = env->scratch_buf_script.count;
    SET(KITE_SET_BEZIER_QUADRATIC(ids, p1, p2, p3, 1.0f, 0.0f, 0.0f), KITE_SET_BEZIER_QUADRATIC_ADD(ids, p2, p3, 1.0f, 0.0f, 0.0f));

    // Both curves live in a single block as sequential chains running in
    // parallel with each other, so the block lasts as long as one curve.
    cassert_size_t_eq(env->scratch_buf_script.count, before + 1);
    cassert_size_t_eq(env->frames_collect_depth, (size_t) 0);
    cassert_size_t_eq(env->frames_capture_count, (size_t) 0);
    Frames *block = &env->scratch_buf_script.elements[env->scratch_buf_script.count - 1];
    cassert_size_t_eq(block->count, (size_t) 2);
    cassert_int_eq((int) block->elements[0].kind, FRAME_NODE_FRAMES);
    cassert_int_eq((int) block->elements[1].kind, FRAME_NODE_FRAMES);
    Frames *chain_a = block->elements[0].as.frames;
    Frames *chain_b = block->elements[1].as.frames;
    cassert_int_eq((int) chain_a->mode, FRAMES_SEQUENTIAL);
    cassert_int_eq((int) chain_b->mode, FRAMES_SEQUENTIAL);
    cassert_size_t_neq(chain_a->count, (size_t) 0);
    cassert_size_t_neq(chain_b->count, (size_t) 0);
    cassert_int_eq((int) chain_a->elements[0].as.frames->elements[0].as.frame.kind, ACTION_KITE_MOVE);
    cassert_int_eq((int) chain_b->elements[0].as.frames->elements[0].as.frame.kind, ACTION_KITE_MOVE_ADD);
    cassert_float_eq(tkbc_original_duration_across_frames_collection(block), 1.0f);

    free(ids.elements);
    tkbc_destroy_env(env);
    return test;
}

Test team_functions_in_one_set(void) {
    Test test = cassert_init_test("SET(team functions in one SET)");
    Env *env = NULL;
    Kite_Ids ids = bezier_test_setup_env(&env);

    // Statement form keeps the classic behaviour: the figure's segments are
    // registered as consecutive blocks and the call reports success.
    size_t before = env->scratch_buf_script.count;
    Vector2 pos = {.x = 0, .y = 0};
    Vector2 off = {.x = 10, .y = 0};
    bool ok = tkbc_script_team_line(env, ids, pos, off, 5.0f, 1.0f) != NULL;
    cassert_bool_eq(ok, true);
    cassert_size_t_neq(env->scratch_buf_script.count, before);
    cassert_size_t_eq(env->frames_capture_count, (size_t) 0);

    // Inside SET the very same calls (and the TEAM_* macro spellings) return
    // sequential chains that run in parallel with their siblings.
    before = env->scratch_buf_script.count;
    SET(tkbc_script_team_box_left(env, ids, 300, 1, 1), tkbc_script_team_diamond_left(env, ids, 300, 1, 1),
        TEAM_LINE(ids, pos, off, 5.0f, 1.0f), KITE_WAIT(2));

    cassert_size_t_eq(env->scratch_buf_script.count, before + 1);
    cassert_size_t_eq(env->frames_collect_depth, (size_t) 0);
    cassert_size_t_eq(env->frames_capture_count, (size_t) 0);
    Frames *block = &env->scratch_buf_script.elements[env->scratch_buf_script.count - 1];
    cassert_size_t_eq(block->count, (size_t) 4);
    cassert_int_eq((int) block->elements[0].kind, FRAME_NODE_FRAMES);
    cassert_int_eq((int) block->elements[0].as.frames->mode, FRAMES_SEQUENTIAL);
    cassert_size_t_neq(block->elements[0].as.frames->count, (size_t) 0);
    cassert_int_eq((int) block->elements[1].kind, FRAME_NODE_FRAMES);
    cassert_int_eq((int) block->elements[1].as.frames->mode, FRAMES_SEQUENTIAL);
    cassert_size_t_neq(block->elements[1].as.frames->count, (size_t) 0);
    cassert_int_eq((int) block->elements[2].kind, FRAME_NODE_FRAMES);
    cassert_int_eq((int) block->elements[2].as.frames->mode, FRAMES_SEQUENTIAL);
    cassert_int_eq((int) block->elements[3].as.frame.kind, ACTION_KITE_WAIT);
    // The 2s WAIT gates the block; the team chains run inside it in parallel.
    cassert_bool_eq(tkbc_original_duration_across_frames_collection(block) >= 2.0f, true);

    free(ids.elements);
    tkbc_destroy_env(env);
    return test;
}

/**
 * @brief Run all script api unit tests.
 *
 * @param tests Pointer to the Tests struct to register results in.
 */
void tkbc_test_script_api(Tests *tests) {
    cassert_dap(tests, bezier_quadratic_emits_move_and_rotation());
    cassert_dap(tests, bezier_cubic_emits_move_and_rotation());
    cassert_dap(tests, bezier_without_rotation_only_moves());
    cassert_dap(tests, bezier_quadratic_add_emits_relative_move());
    cassert_dap(tests, bezier_cubic_add_emits_relative_move());
    cassert_dap(tests, nested_set_builds_parallel_tree());
    cassert_dap(tests, two_bezier_curves_in_one_set());
    cassert_dap(tests, team_functions_in_one_set());
}
