#include "../../external/cassert/cassert.h"

#include "../choreographer/tkbc-parser.h"
#include "../choreographer/tkbc-script-api.h"
#include "../choreographer/tkbc-script-converter.h"
#include "../choreographer/tkbc.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../../external/space/space.h"

/**
 * @brief Sets up an env with two kites and returns their id list.
 */
static Kite_Ids parser_test_setup_env(Env **out_env) {
    Env *env = tkbc_init_env();

    Kite_State s0 = tkbc_init_kite();
    s0.kite_id = 0;
    s0.is_active = true;
    s0.is_script_kite = true;
    tkbc_dap(&env->kite_array, s0);

    Kite_State s1 = tkbc_init_kite();
    s1.kite_id = 1;
    s1.is_active = true;
    s1.is_script_kite = true;
    tkbc_dap(&env->kite_array, s1);

    *out_env = env;
    return tkbc_indexs_range_space(space_get_tspace(), 0, 2);
}

/**
 * @brief Parses the given bezier source with the parser helper and frees the
 * helper local scratch state again.
 *
 * @param env The global state of the application.
 * @param script_kis The already generated script kite ids.
 * @param source The mutable source string that is parsed.
 * @param cubic True for a cubic curve, false for a quadratic curve.
 * @param add True for the additive variant.
 * @param collector The parallel collector to append the curve chain to, NULL at top level.
 * @return True if the parsing and frame construction has worked, otherwise
 * false.
 */
static bool parser_test_parse_bezier(Env *env, Kite_Ids *script_kis, char *source, bool cubic, bool add,
                                     Frames *collector) {
    Kite_Id_Remap remap = {0};
    Kite_Ids destination_kis = {0};
    Content tmp_buffer = {0};
    // The lexer takes ownership of the content and frees it in lexer_del.
    char *content = strdup(source);
    if (!content) {
        return false;
    }
    Lexer *l = lexer_new("bezier-test", content, strlen(content), 0);
    bool ok = tkbc_parse_bezier_curve(env, l, cubic, add, &destination_kis, script_kis, &remap, collector, &tmp_buffer);
    lexer_del(l);
    // The parser allocations (destination_kis, tmp_buffer and remap) are owned
    // by the temporary space and are released by space_free_tspace() in the
    // tests.
    return ok;
}

Test parse_bezier_quadratic_curve(void) {
    Test test = cassert_init_test("tkbc_parse_bezier_curve(quadratic)");
    Env *env = NULL;
    Kite_Ids script_kis = parser_test_setup_env(&env);

    char source[] = "(0 1) 0 0 50 100 100 0 1 90 2";
    bool ok = parser_test_parse_bezier(env, &script_kis, source, false, false, NULL);
    cassert_bool_eq(ok, true);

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
    cassert_float_eq(last->elements[0].as.frame.action.as_move.position.x, 100.0f);
    cassert_float_eq(last->elements[0].as.frame.action.as_move.position.y, 0.0f);

    space_free_tspace();
    tkbc_destroy_env(env);
    return test;
}

Test parse_bezier_cubic_curve(void) {
    Test test = cassert_init_test("tkbc_parse_bezier_curve(cubic)");
    Env *env = NULL;
    Kite_Ids script_kis = parser_test_setup_env(&env);

    char source[] = "(0 1) 0 0 0 100 100 100 100 0 1 -45 1";
    bool ok = parser_test_parse_bezier(env, &script_kis, source, true, false, NULL);
    cassert_bool_eq(ok, true);

    cassert_size_t_neq(env->scratch_buf_script.count, (size_t) 0);
    for (size_t i = 0; i < env->scratch_buf_script.count; ++i) {
        Frames *block = &env->scratch_buf_script.elements[i];
        cassert_size_t_eq(block->count, (size_t) 2);
        cassert_int_eq((int) block->elements[0].as.frame.kind, ACTION_KITE_MOVE);
        cassert_int_eq((int) block->elements[1].as.frame.kind, ACTION_KITE_ROTATION_ADD);
    }

    Frames *last = &env->scratch_buf_script.elements[env->scratch_buf_script.count - 1];
    cassert_float_eq(last->elements[0].as.frame.action.as_move.position.x, 100.0f);
    cassert_float_eq(last->elements[0].as.frame.action.as_move.position.y, 0.0f);

    space_free_tspace();
    tkbc_destroy_env(env);
    return test;
}

