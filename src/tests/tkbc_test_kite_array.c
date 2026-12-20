#include "../../external/cassert/cassert.h"

#include "../choreographer/tkbc.h"
#include "../choreographer/tkbc-script-handler.h"
#include "../global/tkbc-types.h"
#include "../network/tkbc-network-common.h"

#include "../../external/space/space.h"

#include <stdlib.h>
#include <string.h>

extern Env *env;

/**
 * @brief Fills the given kite array with one kite per given is_script_kite
 * flag. The kite_ids start at 1 and increase by one per added kite, therefore
 * the flag at index i belongs to the kite_id i + 1.
 *
 * @param kite_array The kite array that should be filled.
 * @param is_script_kites The flags that describe the added kites.
 * @param amount The amount of flags and therefore of added kites.
 */
static void kite_array_setup(Kite_States *kite_array, const bool *is_script_kites, size_t amount) {
    for (size_t i = 0; i < amount; ++i) {
        Kite_State state = tkbc_init_kite();
        state.kite_id = i + 1;
        state.is_script_kite = is_script_kites[i];
        tkbc_dap(kite_array, state);
    }
}

/**
 * @brief Checks that the kite array holds exactly the expected kite_ids in
 * exactly that order. This is a plain helper instead of a cassert macro,
 * because the cassert macros register into the local test variable and are
 * therefore not usable from within a helper function.
 *
 * @param kite_array The kite array that should be inspected.
 * @param expected_ids The kite_ids that the array should hold in that order.
 * @param amount The amount of expected kite_ids.
 * @return True if the array matches the expectation, otherwise false.
 */
static bool kite_array_holds_ids(Kite_States kite_array, const size_t *expected_ids, size_t amount) {
    if (kite_array.count != amount) {
        return false;
    }
    for (size_t i = 0; i < amount; ++i) {
        if (kite_array.elements[i].kite_id != expected_ids[i]) {
            return false;
        }
        if (kite_array.elements[i].kite == NULL) {
            return false;
        }
    }
    return true;
}

Test remove_non_script_kites_except_removes_all_plain_kites(void) {
    Test test = cassert_init_test("tkbc_remove_non_script_kites_except(all plain kites)");

    Kite_States kite_array = {0};
    bool is_script_kites[] = {false, false, false, false};
    kite_array_setup(&kite_array, is_script_kites, 4);

    // The given kite_id is not part of the array, therefore everything is
    // unwanted. Removing while iterating used to shift the not yet inspected
    // kites one slot to the front and left roughly half of them behind.
    tkbc_remove_non_script_kites_except(&kite_array, 99);
    cassert_size_t_eq(kite_array.count, (size_t) 0);

    tkbc_destroy_kite_array(&kite_array);
    return test;
}

Test remove_non_script_kites_except_removes_two_plain_kites(void) {
    Test test = cassert_init_test("tkbc_remove_non_script_kites_except(two plain kites)");

    Kite_States kite_array = {0};
    bool is_script_kites[] = {false, false};
    kite_array_setup(&kite_array, is_script_kites, 2);

    tkbc_remove_non_script_kites_except(&kite_array, 99);
    cassert_size_t_eq(kite_array.count, (size_t) 0);

    tkbc_destroy_kite_array(&kite_array);
    return test;
}

Test remove_non_script_kites_except_keeps_script_kites_and_given_id(void) {
    Test test = cassert_init_test("tkbc_remove_non_script_kites_except(script kites and given id)");

    Kite_States kite_array = {0};
    // kite_id 2 is a script kite, kite_id 1 is the given one to keep.
    bool is_script_kites[] = {false, true, false, false, false};
    kite_array_setup(&kite_array, is_script_kites, 5);

    tkbc_remove_non_script_kites_except(&kite_array, 1);

    size_t expected_ids[] = {1, 2};
    cassert_bool_eq(kite_array_holds_ids(kite_array, expected_ids, 2), true);

    tkbc_destroy_kite_array(&kite_array);
    return test;
}

Test remove_non_script_kites_except_keeps_trailing_script_kite(void) {
    Test test = cassert_init_test("tkbc_remove_non_script_kites_except(trailing script kite)");

    Kite_States kite_array = {0};
    // The script kite sits at the very end of the array.
    bool is_script_kites[] = {false, false, false, true};
    kite_array_setup(&kite_array, is_script_kites, 4);

    tkbc_remove_non_script_kites_except(&kite_array, 99);

    size_t expected_ids[] = {4};
    cassert_bool_eq(kite_array_holds_ids(kite_array, expected_ids, 1), true);

    tkbc_destroy_kite_array(&kite_array);
    return test;
}

Test remove_non_script_kites_except_keeps_trailing_given_id(void) {
    Test test = cassert_init_test("tkbc_remove_non_script_kites_except(trailing given id)");

    Kite_States kite_array = {0};
    // No script kite at all, so only the given kite_id may survive.
    bool is_script_kites[] = {false, false, false};
    kite_array_setup(&kite_array, is_script_kites, 3);

    tkbc_remove_non_script_kites_except(&kite_array, 3);

    size_t expected_ids[] = {3};
    cassert_bool_eq(kite_array_holds_ids(kite_array, expected_ids, 1), true);

    tkbc_destroy_kite_array(&kite_array);
    return test;
}

