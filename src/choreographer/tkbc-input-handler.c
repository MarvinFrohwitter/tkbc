#include "tkbc-input-handler.h"
#include "../global/tkbc-utils.h"
#include "tkbc-keymaps.h"
#include "tkbc-ui.h"

#include "raylib.h"
#include "raymath.h"
#include "tkbc.h"
#include <math.h>

#define TKBC_CAMERA_MIN_ZOOM 0.25f
#define TKBC_CAMERA_MAX_ZOOM 8.0f
#define TKBC_CAMERA_ZOOM_STEP 1.1f
#define TKBC_CAMERA_PAN_SPEED 800.0f  // Screen pixels per second at zoom 1.

/**
 * @brief Checks if the left alt key is held down. Alt is the modifier for all
 * camera (scene pan and zoom) controls.
 */
bool tkbc_is_alt_down(void) {
    return IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
}

/**
 * @brief Checks if the left alt key is held down. Alt is the modifier for all
 * camera (scene pan and zoom) controls.
 */
bool tkbc_is_shift_down(void) {
    return IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
}

/**
 * @brief Returns the mouse position in scene coordinates instead of window
 * coordinates, so mouse interaction keeps working after panning and zooming.
 */
Vector2 tkbc_scene_mouse_position(const Camera2D *camera) {
    Vector2 mouse = GetMousePosition();
    if (!camera) {
        return mouse;
    }
    return GetScreenToWorld2D(mouse, *camera);
}

/**
 * @brief Handles F3 resetting, ALT + mouse wheel zooming and ALT + WASD/arrow
 * key panning of the kite scene. The UI is not affected by the camera.
 *
 * @param env The global state of the application.
 */
void tkbc_input_handler_camera(Env *env) {
    static bool alt_mouse_dragging = false;
    static Vector2 alt_drag_prev_mouse = {0};

    if (!env) {
        return;
    }

    Camera2D *camera = &env->camera;
    size_t width = tkbc_get_screen_width();
    size_t height = tkbc_get_screen_height();
    tkbc_camera_sync_viewport(camera, width, height);

    if (IsKeyPressed(KEY_F3)) {
        camera->target = env->grid_center;
        camera->zoom = 1.0f;
        return;
    }

    if (!tkbc_is_alt_down()) {
        alt_mouse_dragging = false;
        return;
    }

    Vector2 mouse = GetMousePosition();
    Vector2 world_before_zoom = GetScreenToWorld2D(mouse, *camera);

    float wheel = GetMouseWheelMoveV().y;
    if (fabsf(wheel) > 0.0001f) {
        float zoom =
            tkbc_clamp(camera->zoom * powf(TKBC_CAMERA_ZOOM_STEP, wheel), TKBC_CAMERA_MIN_ZOOM, TKBC_CAMERA_MAX_ZOOM);
        // Move the target so the scene point under the cursor stays under it.
        Vector2 center = {width / 2.0f, height / 2.0f};
        camera->target.x = world_before_zoom.x - (mouse.x - center.x) / zoom;
        camera->target.y = world_before_zoom.y - (mouse.y - center.y) / zoom;
        camera->zoom = zoom;
    }

    // ALT + hold left mouse: drag the scene around (same effect as ALT+WASD panning).
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (!tkbc_kite_speed_sliders_captures_mouse()) {
            alt_mouse_dragging = true;
            alt_drag_prev_mouse = mouse;
        }
    }
    if (alt_mouse_dragging && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        Vector2 delta = {mouse.x - alt_drag_prev_mouse.x, mouse.y - alt_drag_prev_mouse.y};
        camera->target.x -= delta.x / camera->zoom;
        camera->target.y -= delta.y / camera->zoom;
        alt_drag_prev_mouse = mouse;
    } else if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        alt_mouse_dragging = false;
    }

    Vector2 pan = {0};
    if (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT)) pan.x -= 1;
    if (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) pan.x += 1;
    if (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP)) pan.y -= 1;
    if (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN)) pan.y += 1;

    if (pan.x != 0 || pan.y != 0) {
        pan = Vector2Normalize(pan);
        float distance = TKBC_CAMERA_PAN_SPEED * tkbc_get_frame_time() / camera->zoom;
        camera->target.x += pan.x * distance;
        camera->target.y += pan.y * distance;
    }
}

// ========================== KEYBOARD INPUT =================================

/**
 * @brief The function handles all the keyboard input that is provided to
 * control the given state.
 *
 * @param keymaps The current set keymaps.
 * @param state The current state of a kite that should be handled.
 * @param camera The camera of the kite scene, used to convert mouse input.
 */