Test parse_bezier_quadratic_curve_add(void) {
    Test test = cassert_init_test("tkbc_parse_bezier_curve(quadratic_add)");
    Env *env = NULL;
    Kite_Ids script_kis = parser_test_setup_env(&env);

    char source[] = "(0 1) 50 100 100 0 1 90 2";
    bool ok = parser_test_parse_bezier(env, &script_kis, source, false, true, NULL);
    cassert_bool_eq(ok, true);

    // The relative start point is the origin, so the segment deltas sum up to
    // the relative end point of the curve.
    cassert_size_t_neq(env->scratch_buf_script.count, (size_t) 0);
    Vector2 displacement = {.x = 0, .y = 0};
    for (size_t i = 0; i < env->scratch_buf_script.count; ++i) {
        Frames *block = &env->scratch_buf_script.elements[i];
        cassert_size_t_eq(block->count, (size_t) 2);
        cassert_int_eq((int) block->elements[0].as.frame.kind, ACTION_KITE_MOVE_ADD);
        cassert_int_eq((int) block->elements[1].as.frame.kind, ACTION_KITE_ROTATION_ADD);

        displacement.x += block->elements[0].as.frame.action.as_move_add.position.x;
        displacement.y += block->elements[0].as.frame.action.as_move_add.position.y;
    }
    cassert_float_eq(displacement.x, 100.0f);
    cassert_float_eq(displacement.y, 0.0f);

    space_free_tspace();
    tkbc_destroy_env(env);
    return test;
}

Test parse_bezier_cubic_curve_add(void) {
    Test test = cassert_init_test("tkbc_parse_bezier_curve(cubic_add)");
    Env *env = NULL;
    Kite_Ids script_kis = parser_test_setup_env(&env);

    char source[] = "(0 1) 0 100 100 100 100 0 1 -45 1";
    bool ok = parser_test_parse_bezier(env, &script_kis, source, true, true, NULL);
    cassert_bool_eq(ok, true);

    cassert_size_t_neq(env->scratch_buf_script.count, (size_t) 0);
    Vector2 displacement = {.x = 0, .y = 0};
    for (size_t i = 0; i < env->scratch_buf_script.count; ++i) {
        Frames *block = &env->scratch_buf_script.elements[i];
        cassert_size_t_eq(block->count, (size_t) 2);
        cassert_int_eq((int) block->elements[0].as.frame.kind, ACTION_KITE_MOVE_ADD);
        cassert_int_eq((int) block->elements[1].as.frame.kind, ACTION_KITE_ROTATION_ADD);

        displacement.x += block->elements[0].as.frame.action.as_move_add.position.x;
        displacement.y += block->elements[0].as.frame.action.as_move_add.position.y;
    }
    cassert_float_eq(displacement.x, 100.0f);
    cassert_float_eq(displacement.y, 0.0f);

    space_free_tspace();
    tkbc_destroy_env(env);
    return test;
}

Test parse_bezier_curve_inside_brace_builds_chain(void) {
    Test test = cassert_init_test("tkbc_parse_bezier_curve(brace builds chain)");
    Env *env = NULL;
    Kite_Ids script_kis = parser_test_setup_env(&env);

    Frames *collector = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_PARALLEL);
    cassert_ptr_neq(collector, NULL);

    char source[] = "(0 1) 0 0 50 100 100 0 1 90 2";
    bool ok = parser_test_parse_bezier(env, &script_kis, source, false, false, collector);
    cassert_bool_eq(ok, true);

    // Nothing was registered as a top-level block: the curve is one
    // sequential chain inside the collector, its segments in order.
    cassert_size_t_eq(env->scratch_buf_script.count, (size_t) 0);
    cassert_size_t_eq(collector->count, (size_t) 1);
    cassert_int_eq((int) collector->elements[0].kind, FRAME_NODE_FRAMES);
    Frames *chain = collector->elements[0].as.frames;
    cassert_ptr_neq(chain, NULL);
    cassert_int_eq((int) chain->mode, FRAMES_SEQUENTIAL);
    cassert_size_t_neq(chain->count, (size_t) 0);
    Frames *first_segment = chain->elements[0].as.frames;
    cassert_size_t_eq(first_segment->count, (size_t) 2);
    cassert_int_eq((int) first_segment->elements[0].as.frame.kind, ACTION_KITE_MOVE);
    cassert_int_eq((int) first_segment->elements[1].as.frame.kind, ACTION_KITE_ROTATION_ADD);

    space_free_tspace();
    tkbc_destroy_env(env);
    return test;
}