Test remove_non_script_kites_except_keeps_all_script_kites(void) {
    Test test = cassert_init_test("tkbc_remove_non_script_kites_except(all script kites)");

    Kite_States kite_array = {0};
    bool is_script_kites[] = {true, true, true};
    kite_array_setup(&kite_array, is_script_kites, 3);

    tkbc_remove_non_script_kites_except(&kite_array, 99);

    size_t expected_ids[] = {1, 2, 3};
    cassert_bool_eq(kite_array_holds_ids(kite_array, expected_ids, 3), true);

    tkbc_destroy_kite_array(&kite_array);
    return test;
}

Test remove_non_script_kites_except_handles_empty_and_null_array(void) {
    Test test = cassert_init_test("tkbc_remove_non_script_kites_except(empty and null)");

    Kite_States kite_array = {0};
    tkbc_remove_non_script_kites_except(&kite_array, 1);
    cassert_size_t_eq(kite_array.count, (size_t) 0);

    // Must not crash.
    tkbc_remove_non_script_kites_except(NULL, 1);

    return test;
}

/**
 * @brief Creates a locally controlled kite that can be mirrored by ghosts.
 *
 * @param kite_id The kite id that the target should get.
 * @return The initialized target kite state.
 */
static Kite_State ghost_test_target(size_t kite_id) {
    Kite_State target = tkbc_init_kite();
    target.kite_id = kite_id;
    target.is_active = true;
    target.is_kite_input_handler_active = true;
    target.is_script_kite = true;
    target.kite->center.x = 111.0f;
    target.kite->center.y = 222.0f;
    target.kite->angle = 10.0f;
    target.kite->body_color = (Color){10, 20, 30, 255};
    target.kite->top_color = (Color){40, 50, 60, 255};
    tkbc_set_kite_texture_id(target.kite, tkbc_uuid_from_number(kite_id));
    tkbc_kite_update_internal(target.kite);
    return target;
}

/**
 * @brief Searches the ghost array for the ghost of the given remote source.
 *
 * @param env The global state of the application.
 * @param source_kite_id The remote client kite id.
 * @return The matching ghost or NULL if there is none.
 */
static Kite_State *ghost_test_find_by_source(Env *env, int64_t source_kite_id) {
    for (size_t i = 0; i < env->ghost_kites.count; ++i) {
        if (env->ghost_kites.elements[i].ghost_source_kite_id == source_kite_id) {
            return &env->ghost_kites.elements[i];
        }
    }
    return NULL;
}

/**
 * @brief Frees the target kite and all ghosts of a ghost test.
 *
 * @param env The global state of the application.
 * @param target The target kite state.
 */
static void ghost_test_teardown(Env *env, Kite_State *target) {
    tkbc_destroy_kite_array(&env->ghost_kites);
    free(target->kite);
    target->kite = NULL;
}

Test ghost_upsert_copies_appearance_and_remote_transform(void) {
    Test test = cassert_init_test("tkbc_upsert_ghost_kite(copies appearance and remote transform)");

    Env test_env = {0};
    Kite_State target = ghost_test_target(5);

    Kite_State *ghost = tkbc_update_or_create_ghost_kite(&test_env, &target, 7, 300.0f, 400.0f, 30.0f);

    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);
    cassert_bool_eq(ghost != NULL, true);
    if (ghost != NULL) {
        cassert_bool_eq(ghost->is_ghost, true);
        cassert_bool_eq(ghost->is_active, true);
        cassert_size_t_eq(ghost->ghost_target_kite_id, (size_t) 5);
        cassert_int64_t_eq(ghost->ghost_source_kite_id, (int64_t) 7);

        // The remote client is authoritative for position and angle.
        cassert_float_eq(ghost->kite->center.x, 300.0f);
        cassert_float_eq(ghost->kite->center.y, 400.0f);
        cassert_float_eq(ghost->kite->angle, 30.0f);

        // The ghost keeps the appearance of the original kite.
        cassert_bool_eq(tkbc_uuid_equals(ghost->kite->texture_id, target.kite->texture_id), true);
        cassert_struct_eq(ghost->kite->body_color, target.kite->body_color);
        cassert_struct_eq(ghost->kite->top_color, target.kite->top_color);
        cassert_float_eq(ghost->kite->width, target.kite->width);
        cassert_float_eq(ghost->kite->height, target.kite->height);

        // The original kite must not be modified by the ghost.
        cassert_float_eq(target.kite->center.x, 111.0f);
        cassert_float_eq(target.kite->center.y, 222.0f);
        cassert_float_eq(target.kite->angle, 10.0f);

        // The ghost is stored apart from the real kite array.
        cassert_size_t_eq(test_env.kite_array.count, (size_t) 0);
    }

    ghost_test_teardown(&test_env, &target);
    return test;
}

Test ghost_upsert_keeps_one_ghost_per_source(void) {
    Test test = cassert_init_test("tkbc_upsert_ghost_kite(one ghost per source)");

    Env test_env = {0};
    Kite_State target = ghost_test_target(3);

    tkbc_update_or_create_ghost_kite(&test_env, &target, 11, 100.0f, 100.0f, 0.0f);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);

    // The same remote client moves its own ghost instead of adding another one.
    tkbc_update_or_create_ghost_kite(&test_env, &target, 11, 150.0f, 160.0f, 20.0f);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);

    Kite_State *first = ghost_test_find_by_source(&test_env, 11);
    cassert_bool_eq(first != NULL, true);
    if (first != NULL) {
        cassert_float_eq(first->kite->center.x, 150.0f);
        cassert_float_eq(first->kite->center.y, 160.0f);
        cassert_float_eq(first->kite->angle, 20.0f);
    }

    // A second remote client keeps its own, independent ghost.
    tkbc_update_or_create_ghost_kite(&test_env, &target, 12, 200.0f, 250.0f, 40.0f);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 2);

    Kite_State *second = ghost_test_find_by_source(&test_env, 12);
    cassert_bool_eq(second != NULL, true);
    if (second != NULL) {
        cassert_float_eq(second->kite->center.x, 200.0f);
        cassert_float_eq(second->kite->center.y, 250.0f);
        cassert_float_eq(second->kite->angle, 40.0f);
    }

    ghost_test_teardown(&test_env, &target);
    return test;
}

