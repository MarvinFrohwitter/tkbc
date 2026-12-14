#include "../../external/cassert/cassert.h"

#include "../choreographer/tkbc.h"
#include "../global/tkbc-types.h"

extern Assets assets;

Test kite_update_internal(void) {
    Test test = cassert_init_test("tkbc_kite_update_internal()");

    Kite_State kite_state = tkbc_init_kite();
    Kite kite = *kite_state.kite;
    free(kite_state.kite);

    Vector2 position = {200, 100};
    float angle = 90;

    kite.center = position;
    kite.angle = angle;

    tkbc_kite_update_internal(&kite);
    // The v2 offset factor at angle 90 is not 2/3: sin(90 - bl_angle) and
    // -sin(90 - br_angle) both equal sin(42 degrees) = 0.6691306 (see the
    // 42 degree downward interpolation in tkbc_center_rotation()). 2/3 is
    // off by ~0.0025, i.e. ~0.15 for the default inner_space of 60. That
    // only passed before because cassert's epsilon is relative to the
    // magnitude of the compared values, so the 0.01 tolerance grew with
    // the expected value -- except where it is 0.
    float approx = 0.6691306f;  // sin(42 degrees), see above

    cassert_float_eq(kite.center.x, position.x);
    cassert_float_eq(kite.center.y, position.y);
    cassert_float_eq(kite.angle, angle);

    cassert_float_eq(kite.old_center.x, 0);
    cassert_float_eq(kite.old_center.y, 0);
    cassert_float_eq(kite.old_angle, 0);

    cassert_float_eq(kite.left.v1.x, position.x);
    cassert_float_eq(kite.left.v1.y, position.y + kite.width / 2.0);

    cassert_float_eq_epsilon(kite.left.v2.x, position.x + kite.height, EPSILON);
    cassert_float_eq_epsilon(kite.left.v2.y, position.y + kite.inner_space * approx, 0.01);

    cassert_float_eq(kite.left.v3.x, position.x);
    cassert_float_eq(kite.left.v3.y, position.y - kite.overlap);

    cassert_float_eq(kite.right.v1.x, position.x);
    cassert_float_eq(kite.right.v1.y, position.y + kite.overlap);

    cassert_float_eq_epsilon(kite.right.v2.x, position.x + kite.height, EPSILON);
    cassert_float_eq_epsilon(kite.right.v2.y, position.y - kite.inner_space * approx, 0.01);

    cassert_float_eq(kite.right.v3.x, position.x);
    cassert_float_eq(kite.right.v3.y, position.y - kite.width / 2.0);

    cassert_float_eq(kite.rec.width, kite.width);
    cassert_float_eq(kite.rec.height, 3 * PI * kite.spread);
    cassert_float_eq(kite.rec.x, position.x);
    cassert_float_eq(kite.rec.y, position.y + kite.width / 2);

    return test;
}

Test kite_update_position(void) {
    Test test = cassert_init_test("tkbc_kite_update_position()");

    Kite_State kite_state = tkbc_init_kite();
    Kite kite = *kite_state.kite;
    free(kite_state.kite);

    Vector2 position = {200, 100};

    tkbc_kite_update_position(&kite, &position);
    // The v2 offset factor at angle 0 is not 2/3: cos(-bl_angle) and
    // cos(-br_angle) both equal cos(48 degrees) = sin(42 degrees) =
    // 0.6691306 (see tkbc_center_rotation()). 2/3 is off by ~0.0025, i.e.
    // ~0.15 for the default inner_space of 60; cassert's relative epsilon
    // masked that at these magnitudes (~200), but it is still wrong.
    float approx = 0.6691306f;  // sin(42 degrees), see above

    cassert_float_eq(kite.center.x, position.x);
    cassert_float_eq(kite.center.y, position.y);
    cassert_float_eq(kite.angle, 0);

    cassert_float_eq(kite.old_center.x, 0);
    cassert_float_eq(kite.old_center.y, 0);
    cassert_float_eq(kite.old_angle, 0);

    cassert_float_eq(kite.left.v1.x, position.x - kite.width / 2);
    cassert_float_eq(kite.left.v1.y, position.y);

    cassert_float_eq_epsilon(kite.left.v2.x, position.x - kite.inner_space * approx, 0.01);
    cassert_float_eq_epsilon(kite.left.v2.y, position.y + kite.height, EPSILON);

    cassert_float_eq(kite.left.v3.x, position.x + kite.overlap);
    cassert_float_eq(kite.left.v3.y, position.y);

    cassert_float_eq(kite.right.v1.x, position.x - kite.overlap);
    cassert_float_eq(kite.right.v1.y, position.y);

    cassert_float_eq_epsilon(kite.right.v2.x, position.x + kite.inner_space * approx, 0.01);
    cassert_float_eq_epsilon(kite.right.v2.y, position.y + kite.height, EPSILON);

    cassert_float_eq(kite.right.v3.x, position.x + kite.width / 2);
    cassert_float_eq(kite.right.v3.y, position.y);

    cassert_float_eq(kite.rec.width, kite.width);
    cassert_float_eq(kite.rec.height, 3 * PI * kite.spread);
    cassert_float_eq(kite.rec.x, position.x - kite.width / 2);
    cassert_float_eq(kite.rec.y, position.y);

    return test;
}