void tkbc_input_handler(Key_Maps keymaps, Kite_State *state, const Camera2D *camera) {
    // Alt is reserved for camera controls; kites must not move while panning.
    if (tkbc_is_alt_down()) {
        return;
    }
    if (!state->is_kite_input_handler_active) {
        return;
    }
    state->is_center_rotation = false;
    state->fly_velocity = 10;
    state->turn_velocity = 5;

    float dt = tkbc_get_frame_time();
    state->turn_velocity *= dt;
    state->turn_velocity *= state->kite->turn_speed;
    state->fly_velocity *= dt;
    state->fly_velocity *= state->kite->fly_speed;

    tkbc_input_check_speed(keymaps, state);
    // KEY_F
    if (tkbc_check_keymaps_full(keymaps, KMH_TOGGLE_FIXED, KEY_MAP_CHECK_KEY_PRESSED)) {
        state->is_fixed_rotation = !state->is_fixed_rotation;
        state->interrupt_smoothness = false;
    }

    if (tkbc_check_keymaps_full(keymaps, KMH_KEY_KP_8, KEY_MAP_CHECK_DOWN)) tkbc_kite_update_angle(state->kite, 0);
    if (tkbc_check_keymaps_full(keymaps, KMH_KEY_KP_9, KEY_MAP_CHECK_DOWN)) tkbc_kite_update_angle(state->kite, -45);
    if (tkbc_check_keymaps_full(keymaps, KMH_KEY_KP_6, KEY_MAP_CHECK_DOWN)) tkbc_kite_update_angle(state->kite, -90);
    if (tkbc_check_keymaps_full(keymaps, KMH_KEY_KP_3, KEY_MAP_CHECK_DOWN)) tkbc_kite_update_angle(state->kite, -135);
    if (tkbc_check_keymaps_full(keymaps, KMH_KEY_KP_2, KEY_MAP_CHECK_DOWN)) tkbc_kite_update_angle(state->kite, 180);
    if (tkbc_check_keymaps_full(keymaps, KMH_KEY_KP_7, KEY_MAP_CHECK_DOWN)) tkbc_kite_update_angle(state->kite, 45);
    if (tkbc_check_keymaps_full(keymaps, KMH_KEY_KP_4, KEY_MAP_CHECK_DOWN)) tkbc_kite_update_angle(state->kite, 90);
    if (tkbc_check_keymaps_full(keymaps, KMH_KEY_KP_1, KEY_MAP_CHECK_DOWN)) tkbc_kite_update_angle(state->kite, 135);

    if (tkbc_check_keymaps_full(keymaps, KMH_KEY_KP_5, KEY_MAP_CHECK_DOWN)) tkbc_kite_update_angle(state->kite, 42);

    // Because this is a reset functionality not all keys in the mapping should
    // be checked.
    if (IsKeyUp(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_CENTER_CLOCKWISE)) &&
        IsKeyUp(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_CENTER_ANTICLOCKWISE)) &&
        IsKeyUp(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_LEFT_TIP_ANTICLOCKWISE)) &&
        IsKeyUp(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_RIGHT_TIP_CLOCKWISE)) &&
        IsKeyUp(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_LEFT_TIP_CLOCKWISE)) &&
        IsKeyUp(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_RIGHT_TIP_ANTICLOCKWISE)) &&
        (!state->is_mouse_control || (IsMouseButtonUp(MOUSE_BUTTON_RIGHT) && IsMouseButtonUp(MOUSE_BUTTON_LEFT)))) {
        state->interrupt_smoothness = false;
    }

    //
    // NOTE:  If not a single lock state is detected we can be in a continuous
    // interrupt_smoothness state. This is wanted for the basic mouse follow so
    // that the kite can only snap 45 deg or in general the defined snapping
    // angle and can not be overwritten by pressing the other rotation direction
    // (otherwise it could rotate onwards when still hold on to that key).
    //
    if (state->is_angle_locked && ((IsKeyDown(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_CENTER_CLOCKWISE)) &&
                                    IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) &&
                                   (IsKeyDown(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_CENTER_ANTICLOCKWISE)) &&
                                    IsMouseButtonDown(MOUSE_BUTTON_LEFT)))) {

        state->interrupt_smoothness = false;
    }

    //
    // Needed to support tip turns with fixed interrupted steps like 45.
    //
    if (state->is_tip_locked && ((IsKeyUp(tkbc_hash_to_key(keymaps, KMH_MOVES_KITES_TOWARDS_MOUSE)) &&
                                  IsKeyUp(tkbc_hash_to_key(keymaps, KMH_MOVES_KITES_AWAY_MOUSE))) ||

                                 ((IsKeyDown(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_CENTER_CLOCKWISE)) &&
                                   IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) &&
                                  (IsKeyDown(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_CENTER_ANTICLOCKWISE)) &&
                                   IsMouseButtonDown(MOUSE_BUTTON_LEFT))))) {
        state->interrupt_smoothness = false;
    }

    tkbc_mouse_control(keymaps, state, camera);
    if (!state->is_mouse_control) {
        if (state->interrupt_smoothness) {  // This is possibly not needed but while
                                            // implementing the mouse control i don't
                                            // want to break it. Because i now use
                                            // interrupt_smoothness also in the mouse
                                            // control but it was originally used in
                                            // the traditional key map control.

            return;
        }
        tkbc_input_check_mouse(state, camera);
        tkbc_input_check_rotation(keymaps, state);
        tkbc_input_check_tip_turn(keymaps, state);
    }

    if (!state->is_center_rotation) {
        // NOTE: Currently not check for arrow KEY_RIGHT and KEY_LEFT, so that you
        // can still move the kite with no interrupt but with steps of 45 degrees
        // angle.
        // KEY_T && KEY_H && KEY_L

        if (tkbc_check_keymaps(keymaps, KMH_ROTATE_KITES_LEFT_TIP_CLOCKWISE, KEY_MAP_CHECK_UP, KEY | SELECTION_KEY) &&
            tkbc_check_keymaps(keymaps, KMH_ROTATE_KITES_RIGHT_TIP_CLOCKWISE, KEY_MAP_CHECK_UP, KEY | SELECTION_KEY)) {
            state->interrupt_movement = false;
        }
    } else {
        state->is_center_rotation = false;
        // Because this is a reset functionality not all keys in the mapping should
        // be checked.
        //
        // KEY_R
        if (IsKeyUp(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_CENTER_CLOCKWISE)) &&
            IsKeyUp(tkbc_hash_to_key(keymaps, KMH_ROTATE_KITES_CENTER_ANTICLOCKWISE))) {
            state->interrupt_movement = false;
        }
    }
    if (state->interrupt_movement) {
        return;
    }

    if (!state->is_mouse_control) {
        tkbc_input_check_movement(keymaps, state);
    }
}