Test ghost_upsert_refreshes_appearance_of_existing_ghost(void) {
    Test test = cassert_init_test("tkbc_upsert_ghost_kite(refreshes appearance)");

    Env test_env = {0};
    Kite_State target = ghost_test_target(4);

    tkbc_update_or_create_ghost_kite(&test_env, &target, 9, 50.0f, 60.0f, 5.0f);

    // The locally controlled kite changes its design, the next remote update
    // must mirror the new appearance.
    target.kite->body_color = (Color){70, 80, 90, 255};
    target.kite->top_color = (Color){100, 110, 120, 255};
    tkbc_set_kite_texture_id(target.kite, tkbc_uuid_from_number(99));

    Kite_State *ghost = tkbc_update_or_create_ghost_kite(&test_env, &target, 9, 70.0f, 80.0f, 15.0f);

    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);
    cassert_bool_eq(ghost != NULL, true);
    if (ghost != NULL) {
        cassert_struct_eq(ghost->kite->body_color, target.kite->body_color);
        cassert_struct_eq(ghost->kite->top_color, target.kite->top_color);
        cassert_bool_eq(tkbc_uuid_equals(ghost->kite->texture_id, target.kite->texture_id), true);
        cassert_float_eq(ghost->kite->center.x, 70.0f);
        cassert_float_eq(ghost->kite->center.y, 80.0f);
    }

    ghost_test_teardown(&test_env, &target);
    return test;
}

Test ghost_upsert_does_not_require_local_control(void) {
    Test test = cassert_init_test("tkbc_upsert_ghost_kite(no local control required)");

    Env test_env = {0};
    Kite_State target = ghost_test_target(6);
    // The ghost also has to be shown on clients that do not control the kite
    // themselves, so the helper must not depend on the input handler flag.
    target.is_kite_input_handler_active = false;

    Kite_State *ghost = tkbc_update_or_create_ghost_kite(&test_env, &target, 21, 123.0f, 234.0f, 45.0f);

    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);
    cassert_bool_eq(ghost != NULL, true);
    if (ghost != NULL) {
        cassert_float_eq(ghost->kite->center.x, 123.0f);
        cassert_float_eq(ghost->kite->center.y, 234.0f);
        cassert_float_eq(ghost->kite->angle, 45.0f);
    }

    ghost_test_teardown(&test_env, &target);
    return test;
}

Test ghost_clear_for_target_keeps_other_targets(void) {
    Test test = cassert_init_test("tkbc_clear_ghost_kites_for_target(keeps other targets)");

    Env test_env = {0};
    Kite_State target_a = ghost_test_target(1);
    Kite_State target_b = ghost_test_target(2);

    tkbc_update_or_create_ghost_kite(&test_env, &target_a, 10, 10.0f, 10.0f, 0.0f);
    tkbc_update_or_create_ghost_kite(&test_env, &target_a, 11, 20.0f, 20.0f, 0.0f);
    tkbc_update_or_create_ghost_kite(&test_env, &target_b, 10, 30.0f, 30.0f, 0.0f);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 3);

    tkbc_clear_ghost_kites_for_target(&test_env, 1);

    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);
    cassert_size_t_eq(test_env.ghost_kites.elements[0].ghost_target_kite_id, (size_t) 2);

    tkbc_destroy_kite_array(&test_env.ghost_kites);
    free(target_a.kite);
    free(target_b.kite);
    return test;
}

Test ghost_clear_for_source_keeps_other_sources(void) {
    Test test = cassert_init_test("tkbc_clear_ghost_kites_for_source(keeps other sources)");

    Env test_env = {0};
    Kite_State target_a = ghost_test_target(1);
    Kite_State target_b = ghost_test_target(2);

    tkbc_update_or_create_ghost_kite(&test_env, &target_a, 10, 10.0f, 10.0f, 0.0f);
    tkbc_update_or_create_ghost_kite(&test_env, &target_b, 10, 20.0f, 20.0f, 0.0f);
    tkbc_update_or_create_ghost_kite(&test_env, &target_a, 11, 30.0f, 30.0f, 0.0f);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 3);

    // The client with kite id 10 disconnected, both of its ghosts are stale.
    tkbc_clear_ghost_kites_for_source(&test_env, 10);

    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);
    cassert_int64_t_eq(test_env.ghost_kites.elements[0].ghost_source_kite_id, (int64_t) 11);

    tkbc_destroy_kite_array(&test_env.ghost_kites);
    free(target_a.kite);
    free(target_b.kite);
    return test;
}