Test kite_update_angle(void) {
    Test test = cassert_init_test("tkbc_kite_update_angle()");

    Kite_State kite_state = tkbc_init_kite();
    Kite kite = *kite_state.kite;
    free(kite_state.kite);
    float angle = 90;
    kite.center = (Vector2){0, 0};

    tkbc_kite_update_angle(&kite, angle);
    // The v2 offset factor at angle 90 is not 2/3: sin(90 - bl_angle) and
    // -sin(90 - br_angle) both equal sin(42 degrees) = 0.6691306 (see the
    // 42 degree downward interpolation in tkbc_center_rotation()). 2/3 is
    // off by ~0.0025, i.e. ~0.15 for the default inner_space of 60. That
    // only passed before because cassert's epsilon is relative to the
    // magnitude of the compared values, so the 0.01 tolerance grew with
    // the expected value -- except where it is 0.
    float approx = 0.6691306f;  // sin(42 degrees), see above

    cassert_float_eq(kite.center.x, 0);
    cassert_float_eq(kite.center.y, 0);
    cassert_float_eq(kite.angle, angle);

    cassert_float_eq(kite.old_center.x, 0);
    cassert_float_eq(kite.old_center.y, 0);
    cassert_float_eq(kite.old_angle, 0);

    cassert_float_eq_epsilon(kite.left.v1.x, 0, EPSILON);
    cassert_float_eq_epsilon(kite.left.v1.y, kite.width / 2, EPSILON);

    cassert_float_eq_epsilon(kite.left.v2.x, kite.height, EPSILON);
    cassert_float_eq_epsilon(kite.left.v2.y, kite.inner_space * approx, 0.01);

    cassert_float_eq_epsilon(kite.left.v3.x, 0, EPSILON);
    cassert_float_eq_epsilon(kite.left.v3.y, -kite.overlap, EPSILON);

    cassert_float_eq_epsilon(kite.right.v1.x, 0, EPSILON);
    cassert_float_eq_epsilon(kite.right.v1.y, +kite.overlap, EPSILON);

    cassert_float_eq_epsilon(kite.right.v2.x, kite.height, EPSILON);
    cassert_float_eq_epsilon(kite.right.v2.y, -kite.inner_space * approx, 0.01);

    cassert_float_eq_epsilon(kite.right.v3.x, 0, EPSILON);
    cassert_float_eq_epsilon(kite.right.v3.y, -kite.width / 2, EPSILON);

    cassert_float_eq_epsilon(kite.rec.width, kite.width, EPSILON);
    cassert_float_eq_epsilon(kite.rec.height, 3 * PI * kite.spread, EPSILON);
    cassert_float_eq_epsilon(kite.rec.x, 0, EPSILON);
    cassert_float_eq_epsilon(kite.rec.y, kite.width / 2, EPSILON);

    return test;
}

