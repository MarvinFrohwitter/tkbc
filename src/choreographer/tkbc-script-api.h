#ifndef TKBC_SCRIPT_API_H_
#define TKBC_SCRIPT_API_H_

// ===========================================================================
// ========================== SCRIPT API =====================================
// ===========================================================================

#include "../global/tkbc-types.h"

#define LIST_OF_API                                                                                                    \
                                                                                                                       \
    X(void *, space_vstrcat_impl_fl, const char *file, const size_t line, Space *space, const char *first, ...)        \
                                                                                                                       \
    X(void, tkbc__script_begin, Env *env)                                                                              \
    X(void, tkbc__script_end, Env *env)                                                                                \
    X(void, tkbc_set_script_name, Script *script, char *name)                                                          \
    X(void, tkbc_set_script_name_if_not_exists, Script *script)                                                        \
    X(const char *, tkbc_script_name, const Script *script)                                                            \
    X(bool, tkbc_configure_kites, Env *env, Kite_Ids kis, Kite_Config first_config, ...)                               \
    X(void, tkbc_script_update_frames, Env *env)                                                                       \
    X(bool, tkbc_script_finished, Env *env)                                                                            \
                                                                                                                       \
    X(Frame *, tkbc__frame_generate, Env *env, Action_Kind kind, Kite_Ids kite_ids, Action raw_action, float duration) \
    X(void, tkbc__set_begin, Env *env)                                                                           \
    X(Frames *, tkbc__register_frames, Env *env, ...)                                                                \
    X(void, tkbc_register_frames_array, Env *env, Frames *frames)                                                      \
    X(Frames *, tkbc_frames_capture_begin, Env *env, Frames_Mode mode)                                                 \
    X(Frames *, tkbc_frames_capture_end, Env *env)                                                                     \
    X(Kite_Ids, tkbc__indexs_append, Space *space, ...)                                                                \
    X(Kite_Ids, tkbc_indexs_range_space, Space *space, int start, int end)                                             \
    X(Kite_Ids, tkbc_indexs_range, int start, int end)                                                                 \
    X(Kite_Ids, tkbc_kite_array_generate, Env *env, size_t kite_count)                                                 \
    X(Frames *, tkbc_script_by_name, Env *env, const char *name)                                                      \
    X(Frames *, tkbc_script_by_name_build, Env *env, const char *name)                                                \
    X(void, tkbc_print_script, FILE *stream, Script *script)                                                           \
    X(void, tkbc_debug_print_and_export_all_scripts, FILE *stream, Env *env, const char *path)                         \
    X(Frames *, tkbc_kite_bezier_quadratic, Env *env, Kite_Ids kite_index_array, Vector2 p1, Vector2 p2, Vector2 p3,  \
      float move_duration, float angle, float rotation_duration)                                                       \
    X(Frames *, tkbc_kite_bezier_cubic, Env *env, Kite_Ids kite_index_array, Vector2 p1, Vector2 p2, Vector2 p3,      \
      Vector2 p4, float move_duration, float angle, float rotation_duration)                                           \
    X(Frames *, tkbc_kite_bezier_quadratic_add, Env *env, Kite_Ids kite_index_array, Vector2 p2, Vector2 p3,          \
      float move_duration, float angle, float rotation_duration)                                                       \
    X(Frames *, tkbc_kite_bezier_cubic_add, Env *env, Kite_Ids kite_index_array, Vector2 p2, Vector2 p3, Vector2 p4,  \
      float move_duration, float angle, float rotation_duration)                                                       \
    X(Frames *, tkbc_kite_bezier_quadratic_build, Env *env, Kite_Ids kite_index_array, Vector2 p1, Vector2 p2,        \
      Vector2 p3, float move_duration, float angle, float rotation_duration)                                           \
    X(Frames *, tkbc_kite_bezier_cubic_build, Env *env, Kite_Ids kite_index_array, Vector2 p1, Vector2 p2, Vector2 p3, \
      Vector2 p4, float move_duration, float angle, float rotation_duration)                                           \
    X(Frames *, tkbc_kite_bezier_quadratic_add_build, Env *env, Kite_Ids kite_index_array, Vector2 p2, Vector2 p3,    \
      float move_duration, float angle, float rotation_duration)                                                       \
    X(Frames *, tkbc_kite_bezier_cubic_add_build, Env *env, Kite_Ids kite_index_array, Vector2 p2, Vector2 p3,         \
      Vector2 p4, float move_duration, float angle, float rotation_duration)