Test ghost_clear_for_target_and_source_keeps_other_sources(void) {
    Test test = cassert_init_test("tkbc_clear_ghost_kites_for_target_and_source(keeps other sources)");

    Env test_env = {0};
    Kite_State target_a = ghost_test_target(1);
    Kite_State target_b = ghost_test_target(2);

    tkbc_update_or_create_ghost_kite(&test_env, &target_a, 10, 10.0f, 10.0f, 0.0f);
    tkbc_update_or_create_ghost_kite(&test_env, &target_a, 11, 20.0f, 20.0f, 0.0f);
    tkbc_update_or_create_ghost_kite(&test_env, &target_b, 10, 30.0f, 30.0f, 0.0f);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 3);

    // Only the ghost of source 10 on target 1 is stale, the other source of
    // the same target and the same source on another target stay.
    tkbc_clear_ghost_kites_for_target_and_source(&test_env, 1, 10);

    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 2);
    cassert_bool_eq(ghost_test_find_by_source(&test_env, 11) != NULL, true);

    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 2);
    bool found_target_b = false;
    for (size_t i = 0; i < test_env.ghost_kites.count; ++i) {
        Kite_State *ghost = &test_env.ghost_kites.elements[i];
        if (ghost->ghost_target_kite_id == 2 && ghost->ghost_source_kite_id == 10) {
            found_target_b = true;
        }
    }
    cassert_bool_eq(found_target_b, true);

    tkbc_destroy_kite_array(&test_env.ghost_kites);
    free(target_a.kite);
    free(target_b.kite);
    return test;
}

Test ghost_clear_all_removes_every_ghost(void) {
    Test test = cassert_init_test("tkbc_clear_ghost_kites(removes every ghost)");

    Env test_env = {0};
    Kite_State target_a = ghost_test_target(1);
    Kite_State target_b = ghost_test_target(2);

    tkbc_update_or_create_ghost_kite(&test_env, &target_a, 10, 10.0f, 10.0f, 0.0f);
    tkbc_update_or_create_ghost_kite(&test_env, &target_b, 11, 20.0f, 20.0f, 0.0f);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 2);

    tkbc_clear_ghost_kites(&test_env);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 0);

    // Clearing an empty array and a NULL env must not crash.
    tkbc_clear_ghost_kites(&test_env);
    tkbc_clear_ghost_kites(NULL);

    tkbc_destroy_kite_array(&test_env.ghost_kites);
    free(target_a.kite);
    free(target_b.kite);
    return test;
}

Test ghost_remote_edit_ignored_without_loaded_script(void) {
    Test test = cassert_init_test("tkbc_assign_values_to_kitestate_from_source(no ghost without script)");

    Env *saved_env = env;
    Env test_env = {0};
    env = &test_env;
    Kite_State target = ghost_test_target(8);

    // A client that has not processed NO SCRIPT yet can still send an update
    // with is_active and a controller count from the unloaded script. With no
    // script active the edit must neither revive the old script kite nor
    // create a ghost for it.
    tkbc_assign_values_to_kitestate_from_source(&target, 500.0f, 600.0f, 60.0f, target.kite->body_color,
                                                target.kite->texture_id, false, true, true, 7, 2, tkbc_uuid_nil());

    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 0);
    cassert_bool_eq(target.is_active, false);

    tkbc_destroy_kite_array(&test_env.ghost_kites);
    free(target.kite);
    env = saved_env;
    return test;
}

Test ghost_remote_edit_needs_active_target(void) {
    Test test = cassert_init_test("tkbc_assign_values_to_kitestate_from_source(ghost needs active target)");

    Env *saved_env = env;
    Env test_env = {0};
    test_env.server_script_id = tkbc_uuid_from_number(42);
    env = &test_env;
    Kite_State target = ghost_test_target(9);

    // Normal script playback: an active script kite with two controllers gets
    // a ghost for the remote client.
    tkbc_assign_values_to_kitestate_from_source(&target, 300.0f, 400.0f, 30.0f, target.kite->body_color,
                                                target.kite->texture_id, false, true, true, 7, 2, tkbc_uuid_nil());
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);

    // A hidden target must not gain another ghost from a stale edit.
    target.is_active = false;
    tkbc_assign_values_to_kitestate_from_source(&target, 500.0f, 600.0f, 60.0f, target.kite->body_color,
                                                target.kite->texture_id, false, true, true, 7, 2, tkbc_uuid_nil());
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);

    tkbc_destroy_kite_array(&test_env.ghost_kites);
    free(target.kite);
    env = saved_env;
    return test;
}

Test ghost_remote_edit_suppressed_while_recording(void) {
    Test test = cassert_init_test("tkbc_assign_values_to_kitestate_from_source(no ghost while recording)");
    Env *saved_env = env;
    Env test_env = {0};
    test_env.server_script_id = tkbc_uuid_from_number(42);
    test_env.kite_recorder.active = true;
    test_env.kite_recorder.script_id = tkbc_uuid_from_number(42);
    env = &test_env;
    Kite_State target = ghost_test_target(11);
    target.owner_script_id = tkbc_uuid_from_number(42);
    target.is_kite_input_handler_active = false;

    // The same remote edit that creates a ghost during normal playback is
    // applied to the existing kite while its script is being recorded:
    // no new kite, and the controlled kite is the recorded one.
    tkbc_assign_values_to_kitestate_from_source(&target, 300.0f, 400.0f, 30.0f, target.kite->body_color,
                                                target.kite->texture_id, false, true, true, 7, 2, tkbc_uuid_nil());
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 0);
    cassert_float_eq(target.kite->center.x, 300.0f);
    cassert_float_eq(target.kite->center.y, 400.0f);
    cassert_float_eq(target.kite->angle, 30.0f);

    tkbc_destroy_kite_array(&test_env.ghost_kites);
    free(target.kite);
    env = saved_env;
    return test;
}