/**
 * @brief The function handles the kite switching and calls the input handler
 * for each kite in the global kite_array.
 *
 * @param env The global state of the application.
 */
void tkbc_input_handler_kite_array(Env *env) {
    // To only handle 9 kites controllable by the keyboard.
    int max_contolling = 9;
    for (size_t i = 0; max_contolling >= 0 && i < env->kite_array.count; ++i) {
        Kite_State *s = &env->kite_array.elements[i];
        if (!s->is_active) {
            continue;
        }

        if (IsKeyPressed(9 - --max_contolling + 48)) {
            s->is_kite_input_handler_active = !s->is_kite_input_handler_active;
        }
        if (!s->is_kite_input_handler_active) {
            continue;
        }

        tkbc_input_handler(env->keymaps, s, &env->camera);
    }
}

/**
 * @brief The function handles the corresponding rotation invoked by the key
 * input.
 *
 * @param keymaps The current set keymaps.
 * @param s The current state of a kite that should be handled.
 */
void tkbc_input_check_rotation(Key_Maps keymaps, Kite_State *s) {
    // KEY_R && KEY_LEFT_SHIFT && KEY_RIGHT_SHIFT
    if (tkbc_check_keymaps_full(keymaps, KMH_ROTATE_KITES_CENTER_ANTICLOCKWISE, KEY_MAP_CHECK_DOWN)) {
        s->is_center_rotation = true;

        if (!s->is_fixed_rotation) {
            tkbc_kite_update_angle(s->kite, s->kite->angle + 1 + s->turn_velocity);
            return;
        }

        if (!s->interrupt_smoothness) {
            s->interrupt_movement = true;
            tkbc_kite_update_angle(s->kite, s->kite->angle + 45);
        }
        s->interrupt_smoothness = true;

    } else if (tkbc_check_keymaps_full(keymaps, KMH_ROTATE_KITES_CENTER_CLOCKWISE, KEY_MAP_CHECK_DOWN)) {
        s->is_center_rotation = true;

        if (!s->is_fixed_rotation) {
            tkbc_kite_update_angle(s->kite, s->kite->angle - 1 - s->turn_velocity);
            return;
        }

        if (!s->interrupt_smoothness) {
            s->interrupt_movement = true;
            tkbc_kite_update_angle(s->kite, s->kite->angle - 45);
        }
        s->interrupt_smoothness = true;
    }
}

/**
 * @brief The function handles the corresponding tip turn rotation invoked by
 * the key input.
 *
 * @param keymaps The current set keymaps.
 * @param s The current state of a kite that should be handled.
 */