Test center_rotation(void) {
    Test test = cassert_init_test("tkbc_center_rotation()");

    Kite_State kite_state = tkbc_init_kite();
    Kite kite = *kite_state.kite;

    Vector2 position = {200, 100};
    float angle = 90;
    tkbc_center_rotation(&kite, &position, angle);
    // The v2 offset factor at angle 90 is not 2/3: sin(90 - bl_angle) and
    // -sin(90 - br_angle) both equal sin(42 degrees) = 0.6691306 (see the
    // 42 degree downward interpolation in tkbc_center_rotation()). 2/3 is
    // off by ~0.0025, i.e. ~0.15 for the default inner_space of 60. That
    // only passed before because cassert's epsilon is relative to the
    // magnitude of the compared values, so the 0.01 tolerance grew with
    // the expected value -- except where it is 0.
    float approx = 0.6691306f;  // sin(42 degrees), see above

    cassert_float_eq(kite.center.x, position.x);
    cassert_float_eq(kite.center.y, position.y);
    cassert_float_eq(kite.angle, angle);

    cassert_float_eq(kite.old_center.x, 0);
    cassert_float_eq(kite.old_center.y, 0);
    cassert_float_eq(kite.old_angle, 0);

    cassert_float_eq(kite.left.v1.x, position.x);
    cassert_float_eq(kite.left.v1.y, position.y + kite.width / 2.0);

    cassert_float_eq_epsilon(kite.left.v2.x, position.x + kite.height, EPSILON);
    cassert_float_eq_epsilon(kite.left.v2.y, position.y + kite.inner_space * approx, 0.01);

    cassert_float_eq(kite.left.v3.x, position.x);
    cassert_float_eq(kite.left.v3.y, position.y - kite.overlap);

    cassert_float_eq(kite.right.v1.x, position.x);
    cassert_float_eq(kite.right.v1.y, position.y + kite.overlap);

    cassert_float_eq_epsilon(kite.right.v2.x, position.x + kite.height, EPSILON);
    cassert_float_eq_epsilon(kite.right.v2.y, position.y - kite.inner_space * approx, 0.01);

    cassert_float_eq(kite.right.v3.x, position.x);
    cassert_float_eq(kite.right.v3.y, position.y - kite.width / 2.0);

    cassert_float_eq(kite.rec.width, kite.width);
    cassert_float_eq(kite.rec.height, 3 * PI * kite.spread);
    cassert_float_eq(kite.rec.x, position.x);
    cassert_float_eq(kite.rec.y, position.y + kite.width / 2);

    tkbc_destroy_kite(&kite_state);
    return test;
}

Test tip_rotation_left(void) {
    Test test = cassert_init_test("tkbc_tip_rotation(LEFT)");

    Kite_State kite_state = tkbc_init_kite();
    Kite kite = *kite_state.kite;

    Vector2 position = {200, 100};
    float angle = 90;
    tkbc_tip_rotation(&kite, &position, angle, LEFT_TIP);
    // The v2 offset factor at angle 90 is not 2/3: sin(90 - bl_angle) and
    // -sin(90 - br_angle) both equal sin(42 degrees) = 0.6691306 (see the
    // 42 degree downward interpolation in tkbc_center_rotation()). 2/3 is
    // off by ~0.0025, i.e. ~0.15 for the default inner_space of 60. That
    // only passed before because cassert's epsilon is relative to the
    // magnitude of the compared values, so the 0.01 tolerance grew with
    // the expected value -- except where it is 0.
    float approx = 0.6691306f;  // sin(42 degrees), see above

    cassert_float_eq(kite.center.x, position.x - kite.width / 2);
    cassert_float_eq(kite.center.y, position.y - kite.width / 2);

    cassert_float_eq(kite.angle, angle);

    cassert_float_eq(kite.old_center.x, 0);
    cassert_float_eq(kite.old_center.y, 0);
    cassert_float_eq(kite.old_angle, 0);

    cassert_float_eq(kite.left.v1.x, position.x - kite.width / 2);
    cassert_float_eq(kite.left.v1.y, position.y);

    cassert_float_eq_epsilon(kite.left.v2.x, position.x - kite.width / 2 + kite.height, EPSILON);
    cassert_float_eq_epsilon(kite.left.v2.y, position.y - kite.width / 2 + kite.inner_space * approx, 0.01);

    cassert_float_eq(kite.left.v3.x, position.x - kite.width / 2);
    cassert_float_eq(kite.left.v3.y, position.y - kite.width / 2 - kite.overlap);

    cassert_float_eq(kite.right.v1.x, position.x - kite.width / 2);
    cassert_float_eq(kite.right.v1.y, position.y - kite.width / 2 + kite.overlap);

    cassert_float_eq_epsilon(kite.right.v2.x, position.x - kite.width / 2 + kite.height, EPSILON);
    cassert_float_eq_epsilon(kite.right.v2.y, position.y - kite.width / 2 - kite.inner_space * approx, 0.01);

    cassert_float_eq(kite.right.v3.x, position.x - kite.width / 2);
    cassert_float_eq(kite.right.v3.y, position.y - kite.width);

    cassert_float_eq(kite.rec.width, kite.width);
    cassert_float_eq(kite.rec.height, 3 * PI * kite.spread);
    cassert_float_eq(kite.rec.x, position.x - kite.width / 2);
    cassert_float_eq(kite.rec.y, position.y);

    tkbc_destroy_kite(&kite_state);
    return test;
}