Test ghost_remote_edit_ignored_after_script_change(void) {
    Test test = cassert_init_test("tkbc_assign_values_to_kitestate_from_source(stale script change)");

    Env *saved_env = env;
    Env test_env = {0};
    test_env.server_script_id = tkbc_uuid_from_number(42);
    env = &test_env;
    Kite_State target = ghost_test_target(9);
    // This kite was generated for the previous script and is hidden now.
    target.owner_script_id = tkbc_uuid_from_number(41);
    target.is_active = false;

    // A ghost of the old script keeps remote updates in flight. When the view
    // has already switched to script 42, that late edit must neither revive the
    // old kite nor create a new ghost for it.
    tkbc_assign_values_to_kitestate_from_source(&target, 500.0f, 600.0f, 60.0f, target.kite->body_color,
                                                 target.kite->texture_id, false, true, true, 7, 2, tkbc_uuid_nil());

    cassert_bool_eq(target.is_active, false);
    cassert_bool_eq(target.is_kite_input_handler_active, false);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 0);
    cassert_float_eq(target.kite->center.x, 111.0f);
    cassert_float_eq(target.kite->center.y, 222.0f);

    tkbc_destroy_kite_array(&test_env.ghost_kites);
    free(target.kite);
    env = saved_env;
    return test;
}

Test ghost_remote_edit_ignored_after_server_script_change(void) {
    Test test = cassert_init_test("tkbc_assign_values_to_kitestate_from_source(server script change)");

    Env *saved_env = env;
    Env test_env = {0};
    Script active_script = {0};
    active_script.id = tkbc_uuid_from_number(52);
    test_env.script = &active_script;
    env = &test_env;
    Kite_State target = ghost_test_target(10);
    // On the server the active view comes from env->script, not
    // server_script_id. The kite still belongs to the previous script.
    target.owner_script_id = tkbc_uuid_from_number(51);
    target.is_active = false;

    // This is the SINGLE_KITE_UPDATE path on the server. The source id must be
    // honored by the ownership check, otherwise the server reactivates the old
    // kite and the next CLIENTKITES snapshot shows it on every client.
    tkbc_assign_values_to_kitestate_from_source(&target, 500.0f, 600.0f, 60.0f, target.kite->body_color,
                                                 target.kite->texture_id, false, true, true, 7, 2, tkbc_uuid_nil());

    cassert_bool_eq(target.is_active, false);
    cassert_bool_eq(target.is_kite_input_handler_active, false);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 0);
    cassert_float_eq(target.kite->center.x, 111.0f);
    cassert_float_eq(target.kite->center.y, 222.0f);

    tkbc_destroy_kite_array(&test_env.ghost_kites);
    free(target.kite);
    env = saved_env;
    return test;
}