void tkbc_input_check_tip_turn(Key_Maps keymaps, Kite_State *s) {

    // KEY_T && KEY_LEFT_SHIFT && KEY_RIGHT_SHIFT
    Key_Map keymap = tkbc_hash_to_keymap(keymaps, KMH_ROTATE_KITES_LEFT_TIP_ANTICLOCKWISE);
    if (tkbc_check_keymap_full(keymap, KEY_MAP_CHECK_DOWN)) {
        // KEY_H
        if (!s->is_fixed_rotation) {
            tkbc_tip_rotation(s->kite, NULL, s->kite->angle + 1 + s->turn_velocity, LEFT_TIP);
            return;
        }
        if (!s->interrupt_smoothness) {
            s->interrupt_movement = true;
            tkbc_tip_rotation(s->kite, NULL, s->kite->angle + 45, LEFT_TIP);
        }
        s->interrupt_smoothness = true;
        return;
    }

    keymap = tkbc_hash_to_keymap(keymaps, KMH_ROTATE_KITES_RIGHT_TIP_ANTICLOCKWISE);
    if (tkbc_check_keymap_full(keymap, KEY_MAP_CHECK_DOWN)) {
        // KEY_L
        if (!s->is_fixed_rotation) {
            tkbc_tip_rotation(s->kite, NULL, s->kite->angle + 1 + s->turn_velocity, RIGHT_TIP);
            return;
        }
        if (!s->interrupt_smoothness) {
            s->interrupt_movement = true;
            tkbc_tip_rotation(s->kite, NULL, s->kite->angle + 45, RIGHT_TIP);
        }
        s->interrupt_smoothness = true;
        return;
    }

    keymap = tkbc_hash_to_keymap(keymaps, KMH_ROTATE_KITES_LEFT_TIP_CLOCKWISE);
    if (tkbc_check_keymap_full(keymap, KEY_MAP_CHECK_DOWN)) {

        if (!s->is_fixed_rotation) {
            tkbc_tip_rotation(s->kite, NULL, s->kite->angle - 1 - s->turn_velocity, LEFT_TIP);
            return;
        }
        if (!s->interrupt_smoothness) {
            s->interrupt_movement = true;
            tkbc_tip_rotation(s->kite, NULL, s->kite->angle - 45, LEFT_TIP);
        }
        s->interrupt_smoothness = true;
        return;
    }

    keymap = tkbc_hash_to_keymap(keymaps, KMH_ROTATE_KITES_RIGHT_TIP_CLOCKWISE);
    if (tkbc_check_keymap_full(keymap, KEY_MAP_CHECK_DOWN)) {
        if (!s->is_fixed_rotation) {
            tkbc_tip_rotation(s->kite, NULL, s->kite->angle - 1 - s->turn_velocity, RIGHT_TIP);
            return;
        }
        if (!s->interrupt_smoothness) {
            s->interrupt_movement = true;
            tkbc_tip_rotation(s->kite, NULL, s->kite->angle - 45, RIGHT_TIP);
        }
        s->interrupt_smoothness = true;
        return;
    }
}

/**
 * @brief The function handles the key presses invoked by the caller related
 * to basic movement of the kite.
 *
 * @param keymaps The current set keymaps.
 * @param state The current state of a kite that should be handled.
 */
void tkbc_input_check_movement(Key_Maps keymaps, Kite_State *state) {

    // KEY_H

    if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_LEFT, KEY_MAP_CHECK_DOWN)) {
        state->kite->center.x = state->kite->center.x - state->fly_velocity;
    }
    // KEY_J
    if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_DOWN, KEY_MAP_CHECK_DOWN)) {
        state->kite->center.y = state->kite->center.y + state->fly_velocity;
    }
    // KEY_K
    if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_UP, KEY_MAP_CHECK_DOWN)) {
        state->kite->center.y = state->kite->center.y - state->fly_velocity;
    }
    // KEY_L
    if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_RIGHT, KEY_MAP_CHECK_DOWN)) {
        state->kite->center.x = state->kite->center.x + state->fly_velocity;
    }

    tkbc_kite_update_internal(state->kite);
}

/**
 * @brief The function controls the turn speed and the fly speed of the kite
 * corresponding to the key presses.
 *
 * @param keymaps The current set keymaps.
 * @param state The current state of a kite that should be handled.
 */
void tkbc_input_check_speed(Key_Maps keymaps, Kite_State *state) {
    int max = 100;
    int min = 0;

    // KEY_P && KEY_LEFT_SHIFT && KEY_RIGHT_SHIFT
    if (tkbc_check_keymaps_full(keymaps, KMH_REDUCE_FLY_SPEED, KEY_MAP_CHECK_KEY_PRESSED_REPEAT_MOD_DOWN)) {
        state->kite->fly_speed = tkbc_clamp(state->kite->fly_speed - 1, min, max);
        // KEY_P
    } else if (tkbc_check_keymaps_full(keymaps, KMH_INCREASE_FLY_SPEED, KEY_MAP_CHECK_KEY_PRESSED_REPEAT_MOD_DOWN)) {
        state->kite->fly_speed = tkbc_clamp(state->kite->fly_speed + 1, min, max);
    }

    Vector2 mouse_wheel_move = GetMouseWheelMoveV();
    if (mouse_wheel_move.y < 0) {
        state->kite->fly_speed = tkbc_clamp(state->kite->fly_speed - 5, min, max);
    } else if (mouse_wheel_move.y > 0) {
        state->kite->fly_speed = tkbc_clamp(state->kite->fly_speed + 5, min, max);
    }

    if (mouse_wheel_move.x < 0) {
        state->kite->turn_speed = tkbc_clamp(state->kite->turn_speed + 5, min, max);
    } else if (mouse_wheel_move.x > 0) {
        state->kite->turn_speed = tkbc_clamp(state->kite->turn_speed - 5, min, max);
    }

    // KEY_O && KEY_LEFT_SHIFT && KEY_RIGHT_SHIFT
    if (tkbc_check_keymaps_full(keymaps, KMH_REDUCE_TURN_SPEED, KEY_MAP_CHECK_KEY_PRESSED_REPEAT_MOD_DOWN)) {
        state->kite->turn_speed = tkbc_clamp(state->kite->turn_speed - 1, min, max);
        // KEY_O
    } else if (tkbc_check_keymaps_full(keymaps, KMH_INCREASE_TURN_SPEED, KEY_MAP_CHECK_KEY_PRESSED_REPEAT_MOD_DOWN)) {
        state->kite->turn_speed = tkbc_clamp(state->kite->turn_speed + 1, min, max);
    }
}