Test tip_rotation_right(void) {
    Test test = cassert_init_test("tkbc_tip_rotation(RIGHT)");

    Kite_State kite_state = tkbc_init_kite();
    Kite kite = *kite_state.kite;

    Vector2 position = {200, 100};
    float angle = 90;
    tkbc_tip_rotation(&kite, &position, angle, RIGHT_TIP);
    // The v2 offset factor at angle 90 is not 2/3: sin(90 - bl_angle) and
    // -sin(90 - br_angle) both equal sin(42 degrees) = 0.6691306 (see the
    // 42 degree downward interpolation in tkbc_center_rotation()). 2/3 is
    // off by ~0.0025, i.e. ~0.15 for the default inner_space of 60. That
    // only passed before because cassert's epsilon is relative to the
    // magnitude of the compared values, so the 0.01 tolerance grew with
    // the expected value -- except where it is 0.
    float approx = 0.6691306f;  // sin(42 degrees), see above

    cassert_float_eq(kite.center.x, position.x + kite.width / 2);
    cassert_float_eq(kite.center.y, position.y + kite.width / 2);

    cassert_float_eq(kite.angle, angle);

    cassert_float_eq(kite.old_center.x, 0);
    cassert_float_eq(kite.old_center.y, 0);
    cassert_float_eq(kite.old_angle, 0);

    cassert_float_eq(kite.left.v1.x, position.x + kite.width / 2);
    cassert_float_eq(kite.left.v1.y, position.y + kite.width);

    cassert_float_eq_epsilon(kite.left.v2.x, position.x + kite.width / 2 + kite.height, EPSILON);
    cassert_float_eq_epsilon(kite.left.v2.y, position.y + kite.width / 2 + kite.inner_space * approx, 0.01);

    cassert_float_eq(kite.left.v3.x, position.x + kite.width / 2);
    cassert_float_eq(kite.left.v3.y, position.y + kite.width / 2 - kite.overlap);

    cassert_float_eq(kite.right.v1.x, position.x + kite.width / 2);
    cassert_float_eq(kite.right.v1.y, position.y + kite.width / 2 + kite.overlap);

    cassert_float_eq_epsilon(kite.right.v2.x, position.x + kite.width / 2 + kite.height, EPSILON);
    cassert_float_eq_epsilon(kite.right.v2.y, position.y + kite.width / 2 - kite.inner_space * approx, 0.01);

    cassert_float_eq(kite.right.v3.x, position.x + kite.width / 2);
    cassert_float_eq(kite.right.v3.y, position.y);

    cassert_float_eq(kite.rec.width, kite.width);
    cassert_float_eq(kite.rec.height, 3 * PI * kite.spread);
    cassert_float_eq(kite.rec.x, position.x + kite.width / 2);
    cassert_float_eq(kite.rec.y, position.y + kite.width);

    tkbc_destroy_kite(&kite_state);
    return test;
}