Test ghost_wire_owner_governs_stale_edits_across_executions(void) {
    Test test = cassert_init_test("tkbc_assign_values_to_kitestate_from_source(wire owner across executions)");

    Env *saved_env = env;
    Env test_env = {0};
    env = &test_env;

    UUID id_a = tkbc_uuid_from_number(61);
    UUID id_b = tkbc_uuid_from_number(62);

    // Script A (owning kite 21) is known locally, but with per-side kite ids
    // the snapshot kite below is NOT part of A's local id set derivation via
    // the focused script: B is focused, so a focused-script fallback would
    // tag the kite with B. The wire owner (A) must win instead.
    Script script_a = {0};
    script_a.id = id_a;
    tkbc_dap(&script_a.owned_kite_ids, (Id) 21);
    tkbc_dap(&test_env.scripts, script_a);

    Script_Execution entry_a = {0};
    entry_a.script_id = id_a;
    entry_a.mirror_only = true;
    tkbc_dap(&test_env.script_executions, entry_a);
    Script_Execution entry_b = {0};
    entry_b.script_id = id_b;
    entry_b.mirror_only = true;
    tkbc_dap(&test_env.script_executions, entry_b);
    test_env.focused_execution = 1;  // B focused
    test_env.server_script_id = id_b;

    Kite_State target = ghost_test_target(21);
    cassert_bool_eq(tkbc_uuid_is_nil(target.owner_script_id), true);
    tkbc_dap(&test_env.kite_array, target);
    Kite_State *state = &test_env.kite_array.elements[0];

    // Snapshot assign carrying wire owner A: owner becomes A, not focused B.
    tkbc_assign_values_to_kitestate_from_source(state, 200.0f, 200.0f, 20.0f, state->kite->body_color,
                                                state->kite->texture_id, false, true, true, -1, 0, id_a);
    cassert_bool_eq(tkbc_uuid_equals(state->owner_script_id, id_a), true);

    // The kite value round-trips the owner: append (as the server snapshot
    // writer does) and parse it back.
    {
        Space space = {0};
        space_init_capacity(&space, 1024);
        Message message = {0};
        cassert_bool_eq(tkbc_message_append_clientkite(21, &message, &space), true);
        Message reader = {0};
        reader.elements = message.elements;
        reader.count = message.count;
        size_t parsed_id = 0;
        float px = 0, py = 0, pangle = 0;
        Color pcolor = {0};
        UUID ptexture = tkbc_uuid_nil();
        UUID pinline = tkbc_uuid_nil();
        UUID powner = tkbc_uuid_nil();
        bool prev = false, pact = false, pscript = false, pdual = false;
        int tw = 0, th = 0, tf = 0, tds = 0;
        unsigned char *tdata = NULL;
        cassert_bool_eq(tkbc_parse_message_kite_value(&reader, &parsed_id, &px, &py, &pangle, &pcolor, &ptexture,
                                                      &tw, &th, &tf, &space, &tdata, &tds, &pinline, &prev, &pact,
                                                      &pscript, &pdual, &powner),
                        true);
        cassert_size_t_eq(parsed_id, (size_t) 21);
        cassert_bool_eq(tkbc_uuid_equals(powner, id_a), true);
        space_free_space(&space);
    }

    // While A executes, a remote edit with two controllers ghosts correctly
    // and leaves the original kite where this client controls it.
    tkbc_assign_values_to_kitestate_from_source(state, 500.0f, 600.0f, 60.0f, state->kite->body_color,
                                                state->kite->texture_id, false, true, true, 7, 2, id_a);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);
    cassert_float_eq(state->kite->center.x, 111.0f);

    // Stopping A removes its execution and its ghosts; B keeps executing.
    cassert_bool_eq(tkbc_remove_script_execution(&test_env, id_a), true);
    cassert_size_t_eq(test_env.script_executions.count, (size_t) 1);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 0);

    // A late remote edit for A's kite is stale now: no ghost is recreated
    // and the kite is not revived (this is what made foreign kites appear
    // after removing a non-last timeline when the owner was mistagged).
    tkbc_assign_values_to_kitestate_from_source(state, 500.0f, 600.0f, 60.0f, state->kite->body_color,
                                                state->kite->texture_id, false, true, true, 7, 2, id_a);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 0);
    cassert_bool_eq(state->is_active, false);
    cassert_float_eq(state->kite->center.x, 111.0f);

    // A tick snapshot generated before the removal but delivered after it
    // (the originating client's X-click race) must not revive the kite
    // either, even though snapshots carry is_active=true on the wire.
    tkbc_assign_values_to_kitestate_from_source(state, 999.0f, 999.0f, 90.0f, state->kite->body_color,
                                                state->kite->texture_id, false, true, true, -1, 0, id_a);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 0);
    cassert_bool_eq(state->is_active, false);
    cassert_float_eq(state->kite->center.x, 111.0f);

    free(test_env.scripts.elements[0].owned_kite_ids.elements);
    free(test_env.scripts.elements);
    free(test_env.script_executions.elements);
    tkbc_destroy_kite_array(&test_env.kite_array);
    tkbc_destroy_kite_array(&test_env.ghost_kites);
    env = saved_env;
    return test;
}

Test script_delete_clears_ghosts_of_running_script(void) {
    Test test = cassert_init_test("tkbc_unload_script_from_memory(clears ghosts of running script)");

    Env test_env = {0};
    Script script = {0};
    script.id = tkbc_uuid_from_number(77);
    tkbc_dap(&test_env.scripts, script);
    test_env.script = &test_env.scripts.elements[0];
    test_env.server_script_id = script.id;

    Kite_State target = ghost_test_target(12);
    tkbc_dap(&test_env.kite_array, target);
    Kite_State *ghost = tkbc_update_or_create_ghost_kite(&test_env, &target, 13, 100.0f, 200.0f, 0.0f);
    cassert_bool_eq(ghost != NULL, true);
    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 1);

    // Deleting the running script hides it and must not leave ghosts behind.
    // A ghost would otherwise answer the following deselection broadcasts
    // with a stale update for a kite the server has already removed.
    tkbc_unload_script_from_memory(&test_env, script.id);

    cassert_size_t_eq(test_env.ghost_kites.count, (size_t) 0);
    cassert_bool_eq(test_env.script == NULL, true);
    cassert_bool_eq(tkbc_uuid_is_nil(test_env.server_script_id), true);

    free(test_env.scripts.elements);
    tkbc_destroy_kite_array(&test_env.kite_array);
    tkbc_destroy_kite_array(&test_env.ghost_kites);
    return test;
}

Test kite_array_move_up_and_down(void) {
    Test test = cassert_init_test("tkbc_kite_array_move(moves up and down)");

    Kite_States kite_array = {0};
    bool is_script_kites[] = {false, false, false, false};
    kite_array_setup(&kite_array, is_script_kites, 4);

    // New kites start out respected by the ENTER start position.
    cassert_bool_eq(kite_array.elements[0].is_start_position_selected, true);

    // Move the first kite down two slots; the others shift up untouched.
    cassert_bool_eq(tkbc_kite_array_move(&kite_array, 0, 2), true);
    size_t expected_after_down[] = {2, 3, 1, 4};
    cassert_bool_eq(kite_array_holds_ids(kite_array, expected_after_down, 4), true);

    // Move the last kite to the very front.
    cassert_bool_eq(tkbc_kite_array_move(&kite_array, 3, 0), true);
    size_t expected_after_up[] = {4, 2, 3, 1};
    cassert_bool_eq(kite_array_holds_ids(kite_array, expected_after_up, 4), true);

    tkbc_destroy_kite_array(&kite_array);
    return test;
}