/**
 * @brief The function sets the new position of the kite corresponding to the
 * current mouse position and action.
 *
 * @param state The current state of a kite that should be handled.
 * @param camera The camera of the kite scene, used to convert mouse input.
 */
void tkbc_input_check_mouse(Kite_State *state, const Camera2D *camera) {
    Vector2 mouse_pos = tkbc_scene_mouse_position(camera);

    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        tkbc_kite_update_position(state->kite, &mouse_pos);
    } else if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        tkbc_kite_update_position(state->kite, &mouse_pos);
    }
}

/**
 * @brief The function sets the new position of the kite corresponding to the
 * current mouse position. If faces the kites leading edge towards the mouse
 * and can move the kite towards, away and left and right around the mouse,
 * with the keyboard input keys [w,a,s,d] or alternative with [up, left, down,
 * right].
 *
 * @param keymaps The current set keymaps.
 * @param state The current state of a kite that should be handled.
 * @param camera The camera of the kite scene, used to convert mouse input.
 */
void tkbc_mouse_control(Key_Maps keymaps, Kite_State *state, const Camera2D *camera) {
    // KEY_ZERO

    if (tkbc_check_keymaps_full(keymaps, KMH_SWITCH_MOUSE_CONTOL_MOVEMENT, KEY_MAP_CHECK_KEY_PRESSED)) {
        state->is_mouse_control = !state->is_mouse_control;
    }

    Key_Map_Check_Config cfg = {
        .key = MODE_PRESSED,
        .selection_key = MODE_PRESSED,
        .mod_key = MODE_DOWN,

        .is_or = true,
    };

    if (tkbc_check_keymaps_full(keymaps, KMH_KEY_REVERS_MOUSE_FOLLOW, cfg)) {
        if (state->is_kite_reversed) {
            tkbc_kite_update_angle(state->kite, state->kite->angle - 180);
        } else {
            tkbc_kite_update_angle(state->kite, state->kite->angle + 180);
        }
        state->is_kite_reversed = !state->is_kite_reversed;
    }

    if (!state->is_mouse_control) {
        return;
    }

    // Reset to the defaults for state values that are set in each iteration.
    // NOTE: This is especially important to ensure combinations of
    // functionality is not blocked or gets in a unexpected state.
    state->is_angle_locked = false;
    state->is_tip_locked = false;
    state->is_rotating = false;

    Kite *kite = state->kite;
    tkbc_check_is_mouse_in_dead_zone(state, kite->height / 2, camera);
    tkbc_calculate_and_update_locked_angles(keymaps, state);
    tkbc_calculate_and_update_face_mouse_angle(state, camera);
    tkbc_calculate_and_update_snapping_angle(keymaps, state);
    tkbc_calculate_new_kite_position(keymaps, state, camera);

    tkbc_kite_update_internal(state->kite);
}

/**
 * @brief The function handles the corresponding rotation invoked by the key
 * input.
 *
 * @param keymaps The current set keymaps.
 * @param s The current state of a kite that should be handled.
 */
void tkbc_input_check_rotation_mouse_control(Key_Maps keymaps, Kite_State *s) {
    // KEY_R

    bool is_left = tkbc_check_keymaps_full(keymaps, KMH_ROTATE_KITES_CENTER_ANTICLOCKWISE, KEY_MAP_CHECK_DOWN) ||
                   IsMouseButtonDown(MOUSE_BUTTON_LEFT);

    bool is_right = tkbc_check_keymaps_full(keymaps, KMH_ROTATE_KITES_CENTER_CLOCKWISE, KEY_MAP_CHECK_DOWN) ||
                    IsMouseButtonDown(MOUSE_BUTTON_RIGHT);

    if (is_left && is_right) {
        s->is_rotating = true;
        return;
    }
    if (!is_left && !is_right) {
        return;
    }

    if (is_left) {
        if (s->is_fixed_rotation) {
            if (!s->interrupt_smoothness) {
                tkbc_kite_update_angle(s->kite, s->kite->angle + 45);
            }
            s->interrupt_smoothness = true;

        } else {
            tkbc_kite_update_angle(s->kite, s->kite->angle + s->turn_velocity);
        }
        s->is_rotating = true;

    } else if (is_right) {
        if (s->is_fixed_rotation) {
            if (!s->interrupt_smoothness) {
                tkbc_kite_update_angle(s->kite, s->kite->angle - 45);
            }
            s->interrupt_smoothness = true;

        } else {
            tkbc_kite_update_angle(s->kite, s->kite->angle - s->turn_velocity);
        }
        s->is_rotating = true;
    }
}

/**
 * @brief The function handles the corresponding rotation invoked by the key
 * input.
 *
 * @param keymaps The current set keymaps.
 * @param s The current state of a kite that should be handled.
 */