Test center_rotation_dual_line(void) {
    Test test = cassert_init_test("tkbc_center_rotation() dual line pivots at the bottom");

    Kite_State kite_state = tkbc_init_kite();
    Kite kite = *kite_state.kite;

    // No resolvable texture asset, so the pivot height falls back to
    // kite->height.
    kite.is_dual_line = true;
    kite.texture_id = tkbc_uuid_nil();
    kite.height = 100;

    // The pivot height is the texture height; the mouse dead zone for a
    // dual line kite is raised to at least this value.
    cassert_float_eq(tkbc_dual_line_pivot_height(&kite), 100);
    kite.is_dual_line = false;
    cassert_float_eq(tkbc_dual_line_pivot_height(&kite), 0);
    kite.is_dual_line = true;

    // The bottom-center is one pivot height below the center at angle 0 and
    // stays fixed while the kite rotates around it.
    tkbc_center_rotation(&kite, &(Vector2){200, 100}, 0);
    Vector2 bottom = tkbc_dual_line_bottom_center(&kite);
    cassert_float_eq(bottom.x, 200);
    cassert_float_eq(bottom.y, 200);

    tkbc_kite_update_angle(&kite, 90);
    bottom = tkbc_dual_line_bottom_center(&kite);
    cassert_float_eq_epsilon(bottom.x, 200, 0.01);
    cassert_float_eq_epsilon(bottom.y, 200, 0.01);

    // A non dual line kite's bottom-center is its center itself.
    kite.is_dual_line = false;
    bottom = tkbc_dual_line_bottom_center(&kite);
    cassert_float_eq(bottom.x, kite.center.x);
    cassert_float_eq(bottom.y, kite.center.y);
    kite.is_dual_line = true;

    // An explicit position still places the top-center exactly there.
    Vector2 position = {200, 100};
    tkbc_center_rotation(&kite, &position, 0);
    cassert_float_eq(kite.center.x, position.x);
    cassert_float_eq(kite.center.y, position.y);
    cassert_float_eq(kite.angle, 0);

    // Rotating by 90 degrees around the bottom-center (200, 200) moves the
    // top-center to (100, 200) instead of keeping it at (200, 100).
    tkbc_kite_update_angle(&kite, 90);
    cassert_float_eq_epsilon(kite.center.x, 100, 0.01);
    cassert_float_eq_epsilon(kite.center.y, 200, 0.01);
    cassert_float_eq(kite.angle, 90);

    // Explicit placements stay exact even after a bottom-pivot rotation.
    Vector2 target = {300, 50};
    tkbc_center_rotation(&kite, &target, 90);
    cassert_float_eq(kite.center.x, target.x);
    cassert_float_eq(kite.center.y, target.y);

    tkbc_destroy_kite(&kite_state);
    return test;
}

Test tip_rotation_dual_line_left(void) {
    Test test = cassert_init_test("tkbc_tip_rotation(LEFT) dual line pivots at the bottom tip");

    Kite_State kite_state = tkbc_init_kite();
    Kite kite = *kite_state.kite;

    kite.is_dual_line = true;
    kite.texture_id = tkbc_uuid_nil();
    kite.height = 100;

    Vector2 position = {200, 100};
    tkbc_center_rotation(&kite, &position, 0);

    // Bottom-left tip before the turn: left tip shifted down by the height.
    Vector2 bottom_left = {position.x - kite.width / 2, position.y + kite.height};

    tkbc_tip_rotation(&kite, NULL, 90, LEFT_TIP);

    cassert_float_eq(kite.angle, 90);
    cassert_float_eq_epsilon(kite.center.x, bottom_left.x - kite.height, 0.01);
    cassert_float_eq_epsilon(kite.center.y, bottom_left.y - kite.width / 2, 0.01);

    // The pivot itself stayed fixed: the new left tip shifted down by the
    // height at the new angle is still the old bottom-left tip.
    cassert_float_eq_epsilon(kite.left.v1.x + kite.height, bottom_left.x, 0.01);
    cassert_float_eq_epsilon(kite.left.v1.y, bottom_left.y, 0.01);

    tkbc_destroy_kite(&kite_state);
    return test;
}