Test kite_array_move_rejects_invalid_indices(void) {
    Test test = cassert_init_test("tkbc_kite_array_move(invalid indices and null)");

    Kite_States kite_array = {0};
    bool is_script_kites[] = {false, false};
    kite_array_setup(&kite_array, is_script_kites, 2);

    // Moving onto itself is a successful no-op.
    cassert_bool_eq(tkbc_kite_array_move(&kite_array, 1, 1), true);
    // Out of range indices and a NULL array change nothing.
    cassert_bool_eq(tkbc_kite_array_move(&kite_array, 0, 2), false);
    cassert_bool_eq(tkbc_kite_array_move(&kite_array, 2, 0), false);
    cassert_bool_eq(tkbc_kite_array_move(NULL, 0, 0), false);

    size_t expected_ids[] = {1, 2};
    cassert_bool_eq(kite_array_holds_ids(kite_array, expected_ids, 2), true);

    tkbc_destroy_kite_array(&kite_array);
    return test;
}

Test kite_array_apply_order_reorders_and_sets_flags(void) {
    Test test = cassert_init_test("tkbc_kite_array_apply_order(partial, unknown and duplicate ids)");

    Kite_States kite_array = {0};
    bool is_script_kites[] = {false, false, false, false};
    kite_array_setup(&kite_array, is_script_kites, 4);
    kite_array.elements[1].is_start_position_selected = false;  // kite 2
    kite_array.elements[3].is_start_position_selected = false;  // kite 4
    kite_array.elements[0].is_active = true;  // kite 1
    kite_array.elements[1].is_active = true;  // kite 2
    kite_array.elements[2].is_active = true;  // kite 3
    kite_array.elements[3].is_active = true;  // kite 4

    // Only kites 3 and 1 are named (99 is unknown, the second 3 a duplicate):
    // they come first in the given order with the given flags, the unnamed
    // kites 2 and 4 follow in their old relative order with their old flags.
    size_t kite_ids[] = {3, 99, 1, 3};
    bool selected[] = {false, true, true, true};
    bool active[] = {false, true, true, false};
    tkbc_kite_array_apply_order(&kite_array, kite_ids, selected, active, 4);

    size_t expected_ids[] = {3, 1, 2, 4};
    cassert_bool_eq(kite_array_holds_ids(kite_array, expected_ids, 4), true);
    cassert_bool_eq(kite_array.elements[0].is_start_position_selected, false);  // kite 3
    cassert_bool_eq(kite_array.elements[0].is_active, false);                   // kite 3
    cassert_bool_eq(kite_array.elements[1].is_start_position_selected, true);   // kite 1
    cassert_bool_eq(kite_array.elements[1].is_active, true);                    // kite 1
    cassert_bool_eq(kite_array.elements[2].is_start_position_selected, false);  // kite 2, untouched
    cassert_bool_eq(kite_array.elements[2].is_active, true);                    // kite 2, untouched
    cassert_bool_eq(kite_array.elements[3].is_start_position_selected, false);  // kite 4, untouched
    cassert_bool_eq(kite_array.elements[3].is_active, true);                    // kite 4, untouched

    tkbc_destroy_kite_array(&kite_array);
    return test;
}

Test kite_array_apply_order_handles_empty_input(void) {
    Test test = cassert_init_test("tkbc_kite_array_apply_order(empty and null)");

    Kite_States kite_array = {0};
    bool is_script_kites[] = {false, false, false};
    kite_array_setup(&kite_array, is_script_kites, 3);
    kite_array.elements[0].is_start_position_selected = false;

    size_t kite_ids[] = {3, 2, 1};
    bool selected[] = {true, true, true};
    bool active[] = {false, false, false};
    tkbc_kite_array_apply_order(&kite_array, kite_ids, selected, active, 0);
    tkbc_kite_array_apply_order(&kite_array, NULL, NULL, NULL, 3);
    tkbc_kite_array_apply_order(NULL, kite_ids, selected, active, 3);

    size_t expected_ids[] = {1, 2, 3};
    cassert_bool_eq(kite_array_holds_ids(kite_array, expected_ids, 3), true);
    cassert_bool_eq(kite_array.elements[0].is_start_position_selected, false);

    tkbc_destroy_kite_array(&kite_array);
    return test;
}

Test kite_array_start_position_respects_checkbox(void) {
    Test test = cassert_init_test("tkbc_kite_array_start_position(only checked kites are placed)");

    Env test_env = {0};
    test_env.vanilla_kite = malloc(sizeof(*test_env.vanilla_kite));
    memset(test_env.vanilla_kite, 0, sizeof(*test_env.vanilla_kite));
    tkbc_set_kite_defaults(test_env.vanilla_kite, true);

    Kite_States kite_array = {0};
    bool is_script_kites[] = {false, false, false};
    kite_array_setup(&kite_array, is_script_kites, 3);
    for (size_t i = 0; i < kite_array.count; ++i) {
        kite_array.elements[i].is_active = true;
    }
    // Kite 2 is unchecked: ENTER must leave it completely untouched and must
    // not reserve a slot for it in the row.
    kite_array.elements[1].is_start_position_selected = false;
    kite_array.elements[0].kite->center.x = 111.0f;
    kite_array.elements[1].kite->center.x = 999.0f;
    kite_array.elements[1].kite->center.y = 888.0f;
    kite_array.elements[1].kite->angle = 77.0f;
    kite_array.elements[2].kite->center.x = 222.0f;

    cassert_size_t_eq(tkbc_get_start_position_kite_count(&kite_array), (size_t) 2);

    tkbc_kite_array_start_position(&test_env, &kite_array, 1920, 1080, false);

    // The unchecked kite kept its sentinel transform.
    cassert_float_eq(kite_array.elements[1].kite->center.x, 999.0f);
    cassert_float_eq(kite_array.elements[1].kite->center.y, 888.0f);
    cassert_float_eq(kite_array.elements[1].kite->angle, 77.0f);

    // The checked kites were placed into two adjacent slots of the same row:
    // kite 3 follows kite 1 at the usual two-kite-width step.
    cassert_float_eq(kite_array.elements[0].kite->center.y, kite_array.elements[2].kite->center.y);
    cassert_bool_eq(kite_array.elements[2].kite->center.x < kite_array.elements[0].kite->center.x, true);
    cassert_float_eq(kite_array.elements[0].kite->center.x - kite_array.elements[2].kite->center.x,
                     2 * test_env.vanilla_kite->width);
    cassert_bool_eq(kite_array.elements[0].kite->center.x == 111.0f, false);
    cassert_bool_eq(kite_array.elements[2].kite->center.x == 222.0f, false);

    tkbc_destroy_kite_array(&kite_array);
    free(test_env.vanilla_kite);
    return test;
}