void tkbc_input_check_tip_rotation_mouse_control(Key_Maps keymaps, Kite_State *s) {

    bool is_left = tkbc_check_keymaps_full(keymaps, KMH_ROTATE_KITES_CENTER_ANTICLOCKWISE, KEY_MAP_CHECK_DOWN) ||
                   IsMouseButtonDown(MOUSE_BUTTON_LEFT);

    bool is_right = tkbc_check_keymaps_full(keymaps, KMH_ROTATE_KITES_CENTER_CLOCKWISE, KEY_MAP_CHECK_DOWN) ||
                    IsMouseButtonDown(MOUSE_BUTTON_RIGHT);

    if (!is_left && !is_right) {
        // s->interrupt_smoothness = false;
        s->is_angle_locked = true;
        return;
    }
    if (is_left && is_right) {
        s->is_angle_locked = true;
        return;
    }

    // The selected_tips is reseated hear so that the previous tip can be still
    // recognised. For example when both tips are selected and flying forward.
    s->selected_tips = 0;

    // Q //
    if (is_left) {
        s->selected_tips |= LEFT_TIP;
        // W
        if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_TOWARDS_MOUSE, KEY_MAP_CHECK_DOWN)) {

            if (s->is_fixed_rotation) {
                if (!s->interrupt_smoothness) {
                    tkbc_tip_rotation(s->kite, NULL, s->kite->angle + 45, LEFT_TIP);
                }
                s->interrupt_smoothness = true;

            } else {
                tkbc_tip_rotation(s->kite, NULL, s->kite->angle + s->turn_velocity, LEFT_TIP);
            }

            s->is_rotating = true;
        }

        // S
        if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_AWAY_MOUSE, KEY_MAP_CHECK_DOWN)) {

            if (s->is_fixed_rotation) {
                if (!s->interrupt_smoothness) {
                    tkbc_tip_rotation(s->kite, NULL, s->kite->angle - 45, LEFT_TIP);
                }
                s->interrupt_smoothness = true;

            } else {
                tkbc_tip_rotation(s->kite, NULL, s->kite->angle - s->turn_velocity, LEFT_TIP);
            }

            s->is_rotating = true;
        }
    }

    // E //
    if (is_right) {
        s->selected_tips |= RIGHT_TIP;
        // W
        if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_TOWARDS_MOUSE, KEY_MAP_CHECK_DOWN)) {

            if (s->is_fixed_rotation) {
                if (!s->interrupt_smoothness) {
                    tkbc_tip_rotation(s->kite, NULL, s->kite->angle - 45, RIGHT_TIP);
                }
                s->interrupt_smoothness = true;

            } else {
                tkbc_tip_rotation(s->kite, NULL, s->kite->angle - s->turn_velocity, RIGHT_TIP);
            }

            s->is_rotating = true;
        }

        // S
        if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_AWAY_MOUSE, KEY_MAP_CHECK_DOWN)) {

            if (s->is_fixed_rotation) {
                if (!s->interrupt_smoothness) {
                    tkbc_tip_rotation(s->kite, NULL, s->kite->angle + 45, RIGHT_TIP);
                }
                s->interrupt_smoothness = true;

            } else {
                tkbc_tip_rotation(s->kite, NULL, s->kite->angle + s->turn_velocity, RIGHT_TIP);
            }

            s->is_rotating = true;
        }
    }
}

/**
 * @brief The function computes the new position of the kite corresponding to
 * the current mouse position and the keyboard input. If faces the kites
 * leading edge towards the mouse and can move the kite towards, away and left
 * and right around the mouse, with the keyboard input keys [w,a,s,d].
 *
 * @param keymaps The current set keymaps.
 * @param state The current state of a kite that should be handled.
 * @param camera The camera of the kite scene, used to convert mouse input.
 */