Test parse_nested_braces_and_sequential_groups(void) {
    Test test = cassert_init_test("tkbc_script_parser(nested braces + [ ] chain)");
    const char *path = "build/parser_nested_test.kite";
    const char *content = "KITES 1\n"
                          "BEGIN\n"
                          "{\n"
                          "  {\n"
                          "    MOVE (0) 100 0 1\n"
                          "  }\n"
                          "  [\n"
                          "    MOVE_ADD (0) 10 0 0.5\n"
                          "    {\n"
                          "      MOVE_ADD (0) 10 0 0.5\n"
                          "      MOVE_ADD (0) 0 10 0.5\n"
                          "    }\n"
                          "  ]\n"
                          "  WAIT 2\n"
                          "  EXTERN TEAM_LINE KITES 0 0 5 0 10 1\n"
                          "}\n"
                          "END\n";
    cassert_int_eq(tkbc_write_file(path, content, strlen(content)), 0);

    Env *env = NULL;
    parser_test_setup_env(&env);
    env->script_file_name = strdup(path);
    tkbc_script_parser(env);

    cassert_size_t_eq(env->scripts.count, (size_t) 1);
    Script *script = &env->scripts.elements[0];
    // Block 0 is the zero WAIT every script starts with.
    cassert_size_t_eq(script->count, (size_t) 2);
    Frames *block = &script->elements[1];
    cassert_size_t_eq(block->count, (size_t) 4);
    cassert_int_eq((int) block->elements[0].kind, FRAME_NODE_FRAMES);
    cassert_int_eq((int) block->elements[0].as.frames->mode, FRAMES_PARALLEL);
    cassert_int_eq((int) block->elements[1].kind, FRAME_NODE_FRAMES);
    Frames *chain = block->elements[1].as.frames;
    cassert_int_eq((int) chain->mode, FRAMES_SEQUENTIAL);
    cassert_size_t_eq(chain->count, (size_t) 2);
    cassert_size_t_eq(chain->elements[0].as.frames->count, (size_t) 1);
    cassert_size_t_eq(chain->elements[1].as.frames->count, (size_t) 2);
    cassert_int_eq((int) block->elements[2].as.frame.kind, ACTION_KITE_WAIT);
    // The team figure inside the braces became a sequential chain element.
    cassert_int_eq((int) block->elements[3].kind, FRAME_NODE_FRAMES);
    cassert_int_eq((int) block->elements[3].as.frames->mode, FRAMES_SEQUENTIAL);
    cassert_size_t_neq(block->elements[3].as.frames->count, (size_t) 0);
    cassert_float_eq(tkbc_original_duration_across_frames_collection(block), 2.0f);

    // Exporting and reparsing the exported file reproduces the same tree.
    const char *export_path = "build/parser_nested_export.kite";
    cassert_int_eq(tkbc_export_script_to_dot_kite_file_from_mem(space_get_tspace(), script, export_path), 0);
    space_reset_tspace();
    tkbc_destroy_env(env);

    Env *env2 = NULL;
    parser_test_setup_env(&env2);
    env2->script_file_name = strdup(export_path);
    tkbc_script_parser(env2);
    cassert_size_t_eq(env2->scripts.count, (size_t) 1);
    // The exported WAIT 0 block becomes an extra leading block on reparse.
    Frames *block2 = &env2->scripts.elements[0].elements[env2->scripts.elements[0].count - 1];
    cassert_size_t_eq(block2->count, (size_t) 4);
    cassert_int_eq((int) block2->elements[1].as.frames->mode, FRAMES_SEQUENTIAL);
    cassert_size_t_eq(block2->elements[1].as.frames->count, (size_t) 2);
    cassert_size_t_eq(block2->elements[1].as.frames->elements[1].as.frames->count, (size_t) 2);
    cassert_int_eq((int) block2->elements[3].as.frames->mode, FRAMES_SEQUENTIAL);
    cassert_float_eq(tkbc_original_duration_across_frames_collection(block2), 2.0f);

    tkbc_destroy_env(env2);
    return test;
}

/**
 * @brief Run all parser unit tests.
 *
 * @param tests Pointer to the Tests struct to register results in.
 */
void tkbc_test_parser(Tests *tests) {
    cassert_dap(tests, parse_bezier_quadratic_curve());
    cassert_dap(tests, parse_bezier_cubic_curve());
    cassert_dap(tests, parse_bezier_quadratic_curve_add());
    cassert_dap(tests, parse_bezier_cubic_curve_add());
    cassert_dap(tests, parse_bezier_curve_inside_brace_builds_chain());
    cassert_dap(tests, parse_nested_braces_and_sequential_groups());
}
