#ifndef TKBC_H_
#define TKBC_H_

#include "../global/tkbc-types.h"
#include "raylib.h"
#include "tkbc-asset-handler.h"

#define TEAL CLITERAL(Color){0, 128, 128, 255}  // Teal

#define ICAREX_white CLITERAL(Color){0xFF, 0xFF, 0xFF, 0xFF}
#define ICAREX_hellgrau CLITERAL(Color){169, 169, 169, 0xFF}
#define ICAREX_dunkelgrau CLITERAL(Color){58, 58, 58, 0xFF}
#define ICAREX_schwarz CLITERAL(Color){0, 0, 0, 0xFF}
#define ICAREX_rot CLITERAL(Color){255, 0, 0, 0xFF}
#define ICAREX_orange CLITERAL(Color){255, 101, 50, 0xFF}
#define ICAREX_gold CLITERAL(Color){204, 153, 0, 0xFF}
#define ICAREX_gelb CLITERAL(Color){255, 204, 50, 0xFF}

#define ICAREX_green CLITERAL(Color){0, 128, 0, 0xFF}
#define ICAREX_cedar CLITERAL(Color){60, 179, 113, 0xFF}

#define ICAREX_teal CLITERAL(Color){0, 153, 153, 0xFF}
#define ICAREX_caribbean CLITERAL(Color){44, 164, 173, 0xFF}
#define ICAREX_slate CLITERAL(Color){70, 130, 180, 79}
#define ICAREX_hellblau CLITERAL(Color){50, 211, 255, 0xFF}

#define ICAREX_blau CLITERAL(Color){30, 144, 255, 0xFF}
#define ICAREX_dunkelblau CLITERAL(Color){0, 0, 205, 0xFF}

#define ICAREX_plum CLITERAL(Color){132, 68, 82, 0xFF}
#define ICAREX_aubergin CLITERAL(Color){102, 0, 80, 0xFF}
#define ICAREX_milkalila1 CLITERAL(Color){147, 95, 255, 0xFF}
#define ICAREX_milkalila2 CLITERAL(Color){114, 84, 154, 0xFF}
#define ICAREX_lila CLITERAL(Color){153, 0, 153, 0xFF}

#define ICAREX_rasberry CLITERAL(Color){255, 0, 129, 0xFF}
#define ICAREX_zartrosa CLITERAL(Color){255, 136, 153, 0xFF}
#define ICAREX_brown CLITERAL(Color){139, 69, 0, 0xFF}

#define ICAREX_neongelb CLITERAL(Color){199, 255, 0, 0xFF}
#define ICAREX_neonorange CLITERAL(Color){255, 65, 0, 0xFF}
#define ICAREX_neongreen CLITERAL(Color){0, 255, 0, 0xFF}

#define TKBC_UI_WHITE ColorBrightness(WHITE, 0)
#define TKBC_UI_SKYBLUE ColorBrightness(SKYBLUE, 0)
#define TKBC_UI_PURPLE ColorBrightness(PURPLE, 0)
#define TKBC_UI_LIGHTGRAY ColorBrightness(LIGHTGRAY, 0)

#define TKBC_UI_TEAL ColorBrightness(TEAL, 0.1)
#define TKBC_UI_GRAY ColorBrightness(GRAY, -0.2)
#define TKBC_UI_RED ColorBrightness(RED, -0.3)
#define TKBC_UI_BLACK ColorBrightness(BLACK, -0.2)

#define ALPHA_RATIO 0.7
#define TKBC_UI_TEAL_ALPHA ColorAlpha(TKBC_UI_TEAL, ALPHA_RATIO)
#define TKBC_UI_PURPLE_ALPHA ColorAlpha(PURPLE, ALPHA_RATIO)
#define TKBC_UI_DARKPURPLE_ALPHA ColorAlpha(DARKPURPLE, ALPHA_RATIO)
#define TKBC_UI_LIGHTGRAY_ALPHA ColorAlpha(LIGHTGRAY, ALPHA_RATIO - 0.2)
#define TKBC_UI_GRAY_ALPHA ColorAlpha(GRAY, ALPHA_RATIO - 0.2)
#define TKBC_UI_BLACK_ALPHA ColorAlpha(BLACK, ALPHA_RATIO - 0.35)
#define TKBC_UI_WHITE_ALPHA ColorAlpha(WHITE, ALPHA_RATIO)

// How strongly the ghost kites are dimmed compared to their original kite.
#define TKBC_GHOST_KITE_DIM 0.6f