Test tip_rotation_dual_line_right(void) {
    Test test = cassert_init_test("tkbc_tip_rotation(RIGHT) dual line pivots at the bottom tip");

    Kite_State kite_state = tkbc_init_kite();
    Kite kite = *kite_state.kite;

    kite.is_dual_line = true;
    kite.texture_id = tkbc_uuid_nil();
    kite.height = 100;

    Vector2 position = {200, 100};
    tkbc_center_rotation(&kite, &position, 0);

    // Bottom-right tip before the turn: right tip shifted down by the height.
    Vector2 bottom_right = {position.x + kite.width / 2, position.y + kite.height};

    tkbc_tip_rotation(&kite, NULL, 90, RIGHT_TIP);

    cassert_float_eq(kite.angle, 90);
    cassert_float_eq_epsilon(kite.center.x, bottom_right.x - kite.height, 0.01);
    cassert_float_eq_epsilon(kite.center.y, bottom_right.y + kite.width / 2, 0.01);

    // The pivot itself stayed fixed: the new right tip shifted down by the
    // height at the new angle is still the old bottom-right tip.
    cassert_float_eq_epsilon(kite.right.v3.x + kite.height, bottom_right.x, 0.01);
    cassert_float_eq_epsilon(kite.right.v3.y, bottom_right.y, 0.01);

    tkbc_destroy_kite(&kite_state);
    return test;
}

Test collision_point_dual_line(void) {
    Test test = cassert_init_test("tkbc_check_collision_point_kite() dual line checks texture alpha");

    Kite_State kite_state = tkbc_init_kite();
    Kite kite = *kite_state.kite;

    // Use the baked in dual line design so the texture alpha check runs
    // against real pixels.
    tkbc_set_kite_texture_id(&kite, _tkbc_get_asset_kite_design(IMAGE_111_DEFAULT).id);
    cassert_bool_eq(kite.is_dual_line, true);

    Vector2 position = {200, 100};
    tkbc_center_rotation(&kite, &position, 0);

    // Opaque texture center below the top-center.
    cassert_bool_eq(tkbc_check_collision_point_kite((Vector2){200, 130}, &kite, false), true);
    // Inside the drawn texture rect (near its top-left corner) but on a
    // transparent pixel of the texture.
    cassert_bool_eq(tkbc_check_collision_point_kite((Vector2){127, 101}, &kite, false), false);
    // Outside the drawn texture rect: above the top edge and below the
    // bottom edge.
    cassert_bool_eq(tkbc_check_collision_point_kite((Vector2){200, 99}, &kite, false), false);
    cassert_bool_eq(tkbc_check_collision_point_kite((Vector2){200, 161}, &kite, false), false);

    // This point sits on a transparent pixel whose mirrored counterpart is
    // opaque, so only the reversed (mirrored) draw hits it.
    cassert_bool_eq(tkbc_check_collision_point_kite((Vector2){234.1f, 126.0f}, &kite, false), false);
    cassert_bool_eq(tkbc_check_collision_point_kite((Vector2){234.1f, 126.0f}, &kite, true), true);

    // Rotating the kite by 90 degrees rotates the texture with it: the
    // texture now extends to the right of the center.
    tkbc_center_rotation(&kite, &position, 90);
    cassert_bool_eq(tkbc_check_collision_point_kite((Vector2){230, 100}, &kite, false), true);
    cassert_bool_eq(tkbc_check_collision_point_kite((Vector2){201, 173}, &kite, false), false);

    tkbc_destroy_kite(&kite_state);
    return test;
}

/**
 * @brief Run all geometric unit tests.
 *
 * @param tests Pointer to the Tests struct to register results in.
 */
void tkbc_test_geometrics(Tests *tests) {
    cassert_dap(tests, center_rotation());
    cassert_dap(tests, tip_rotation_left());
    cassert_dap(tests, tip_rotation_right());
    cassert_dap(tests, center_rotation_dual_line());
    cassert_dap(tests, tip_rotation_dual_line_left());
    cassert_dap(tests, tip_rotation_dual_line_right());
    cassert_dap(tests, collision_point_dual_line());
    cassert_dap(tests, kite_update_internal());
    cassert_dap(tests, kite_update_position());
    cassert_dap(tests, kite_update_angle());
}