Test kite_array_order_message_roundtrip(void) {
    Test test = cassert_init_test("kite array order message(write/read roundtrip)");

    bool is_script_kites[] = {false, false, false};

    Kite_States source = {0};
    kite_array_setup(&source, is_script_kites, 3);
    size_t source_order[] = {3, 1, 2};
    bool source_selected[] = {true, false, true};
    bool source_active[] = {false, true, false};
    tkbc_kite_array_apply_order(&source, source_order, source_selected, source_active, 3);

    Kite_States target = {0};
    kite_array_setup(&target, is_script_kites, 3);

    Space space = {0};
    space_init_capacity(&space, 256);
    Message message = {0};
    tkbc_message_write_kite_array_order(&message, &space, &source);
    cassert_bool_eq(tkbc_is_message_complete(&message, 0), true);

    Message reader = tkbc_message_reader(&message, 0);
    // The dispatch reads the kind byte first; the payload follows it.
    uint8_t kind = 0;
    cassert_bool_eq(tkbc_message_read_u8(&reader, &kind), true);
    cassert_int_eq(kind, MESSAGE_KITE_ARRAY_ORDER);
    cassert_bool_eq(tkbc_message_read_and_apply_kite_array_order(&reader, &target), true);

    cassert_bool_eq(kite_array_holds_ids(target, source_order, 3), true);
    cassert_bool_eq(target.elements[0].is_start_position_selected, true);
    cassert_bool_eq(target.elements[0].is_active, false);
    cassert_bool_eq(target.elements[1].is_start_position_selected, false);
    cassert_bool_eq(target.elements[1].is_active, true);
    cassert_bool_eq(target.elements[2].is_start_position_selected, true);
    cassert_bool_eq(target.elements[2].is_active, false);

    space_free_space(&space);
    tkbc_destroy_kite_array(&source);
    tkbc_destroy_kite_array(&target);
    return test;
}

/**
 * @brief Run all kite array unit tests.
 *
 * @param tests Pointer to the Tests struct to register results in.
 */
void tkbc_test_kite_array(Tests *tests) {
    cassert_dap(tests, remove_non_script_kites_except_removes_all_plain_kites());
    cassert_dap(tests, remove_non_script_kites_except_removes_two_plain_kites());
    cassert_dap(tests, remove_non_script_kites_except_keeps_script_kites_and_given_id());
    cassert_dap(tests, remove_non_script_kites_except_keeps_trailing_script_kite());
    cassert_dap(tests, remove_non_script_kites_except_keeps_trailing_given_id());
    cassert_dap(tests, remove_non_script_kites_except_keeps_all_script_kites());
    cassert_dap(tests, remove_non_script_kites_except_handles_empty_and_null_array());
    cassert_dap(tests, ghost_upsert_copies_appearance_and_remote_transform());
    cassert_dap(tests, ghost_upsert_keeps_one_ghost_per_source());
    cassert_dap(tests, ghost_upsert_refreshes_appearance_of_existing_ghost());
    cassert_dap(tests, ghost_upsert_does_not_require_local_control());
    cassert_dap(tests, ghost_clear_for_target_keeps_other_targets());
    cassert_dap(tests, ghost_clear_for_source_keeps_other_sources());
    cassert_dap(tests, ghost_clear_for_target_and_source_keeps_other_sources());
    cassert_dap(tests, ghost_clear_all_removes_every_ghost());
    cassert_dap(tests, ghost_remote_edit_ignored_without_loaded_script());
    cassert_dap(tests, ghost_remote_edit_needs_active_target());
    cassert_dap(tests, ghost_remote_edit_suppressed_while_recording());
    cassert_dap(tests, ghost_remote_edit_ignored_after_script_change());
    cassert_dap(tests, ghost_remote_edit_ignored_after_server_script_change());
    cassert_dap(tests, ghost_wire_owner_governs_stale_edits_across_executions());
    cassert_dap(tests, script_delete_clears_ghosts_of_running_script());
    cassert_dap(tests, kite_array_move_up_and_down());
    cassert_dap(tests, kite_array_move_rejects_invalid_indices());
    cassert_dap(tests, kite_array_apply_order_reorders_and_sets_flags());
    cassert_dap(tests, kite_array_apply_order_handles_empty_input());
    cassert_dap(tests, kite_array_start_position_respects_checkbox());
    cassert_dap(tests, kite_array_order_message_roundtrip());
}