#define VECTOR2_FMT "(%f,%f)"
#define Vector2_FMT_ARGS(arg) (float) (arg).x, (float) (arg).y
#define HEX_COLOR_LENGTH 8
#ifndef EPSILON
#define EPSILON 0.001f
#endif  // EPSILON
#define TARGET_FPS 60
#define TARGET_DT (1 / (double) TARGET_FPS)
// #define TARGET_DT 0

#define CLIENT_BASE_ID 10e6

// ===========================================================================
// ===========================================================================
// ========================== KITE DECLARATIONS ==============================
// ===========================================================================
// ===========================================================================

Env *tkbc_init_env(void);
Kite_State tkbc_init_kite(void);
void tkbc_destroy_env(Env *env);
void tkbc_destroy_kite(Kite_State *state);
void tkbc_destroy_kite_array(Kite_States *kite_states);
void tkbc_kite_array_index_rebuild(Kite_States *kite_array);
void tkbc_kite_array_append(Kite_States *kite_array, Kite_State state);
void tkbc_kite_array_truncate(Kite_States *kite_array, size_t new_count);
Kite_State *tkbc_kite_array_find_by_id(Kite_States *kite_array, Id kite_id);
void tkbc_remove_non_script_kites_except(Kite_States *kite_array, size_t kite_id);
bool tkbc_remove_ordered_kite_from_list(Kite_States *kite_array, size_t kite_id);
bool tkbc_remove_unordered_kite_from_list(Kite_States *kite_array, size_t kite_id);

Kite_State *tkbc_update_or_create_ghost_kite(Env *env, Kite_State *target, int64_t source_kite_id, float x, float y,
                                             float angle);
void tkbc_remove_ghost_at(Env *env, size_t index);
void tkbc_clear_ghost_kites(Env *env);
void tkbc_clear_ghost_kites_for_target(Env *env, size_t target_kite_id);
void tkbc_clear_ghost_kites_for_source(Env *env, int64_t source_kite_id);
void tkbc_clear_ghost_kites_for_target_and_source(Env *env, size_t target_kite_id, int64_t source_kite_id);
bool tkbc_kite_array_move(Kite_States *kite_array, size_t from_index, size_t to_index);
void tkbc_kite_array_apply_order(Kite_States *kite_array, const size_t *kite_ids,
                                 const bool *is_start_position_selected, const bool *is_active, size_t count);
size_t tkbc_get_start_position_kite_count(const Kite_States *kite_states);
Vector2 tkbc_calculate_start_position(Env *env, Kite_States *kite_states, size_t window_width, size_t window_height);
void tkbc_kite_array_start_position(Env *env, Kite_States *kite_states, size_t window_width, size_t window_height,
                                    bool set_defaults);

// This is a little bit UI handling so the server should not use that.
#ifndef TKBC_SERVER
void tkbc_file_handler(Env *env);
#endif
bool tkbc_check_collision_point_kite(Vector2 point, Kite *kite, bool is_kite_reversed);
void tkbc_set_kite_defaults(Kite *kite, bool is_generated);
void tkbc_set_kite_state_defaults(Kite_State *state);
void tkbc_set_kite_internals(Kite *kite, float fly_speed, float turn_speed, Color body_color, Color top_color,
                             float overlap, float inner_space, float spread, float width, float height, float angle,
                             Vector2 center, float scale);

// ========================== KITE POSITION ==================================

float tkbc_dual_line_pivot_height(const Kite *kite);
Vector2 tkbc_dual_line_bottom_center(const Kite *kite);
void tkbc_kite_update_internal(Kite *kite);
void tkbc_kite_update_scale(Kite *kite, float scale);
void tkbc_kite_update_position(Kite *kite, const Vector2 *position);
void tkbc_kite_update_angle(Kite *kite, float center_deg_rotation);
void tkbc_center_rotation(Kite *kite, const Vector2 *position, float center_deg_rotation);
void tkbc_tip_rotation(Kite *kite, const Vector2 *position, float tip_deg_rotation, TIP tip);

// ========================== KITE DISPLAY ===================================

void tkbc_camera_sync_viewport(Camera2D *camera, size_t width, size_t height);
void tkbc_draw_kite_with_factor(Kite_State *state, float factor, const Camera2D *camera);
void tkbc_draw_kite(Kite_State *state, const Camera2D *camera);
void tkbc_draw_kite_array(Kite_States kite_states, const Camera2D *camera);
void tkbc_draw_ghost_kites(Env *env);
void tkbc_set_kite_texture_id(Kite *kite, UUID texture_id);
void tkbc_update_kites_for_resize_window(Env *env);

Color tkbc_get_random_color(void);
Font tkbc_load_font_international(const char *font_path);

#endif  // TKBC_H_