#define X(ret, name, ...) ret name(__VA_ARGS__);
LIST_OF_API
#undef X

// This is manually declared to not inject it to the tcc symbol list and therefore get the new compiled version.
void tkbc__script_input(Env *env);
#define skystep_script void tkbc__script_input(Env *env)
#define script_begin(...)                                                                                         \
    do {                                                                                                               \
        tkbc__script_begin(env);                                                                                       \
        char *tmp = space_vstrcat(&env->scratch_buf_script.space, NULL, ##__VA_ARGS__);                                \
        tkbc_set_script_name(&env->scratch_buf_script, tmp);                                                           \
    } while (0)
#define script_end() tkbc__script_end(env)

// ===========================================================================
// ========================== SCRIPT HANDLER API =============================
// ===========================================================================

#define tkbc_frame_generate(kind, kite_ids, raw_action, duration)                                                      \
    tkbc__frame_generate(env, kind, kite_ids, (Action) raw_action, duration)
#define tkbc_register_frames(env, ...) (tkbc__set_begin(env), tkbc__register_frames(env, __VA_ARGS__, NULL))
// SET works as a statement (registers one parallel block) and as a nested
// expression inside another SET (returns the nested collection). The comma
// operator sequences tkbc__set_begin() before the arguments are evaluated.
#define SET(...) (tkbc__set_begin(env), tkbc__register_frames(env, __VA_ARGS__, NULL))
#define COLLECTION(...) SET(__VA_ARGS__)

// Runs the given SET statements as one SEQUENTIAL chain instead of
// consecutive script blocks, so the chain can be nested inside a SET(...)
// as an element running sequentially in itself but in parallel with its
// siblings. Only meaningful inside SET(...); at the top level a sequence
// of SET statements already runs sequentially.
#define SEQUENCE(...) (tkbc_frames_capture_begin(env, FRAMES_SEQUENTIAL), __VA_ARGS__, tkbc_frames_capture_end(env))

// Expands the named, already finished script (script_end() called) as a
// SEQUENTIAL chain of its blocks: inside SET(...) it runs in parallel with
// its siblings, as a statement its blocks become consecutive script blocks.
#define script_by_name(name) tkbc_script_by_name(env, (name))

#define KITE_QUIT(duration) tkbc_frame_generate(ACTION_KITE_QUIT, ((Kite_Ids){0}), ((Quit_Action){}), (duration))
#define KITE_WAIT(duration) tkbc_frame_generate(ACTION_KITE_WAIT, ((Kite_Ids){0}), ((Wait_Action){}), (duration))
#define KITE_MOVE_ADD(kite_ids, pos_x, pos_y, duration)                                                                \
    tkbc_frame_generate(ACTION_KITE_MOVE_ADD, (kite_ids),                                                              \
                        ((Move_Add_Action){.position.x = (pos_x), .position.y = (pos_y)}), (duration))
#define KITE_MOVE(kite_ids, pos_x, pos_y, duration)                                                                    \
    tkbc_frame_generate(ACTION_KITE_MOVE, (kite_ids), ((Move_Action){.position.x = (pos_x), .position.y = (pos_y)}),   \
                        (duration))
#define KITE_ROTATION_ADD(kite_ids, new_angle, duration)                                                               \
    tkbc_frame_generate(ACTION_KITE_ROTATION_ADD, (kite_ids), ((Rotation_Add_Action){.angle = (new_angle)}), (duration))
#define KITE_ROTATION(kite_ids, new_angle, duration)                                                                   \
    tkbc_frame_generate(ACTION_KITE_ROTATION, (kite_ids), ((Rotation_Action){.angle = (new_angle)}), (duration))
#define KITE_TIP_ROTATION_ADD(kite_ids, new_angle, new_tip, duration)                                                  \
    tkbc_frame_generate(ACTION_KITE_TIP_ROTATION_ADD, (kite_ids),                                                      \
                        ((Tip_Rotation_Add_Action){.angle = (new_angle), .tip = (new_tip)}), (duration))
#define KITE_TIP_ROTATION(kite_ids, new_angle, new_tip, duration)                                                      \
    tkbc_frame_generate(ACTION_KITE_TIP_ROTATION, (kite_ids),                                                          \
                        ((Tip_Rotation_Action){.angle = (new_angle), .tip = (new_tip)}), (duration))

#define tkbc_indexs_append(...) tkbc__indexs_append(&env->_id_space, __VA_ARGS__, SIZE_MAX)
#define ID(...) tkbc_indexs_append(__VA_ARGS__)
#define tkbc_indexs_generate(count) tkbc_indexs_range(0, count)

#define KITE_SET_BEZIER_QUADRATIC(kite_ids, p1, p2, p3, move_duration, angle, rotation_duration)                       \
    tkbc_kite_bezier_quadratic(env, kite_ids, p1, p2, p3, move_duration, angle, rotation_duration)

#define KITE_SET_BEZIER_CUBIC(kite_ids, p1, p2, p3, p4, move_duration, angle, rotation_duration)                       \
    tkbc_kite_bezier_cubic(env, kite_ids, p1, p2, p3, p4, move_duration, angle, rotation_duration)

#define KITE_SET_BEZIER_QUADRATIC_ADD(kite_ids, p2, p3, move_duration, angle, rotation_duration)                       \
    tkbc_kite_bezier_quadratic_add(env, kite_ids, p2, p3, move_duration, angle, rotation_duration)

#define KITE_SET_BEZIER_CUBIC_ADD(kite_ids, p2, p3, p4, move_duration, angle, rotation_duration)                       \
    tkbc_kite_bezier_cubic_add(env, kite_ids, p2, p3, p4, move_duration, angle, rotation_duration)

// ===========================================================================
// ========================== Script Team Figures ============================
// ===========================================================================

typedef enum { LEFT, RIGHT } DIRECTION;
typedef enum { ODD, EVEN } ODD_EVEN;

#define LIST_OF_TEAM_API                                                                                               \
    X(Frames *, tkbc_script_team_roll_two_diffrent_angle, Env *env, Kite_Ids kite_index_array, float radius,               \
      size_t begin_angle_1, size_t end_angle_1, size_t begin_angle_2, size_t end_angle_2, float move_duration_1,       \
      float move_duration_2)                                                                                           \
    X(Frames *, tkbc_script_team_roll_split_up, Env *env, Kite_Ids kite_index_array, ODD_EVEN odd_even, float radius,      \
      size_t begin_angle, size_t end_angle, float move_duration)                                                       \
    X(Frames *, tkbc_script_team_roll_split_down, Env *env, Kite_Ids kite_index_array, ODD_EVEN odd_even, float radius,    \
      size_t begin_angle, size_t end_angle, float move_duration)                                                       \
    X(Frames *, tkbc_script_team_roll_up_anti_clockwise, Env *env, Kite_Ids kite_index_array, float radius,                \
      size_t begin_angle, size_t end_angle, float move_duration)                                                       \
    X(Frames *, tkbc_script_team_roll_up_clockwise, Env *env, Kite_Ids kite_index_array, float radius, size_t begin_angle, \
      size_t end_angle, float move_duration)                                                                           \
    X(Frames *, tkbc_script_team_roll_down_anti_clockwise, Env *env, Kite_Ids kite_index_array, float radius,              \
      size_t begin_angle, size_t end_angle, float move_duration)                                                       \
    X(Frames *, tkbc_script_team_roll_down_clockwise, Env *env, Kite_Ids kite_index_array, float radius,                   \
      size_t begin_angle, size_t end_angle, float move_duration)                                                       \
    X(Frames *, tkbc_script_team_line, Env *env, Kite_Ids kite_index_array, Vector2 position, Vector2 offset,              \
      float h_padding, float move_duration)                                                                            \
    X(Frames *, tkbc_script_team_grid, Env *env, Kite_Ids kite_index_array, Vector2 position, Vector2 offset,              \
      float v_padding, float h_padding, size_t rows, size_t columns, float move_duration)                              \
    X(Frames *, tkbc_script_team_ball, Env *env, Kite_Ids kite_index_array, Vector2 position, Vector2 offset,              \
      float radius, float move_duration, float rotation_duration)                                                      \
    X(Frames *, tkbc_script_team_mountain, Env *env, Kite_Ids kite_index_array, Vector2 position, Vector2 offset,          \
      float v_padding, float h_padding, float move_duration, float rotation_duration)                                  \
    X(Frames *, tkbc_script_team_valley, Env *env, Kite_Ids kite_index_array, Vector2 position, Vector2 offset,            \
      float v_padding, float h_padding, float move_duration, float rotation_duration)                                  \
    X(Frames *, tkbc_script_team_arc, Env *env, Kite_Ids kite_index_array, Vector2 position, Vector2 offset,               \
      float v_padding, float h_padding, float angle, float move_duration, float rotation_duration)                     \
    X(Frames *, tkbc_script_team_mouth, Env *env, Kite_Ids kite_index_array, Vector2 position, Vector2 offset,             \
      float v_padding, float h_padding, float angle, float move_duration, float rotation_duration)                     \
    X(Frames *, tkbc_script_team_box, Env *env, Kite_Ids kite_index_array, DIRECTION direction, float angle,               \
      float box_size, float move_duration, float rotation_duration)                                                    \
    X(Frames *, tkbc_script_team_box_left, Env *env, Kite_Ids kite_index_array, float box_size, float move_duration,       \
      float rotation_duration)                                                                                         \
    X(Frames *, tkbc_script_team_box_right, Env *env, Kite_Ids kite_index_array, float box_size, float move_duration,      \
      float rotation_duration)                                                                                         \
    X(Frames *, tkbc_script_team_split_box_up, Env *env, Kite_Ids kite_index_array, ODD_EVEN odd_even, float box_size,     \
      float move_duration, float rotation_duration)                                                                    \
    X(Frames *, tkbc_script_team_diamond, Env *env, Kite_Ids kite_index_array, DIRECTION direction, float angle,           \
      float box_size, float move_duration, float rotation_duration)                                                    \
    X(Frames *, tkbc_script_team_diamond_left, Env *env, Kite_Ids kite_index_array, float box_size, float move_duration,   \
      float rotation_duration)                                                                                         \
    X(Frames *, tkbc_script_team_diamond_right, Env *env, Kite_Ids kite_index_array, float box_size, float move_duration,  \
      float rotation_duration)

#define X(ret, name, ...) ret name(__VA_ARGS__);
LIST_OF_TEAM_API
#undef X

// Team figures expand into a SEQUENTIAL chain of blocks. Their public calls
// return that chain: inside SET(...) the chain becomes an element running in
// parallel with its siblings, at top level the segments are registered as
// consecutive blocks (the classic statement behaviour). A NULL return means
// the figure could not be built. The TEAM_* macros are the env-implicit
// spellings for use inside SET(...).
#define TEAM_ROLL_TWO_DIFFRENT_ANGLE(kite_index_array, radius, begin_angle_1, end_angle_1, begin_angle_2, end_angle_2, move_duration_1, move_duration_2) tkbc_script_team_roll_two_diffrent_angle(env, kite_index_array, radius, begin_angle_1, end_angle_1, begin_angle_2, end_angle_2, move_duration_1, move_duration_2)
#define TEAM_ROLL_SPLIT_UP(kite_index_array, odd_even, radius, begin_angle, end_angle, move_duration) tkbc_script_team_roll_split_up(env, kite_index_array, odd_even, radius, begin_angle, end_angle, move_duration)
#define TEAM_ROLL_SPLIT_DOWN(kite_index_array, odd_even, radius, begin_angle, end_angle, move_duration) tkbc_script_team_roll_split_down(env, kite_index_array, odd_even, radius, begin_angle, end_angle, move_duration)
#define TEAM_ROLL_UP_ANTI_CLOCKWISE(kite_index_array, radius, begin_angle, end_angle, move_duration) tkbc_script_team_roll_up_anti_clockwise(env, kite_index_array, radius, begin_angle, end_angle, move_duration)
#define TEAM_ROLL_UP_CLOCKWISE(kite_index_array, radius, begin_angle, end_angle, move_duration) tkbc_script_team_roll_up_clockwise(env, kite_index_array, radius, begin_angle, end_angle, move_duration)
#define TEAM_ROLL_DOWN_ANTI_CLOCKWISE(kite_index_array, radius, begin_angle, end_angle, move_duration) tkbc_script_team_roll_down_anti_clockwise(env, kite_index_array, radius, begin_angle, end_angle, move_duration)
#define TEAM_ROLL_DOWN_CLOCKWISE(kite_index_array, radius, begin_angle, end_angle, move_duration) tkbc_script_team_roll_down_clockwise(env, kite_index_array, radius, begin_angle, end_angle, move_duration)
#define TEAM_LINE(kite_index_array, position, offset, h_padding, move_duration) tkbc_script_team_line(env, kite_index_array, position, offset, h_padding, move_duration)
#define TEAM_GRID(kite_index_array, position, offset, v_padding, h_padding, rows, columns, move_duration) tkbc_script_team_grid(env, kite_index_array, position, offset, v_padding, h_padding, rows, columns, move_duration)
#define TEAM_BALL(kite_index_array, position, offset, radius, move_duration, rotation_duration) tkbc_script_team_ball(env, kite_index_array, position, offset, radius, move_duration, rotation_duration)
#define TEAM_MOUNTAIN(kite_index_array, position, offset, v_padding, h_padding, move_duration, rotation_duration) tkbc_script_team_mountain(env, kite_index_array, position, offset, v_padding, h_padding, move_duration, rotation_duration)
#define TEAM_VALLEY(kite_index_array, position, offset, v_padding, h_padding, move_duration, rotation_duration) tkbc_script_team_valley(env, kite_index_array, position, offset, v_padding, h_padding, move_duration, rotation_duration)
#define TEAM_ARC(kite_index_array, position, offset, v_padding, h_padding, angle, move_duration, rotation_duration) tkbc_script_team_arc(env, kite_index_array, position, offset, v_padding, h_padding, angle, move_duration, rotation_duration)
#define TEAM_MOUTH(kite_index_array, position, offset, v_padding, h_padding, angle, move_duration, rotation_duration) tkbc_script_team_mouth(env, kite_index_array, position, offset, v_padding, h_padding, angle, move_duration, rotation_duration)
#define TEAM_BOX(kite_index_array, direction, angle, box_size, move_duration, rotation_duration) tkbc_script_team_box(env, kite_index_array, direction, angle, box_size, move_duration, rotation_duration)
#define TEAM_BOX_LEFT(kite_index_array, box_size, move_duration, rotation_duration) tkbc_script_team_box_left(env, kite_index_array, box_size, move_duration, rotation_duration)
#define TEAM_BOX_RIGHT(kite_index_array, box_size, move_duration, rotation_duration) tkbc_script_team_box_right(env, kite_index_array, box_size, move_duration, rotation_duration)
#define TEAM_SPLIT_BOX_UP(kite_index_array, odd_even, box_size, move_duration, rotation_duration) tkbc_script_team_split_box_up(env, kite_index_array, odd_even, box_size, move_duration, rotation_duration)
#define TEAM_DIAMOND(kite_index_array, direction, angle, box_size, move_duration, rotation_duration) tkbc_script_team_diamond(env, kite_index_array, direction, angle, box_size, move_duration, rotation_duration)
#define TEAM_DIAMOND_LEFT(kite_index_array, box_size, move_duration, rotation_duration) tkbc_script_team_diamond_left(env, kite_index_array, box_size, move_duration, rotation_duration)
#define TEAM_DIAMOND_RIGHT(kite_index_array, box_size, move_duration, rotation_duration) tkbc_script_team_diamond_right(env, kite_index_array, box_size, move_duration, rotation_duration)

#endif  // TKBC_SCRIPT_API_H_
