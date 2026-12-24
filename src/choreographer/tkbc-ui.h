#ifndef TKBC_UI_H
#define TKBC_UI_H

#include "../global/tkbc-types.h"

void tkbc_draw_grid_lines(Env *env);
void tkbc_draw_original_view(Env *env);
void tkbc_draw_ui(Env *env);
bool tkbc_ui_kite_order_popup(Env *env);
void tkbc_remove_kite_by_click_ui(Env *env);
Color tkbc_get_color_from_screen_position(Vector2 position);
Vector2 tkbc_get_position_in_rect(Rectangle rect, float rectangle_scale, Vector2 pos);
void tkbc_ui_post_handler(Env *env);
void tkbc_display_kite_information_text(Env *env, Kite_State *kite_state);
void tkbc_display_kite_information(Env *env);
bool tkbc_kite_speed_sliders_captures_mouse(void);

void tkbc_scrollbar(Scrollbar *scrollbar, Rectangle outer_container, size_t items_height, size_t items_count,
                    size_t screen_items, size_t *top_interaction_box);
bool tkbc_ui_script_menu(Env *env);
bool tkbc_ui_audio_menu(Env *env);
bool tkbc_ui_mic_popup(Env *env);
bool tkbc_ui_script_download_popup(Env *env);
void tkbc_ui_menus_handle_keys(Env *env);
void tkbc_ui_close_menus(Env *env);
void tkbc_ui_open_menus(Env *env);
void tkbc_ui_live_script_editor(Env *env);
bool tkbc_ui_timeline(Env *env, Script_Execution *execution, size_t slot_index, bool first_timeline);
void tkbc_ui_music_bar(Env *env);
void tkbc_ui_bottom_bars_update_visibility(Env *env);
bool tkbc_ui_bottom_bars_suppressed(Env *env);

void tkbc_set_key_or_delete(int *dest_key, const char **dest_str, int key_value);
void tkbc_draw_key_box(Env *env, Rectangle rectangle, Key_Box iteration, size_t cur_major_box);
void tkbc_ui_keymaps(Env *env);

void tkbc_set_input_text_to_hex_color(Text_Input *input, Space *space, Color color);

bool tkbc_is_hex_color_codepoint(int codepoint);
bool tkbc_is_port_number_codepoint(int codepoint);
bool tkbc_is_domain_name_codepoint(int codepoint);
bool tkbc_is_any_ascii_codepoint(int codepoint);
void tkbc_ui_color_picker(Env *env);
void tkbc_set_color_for_selected_kites(Env *env, Color color);
void tkbc_set_texture_for_selected_kites(Env *env, UUID texture_id, bool is_texture_new);
void tkbc_set_colorizer_texture_insted_of_texture_id(Kite_States *kite_array, UUID texture_id, bool is_dual_line);

Rectangle tkbc_draw_shadow(Rectangle shadow, bool is_dual_line);
void tkbc_update_kite_texture(Kite_Texture *kite_texture, Kite_Image kite_image);
void tkbc_update_kite_texture_region(Kite_Texture *kite_texture, Kite_Image kite_image, int x0, int y0, int x1, int y1);
void tkbc_update_kite_image_color(Kite_Image *kite_image, Color old, Color replace);

void tkbc_draw_pannels(Env *env, bool is_dual_line, Rectangle *view_background, float *view_scale, Rectangle color_box);

void tkbc_set_single_pixel_in_kite_image_colorizer(bool is_dual_line, Vector2 p, Color replace);
void tkbc_set_single_pixel_in_kite_image(Kite_Image kite_image, Vector2 p, Color replace);
void tkbc_colorizer(Env *env, bool is_dual_line, Image image, Rectangle collision_rec, float rec_scale,
                    Colorizer_Mode mode);
void tkbc_draw_cursor(Rectangle text_box, Vector2 text_size, size_t padding);
bool tkbc_text_input_reserve(Space *space, Text_Buffer *buffer, size_t needed_count);
void tkbc_text_input_set_text(Text_Input *input, Space *space, const char *str);
void tkbc_text_input_init(Text_Input *input, Space *space, const char *initial);
const char *tkbc_text_input_cstr(const Text_Input *input);
void tkbc_handle_text_input(Text_Input *input, Space *space);
bool tkbc_display_kite_designs(Env *env, Rectangle display_box, float padding);
bool tkbc_import_kite_design_from_file(const char *file_path, bool is_dual_line);
void tkbc_display_color_pallet(Env *env, Rectangle display_box, float circle_radius, float padding);
void tkbc_draw_circle_with_x(Vector2 center, float radius, Color color);
void tkbc_draw_circle_with_down_arrow(Vector2 center, float radius, Color color);
void tkbc_draw_circle_with_up_arrow(Vector2 center, float radius, Color color);
void tkbc_draw_circle_with_plus(Vector2 center, float radius, Color color);
void tkbc_draw_circle_with_pen(Vector2 center, float radius, Color color);
void tkbc_draw_circle_with_arrow(Vector2 center, float radius, Color color);
void tkbc_draw_circle_with_kite(Env *env, Vector2 center, float radius, Color color);
void tkbc_draw_circle_with_check_box(Vector2 center, float radius, bool enabled, Color color);
bool tkbc_activate_script_text_input(Text_Input *input, void *data);
void tkbc_draw_tool_tip(Env *env, Font font, Vector2 mouse, float width, float height, const char *text, int font_size,
                        float spacing, float padding);
void tkbc_BeginScissorMode(Rectangle box);


#endif  // TKBC_UI_H