void tkbc_calculate_new_kite_position(Key_Maps keymaps, Kite_State *state, const Camera2D *camera) {
    // Movement corresponding to the mouse position.
    Kite *kite = state->kite;
    Vector2 mouse_pos = tkbc_scene_mouse_position(camera);
    Vector2 face = {
        .x = kite->right.v3.x - kite->left.v1.x,
        .y = kite->right.v3.y - kite->left.v1.y,
    };
    face = Vector2Normalize(face);

    Vector2 distance_to_mouse = {
        .x = mouse_pos.x - kite->center.x,
        .y = mouse_pos.y - kite->center.y,
    };
    distance_to_mouse = Vector2Normalize(distance_to_mouse);

    Vector2 around = {
        .x = -distance_to_mouse.y,
        .y = distance_to_mouse.x,
    };

    Vector2 face_orthogonal_norm = {
        .x = face.y,
        .y = -face.x,
    };

    if (state->is_angle_locked) {

        if (state->is_kite_reversed) {

            if (state->is_rotating) {
                // KEY_W
                if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_UP, KEY_MAP_CHECK_DOWN)) {
                    kite->center.y -= state->fly_velocity;
                }

                // KEY_S
                if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_DOWN, KEY_MAP_CHECK_DOWN)) {
                    kite->center.y += state->fly_velocity;
                }

            } else {
                // KEY_W
                if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_TOWARDS_MOUSE, KEY_MAP_CHECK_DOWN)) {
                    kite->center.x -= state->fly_velocity * face_orthogonal_norm.x;
                    kite->center.y -= state->fly_velocity * face_orthogonal_norm.y;
                }

                // KEY_S
                if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_AWAY_MOUSE, KEY_MAP_CHECK_DOWN)) {
                    kite->center.x += state->fly_velocity * face_orthogonal_norm.x;
                    kite->center.y += state->fly_velocity * face_orthogonal_norm.y;
                }
            }

        } else {
            if (state->is_rotating) {
                // KEY_W
                if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_UP, KEY_MAP_CHECK_DOWN)) {
                    kite->center.y -= state->fly_velocity;
                }

                // KEY_S
                if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_DOWN, KEY_MAP_CHECK_DOWN)) {
                    kite->center.y += state->fly_velocity;
                }

            } else {
                // KEY_W
                if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_TOWARDS_MOUSE, KEY_MAP_CHECK_DOWN)) {
                    kite->center.x += state->fly_velocity * face_orthogonal_norm.x;
                    kite->center.y += state->fly_velocity * face_orthogonal_norm.y;
                }

                // KEY_S
                if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_AWAY_MOUSE, KEY_MAP_CHECK_DOWN)) {
                    kite->center.x -= state->fly_velocity * face_orthogonal_norm.x;
                    kite->center.y -= state->fly_velocity * face_orthogonal_norm.y;
                }
            }
        }

    } else {
        // KEY_W
        if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_TOWARDS_MOUSE, KEY_MAP_CHECK_DOWN)) {
            if (!state->is_mouse_in_dead_zone) {
                kite->center.x += state->fly_velocity * distance_to_mouse.x;
                kite->center.y += state->fly_velocity * distance_to_mouse.y;
            }
        }

        // KEY_S
        if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_AWAY_MOUSE, KEY_MAP_CHECK_DOWN)) {
            if (!state->is_tip_locked) {
                kite->center.x -= state->fly_velocity * distance_to_mouse.x;
                kite->center.y -= state->fly_velocity * distance_to_mouse.y;
            }
        }
    }

    if (state->is_rotating) {
        if (state->is_angle_locked) {
            // KEY_D
            if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_RIGHT, KEY_MAP_CHECK_DOWN)) {
                kite->center.x += state->fly_velocity;
            }
            // KEY_A
            if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_LEFT, KEY_MAP_CHECK_DOWN)) {
                kite->center.x -= state->fly_velocity;
            }
        } else if (state->is_tip_locked) {
            // NOTE: This has currently no pair in the W/S direction so it is
            // disabled. But the "else if" branch prevents a sudle bug where if
            // rotating and moving the mouse while pressing A/D will move the kite.
            // So the mouse will affect the kite but should not because of locking.

            // // KEY_D
            // if (tkbc_check_keymaps_full(keymaps,
            // KMH_MOVES_KITES_RIGHT_AROUND_MOUSE,
            //                             KEY_MAP_CHECK_DOWN)) {
            //   kite->center.x -= state->fly_velocity * face.x;
            //   kite->center.y -= state->fly_velocity * face.y;
            // }
            // // KEY_A
            // if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_LEFT_AROUND_MOUSE,
            //                             KEY_MAP_CHECK_DOWN)) {
            //   kite->center.x += state->fly_velocity * face.x;
            //   kite->center.y += state->fly_velocity * face.y;
            // }

        } else {
            // KEY_D
            if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_RIGHT_AROUND_MOUSE, KEY_MAP_CHECK_DOWN)) {
                kite->center.x -= state->fly_velocity * around.x;
                kite->center.y -= state->fly_velocity * around.y;
            }
            // KEY_A
            if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_LEFT_AROUND_MOUSE, KEY_MAP_CHECK_DOWN)) {
                kite->center.x += state->fly_velocity * around.x;
                kite->center.y += state->fly_velocity * around.y;
            }
        }

    } else {
        // KEY_D
        if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_RIGHT_AROUND_MOUSE, KEY_MAP_CHECK_DOWN)) {
            kite->center.x -= state->fly_velocity * face.x;
            kite->center.y -= state->fly_velocity * face.y;
        }
        // KEY_A
        if (tkbc_check_keymaps_full(keymaps, KMH_MOVES_KITES_LEFT_AROUND_MOUSE, KEY_MAP_CHECK_DOWN)) {
            kite->center.x += state->fly_velocity * face.x;
            kite->center.y += state->fly_velocity * face.y;
        }
    }
}

/**
 * @brief The function calculates the snapping angle in 45 degrees steps.
 * This is only activated if the kite control is in precision mode.
 *
 * @param keymaps The current set keymaps.
 * @param state The current state of a kite that should be handled.
 */
void tkbc_calculate_and_update_snapping_angle(Key_Maps keymaps, Kite_State *state) {
    if (tkbc_check_keymaps_full(keymaps, KMH_SNAP_KITE_ANGLE, KEY_MAP_CHECK_KEY_PRESSED)) {
        state->is_snapping_to_angle = !state->is_snapping_to_angle;
    }

    if (!state->is_snapping_to_angle) {
        return;
    }

    if (state->is_rotating) {
        return;
    }

    if (state->is_angle_locked || state->is_tip_locked || state->interrupt_smoothness) {
        float remainder = fmodf(state->kite->angle, 45);
        float result_angle = state->kite->angle - remainder;
        if (fabsf(remainder) > 22.5) {
            result_angle += remainder < 0 ? -45 : 45;
        }

        if (state->is_tip_locked) {

            if (!state->selected_tips) {
                tkbc_kite_update_angle(state->kite, result_angle);
            }

            if (state->selected_tips & LEFT_TIP && state->selected_tips & RIGHT_TIP) {
                // This is needed to prevent floating point precision errors.
                // Normally both cases down below should result in this behavior
                // anyway.
                tkbc_kite_update_angle(state->kite, result_angle);
            }
            if (state->selected_tips & LEFT_TIP) {
                tkbc_tip_rotation(state->kite, NULL, result_angle, LEFT_TIP);
            }
            if (state->selected_tips & RIGHT_TIP) {
                tkbc_tip_rotation(state->kite, NULL, result_angle, RIGHT_TIP);
            }
        } else {

            // This is needed to ensure angel lock when tip lock is on.
            // When pressing both tips is should snap as a tip and not center.
            if (state->is_angle_locked || state->interrupt_smoothness) {
                tkbc_kite_update_angle(state->kite, result_angle);
            }
        }
    }
}

/**
 * @brief The function checks if the mouse is to close to the kite. To close
 * is defined by the dead_zone_radius.
 *
 * @param state The current state of a kite that should be handled.
 * @param dead_zone_radius Represents the radius where the kite can't move any
 * closer to the mouse.
 * @param camera The camera of the kite scene, used to convert mouse input.
 * @return True if the mouse is to close to the kite, otherwise false.
 */
bool tkbc_check_is_mouse_in_dead_zone(Kite_State *state, size_t dead_zone_radius, const Camera2D *camera) {
    Vector2 mouse_position = tkbc_scene_mouse_position(camera);
    if (fabsf(mouse_position.x - state->kite->center.x) <= dead_zone_radius &&
        fabsf(mouse_position.y - state->kite->center.y) <= dead_zone_radius) {
        state->is_mouse_in_dead_zone = true;
        return true;
    }
    state->is_mouse_in_dead_zone = false;
    return false;
}

/**
 * @brief The function checks if the precision mode is activated and the
 * current kite angle is locked in and checks for the new rotation.
 *
 * @param keymaps The current set keymaps.
 * @param state The current state of a kite that should be handled.
 * @return True if the kite angle is locked to a fixed angle, otherwise false.
 */
bool tkbc_calculate_and_update_locked_angles(Key_Maps keymaps, Kite_State *state) {

    if (tkbc_check_keymaps_full(keymaps, KMH_LOCK_KITE_ANGLE, KEY_MAP_CHECK_DOWN)) {
        state->is_angle_locked = true;
    }

    if (tkbc_check_keymaps_full(keymaps, KMH_LOCK_KITE_TIP, KEY_MAP_CHECK_DOWN)) {
        state->is_tip_locked = true;
    }

    if (state->is_tip_locked) {
        state->is_mouse_in_dead_zone = true;
        tkbc_input_check_tip_rotation_mouse_control(keymaps, state);
        return true;
    } else {
        tkbc_input_check_rotation_mouse_control(keymaps, state);
    }

    if (state->is_angle_locked) {
        state->is_mouse_in_dead_zone = true;
        return true;
    }
    return false;
}

/**
 * @brief The function computes the new angle in respect to the mouse position.
 *
 * @param state The current state of a kite that should be handled.
 * @param camera The camera of the kite scene, used to convert mouse input.
 */
void tkbc_calculate_and_update_face_mouse_angle(Kite_State *state, const Camera2D *camera) {
    if (state->is_rotating) {
        return;
    }

    Kite *kite = state->kite;
    Vector2 face = {
        .x = kite->right.v3.x - kite->left.v1.x,
        .y = kite->right.v3.y - kite->left.v1.y,
    };
    Vector2 mouse_pos = tkbc_scene_mouse_position(camera);
    // A dual line kite rotates around the bottom of its texture, so the
    // direction to the mouse has to be measured from that pivot point.
    // Measuring it from kite->center (which moves around the pivot while
    // rotating) makes the facing angle flip back and forth every frame
    // whenever the mouse is over the texture.
    Vector2 pivot = tkbc_dual_line_bottom_center(kite);
    Vector2 distance_to_mouse = {
        .x = mouse_pos.x - pivot.x,
        .y = mouse_pos.y - pivot.y,
    };
    if (distance_to_mouse.x * distance_to_mouse.x + distance_to_mouse.y * distance_to_mouse.y <= EPSILON * EPSILON) {
        return;
    }
    distance_to_mouse = Vector2Normalize(distance_to_mouse);
    face = Vector2Normalize(face);

    if ((!state->is_mouse_in_dead_zone || !state->is_angle_locked) && !state->is_tip_locked) {
        float angle = Vector2Angle(face, distance_to_mouse) * 180 / PI;
        float result_angle = state->kite->angle - angle - 90;

        if (state->is_kite_reversed) {
            tkbc_kite_update_angle(state->kite, result_angle + 180);
        } else {
            tkbc_kite_update_angle(state->kite, result_angle);
        }
    }
}
