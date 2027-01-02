#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../../external/profiler/profiler.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include "raylib.h"
#include "rlgl.h"
#include "tkbc-input-handler.h"
#include "tkbc-keymaps.h"
#include "tkbc-kite-recorder.h"
#include "tkbc-mic-recorder.h"
#include "tkbc-script-api.h"
#include "tkbc-script-converter.h"
#include "tkbc-script-handler.h"
#include "tkbc-sound-handler.h"
#include "tkbc-ui.h"
#include "tkbc.h"

#include "tkbc-asset-handler.h"

extern Assets assets;
extern bool offline_mode;

/* Draws the tooltip requested via tkbc_draw_tool_tip() during this frame, if
 * any. Defined below next to tkbc_draw_tool_tip(); tkbc_draw_ui() flushes it
 * before returning so only one tooltip is displayed per frame. */
static void tkbc_flush_tool_tip(Env *env);

/* Typography and spacing parameters of the live editor layout. */
#define TKBC_LIVE_EDITOR_HEADER_FONT_SIZE 26
#define TKBC_LIVE_EDITOR_SECTION_FONT_SIZE 22
#define TKBC_LIVE_EDITOR_TITLE_FONT_SIZE 20
#define TKBC_LIVE_EDITOR_INPUT_FONT_SIZE 20
#define TKBC_LIVE_EDITOR_BUTTON_FONT_SIZE 18
#define TKBC_LIVE_EDITOR_LABEL_FONT_SIZE 16
#define TKBC_LIVE_EDITOR_LIST_LABEL_FONT_SIZE 16

#define TKBC_LIVE_EDITOR_TEXT_SPACING 2
#define TKBC_LIVE_EDITOR_COMPACT_TEXT_SPACING 1
#define TKBC_LIVE_EDITOR_TITLE_SPACING TKBC_LIVE_EDITOR_TEXT_SPACING
#define TKBC_LIVE_EDITOR_LABEL_SPACING TKBC_LIVE_EDITOR_COMPACT_TEXT_SPACING

#define TKBC_LIVE_EDITOR_LABEL_GAP_RATIO 0.1f

/* Panel geometry shared by the live editor widgets. Keep the corner radius
 * small so the backgrounds read as rectangles instead of pills. */
#define TKBC_LIVE_EDITOR_PANEL_ROUNDNESS 0.5f
#define TKBC_LIVE_EDITOR_PANEL_CORNER_SEGMENTS 10.0f

/* Initial values used when a new action is started. */
#define TKBC_LIVE_EDITOR_DEFAULT_DURATION "1"
#define TKBC_LIVE_EDITOR_DEFAULT_VALUE "0"

/**
 * @brief Checks whether one of the two colorizers is currently active.
 */
static bool tkbc_any_colorizer_active(Env *env) {
    return env->colorizer || env->colorizer_111;
}

/**
 * @brief Checks whether the colorizer for the given kite design type is active.
 */
static bool tkbc_is_colorizer_active(Env *env, bool is_dual_line) {
    return is_dual_line ? env->colorizer_111 : env->colorizer;
}

/**
 * @brief Activates one colorizer and deactivates the other one.
 *
 * Only one colorizer can be displayed and edited at a time.
 */
static void tkbc_activate_colorizer(Env *env, bool is_dual_line) {
    env->colorizer = !is_dual_line;
    env->colorizer_111 = is_dual_line;
}

/**
 * @brief Returns the enum id of the filled panel a colorizer starts from.
 */
static Asset_Id_Kind tkbc_colorizer_filled_panel_id(bool is_dual_line) {
    return is_dual_line ? IMAGE_111_FILLED_PANEL : IMAGE_CE_NG_FILLED_PANEL;
}

/**
 * @brief Returns the first panel that belongs to a colorizer's design type.
 */
static size_t tkbc_colorizer_panel_begin(bool is_dual_line) {
    return is_dual_line ? IMAGE_111_PANNEL_PARTS_BEGIN : IMAGE_PANNEL_PARTS_BEGIN;
}

/**
 * @brief Returns the last panel that belongs to a colorizer's design type.
 */
static size_t tkbc_colorizer_panel_end(bool is_dual_line) {
    return is_dual_line ? IMAGE_PANNEL_PARTS_END : IMAGE_CE_NG_PANNEL_PARTS_END;
}

/**
 * @brief Checks whether a panel should be skipped while colorizing.
 *
 * The filled panel is never paintable. The skeleton is skipped in SELECT_PANEL
 * mode, which keeps the original behavior of both modes.
 */
static bool tkbc_skip_colorizer_panel(bool is_dual_line, size_t panel, bool is_select_panel_mode) {
    if (is_dual_line) {
        return panel == IMAGE_111_FILLED_PANEL || (is_select_panel_mode && panel == IMAGE_111_SKELETON);
    }

    if (panel == IMAGE_CE_NG_FILLED_PANEL) {
        return true;
    }
    return is_select_panel_mode && panel == IMAGE_CE_NG_SKELETON;
}

/**
 * @brief Resets a colorizer image back to its filled panel.
 */
static void tkbc_reset_colorizer(bool is_dual_line) {
    Asset *colorizer = tkbc_get_colorizer_asset(is_dual_line);
    Image filled = _tkbc_get_asset_image(tkbc_colorizer_filled_panel_id(is_dual_line)).as.image;
    Image dst = colorizer->as.kite_image.normal;

    if (!tkbc_is_same_image(dst, filled)) {
        assert(dst.width == filled.width && dst.height == filled.height);
        assert(dst.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        assert(filled.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        // The buffers never change size; reusing the existing one avoids a
        // full-size UnloadImage()/ImageCopy() pair on every reset.
        memcpy(dst.data, filled.data, (size_t) dst.width * (size_t) dst.height * 4);
        tkbc_update_kite_texture(&colorizer->as.kite_texture, colorizer->as.kite_image);
    }
}

/**
 * @brief Draws and handles one COLORIZER / RESET button of the color picker.
 */
static void tkbc_draw_colorizer_button(Env *env, Rectangle button, bool is_dual_line, Vector2 mouse, int font_size) {
    if (CheckCollisionPointRec(mouse, button)) {
        if (!env->color_picker_window_picking) {
            DrawRectangleRounded(button, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
        }
    } else {
        DrawRectangleRounded(button, 1, 10, TKBC_UI_TEAL_ALPHA);
    }

    if (!env->color_picker_window_picking && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
        CheckCollisionPointRec(mouse, button)) {
        DrawRectangleRounded(button, 1, 10, TKBC_UI_PURPLE_ALPHA);
        if (!tkbc_is_colorizer_active(env, is_dual_line)) {
            tkbc_activate_colorizer(env, is_dual_line);
        } else {
            tkbc_reset_colorizer(is_dual_line);
        }
    }

    const char *label = "RESET";
    if (!tkbc_is_colorizer_active(env, is_dual_line)) {
        label = is_dual_line ? "Dualline" : "Quadline";
    }

    const float spacing = 2;
    int label_font_size = font_size;
    Vector2 text_size = tkbc_reduce_str_to_fit_box(env->font, label, &label_font_size, spacing, button);
    Vector2 p = {
        .x = button.x + button.width * 0.5f - text_size.x * 0.5f,
        .y = button.y + button.height * 0.5f - text_size.y * 0.5f,
    };
    tkbc_BeginScissorMode(button);
    DrawTextEx(env->font, label, p, label_font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();
}

/**
 * @brief This function draws a grid of lines in the background so that when flying a kite you can orient yourself on
 * that. It is also useful for scripts to get and understanding of a correct position.
 *
 * @param env The global state of the application.
 */
void tkbc_draw_grid_lines(Env *env) {
    tkbc_draw_original_view(env);

    if (tkbc_check_keymaps_full(env->keymaps, KMH_SHOW_GRID_LINES, KEY_MAP_CHECK_KEY_PRESSED)) {
        env->show_grid_lines = !env->show_grid_lines;
    }

    if (!env->show_grid_lines) {
        return;
    }

    Color color = GRAY;
    float thick = 1;

    size_t segment_width;
    size_t segment_height;
    segment_width = segment_height = (size_t) env->vanilla_kite->width >> 1;

    if (segment_width == 0 || segment_height == 0) {
        return;
    }

    // Draw over the currently visible part of the scene, not just the original
    // window-sized area, so the grid follows panning and zooming.
    Vector2 top_left = GetScreenToWorld2D((Vector2){0, 0}, env->camera);
    Vector2 bottom_right =
        GetScreenToWorld2D((Vector2){(float) tkbc_get_screen_width(), (float) tkbc_get_screen_height()}, env->camera);

    // Lay the grid out from the original scene center so the red/green lines
    // are the actual middle grid lines instead of a separate overlay.
    float first_x = env->grid_center.x + floorf((top_left.x - env->grid_center.x) / segment_width) * segment_width;
    float last_x = env->grid_center.x + ceilf((bottom_right.x - env->grid_center.x) / segment_width) * segment_width;
    float first_y = env->grid_center.y + floorf((top_left.y - env->grid_center.y) / segment_height) * segment_height;
    float last_y = env->grid_center.y + ceilf((bottom_right.y - env->grid_center.y) / segment_height) * segment_height;

    // Guard against drawing an unreasonable number of lines for very small
    // kite widths combined with a zoomed out view.
    if ((last_x - first_x) / segment_width > 2048 || (last_y - first_y) / segment_height > 2048) {
        return;
    }

    for (float x = first_x; x <= last_x; x += segment_width) {
        Vector2 start_position = {.x = x, .y = top_left.y};
        Vector2 end_position = {.x = x, .y = bottom_right.y};
        DrawLineEx(start_position, end_position, thick, color);
    }

    for (float y = first_y; y <= last_y; y += segment_height) {
        Vector2 start_position = {.x = top_left.x, .y = y};
        Vector2 end_position = {.x = bottom_right.x, .y = y};
        DrawLineEx(start_position, end_position, thick, color);
    }

    // Mark the center of the original view so it stays recognizable after
    // panning and zooming. Keep the lines equally thick on screen at any zoom.
    float center_thick = 2.0f / env->camera.zoom;
    DrawLineEx((Vector2){top_left.x, env->grid_center.y}, (Vector2){bottom_right.x, env->grid_center.y}, center_thick,
               RED);
    DrawLineEx((Vector2){env->grid_center.x, top_left.y}, (Vector2){env->grid_center.x, bottom_right.y}, center_thick,
               GREEN);
}

/**
 * @brief Draws a rectangle around the area that was visible in the original
 * view, so it stays recognizable after panning and zooming out. Toggled with
 * F4 (KMH_SHOW_ORIGINAL_VIEW), like the grid lines are toggled with F2.
 * Must be called between BeginMode2D/EndMode2D so the rectangle follows the
 * camera like the grid lines do.
 *
 * @param env The global state of the application.
 */
void tkbc_draw_original_view(Env *env) {

    if (tkbc_check_keymaps_full(env->keymaps, KMH_SHOW_ORIGINAL_VIEW, KEY_MAP_CHECK_KEY_PRESSED)) {
        env->show_original_view = !env->show_original_view;
    }

    if (!env->show_original_view) {
        return;
    }

    // Envs created before a window existed (tests, server) have no original
    // view to draw.
    if (env->original_view.width <= 0 || env->original_view.height <= 0) {
        return;
    }

    // Keep the border equally thick on screen at any zoom, like the grid
    // center lines.
    float thick = env->camera.zoom > 0 ? 2.0f / env->camera.zoom : 2.0f;
    DrawRectangleLinesEx(env->original_view, thick, VIOLET);
}

/**
 * @brief The function wraps all the UI-elements to a single draw handler that
 * computes the position and size of the UI-components.
 *
 * @param env The global state of the application.
 */
/**
 * @brief Draws the profiler overlay in the top-left corner: zones sorted by
 * average time (descending), each with a bar scaled to the slowest zone and
 * colored by severity, plus avg/last/max ms and the call count. Stats decay
 * smoothly every second while shown; see profiler.h.
 *
 * @param env The global state of the application (font).
 */
/**
 * @brief Formats a millisecond value with adaptive precision: sub-millisecond
 * zones keep 3 decimals instead of collapsing to 0.00, large values drop
 * decimals they no longer need (e.g. 0.123 / 1.23 / 12.3 / 123).
 *
 * @param buf Destination buffer.
 * @param size Destination buffer size.
 * @param ms The value to format.
 */
static void tkbc_profiler_format_ms(char *buf, size_t size, double ms) {
    if (ms < 1.0) {
        snprintf(buf, size, "%.3f", ms);
    } else if (ms < 10.0) {
        snprintf(buf, size, "%.2f", ms);
    } else if (ms < 100.0) {
        snprintf(buf, size, "%.1f", ms);
    } else {
        snprintf(buf, size, "%.0f", ms);
    }
}

static void tkbc_ui_draw_profiler(Env *env) {
    if (!tkbc_profiler_is_enabled()) {
        return;
    }
    tkbc_profiler_update();

    // Compact to zones that recorded calls in this window, then sort by
    // average time so the hottest zone is always on top.
    Tkbc_Prof_Stat stats[64];
    size_t count = tkbc_profiler_get_stats(stats, 64);
    size_t shown = 0;
    for (size_t i = 0; i < count; ++i) {
        if (stats[i].calls > 0) {
            stats[shown++] = stats[i];
        }
    }
    for (size_t i = 1; i < shown; ++i) {
        Tkbc_Prof_Stat key = stats[i];
        size_t j = i;
        while (j > 0 && stats[j - 1].avg_ms < key.avg_ms) {
            stats[j] = stats[j - 1];
            j -= 1;
        }
        stats[j] = key;
    }

    const size_t max_rows = 20;
    size_t rows = shown < max_rows ? shown : max_rows;

    const float font_size = 15.0f;
    const float spacing = 1.0f;
    const float padding = 10.0f;
    const float name_width = 195.0f;
    const float bar_width = 110.0f;
    const float column_gap = 12.0f;
    const float title_height = font_size + 8.0f;
    const float line_height = font_size + 5.0f;

    // Fixed panel width: deriving it from the current numbers made the
    // background resize (flicker) whenever a value changed width. The
    // height follows the number of currently visible zones (capped at
    // max_rows, beyond which the list scrolls); with decayed stats zones
    // fade in/out smoothly instead of popping at a hard reset.
    const float panel_width = 700.0f;
    size_t height_rows = shown < max_rows ? shown : max_rows;
    if (height_rows == 0) {
        height_rows = 1;
    }
    const float panel_height =
        padding * 2.0f + title_height + 6.0f + line_height * (float) (1 + height_rows + 1);

    // The panel can be dragged around by its title bar.
    static float panel_x = 10.0f;
    static float panel_y = 36.0f;
    static bool dragging = false;
    static Vector2 drag_offset = {0};
    Vector2 mouse = GetMousePosition();
    Rectangle title_bar = {panel_x, panel_y, panel_width, padding + title_height};
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, title_bar)) {
        dragging = true;
        drag_offset = (Vector2){mouse.x - panel_x, mouse.y - panel_y};
    }
    if (dragging && !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        dragging = false;
    }
    if (dragging) {
        panel_x = mouse.x - drag_offset.x;
        panel_y = mouse.y - drag_offset.y;
    }
    float max_x = fmaxf(0.0f, (float) env->window_width - panel_width);
    float max_y = fmaxf(0.0f, (float) env->window_height - panel_height);
    panel_x = fminf(fmaxf(panel_x, 0.0f), max_x);
    panel_y = fminf(fmaxf(panel_y, 0.0f), max_y);
    if (dragging) {
        SetMouseCursor(MOUSE_CURSOR_RESIZE_ALL);
    } else if (CheckCollisionPointRec(mouse, title_bar)) {
        SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
    } else {
        SetMouseCursor(MOUSE_CURSOR_DEFAULT);
    }

    // Zone list scrolling uses the shared app scrollbar widget (see the
    // tkbc_scrollbar call before the row loop), with this persistent offset.
    static Scrollbar profiler_scrollbar = {0};
    static size_t profiler_top = 0;

    float x = panel_x + padding;
    float y = panel_y + padding;
    const float roundness = 0.08f;

    // Title strip (the drag handle) is darker than the rest of the panel.
    // Both areas are drawn as the same full-panel rounded rect (identical
    // corner radius top and bottom), with the body color clipped by a
    // scissor to below the divider: a separate strip rect would get a
    // different absolute radius (raylib scales rounding by rect height)
    // and its corners would poke out of the panel curve.
    float divider_y = panel_y + padding + title_height - 4.0f;
    DrawRectangleRounded((Rectangle){panel_x, panel_y, panel_width, panel_height}, roundness, 10,
                         CLITERAL(Color){0, 0, 0, 205});
    BeginScissorMode((int) panel_x, (int) divider_y, (int) panel_width,
                     (int) (panel_y + panel_height - divider_y));
    DrawRectangleRounded((Rectangle){panel_x, panel_y, panel_width, panel_height}, roundness, 10,
                         CLITERAL(Color){0, 0, 0, 150});
    EndScissorMode();
    DrawRectangleRoundedLinesEx((Rectangle){panel_x, panel_y, panel_width, panel_height}, roundness, 10, 1.0f,
                                TKBC_UI_TEAL_ALPHA);

    DrawTextEx(env->font, "PROFILER", (Vector2){x, y}, font_size + 1.0f, spacing, TKBC_UI_TEAL);
    char hint[32] = {0};
    snprintf(hint, sizeof(hint), "%zu zones", shown);
    Vector2 hint_size = MeasureTextEx(env->font, hint, font_size, spacing);
    DrawTextEx(env->font, hint, (Vector2){x + panel_width - padding * 2.0f - hint_size.x, y}, font_size, spacing,
               TKBC_UI_LIGHTGRAY);
    y += title_height - 4.0f;
    DrawLineEx((Vector2){x, y}, (Vector2){x + panel_width - padding * 2.0f, y}, 1.0f, TKBC_UI_TEAL_ALPHA);
    y += 6.0f;

    // Fixed value columns: header labels and row values are right-aligned
    // per column, and the separators are vertical lines at fixed x, so the
    // columns stay aligned regardless of the proportional font. The rows
    // themselves only carry numbers.
    const float col_widths[3] = {78.0f, 78.0f, 84.0f};
    const float col_gap_x = 10.0f;
    float col_x[4] = {0};
    col_x[0] = x + name_width + column_gap + bar_width + column_gap;
    for (size_t c = 1; c < 4; ++c) {
        col_x[c] = col_x[c - 1] + col_widths[c - 1] + col_gap_x;
    }
    const char *labels[3] = {"avg ms", "last ms", "max ms"};
    for (size_t c = 0; c < 3; ++c) {
        float tw = MeasureTextEx(env->font, labels[c], font_size, spacing).x;
        DrawTextEx(env->font, labels[c], (Vector2){col_x[c] + col_widths[c] - tw, y}, font_size, spacing,
                   TKBC_UI_LIGHTGRAY);
    }
    DrawTextEx(env->font, "calls", (Vector2){col_x[3], y}, font_size, spacing, TKBC_UI_LIGHTGRAY);
    y += line_height;
    float rows_start_y = y;
    float rows_bottom = rows_start_y + line_height * (float) height_rows;
    for (size_t c = 0; c < 3; ++c) {
        float sep_x = col_x[c] + col_widths[c] + col_gap_x / 2.0f;
        DrawLineEx((Vector2){sep_x, rows_start_y - line_height - 2.0f}, (Vector2){sep_x, rows_bottom - 2.0f}, 1.0f,
                   ColorAlpha(TKBC_UI_WHITE, 0.25f));
    }

    if (rows == 0) {
        DrawTextEx(env->font, "no zones recorded yet", (Vector2){x, y}, font_size, spacing, TKBC_UI_LIGHTGRAY);
        return;
    }

    // Shared app scrollbar: click/drag the handle, click-hold the empty
    // track to keep scrolling that way, or use the wheel over the list.
    // Updates profiler_top, which the rows below are drawn from.
    {
        Rectangle rows_area = {panel_x, rows_start_y, panel_width, line_height * (float) height_rows};
        tkbc_scrollbar(&profiler_scrollbar, rows_area, (size_t) line_height, shown, rows, &profiler_top);
    }

    // Formatted after the scrollbar update so texts and names use the
    // same scroll offset within this frame.
    char col_texts[20][3][24] = {0};
    for (size_t i = 0; i < rows; ++i) {
        char avg[16] = {0};
        char last[16] = {0};
        char max[16] = {0};
        tkbc_profiler_format_ms(avg, sizeof(avg), stats[profiler_top + i].avg_ms);
        tkbc_profiler_format_ms(last, sizeof(last), stats[profiler_top + i].last_ms);
        tkbc_profiler_format_ms(max, sizeof(max), stats[profiler_top + i].max_ms);
        snprintf(col_texts[i][0], sizeof(col_texts[i][0]), "%s ms", avg);
        snprintf(col_texts[i][1], sizeof(col_texts[i][1]), "%s ms", last);
        snprintf(col_texts[i][2], sizeof(col_texts[i][2]), "%s ms", max);
    }

    double max_avg = stats[0].avg_ms;
    for (size_t i = 0; i < rows; ++i) {
        size_t idx = profiler_top + i;
        if (i % 2 == 0) {
            // Row boxes end before the scrollbar (plus a small gap).
            DrawRectangleRounded((Rectangle){x, y - 1.0f,
                                             panel_width - padding * 2.0f - profiler_scrollbar.base.width - 4.0f,
                                             line_height - 2.0f},
                                 roundness, 10, ColorAlpha(TKBC_UI_WHITE, 0.06f));
        }
        DrawTextEx(env->font, stats[idx].name, (Vector2){x, y}, font_size, spacing, TKBC_UI_WHITE);

        float bar_x = x + name_width + column_gap;
        DrawRectangleRounded((Rectangle){bar_x, y + 2.0f, bar_width, font_size - 5.0f}, roundness, 10,
                             CLITERAL(Color){70, 70, 70, 200});
        if (max_avg > 0.0 && stats[idx].avg_ms > 0.0) {
            float fill = bar_width * (float) (stats[idx].avg_ms / max_avg);
            if (fill < 2.0f) {
                fill = 2.0f;
            }
            Color bar_color = TKBC_UI_TEAL;
            if (stats[idx].avg_ms >= 8.0) {
                bar_color = TKBC_UI_RED;
            } else if (stats[idx].avg_ms >= 4.0) {
                bar_color = ORANGE;
            } else if (stats[idx].avg_ms >= 1.0) {
                bar_color = YELLOW;
            }
            DrawRectangleRounded((Rectangle){bar_x, y + 2.0f, fill, font_size - 5.0f}, roundness, 10, bar_color);
        }

        for (size_t c = 0; c < 3; ++c) {
            float tw = MeasureTextEx(env->font, col_texts[i][c], font_size, spacing).x;
            DrawTextEx(env->font, col_texts[i][c], (Vector2){col_x[c] + col_widths[c] - tw, y}, font_size, spacing,
                       TKBC_UI_WHITE);
        }
        char calls_buf[32] = {0};
        snprintf(calls_buf, sizeof(calls_buf), "x%llu", stats[idx].calls);
        DrawTextEx(env->font, calls_buf, (Vector2){col_x[3], y}, font_size, spacing, TKBC_UI_WHITE);
        y += line_height;
    }

    // Footer at the fixed bottom slot of the reserved row area, so its
    // position does not jump when zones enter/leave the visible set.
    float footer_y = rows_start_y + line_height * (float) height_rows;
    if (shown > max_rows) {
        char range[64] = {0};
        snprintf(range, sizeof(range), "zones %zu-%zu of %zu (scroll)", profiler_top + 1, profiler_top + rows,
                 shown);
        DrawTextEx(env->font, range, (Vector2){x, footer_y}, font_size, spacing, TKBC_UI_LIGHTGRAY);
    } else {
        DrawTextEx(env->font, "drag title bar to move", (Vector2){x, footer_y}, font_size, spacing,
                   TKBC_UI_LIGHTGRAY);
    }
}

void tkbc_draw_ui(Env *env) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("draw ui");
    env->window_height = tkbc_get_screen_height();
    env->window_width = tkbc_get_screen_width();

    if (env->window_width == 0 || env->window_height == 0) {
        goto flush;
    }

    if (env->live_editor.active) {
        // The live editor is a modal window: while it is open no other UI
        // element (including the script menu) receives input or is drawn.
        tkbc_ui_live_script_editor(env);
        goto flush;
    }

    if (env->kite_order_popup.active) {
        // The kite order popup is modal too: it is the only UI drawn (and
        // the only one receiving input) until it closes.
        tkbc_ui_kite_order_popup(env);
        goto flush;
    }

    if (env->mic_popup.active) {
        // The microphone selection popup (audio menu plus button) is modal
        // as well: only it is drawn (and receives input) until a microphone
        // is picked or it is cancelled. The menus stay open underneath.
        tkbc_ui_mic_popup(env);
        goto flush;
    }

    if (env->script_download_popup.active) {
        // The script download format popup (script menu DOWNLOAD button)
        // is modal too: only it is drawn (and receives input) until a
        // format is picked or it is cancelled. The menus stay open
        // underneath, with the download selection kept until the pick.
        tkbc_ui_script_download_popup(env);
        goto flush;
    }

    // Refresh the hover timeout once per frame, before any bottom bar is drawn,
    // so the timeline, music bar, transport buttons and bracket all share the
    // same visibility state.
    tkbc_ui_bottom_bars_update_visibility(env);

    if ((env->frames || !tkbc_uuid_is_nil(env->server_script_id) || env->script_executions.count > 0) &&
        !(env->menus_interaction || env->keymaps_interaction)) {
        // One or more scripts are currently executing: draw one timeline
        // bar per execution, stacked above the music bars.
        Tkbc_Prof_Token prof_timelines = tkbc_profiler_begin("timelines");

        if (env->script_executions.count > 0) {
            // Iterate over a snapshot of the execution ids with snapshot
            // slots taken at frame start. Clicking a bar's X button removes
            // its execution mid-frame; without the snapshot the next
            // execution would shift into the removed bar's slot and the
            // same still-pressed mouse button would immediately hit its X
            // button too, removing script after script in one click. With
            // snapshot slots the remaining bars keep their frame-start
            // positions for this frame and compact again next frame.
            UUIDs snapshot = {0};
            for (size_t i = 0; i < env->script_executions.count; ++i) {
                tkbc_dap(&snapshot, env->script_executions.elements[i].script_id);
            }
            for (size_t slot = 0; slot < snapshot.count; ++slot) {
                Script_Execution *execution = tkbc_find_script_execution(env, snapshot.elements[slot]);
                if (execution) {
                    tkbc_ui_timeline(env, execution, slot, slot == 0);
                }
            }
            free(snapshot.elements);
        } else if (!tkbc_uuid_is_nil(env->server_script_id)) {
            // Legacy mirror without an entry (directly set server view).
            Script_Execution legacy = {0};
            legacy.script_id = env->server_script_id;
            legacy.finished = env->script_finished;
            legacy.frames_index = env->server_script_frames_index;
            legacy.frames_count = env->server_script_frames_count;
            legacy.elapsed = env->server_script_elapsed;
            legacy.duration = env->server_script_duration;
            legacy.times_valid = env->server_script_times_valid;
            legacy.mirror_only = true;
            tkbc_ui_timeline(env, &legacy, 0, true);
        } else if (env->frames && env->script) {
            // Legacy loaded script without an entry (directly loaded).
            Script_Execution legacy = {0};
            legacy.script_id = env->script->id;
            legacy.finished = env->script_finished;
            legacy.frames_index = env->frames->frames_index;
            legacy.frames_count = env->script->count;
            tkbc_ui_timeline(env, &legacy, 0, true);
        }
        tkbc_profiler_end(prof_timelines);
    }

    if (!tkbc_ui_bottom_bars_suppressed(env)) {
        tkbc_ui_music_bar(env);
    }

    if (!env->rendering) {
        Color color = TKBC_UI_TEAL;
        int fps = GetFPS();
        if (fps < 25) {
            color = TKBC_UI_PURPLE;
        }

        char buf[16] = {0};
        sprintf(buf, "%2i FPS", fps);
        Vector2 p = {
            .x = env->window_width / 2.0f,
            .y = 10,
        };
        DrawTextEx(env->font, buf, p, 20, 2, color);
    }

    // The script and audio menus are one shared unit: this handles their
    // visibility keys (TAB toggles both, ESC hides both) exactly once per
    // frame, before either menu is drawn. Each menu keeps its own
    // selection/scroll state, only the open/closed state is shared.
    tkbc_ui_menus_handle_keys(env);

    if (env->scripts_parsed) {
        Tkbc_Prof_Token prof_script_menu = tkbc_profiler_begin("script menu");
        tkbc_ui_script_menu(env);
        tkbc_profiler_end(prof_script_menu);
    }

    // The audio menu mirrors the script menu on the right side of the screen.
    {
        Tkbc_Prof_Token prof_audio_menu = tkbc_profiler_begin("audio menu");
        tkbc_ui_audio_menu(env);
        tkbc_profiler_end(prof_audio_menu);
    }

    if (!env->menus_interaction) {
        if (!tkbc_any_colorizer_active(env)) {
            tkbc_ui_keymaps(env);
        }
        tkbc_ui_color_picker(env);
    }

    if (!env->keymaps_interaction && !env->menus_interaction) {
        tkbc_display_kite_information(env);
    }

    // ALT + right click on a kite opens the kite order popup; drawn last so
    // it is on top of every other UI element in the frame it opens.
    tkbc_ui_kite_order_popup(env);

    // Only now, after every UI element of this frame, draw the one tooltip
    // requested during it (see tkbc_draw_tool_tip()).
flush:
    tkbc_profiler_end(prof);
    if (IsKeyPressed(KEY_F10)) {
        tkbc_profiler_set_enabled(!tkbc_profiler_is_enabled());
    }
    tkbc_ui_draw_profiler(env);
    tkbc_flush_tool_tip(env);
}

void tkbc_remove_kite_by_click_ui(Env *env) {
    Vector2 mouse = tkbc_scene_mouse_position(&env->camera);
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *ks = &env->kite_array.elements[i];
        if (ks->is_script_kite) continue;
        if (tkbc_check_collision_point_kite(mouse, ks->kite, ks->is_kite_reversed)) {
            tkbc_remove_unordered_kite_from_list(&env->kite_array, ks->kite_id);
            return;
        }
    }

    for (size_t i = 0; i < env->ghost_kites.count; ++i) {
        Kite_State *ks = &env->ghost_kites.elements[i];
        if (tkbc_check_collision_point_kite(mouse, ks->kite, ks->is_kite_reversed)) {
            tkbc_remove_unordered_kite_from_list(&env->ghost_kites, ks->kite_id);
            return;
        }
    }
}

/**
 * @brief Closes the kite order popup and drops every in-progress drag state.
 *
 * @param popup The kite order popup to close.
 */
static void tkbc_kite_order_popup_close(Kite_Order_Popup *popup) {
    popup->active = false;
    popup->drag_index = -1;
    popup->drag_active = false;
    popup->drag_target_index = -1;
    popup->drag_insert_before = false;
    popup->drag_scroll_time = 0.0f;
    popup->scrollbar.interaction = false;
}

/**
 * @brief Checks whether ALT + right click just hit a kite. Alt is otherwise
 * reserved for camera control, so this never fights the mouse/flight input,
 * and no other modal UI may be open at the same time.
 *
 * @param env The global state of the application.
 * @param kite_index Receives the index of the clicked kite in env->kite_array.
 * @return True if a kite was clicked, otherwise false.
 */
static bool tkbc_kite_order_popup_find_clicked_kite(Env *env, size_t *kite_index) {
    if (!tkbc_alt_is_down() || !IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        return false;
    }
    if (env->live_editor.active || env->menus_interaction || env->keymaps_interaction ||
        tkbc_any_colorizer_active(env)) {
        return false;
    }

    // Kites are drawn in array order, so the last hit in the array is the
    // topmost (visible) kite under the mouse.
    Vector2 mouse = tkbc_scene_mouse_position(&env->camera);
    for (ssize_t i = (ssize_t) env->kite_array.count - 1; i >= 0; --i) {
        Kite_State *state = &env->kite_array.elements[i];
        if (state->kite && tkbc_check_collision_point_kite(mouse, state->kite, state->is_kite_reversed)) {
            *kite_index = (size_t) i;
            return true;
        }
    }
    return false;
}

/**
 * @brief Returns the kite row under the mouse, or -1 when the pointer is
 * outside the visible part of the kite list.
 */
static ssize_t tkbc_kite_order_popup_hovered_row(Rectangle list, float row_height, size_t top, size_t count,
                                                 size_t screen_items, Vector2 mouse) {
    if (!CheckCollisionPointRec(mouse, list) || row_height <= 0.0f) {
        return -1;
    }
    size_t visible_row = (size_t) ((mouse.y - list.y) / row_height);
    if (visible_row >= screen_items) {
        return -1;
    }
    size_t index = top + visible_row;
    return index < count ? (ssize_t) index : -1;
}

/**
 * @brief Advances an in-progress kite row drag (left mouse button, like the
 * row handling around it), applying the reorder of the real kite array when
 * the button is released over a valid target row.
 */
static void tkbc_kite_order_popup_update_drag(Env *env, Rectangle list, float row_height, size_t screen_items,
                                              Vector2 mouse) {
    Kite_Order_Popup *popup = &env->kite_order_popup;
    if (popup->drag_index < 0) {
        return;
    }
    if (popup->drag_index >= (ssize_t) env->kite_array.count) {
        popup->drag_index = -1;
        popup->drag_active = false;
        popup->drag_target_index = -1;
        return;
    }

    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        if (!popup->drag_active) {
            Vector2 delta = {mouse.x - popup->drag_start.x, mouse.y - popup->drag_start.y};
            const float drag_threshold = row_height * 0.2f;
            if (sqrtf(delta.x * delta.x + delta.y * delta.y) < drag_threshold) {
                return;
            }
            popup->drag_active = true;
        }

        const size_t count = env->kite_array.count;
        // Dragging against a list edge keeps scrolling so rows outside the
        // visible part stay reachable as drop targets.
        if (CheckCollisionPointRec(mouse, list) && count > screen_items) {
            popup->drag_scroll_time += tkbc_get_frame_time();
            if (popup->drag_scroll_time >= 0.08f) {
                popup->drag_scroll_time = 0.0f;
                if (mouse.y < list.y + row_height && popup->top > 0) {
                    popup->top -= 1;
                } else if (mouse.y > list.y + list.height - row_height && popup->top + screen_items < count) {
                    popup->top += 1;
                }
            }
        } else {
            popup->drag_scroll_time = 0.0f;
        }

        ssize_t hovered = tkbc_kite_order_popup_hovered_row(list, row_height, popup->top, count, screen_items, mouse);
        if (hovered < 0) {
            popup->drag_target_index = -1;
            return;
        }
        size_t visible_row = (size_t) hovered - popup->top;
        float row_top = list.y + visible_row * row_height;
        popup->drag_target_index = hovered;
        popup->drag_insert_before = (mouse.y - row_top) < (row_height - 4.0f) * 0.5f;
        return;
    }

    if (IsMouseButtonUp(MOUSE_BUTTON_LEFT)) {
        if (popup->drag_active && popup->drag_target_index >= 0 && popup->drag_target_index != popup->drag_index) {
            size_t from = (size_t) popup->drag_index;
            size_t insert = (size_t) popup->drag_target_index + (popup->drag_insert_before ? 0 : 1);
            // The insert index counts in the array before the move; dropping
            // right after itself collapses back to the dragged kite's index.
            size_t to = insert > from ? insert - 1 : insert;
            if (to != from && tkbc_kite_array_move(&env->kite_array, from, to)) {
                env->kite_array_order_pending = true;
            }
        }
        popup->drag_index = -1;
        popup->drag_active = false;
        popup->drag_target_index = -1;
        popup->drag_insert_before = false;
        popup->drag_scroll_time = 0.0f;
    }
}

/**
 * @brief Draws a small eye icon used as the per-kite visibility toggle in the
 * kite order popup.
 *
 * @param center The center of the icon circle.
 * @param radius The radius of the icon circle.
 * @param visible Whether the kite is currently visible (open eye vs slashed).
 * @param color The fill color of the circle.
 */
static void tkbc_draw_circle_with_eye(Vector2 center, float radius, bool visible, Color color) {
    DrawCircleV(center, radius, color);

    const float w = radius * 0.55f;
    const float h = radius * 0.30f;
    const int segments = 12;
    for (int i = 0; i < segments; ++i) {
        float t0 = (float) i / (float) segments;
        float t1 = (float) (i + 1) / (float) segments;
        float x0 = -w + 2.0f * w * t0;
        float x1 = -w + 2.0f * w * t1;
        // Parabolic eyelids: y = h * (1 - (x/w)^2)
        float y0 = h * (1.0f - (x0 * x0) / (w * w));
        float y1 = h * (1.0f - (x1 * x1) / (w * w));
        DrawLineEx((Vector2){center.x + x0, center.y - y0}, (Vector2){center.x + x1, center.y - y1}, 1.5f,
                   TKBC_UI_BLACK);
        DrawLineEx((Vector2){center.x + x0, center.y + y0}, (Vector2){center.x + x1, center.y + y1}, 1.5f,
                   TKBC_UI_BLACK);
    }

    if (visible) {
        DrawCircleV(center, radius * 0.16f, TKBC_UI_BLACK);
    } else {
        // Hidden: draw a pupil and a slash through the eye.
        DrawCircleLines((int) center.x, (int) center.y, radius * 0.16f, TKBC_UI_BLACK);
        DrawLineEx((Vector2){center.x - w * 0.75f, center.y + h * 1.15f},
                   (Vector2){center.x + w * 0.75f, center.y - h * 1.15f}, 1.5f, TKBC_UI_BLACK);
    }
}

/**
 * @brief Draws a small record-dot icon used as the per-kite recording toggle
 * in the kite order popup. A filled inner dot means the kite is tracked by
 * script recording (when visible); an empty ring means it is excluded.
 *
 * @param center The center of the icon circle.
 * @param radius The radius of the icon circle.
 * @param enabled Whether the kite is tracked by script recording.
 * @param color The fill color of the circle.
 */
static void tkbc_draw_circle_with_record_dot(Vector2 center, float radius, bool enabled, Color color) {
    DrawCircleV(center, radius, color);
    if (enabled) {
        DrawCircleV(center, radius * 0.32f, TKBC_UI_RED);
        DrawCircleLines((int) center.x, (int) center.y, radius * 0.32f, TKBC_UI_BLACK);
    } else {
        DrawCircleLines((int) center.x, (int) center.y, radius * 0.32f, TKBC_UI_BLACK);
        DrawLineEx((Vector2){center.x - radius * 0.32f, center.y + radius * 0.32f},
                   (Vector2){center.x + radius * 0.32f, center.y - radius * 0.32f}, 1.5f, TKBC_UI_BLACK);
    }
}

/**
 * @brief Draws a kite's texture as an icon in the row's swatch area.
 *
 * Only texture kites get an icon: a kite whose body color is BLANK is drawn
 * from its texture asset in the scene (see tkbc_draw_kite()), so a blank
 * swatch would otherwise show nothing. The whole texture is scaled down
 * preserving its aspect ratio to fit the given box, which the caller keeps
 * inside the row rectangle, so the icon is never bigger than the entry.
 * A kite whose texture asset is not (yet) known or usable draws nothing
 * here and the caller falls back to the plain color swatch.
 *
 * @param kite The kite whose texture should be drawn.
 * @param box The area (inside the row) the icon should fit into.
 * @return True if the texture icon was drawn, otherwise false.
 */
static bool tkbc_kite_order_popup_draw_texture_swatch(Kite *kite, Rectangle box) {
    if (!kite || !ColorIsEqual(kite->body_color, BLANK)) {
        return false;
    }

    // tkbc_get_kite_texture() asserts on a missing or non-design asset, so
    // the texture id of a kite that is still waiting for its design transfer
    // must be resolved defensively here.
    Asset *asset = tkbc_find_asset_from_id(kite->texture_id);
    if (!asset || asset->type != ASSETS_KITE_DESIGN) {
        return false;
    }

    Texture2D texture = tkbc_get_kite_texture(asset);
    if (!IsTextureValid(texture) || texture.width <= 0 || texture.height <= 0) {
        return false;
    }

    const float scale = fminf(box.width / texture.width, box.height / texture.height);
    Rectangle dest = {
        box.x + (box.width - texture.width * scale) / 2.0f,
        box.y + (box.height - texture.height * scale) / 2.0f,
        texture.width * scale,
        texture.height * scale,
    };
    Rectangle source = {0, 0, (float) texture.width, (float) texture.height};
    DrawTexturePro(texture, source, dest, (Vector2){0}, 0.0f, WHITE);
    return true;
}

/**
 * @brief Draws and handles the kite order popup. ALT + right click on a kite
 * opens it at the mouse; it lists every kite of the internal kite array in
 * array order. Rows can be dragged (left mouse button) to reorder the
 * array, each row's checkbox toggles whether the kite is respected by
 * tkbc_kite_array_start_position() when ENTER is pressed, the eye toggle
 * before the swatch shows/hides the kite (is_active), and the list scrolls
 * with the mouse wheel and its scrollbar. Clicking a row highlights it (and
 * the kite clicked in the scene to open the popup is highlighted on open).
 * ESC, the close button or a click outside closes it. Every change is
 * applied to the local array immediately (see env->kite_array_order_pending
 * for the online sync).
 *
 * @param env The global state of the application.
 * @return True while the popup is active (modal), otherwise false.
 */
bool tkbc_ui_kite_order_popup(Env *env) {
    bool ok = true;
    Kite_Order_Popup *popup = &env->kite_order_popup;
    const float padding = 12.0f;
    const float row_height = 36.0f;
    const float header_height = 36.0f;
    const float footer_height = 38.0f;
    const float panel_roundness = 0.5f;
    const float panel_corner_segments = 10.0f;
    Vector2 mouse = GetMousePosition();

    size_t clicked_index = 0;
    bool just_opened = false;
    if (!popup->active) {
        if (!tkbc_kite_order_popup_find_clicked_kite(env, &clicked_index)) {
            return false;
        }
        popup->active = true;
        just_opened = true;
        popup->anchor_kite_id = env->kite_array.elements[clicked_index].kite_id;
        popup->base.x = mouse.x;
        popup->base.y = mouse.y;
        popup->top = 0;
        popup->drag_index = -1;
        popup->drag_active = false;
        popup->drag_target_index = -1;
        popup->drag_insert_before = false;
        popup->drag_scroll_time = 0.0f;
        popup->scrollbar.interaction = false;
    }

    const size_t count = env->kite_array.count;
    const float width = fminf(560.0f, fmaxf((float) env->window_width - 2 * padding, 0.0f));
    const float max_height =
        fmaxf((float) env->window_height - 2 * padding, header_height + footer_height + row_height);
    size_t max_rows = (size_t) ((max_height - header_height - footer_height) / row_height);
    if (max_rows == 0) {
        max_rows = 1;
    }
    size_t screen_items = count < max_rows ? count : max_rows;
    if (screen_items == 0) {
        screen_items = 1;  // All kites vanished while open; keep a visible empty list.
    }
    if (just_opened && clicked_index >= screen_items) {
        popup->top = clicked_index - screen_items + 1;
    }

    popup->base.width = width;
    popup->base.height = header_height + screen_items * row_height + footer_height;
    float max_x = (float) env->window_width - width - padding;
    if (max_x < padding) {
        max_x = padding;
    }
    float max_y = (float) env->window_height - popup->base.height - padding;
    if (max_y < padding) {
        max_y = padding;
    }
    popup->base.x = tkbc_clamp(popup->base.x, padding, max_x);
    popup->base.y = tkbc_clamp(popup->base.y, padding, max_y);
    Rectangle base = popup->base;
    tkbc_BeginScissorMode(base);

    const float close_radius = header_height * 0.3f;
    Vector2 close_center = {base.x + base.width - padding - close_radius, base.y + header_height / 2};
    bool close_hovered = CheckCollisionPointCircle(mouse, close_center, close_radius);

    if (IsKeyPressed(KEY_ESCAPE)) {
        tkbc_kite_order_popup_close(popup);
        check_return(false);
    }
    if (close_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        tkbc_kite_order_popup_close(popup);
        check_return(false);
    }
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(mouse, base)) {
        tkbc_kite_order_popup_close(popup);
        check_return(false);
    }

    DrawRectangleRounded(base, 0.05f, panel_corner_segments, TKBC_UI_BLACK_ALPHA);
    DrawRectangleRoundedLinesEx(base, 0.05f, panel_corner_segments, 2, TKBC_UI_WHITE);

    DrawTextEx(env->font, "KITE ORDER", (Vector2){base.x + padding, base.y + (header_height - 22.0f) / 2}, 22, 2,
               TKBC_UI_WHITE);
    tkbc_draw_circle_with_x(close_center, close_radius, close_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA);

    Rectangle list_base = {
        base.x + padding,
        base.y + header_height,
        fmaxf(base.width - 2 * padding, 0.0f),
        screen_items * row_height,
    };
    tkbc_scrollbar(&popup->scrollbar, list_base, row_height, count, screen_items, &popup->top);
    Rectangle list_content = {
        list_base.x,
        list_base.y,
        fmaxf(list_base.width - popup->scrollbar.base.width - padding, 0.0f),
        list_base.height,
    };
    tkbc_kite_order_popup_update_drag(env, list_content, row_height, screen_items, mouse);

    tkbc_BeginScissorMode(list_content);
    if (count == 0) {
        DrawTextEx(env->font, "No kites", (Vector2){list_content.x + padding, list_content.y + padding}, 18, 2,
                   TKBC_UI_WHITE);
    }
    for (size_t i = popup->top; i < count && i < popup->top + screen_items; ++i) {
        Kite_State *state = &env->kite_array.elements[i];
        Rectangle row = {
            list_content.x,
            list_content.y + (i - popup->top) * row_height,
            list_content.width,
            row_height - 4.0f,
        };
        bool drag_source = popup->drag_active && popup->drag_index == (ssize_t) i;
        bool drop_target = popup->drag_active && popup->drag_target_index == (ssize_t) i;
        bool row_hovered = CheckCollisionPointRec(mouse, row);
        bool anchored = state->kite_id == popup->anchor_kite_id;

        if (drag_source) {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_DARKPURPLE_ALPHA);
        } else if (drop_target && !popup->drag_insert_before) {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_TEAL_ALPHA);
        } else if (anchored) {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_TEAL_ALPHA);
        } else if (row_hovered) {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_DARKPURPLE_ALPHA);
        } else {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_GRAY_ALPHA);
        }
        if (anchored && !drag_source) {
            DrawRectangleRoundedLinesEx(row, panel_roundness, panel_corner_segments, 2, TKBC_UI_TEAL);
        }
        if (drop_target) {
            float line_y = popup->drag_insert_before ? row.y : row.y + row.height;
            DrawLineEx((Vector2){row.x, line_y}, (Vector2){row.x + row.width, line_y}, 3, TKBC_UI_PURPLE);
        }
        if (drag_source) {
            DrawRectangleRoundedLinesEx(row, panel_roundness, panel_corner_segments, 2, TKBC_UI_WHITE);
        }

        float check_radius = row.height * 0.35f;
        Vector2 check_center = {row.x + padding + check_radius, row.y + row.height / 2};
        bool check_hovered = CheckCollisionPointCircle(mouse, check_center, check_radius);
        tkbc_draw_circle_with_check_box(check_center, check_radius, state->is_start_position_selected, TKBC_UI_WHITE);
        // The checkbox takes precedence over starting a drag on this row.
        if (check_hovered && !popup->drag_active && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            state->is_start_position_selected = !state->is_start_position_selected;
            env->kite_array_order_pending = true;
        }

        char label[96];
        snprintf(label, sizeof(label), "%zu. Kite %zu%s%s%s", i + 1, state->kite_id,
                 state->is_script_kite ? " (script)" : "", state->is_active ? "" : " (hidden)",
                 state->is_record_enabled ? "" : " (not tracked)");

        // The swatch area at the right end of the row: wide/high enough for a
        // readable texture icon, but kept inside the row with a small inset
        // so the icon is never bigger than the entry itself.
        const float swatch_width = 78.0f;
        Rectangle swatch_box = {
            row.x + row.width - padding - swatch_width,
            row.y + 3.0f,
            swatch_width,
            row.height - 6.0f,
        };
        Vector2 swatch_center = {swatch_box.x + swatch_box.width / 2, row.y + row.height / 2};

        // Visibility toggle sits between the label and the swatch.
        float vis_radius = row.height * 0.32f;
        Vector2 vis_center = {swatch_box.x - padding - vis_radius, row.y + row.height / 2};
        bool vis_hovered = CheckCollisionPointCircle(mouse, vis_center, vis_radius);
        tkbc_draw_circle_with_eye(vis_center, vis_radius, state->is_active,
                                  vis_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA);
        if (vis_hovered && !popup->drag_active && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            state->is_active = !state->is_active;
            state->is_kite_input_handler_active = false;

            if (state->is_active && !state->is_script_kite) {
                state->is_kite_input_handler_active = true;
            }
            env->kite_array_order_pending = true;
        }

        // Recording toggle sits left of the eye. It only affects tracking
        // while the kite is visible and a recording is running.
        Vector2 rec_center = {vis_center.x - padding - vis_radius * 2.0f, row.y + row.height / 2};
        bool rec_hovered = CheckCollisionPointCircle(mouse, rec_center, vis_radius);
        bool rec_armed = state->is_active && state->is_record_enabled;
        tkbc_draw_circle_with_record_dot(rec_center, vis_radius, rec_armed,
                                         rec_hovered ? TKBC_UI_DARKPURPLE_ALPHA
                                                     : (state->is_active ? TKBC_UI_TEAL_ALPHA : TKBC_UI_GRAY_ALPHA));
        if (rec_hovered && !popup->drag_active && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            state->is_record_enabled = !state->is_record_enabled;
        }

        if (!popup->drag_active && row_hovered && !check_hovered && !vis_hovered && !rec_hovered &&
            IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            popup->anchor_kite_id = state->kite_id;
            popup->drag_index = (ssize_t) i;
            popup->drag_active = false;
            popup->drag_target_index = -1;
            popup->drag_insert_before = false;
            popup->drag_start = mouse;
            popup->drag_scroll_time = 0.0f;
        }

        Rectangle label_box = {
            check_center.x + check_radius + padding,
            row.y,
            fmaxf(rec_center.x - vis_radius - padding - (check_center.x + check_radius + padding), 0.0f),
            row.height,
        };
        int label_font_size = 18;
        Vector2 label_size = tkbc_reduce_str_to_fit_box(env->font, label, &label_font_size, 2, label_box);
        tkbc_BeginScissorMode(label_box);
        DrawTextEx(env->font, label, (Vector2){label_box.x, row.y + row.height / 2 - label_size.y / 2}, label_font_size,
                   2, state->is_active ? TKBC_UI_BLACK : TKBC_UI_LIGHTGRAY);
        EndScissorMode();

        // A blank swatch means a texture kite: show its texture scaled down
        // as an icon instead of an empty circle, with no circle around it.
        // Only the plain color swatches keep their circle (fill + outline).
        bool texture_swatch_drawn = state->kite && tkbc_kite_order_popup_draw_texture_swatch(state->kite, swatch_box);
        if (!texture_swatch_drawn) {
            Color swatch = (state->kite && state->kite->body_color.a > 0) ? state->kite->body_color : BLANK;
            DrawCircleV(swatch_center, 8.0f, swatch);
            DrawCircleLines((int) swatch_center.x, (int) swatch_center.y, 8.0f, TKBC_UI_BLACK);
        }
    }
    EndScissorMode();

    const char *hint = "Drag to reorder - checkbox: ENTER - rec: track - eye: visible";
    Rectangle hint_box = {
        base.x + padding,
        base.y + base.height - footer_height + 2.0f,
        fmaxf(base.width - 2 * padding, 0.0f),
        footer_height - 4.0f,
    };
    int hint_font_size = 16;
    Vector2 hint_size = tkbc_reduce_str_to_fit_box(env->font, hint, &hint_font_size, 1, hint_box);
    DrawTextEx(env->font, hint, (Vector2){hint_box.x, hint_box.y + hint_box.height / 2 - hint_size.y / 2},
               hint_font_size, 1, TKBC_UI_LIGHTGRAY);

check:
    EndScissorMode();
    return ok;
}

static size_t tkbc_ui_menu_screen_items(Env *env);

/**
 * @brief Draws and handles the microphone selection popup opened by the audio
 * menu's plus button. It lists every capture device miniaudio enumerates
 * (the system default is marked), scrollable like the other lists. Picking
 * a device creates a new mic placeholder track with its own timeline (ready
 * to record into) and closes the menus so that timeline is reachable right
 * away. ESC, the close button or a click outside cancels without creating
 * anything; REFRESH re-enumerates the devices.
 *
 * @param env The global state of the application.
 * @return True while the popup is active (modal), otherwise false.
 */
bool tkbc_ui_mic_popup(Env *env) {
    bool ok = true;
    Mic_Popup *popup = &env->mic_popup;
    if (!popup->active) {
        return false;
    }

    const float padding = 12.0f;
    const float row_height = 36.0f;
    const float header_height = 36.0f;
    const float footer_height = 38.0f;
    const float panel_roundness = 0.5f;
    const float panel_corner_segments = 10.0f;
    Vector2 mouse = GetMousePosition();

    const size_t count = popup->devices.count;
    const float width = fminf(420.0f, fmaxf((float) env->window_width - 2 * padding, 0.0f));
    const float max_height =
        fmaxf((float) env->window_height - 2 * padding, header_height + footer_height + row_height);
    size_t max_rows = (size_t) ((max_height - header_height - footer_height) / row_height);
    if (max_rows == 0) {
        max_rows = 1;
    }
    size_t screen_items = count < max_rows ? count : max_rows;
    if (screen_items == 0) {
        screen_items = 1;  // Keep one visible row for the empty/status text.
    }

    popup->base.width = width;
    popup->base.height = header_height + screen_items * row_height + footer_height;
    float max_x = (float) env->window_width - width - padding;
    if (max_x < padding) {
        max_x = padding;
    }
    float max_y = (float) env->window_height - popup->base.height - padding;
    if (max_y < padding) {
        max_y = padding;
    }
    popup->base.x = tkbc_clamp(popup->base.x, padding, max_x);
    popup->base.y = tkbc_clamp(popup->base.y, padding, max_y);
    Rectangle base = popup->base;
    tkbc_BeginScissorMode(base);

    const float close_radius = header_height * 0.3f;
    Vector2 close_center = {base.x + base.width - padding - close_radius, base.y + header_height / 2};
    bool close_hovered = CheckCollisionPointCircle(mouse, close_center, close_radius);

    if (IsKeyPressed(KEY_ESCAPE)) {
        tkbc_mic_popup_close(env);
        check_return(false);
    }
    if (close_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        tkbc_mic_popup_close(env);
        check_return(false);
    }
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(mouse, base)) {
        tkbc_mic_popup_close(env);
        check_return(false);
    }

    const float roundness = 0.1f;
    DrawRectangleRounded(base, roundness, panel_corner_segments, TKBC_UI_BLACK_ALPHA);
    DrawRectangleRoundedLinesEx(base, roundness, panel_corner_segments, 2, TKBC_UI_WHITE);

    DrawTextEx(env->font, "SELECT MICROPHONE", (Vector2){base.x + padding, base.y + (header_height - 22.0f) / 2}, 22, 2,
               TKBC_UI_WHITE);
    tkbc_draw_circle_with_x(close_center, close_radius, close_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA);

    Rectangle list_base = {
        base.x + padding,
        base.y + header_height,
        fmaxf(base.width - 2 * padding, 0.0f),
        screen_items * row_height,
    };
    tkbc_scrollbar(&popup->scrollbar, list_base, row_height, count, screen_items, &popup->top);
    Rectangle list_content = {
        list_base.x,
        list_base.y,
        fmaxf(list_base.width - popup->scrollbar.base.width - padding, 0.0f),
        list_base.height,
    };

    bool picked = false;
    tkbc_BeginScissorMode(list_content);
    if (count == 0) {
        const char *text = popup->status[0] != '\0' ? popup->status : "No microphone found";
        DrawTextEx(env->font, text, (Vector2){list_content.x + padding, list_content.y + padding}, 18, 2,
                   TKBC_UI_WHITE);
    }
    for (size_t i = popup->top; i < count && i < popup->top + screen_items; ++i) {
        Rectangle row = {
            list_content.x,
            list_content.y + (i - popup->top) * row_height,
            list_content.width,
            row_height - 4.0f,
        };
        bool row_hovered = CheckCollisionPointRec(mouse, row);
        if (row_hovered) {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_DARKPURPLE_ALPHA);
        } else {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_GRAY_ALPHA);
        }

        if (row_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            // The placeholder copies the device name, so it can be created
            // before the popup (and its device list) is torn down below.
            if (tkbc_mic_create_track(env, popup->devices.elements[i].name)) {
                picked = true;
            }
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_PURPLE_ALPHA);
            break;
        }

        char label[288];
        snprintf(label, sizeof(label), "%s%s", popup->devices.elements[i].name,
                 popup->devices.elements[i].is_default ? " (default)" : "");
        Rectangle label_box = {
            row.x + padding,
            row.y,
            fmaxf(row.width - 2 * padding, 0.0f),
            row.height,
        };
        int label_font_size = 18;
        Vector2 label_size = tkbc_reduce_str_to_fit_box(env->font, label, &label_font_size, 2, label_box);
        tkbc_BeginScissorMode(label_box);
        DrawTextEx(env->font, label, (Vector2){label_box.x, row.y + row.height / 2 - label_size.y / 2}, label_font_size,
                   2, TKBC_UI_WHITE);
        EndScissorMode();
    }
    EndScissorMode();

    if (picked) {
        // The new placeholder is the last track: select it in the audio
        // menu and scroll the list so it becomes visible there too, then
        // close the menus (shared with the script menu) so the new
        // timeline the recording controls live on shows immediately.
        size_t new_index = env->music_tracks.count - 1;
        for (size_t i = 0; i < env->music_tracks.count; ++i) {
            env->music_tracks.elements[i].selected = false;
        }
        env->music_tracks.elements[new_index].selected = true;
        env->audio_menu_mouse_interaction = true;
        env->audio_menu_mouse_interaction_box = (long) new_index;
        env->audio_menu_selection_anchor = -1;
        size_t menu_items = tkbc_ui_menu_screen_items(env);
        env->audio_menu_top_interaction_box =
            env->music_tracks.count > menu_items ? env->music_tracks.count - menu_items : 0;

        tkbc_mic_popup_close(env);
        tkbc_ui_close_menus(env);
        check_return(false);
    }

    {
        Rectangle refresh = {
            base.x + padding,
            base.y + base.height - footer_height + 6.0f,
            92.0f,
            footer_height - 12.0f,
        };
        bool refresh_hovered = CheckCollisionPointRec(mouse, refresh);
        if (refresh_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            DrawRectangleRounded(refresh, panel_roundness, panel_corner_segments, TKBC_UI_PURPLE_ALPHA);
            // Re-enumeration replaces the device list; it is only read
            // again on the next frame.
            tkbc_mic_enumerate(env);
        } else if (refresh_hovered) {
            DrawRectangleRounded(refresh, panel_roundness, panel_corner_segments, TKBC_UI_DARKPURPLE_ALPHA);
        } else {
            DrawRectangleRounded(refresh, panel_roundness, panel_corner_segments, TKBC_UI_TEAL_ALPHA);
        }
        const char *refresh_label = "REFRESH";
        int refresh_font_size = 16;
        Vector2 refresh_size = tkbc_reduce_str_to_fit_box(env->font, refresh_label, &refresh_font_size, 1, refresh);
        DrawTextEx(env->font, refresh_label,
                   (Vector2){refresh.x + refresh.width / 2 - refresh_size.x / 2,
                             refresh.y + refresh.height / 2 - refresh_size.y / 2},
                   refresh_font_size, 1, TKBC_UI_WHITE);

        const char *hint = popup->status[0] != '\0' ? popup->status : "Click a microphone - ESC cancels";
        Rectangle hint_box = {
            refresh.x + refresh.width + padding,
            refresh.y,
            fmaxf(base.x + base.width - padding - (refresh.x + refresh.width + padding), 0.0f),
            refresh.height,
        };
        int hint_font_size = 16;
        Vector2 hint_size = tkbc_reduce_str_to_fit_box(env->font, hint, &hint_font_size, 1, hint_box);
        DrawTextEx(env->font, hint, (Vector2){hint_box.x, hint_box.y + hint_box.height / 2 - hint_size.y / 2},
                   hint_font_size, 1, popup->status[0] != '\0' ? TKBC_UI_RED : TKBC_UI_LIGHTGRAY);
    }

check:
    EndScissorMode();
    return ok;
}

// Defined below with the script menu selection helpers; the download
// popup's pick action clears the selection like the DOWNLOAD button used
// to right after writing the files.
static void tkbc_script_menu_remove_all_selected_targets(Env *env);

/**
 * @brief Opens the script download format popup at the current mouse
 * position, like the microphone popup is anchored at its opening click.
 *
 * @param env The global state of the application.
 */
static void tkbc_script_download_popup_open(Env *env) {
    if (env == NULL) return;
    Script_Download_Popup *popup = &env->script_download_popup;
    Vector2 mouse = GetMousePosition();
    popup->base.x = 0;
    popup->base.y = mouse.y;
    popup->active = true;
}

/**
 * @brief Closes the script download format popup without downloading.
 * The script menu selection is kept, so another button (or DOWNLOAD
 * again) can still act on it.
 *
 * @param env The global state of the application.
 */
static void tkbc_script_download_popup_close(Env *env) {
    if (env == NULL) return;
    env->script_download_popup.active = false;
}

/**
 * @brief Draws the script download format popup opened by the script
 * menu's DOWNLOAD button, styled like the microphone selection popup:
 * black panel with a white outline, header with close button, one row
 * per choice and a hint footer. The first row downloads every selected
 * script as a .kite file, the second as a .c file using the script C
 * API; either way all selected scripts end up in the same format.
 * ESC, the close button or a click outside cancels without downloading.
 *
 * @param env The global state of the application.
 * @return True while the popup is active (modal), otherwise false.
 */
bool tkbc_ui_script_download_popup(Env *env) {
    bool ok = true;
    Script_Download_Popup *popup = &env->script_download_popup;
    if (!popup->active) {
        return false;
    }

    const float padding = 12.0f;
    const float row_height = 36.0f;
    const float header_height = 36.0f;
    const float footer_height = 38.0f;
    const float panel_roundness = 0.5f;
    const float panel_corner_segments = 10.0f;
    Vector2 mouse = GetMousePosition();

    static const struct {
        const char *label;
        Script_Download_Format format;
    } options[] = {
        {".kite file", SCRIPT_DOWNLOAD_DOT_KITE},
        {".c file", SCRIPT_DOWNLOAD_DOT_C},
    };
    const size_t count = ARRAY_LENGTH(options);

    const float width = fminf(420.0f, fmaxf((float) env->window_width - 2 * padding, 0.0f));
    popup->base.width = width;
    popup->base.height = header_height + count * row_height + footer_height;
    float max_x = (float) env->window_width - width - padding;
    if (max_x < padding) {
        max_x = padding;
    }
    float max_y = (float) env->window_height - popup->base.height - padding;
    if (max_y < padding) {
        max_y = padding;
    }
    popup->base.x = tkbc_clamp(popup->base.x, padding, max_x);
    popup->base.y = tkbc_clamp(popup->base.y, padding, max_y);
    Rectangle base = popup->base;
    tkbc_BeginScissorMode(base);

    const float close_radius = header_height * 0.3f;
    Vector2 close_center = {base.x + base.width - padding - close_radius, base.y + header_height / 2};
    bool close_hovered = CheckCollisionPointCircle(mouse, close_center, close_radius);

    if (IsKeyPressed(KEY_ESCAPE)) {
        tkbc_script_download_popup_close(env);
        check_return(false);
    }
    if (close_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        tkbc_script_download_popup_close(env);
        check_return(false);
    }
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(mouse, base)) {
        tkbc_script_download_popup_close(env);
        check_return(false);
    }

    const float roundness = 0.1f;
    DrawRectangleRounded(base, roundness, panel_corner_segments, TKBC_UI_BLACK_ALPHA);
    DrawRectangleRoundedLinesEx(base, roundness, panel_corner_segments, 2, TKBC_UI_WHITE);

    DrawTextEx(env->font, "SELECT DOWNLOAD FORMAT", (Vector2){base.x + padding, base.y + (header_height - 22.0f) / 2},
               22, 2, TKBC_UI_WHITE);
    tkbc_draw_circle_with_x(close_center, close_radius, close_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA);

    Rectangle list_content = {
        base.x + padding,
        base.y + header_height,
        fmaxf(base.width - 2 * padding, 0.0f),
        count * row_height,
    };

    bool picked = false;
    Script_Download_Format picked_format = SCRIPT_DOWNLOAD_DOT_KITE;
    tkbc_BeginScissorMode(list_content);
    for (size_t i = 0; i < count; ++i) {
        Rectangle row = {
            list_content.x,
            list_content.y + i * row_height,
            list_content.width,
            row_height - 4.0f,
        };
        bool row_hovered = CheckCollisionPointRec(mouse, row);
        if (row_hovered) {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_DARKPURPLE_ALPHA);
        } else {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_GRAY_ALPHA);
        }

        if (row_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            picked = true;
            picked_format = options[i].format;
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_PURPLE_ALPHA);
            break;
        }

        Rectangle label_box = {
            row.x + padding,
            row.y,
            fmaxf(row.width - 2 * padding, 0.0f),
            row.height,
        };
        int label_font_size = 18;
        Vector2 label_size = tkbc_reduce_str_to_fit_box(env->font, options[i].label, &label_font_size, 2, label_box);
        tkbc_BeginScissorMode(label_box);
        DrawTextEx(env->font, options[i].label, (Vector2){label_box.x, row.y + row.height / 2 - label_size.y / 2},
                   label_font_size, 2, TKBC_UI_WHITE);
        EndScissorMode();
    }
    EndScissorMode();

    if (picked) {
        // Download every selected script in the picked format, then clear
        // the selection exactly like the DOWNLOAD button did before the
        // popup existed.
        tkbc_make_dir_recursive_if_not_existis(env->tkbc_dir);
        tkbc_download_all_selected_scripts(env, picked_format);

        tkbc_script_menu_remove_all_selected_targets(env);
        env->script_menu_mouse_interaction_box = -1;
        env->script_menu_mouse_interaction = false;
        env->script_menu_selection_anchor = -1;

        tkbc_script_download_popup_close(env);
        check_return(false);
    }

    {
        const char *hint = "Click a format - ESC cancels";
        Rectangle hint_box = {
            base.x + padding,
            base.y + base.height - footer_height + 6.0f,
            fmaxf(base.width - 2 * padding, 0.0f),
            footer_height - 12.0f,
        };
        int hint_font_size = 16;
        Vector2 hint_size = tkbc_reduce_str_to_fit_box(env->font, hint, &hint_font_size, 1, hint_box);
        DrawTextEx(env->font, hint,
                   (Vector2){hint_box.x + hint_box.width / 2 - hint_size.x / 2,
                             hint_box.y + hint_box.height / 2 - hint_size.y / 2},
                   hint_font_size, 1, TKBC_UI_LIGHTGRAY);
    }

check:
    EndScissorMode();
    return ok;
}

/**
 * @brief The function updates the GPU texture with new data from the kite
 * image.
 *
 * @param kite_texture The texture to update.
 * @param kite_image The image data to upload to the texture.
 */
void tkbc_update_kite_texture(Kite_Texture *kite_texture, Kite_Image kite_image) {
    // UpdateTexture() only replaces mip level 0. Kite textures are drawn at
    // arbitrary scales; when they are minified (the colorizer preview draws the
    // 8000x2614 image far smaller than its native size) the sampler uses one of
    // the coarser mip levels. Those were generated once during texture loading
    // and still contained the old pixels, so the changes were invisible.
    // Regenerate the whole mip chain from the freshly uploaded base level.
    // The texture is passed by pointer so the mipmap count written by
    // GenTextureMipmaps() stays in the asset instead of a temporary copy.
    tkbc_update_kite_texture_region(kite_texture, kite_image, 0, 0, kite_image.normal.width - 1,
                                    kite_image.normal.height - 1);
}

/**
 * @brief Uploads only the part of the image that was actually modified.
 *
 * A colorizer image is 8000x2614 (~84 MB). Uploading all of it on every frame
 * while a mouse button is held down is far more expensive than the few pixels
 * that change. Small edits use UpdateTextureRec(), large ones fall back to a
 * full upload because extracting an equally large temporary buffer would not
 * save anything.
 */
void tkbc_update_kite_texture_region(Kite_Texture *kite_texture, Kite_Image kite_image, int x0, int y0, int x1,
                                     int y1) {
    if (x1 < x0 || y1 < y0) {
        return;
    }

    const int width = kite_image.normal.width;
    const int height = kite_image.normal.height;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= width) x1 = width - 1;
    if (y1 >= height) y1 = height - 1;
    if (x1 < x0 || y1 < y0) {
        return;
    }

    const int region_width = x1 - x0 + 1;
    const int region_height = y1 - y0 + 1;
    const size_t full_size = (size_t) width * (size_t) height * 4;
    const size_t region_size = (size_t) region_width * (size_t) region_height * 4;

    if (region_size >= full_size / 2) {
        UpdateTexture(kite_texture->normal, kite_image.normal.data);
    } else {
        unsigned char *pixels = (unsigned char *) malloc(region_size);
        assert(pixels != NULL && "Out of memory while updating a kite texture region");
        if (pixels == NULL) {
            return;
        }
        const unsigned char *src = (const unsigned char *) kite_image.normal.data;
        for (int y = 0; y < region_height; ++y) {
            memcpy(pixels + (size_t) y * region_width * 4, src + ((size_t) (y0 + y) * (size_t) width + (size_t) x0) * 4,
                   (size_t) region_width * 4);
        }
        UpdateTextureRec(kite_texture->normal,
                         (Rectangle){(float) x0, (float) y0, (float) region_width, (float) region_height}, pixels);
        free(pixels);
    }

    // UpdateTextureRec()/UpdateTexture() only replace mip level 0.
    if (kite_texture->normal.mipmaps > 1) {
        GenTextureMipmaps(&kite_texture->normal);
    }
}

/** @brief Expands a dirty rectangle. An empty rectangle has x1 < x0. */
static void tkbc_dirty_union(int *dx0, int *dy0, int *dx1, int *dy1, int x0, int y0, int x1, int y1) {
    if (x1 < x0 || y1 < y0) {
        return;
    }
    if (*dx1 < *dx0) {
        *dx0 = x0;
        *dy0 = y0;
        *dx1 = x1;
        *dy1 = y1;
        return;
    }
    if (x0 < *dx0) *dx0 = x0;
    if (y0 < *dy0) *dy0 = y0;
    if (x1 > *dx1) *dx1 = x1;
    if (y1 > *dy1) *dy1 = y1;
}

/**
 * @brief The function replaces all occurrences of a color in the kite image
 * with a new color.
 *
 * @param kite_image The kite image to modify.
 * @param old The color to replace.
 * @param replace The new color to use.
 */
void tkbc_update_kite_image_color(Kite_Image *kite_image, Color old, Color replace) {
    ImageColorReplace(&kite_image->normal, old, replace);
}

/**
 * @brief The function dispatches the colorizer mode based on mouse and keyboard
 * input. Different modes are activated depending on modifier keys and mouse
 * buttons.
 *
 * @param env The global state of the application.
 * @param image The image being colorized.
 * @param collision_rec The bounding rectangle for the colorizer.
 * @param scale The current view scale.
 */
void tkbc_dispatch_colorizer_mode(Env *env, bool is_dual_line, Image image, Rectangle collision_rec, float scale) {

    if (tkbc_check_key(KEY_LEFT_CONTROL, MODE_DOWN)) {
        return;
    }
    if (!CheckCollisionPointRec(GetMousePosition(), collision_rec)) {
        return;
    }

    if (tkbc_check_key(KEY_LEFT_SHIFT, MODE_DOWN) && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        tkbc_colorizer(env, is_dual_line, image, collision_rec, scale, SELECT_COLOR);
    } else if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        tkbc_colorizer(env, is_dual_line, image, collision_rec, scale, SELECT_PANEL);
    } else if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        tkbc_colorizer(env, is_dual_line, image, collision_rec, scale, SINGLE_PIXEL);
    }
}

/**
 * @brief The function draws the colorizer panels including the kite texture
 * view and color selection boxes.
 *
 * @param env The global state of the application.
 * @param view_background The background rectangle for the view.
 * @param view_scale Pointer to store the calculated view scale.
 * @param color_box The rectangle for the color selection box.
 */
void tkbc_draw_pannels(Env *env, bool is_dual_line, Rectangle *view_background, float *view_scale,
                       Rectangle color_box) {
    Vector2 view;

    Asset *colorizer = tkbc_get_colorizer_asset(is_dual_line);
    Texture2D view_texture = tkbc_get_kite_texture(colorizer);
    *view_scale = (env->window_width - env->color_picker_base.width - env->keymaps_base.width) / view_texture.width;
    view.x = env->color_picker_base.x - (env->window_width - env->color_picker_base.width) / 2 -
             *view_scale * view_texture.width / 2;
    view.y = color_box.y;

    view_background->x = view.x;
    view_background->y = view.y;
    view_background->width = view_texture.width * *view_scale;
    view_background->height = view_texture.height * *view_scale;

    if (tkbc_is_colorizer_active(env, is_dual_line)) {
        Rectangle shadow = *view_background;
        tkbc_draw_shadow(shadow, is_dual_line);

        shadow.y -= shadow.height * 0.05;
        shadow.x -= shadow.width * 0.05;
        shadow.width *= 1.1;
        shadow.height *= 1.35;
        float thick = 3;
        DrawRectangleRoundedLinesEx(shadow, 0.25, 20, thick, TKBC_UI_BLACK);

        DrawTextureEx(view_texture, view, 0, *view_scale, WHITE);
    }
}

/**
 * @brief The function sets a single pixel in the colorizer kite image at the
 * given position with the specified color.
 *
 * @param p The position of the pixel to set.
 * @param replace The color to set at the position.
 */
void tkbc_set_single_pixel_in_kite_image_colorizer(bool is_dual_line, Vector2 p, Color replace) {
    Kite_Image *kite_image = &tkbc_get_colorizer_asset(is_dual_line)->as.kite_image;
    tkbc_set_single_pixel_in_kite_image(*kite_image, p, replace);
}

/**
 * @brief The function sets a single pixel in the kite image to the specified
 * color. This is used for the colorizer tool in single pixel mode.
 *
 * @param kite_image The kite image to modify.
 * @param p The position of the pixel to set.
 * @param replace The color to set at the position.
 */
void tkbc_set_single_pixel_in_kite_image(Kite_Image kite_image, Vector2 p, Color replace) {
    unsigned char *ptr = tkbc_get_position_in_image(kite_image.normal, p.x, p.y);
    SetPixelColor(ptr, replace, kite_image.normal.format);
}

/**
 * @brief The function handles the colorizer tool which allows painting on
 * kite images. It supports different modes: selecting colors, selecting
 * panels, and painting single pixels.
 *
 * @param env The global state of the application.
 * @param image The image being colorized.
 * @param collision_rec The bounding rectangle for the colorizer.
 * @param rec_scale The scale of the rectangle.
 * @param mode The colorizer mode to use.
 */
void tkbc_colorizer(Env *env, bool is_dual_line, Image image, Rectangle collision_rec, float rec_scale,
                    Colorizer_Mode mode) {

    tkbc_activate_colorizer(env, is_dual_line);
    Vector2 mouse = GetMousePosition();
    Vector2 p = tkbc_get_position_in_rect(collision_rec, rec_scale, mouse);

    Asset *colorizer = tkbc_get_colorizer_asset(is_dual_line);
    Image filled = _tkbc_get_asset_image(tkbc_colorizer_filled_panel_id(is_dual_line)).as.image;
    size_t panel_begin = tkbc_colorizer_panel_begin(is_dual_line);
    size_t panel_end = tkbc_colorizer_panel_end(is_dual_line);

    assert(filled.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    assert(filled.width == colorizer->as.kite_image.normal.width);
    assert(filled.height == colorizer->as.kite_image.normal.height);

    Color old_color = GetImageColor(image, p.x, p.y);
    char alpha_threshold = 0;
    if (old_color.a <= alpha_threshold && GetImageColor(filled, p.x, p.y).a <= 0) {
        return;
    }

    Color replace = env->last_selected_color;
    // The dispatch calls this once per frame while a button is held down. Only
    // touch the GPU texture when pixels really changed, and only upload the
    // region that was modified.
    int dx0 = 0, dy0 = 0, dx1 = -1, dy1 = -1;

    switch (mode) {
    case SINGLE_PIXEL: {
        if (old_color.r != replace.r || old_color.g != replace.g || old_color.b != replace.b ||
            old_color.a != replace.a) {
            tkbc_set_single_pixel_in_kite_image_colorizer(is_dual_line, p, replace);
            int px = (int) p.x;
            int py = (int) p.y;
            tkbc_dirty_union(&dx0, &dy0, &dx1, &dy1, px, py, px, py);
        }
    } break;

    case SELECT_COLOR: {
        if (old_color.a <= alpha_threshold) {
            Image colorizer_image = colorizer->as.kite_image.normal;
            unsigned char *dst = (unsigned char *) colorizer_image.data;

            // The original implementation checked inside the per-pixel loop
            // which panel covers the click and then painted that panel and
            // every eligible panel after it. Determine that first panel once.
            size_t first_panel = panel_end + 1;
            for (size_t i = panel_begin; i <= panel_end; ++i) {
                if (tkbc_skip_colorizer_panel(is_dual_line, i, false)) {
                    continue;
                }
                assert(assets.elements[i].type == ASSETS_PANEL_MASK);

                Panel_Mask *mask = &_tkbc_get_asset_panel_mask(i).as.panel_mask;
                assert(mask->width == filled.width);
                assert(mask->height == filled.height);

                if (tkbc_panel_mask_alpha_at(mask, p.x, p.y) > alpha_threshold) {
                    first_panel = i;
                    break;
                }
            }

            for (size_t i = first_panel; i <= panel_end; ++i) {
                if (tkbc_skip_colorizer_panel(is_dual_line, i, false)) {
                    continue;
                }
                assert(assets.elements[i].type == ASSETS_PANEL_MASK);

                Panel_Mask *mask = &_tkbc_get_asset_panel_mask(i).as.panel_mask;
                assert(mask->width == filled.width);
                assert(mask->height == filled.height);
                if ((mask->width != filled.width) || (mask->height != filled.height)) {
                    continue;
                }

                int mx0 = 0, my0 = 0, mx1 = -1, my1 = -1;
                if (tkbc_panel_mask_paint(mask, dst, replace, alpha_threshold, false, &mx0, &my0, &mx1, &my1)) {
                    tkbc_dirty_union(&dx0, &dy0, &dx1, &dy1, mx0, my0, mx1, my1);
                }
            }

        } else {
            tkbc_update_kite_image_color(&colorizer->as.kite_image, old_color, replace);
            tkbc_dirty_union(&dx0, &dy0, &dx1, &dy1, 0, 0, image.width - 1, image.height - 1);
        }

    } break;
    case SELECT_PANEL: {
        Image colorizer_image = colorizer->as.kite_image.normal;
        unsigned char *dst = (unsigned char *) colorizer_image.data;

        for (size_t i = panel_begin; i <= panel_end; ++i) {
            if (tkbc_skip_colorizer_panel(is_dual_line, i, true)) {
                continue;
            }

            assert(assets.elements[i].type == ASSETS_PANEL_MASK);

            Panel_Mask *mask = &_tkbc_get_asset_panel_mask(i).as.panel_mask;
            assert(mask->width == filled.width);
            assert(mask->height == filled.height);
            if ((mask->width != filled.width) || (mask->height != filled.height)) {
                continue;
            }

            // Only panels that contain the clicked pixel are selected.
            if (tkbc_panel_mask_alpha_at(mask, p.x, p.y) <= alpha_threshold) {
                continue;
            }

            int mx0 = 0, my0 = 0, mx1 = -1, my1 = -1;
            if (tkbc_panel_mask_paint(mask, dst, replace, alpha_threshold, true, &mx0, &my0, &mx1, &my1)) {
                tkbc_dirty_union(&dx0, &dy0, &dx1, &dy1, mx0, my0, mx1, my1);
            }
        }

        // Image im = tkbc_get_asset_kite_design(IMAGE_SKELETON).as.image;
        // assert(im.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        // assert(im.width ==
        // assets.elements[KITE_COLORIZER].kite_image.normal.width);
        // assert(im.height ==
        //        assets.elements[KITE_COLORIZER].kite_image.normal.height);
        // // Copy the panel into the KITE_COLORIZER texture
        // for (size_t y = 0; y < (size_t)im.height; ++y) {
        //   for (size_t x = 0; x < (size_t)im.width; ++x) {
        //     Color c = *(Color *)tkbc_get_position_in_image(im, x, y);
        //     if (c.a <= alpha_threshold) {
        //       continue;
        //     }

        //     Vector2 pixel = {.x = x, .y = y};
        //     tkbc_set_single_pixel_in_kite_image_colorizer(is_dual_line, pixel, c);
        //   }
        // }

    } break;
    default: assert(0 && "UNREACHABLE tkbc_colorizer");
    }

    tkbc_update_kite_texture_region(&colorizer->as.kite_texture, colorizer->as.kite_image, dx0, dy0, dx1, dy1);
}

/**
 * @brief The function converts a screen position to a position within a
 * scaled rectangle.
 *
 * @param rect The bounding rectangle.
 * @param rectangle_scale The scale factor.
 * @param pos The screen position to convert.
 * @return The position within the scaled rectangle.
 */
Vector2 tkbc_get_position_in_rect(Rectangle rect, float rectangle_scale, Vector2 pos) {
    return (Vector2){
        .x = (pos.x - rect.x) * rectangle_scale,
        .y = (pos.y - rect.y) * rectangle_scale,
    };
}

/**
 * @brief The function gets the color from a specific position on the screen.
 * It captures the screen and extracts the color at the given position.
 *
 * @param position The screen position to get the color from.
 * @return The color at the specified position.
 */
Color tkbc_get_color_from_screen_position(Vector2 position) {
    int x = (int) position.x;
    int y = (int) position.y;

    Image image = LoadImageFromScreen();
    if (image.data == NULL) {
        return (Color){0, 0, 0, 0};
    }

    Color color = GetImageColor(image, x, y);
    UnloadImage(image);
    return color;
}

/**
 * @brief The function handles post-update UI interactions that includes getting
 * a color from a screen position after all draw calls are completed.
 *
 * @param env The global state of the application.
 */
void tkbc_ui_post_handler(Env *env) {
    env->color_picker_window_picking = false;
    if (env->script_setup) {
        return;
    }
    if (env->menus_interaction) {
        return;
    }
    if (!env->color_picker_interaction) {
        return;
    }
    if (tkbc_check_key(KEY_LEFT_CONTROL, MODE_DOWN) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        env->color_picker_window_picking = true;
        Color c = tkbc_get_color_from_screen_position(GetMousePosition());
        env->last_selected_color = c;
        tkbc_set_input_text_to_hex_color(&env->color_picker_input, &env->color_picker_input_space,
                                         env->last_selected_color);
    }
}

/**
 * @brief The function is responsible for managing and displaying a given
 * scrollbar. The bar will automatically scaled and moved according to the given
 * items_count and its currently first displayed item.
 *
 * @param scrollbar The scrollbar that contains the interaction information and
 * it's geometry.
 * @param outer_container The rectangle where the scrollbar should be placed in.
 * @param items_height The height of one item that is visible.
 * @param items_count The maximum items that should be represented by the
 * scrollbar position.
 * @param screen_items The amount of items that should be displayed on the screen.
 * @param top_interaction_box The first item that is displayed currently on the
 * screen, that must not necessary be the first item of the item_count.
 */
void tkbc_scrollbar(Scrollbar *scrollbar, Rectangle outer_container, size_t items_height, size_t items_count,
                    size_t screen_items, size_t *top_interaction_box) {
    Vector2 mouse = GetMousePosition();

    scrollbar->base.width = outer_container.width * 0.025;
    scrollbar->base.height = items_height * screen_items;

    if (scrollbar->base.height > outer_container.height) {
        scrollbar->base.height = outer_container.height;
    }

    scrollbar->base.x = outer_container.x + outer_container.width - scrollbar->base.width;
    scrollbar->base.y = outer_container.y;

    DrawRectangleRounded(scrollbar->base, 1, 10, TKBC_UI_GRAY_ALPHA);

    //
    // The inner scroll_bar handle
    scrollbar->inner_scrollbar.x = outer_container.x + outer_container.width - scrollbar->base.width;
    scrollbar->inner_scrollbar.width = scrollbar->base.width;
    scrollbar->inner_scrollbar.y = scrollbar->base.y;

    // Clamp the scroll offset to the valid interval of the current
    // items_count/screen_items. Without this, a list scrolled to the bottom in a
    // smaller window keeps its too-large offset after the window is enlarged.
    // The list then starts below the top elements and the scrollbar refuses to
    // scroll back up to them.
    if (items_count > screen_items && *top_interaction_box > items_count - screen_items) {
        *top_interaction_box = items_count - screen_items;
    }

    if (items_count <= screen_items) {
        // When the whole list fits onto the screen there is nothing to scroll,
        // so reset the offset to the top again. This must happen before any of
        // the handle geometry below is calculated, otherwise the divisions by
        // (items_count - screen_items) would divide by zero.
        *top_interaction_box = 0;
        scrollbar->inner_scrollbar = scrollbar->base;
        DrawRectangleRounded(scrollbar->inner_scrollbar, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
        return;
    }

    size_t minimum_handle_height = (size_t) scrollbar->base.height >> 2;
    scrollbar->inner_scrollbar.height =
        minimum_handle_height + scrollbar->base.height / (float) (items_count - screen_items + 1);

    {
        // Enable the lerping for extra smooth scrolling.
        // float before = scrollbar->inner_scrollbar.y;

        scrollbar->inner_scrollbar.y =
            scrollbar->base.y + (scrollbar->base.height - scrollbar->inner_scrollbar.height) /
                                    (items_count - screen_items) * *top_interaction_box;

        // float after = scrollbar->inner_scrollbar.y;

        // scrollbar->inner_scrollbar.y =
        //     before + (after - before) * tkbc_get_frame_time();
    }

    // This is just needed for window resizing problems. When the list of items
    // is scrolled to the bottom in a small window and then the window gets
    // resized to a lager one, the scrollbar should not be outside of the base
    // scroll container. The list it self may float to the top but that is not a
    // bug in it self list can handle a scroll offset. Below the list there is
    // nothing to display so it just empty space there is no need to
    // recalculate the position of the items for the lager window.
    //
    // -- M.Frohwitter 07.04.2025
    if (scrollbar->inner_scrollbar.y > scrollbar->base.y + scrollbar->base.height - scrollbar->inner_scrollbar.height) {
        scrollbar->inner_scrollbar.y = scrollbar->base.y + scrollbar->base.height - scrollbar->inner_scrollbar.height;
    }

    DrawRectangleRounded(scrollbar->inner_scrollbar, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);

    if (IsMouseButtonUp(MOUSE_BUTTON_LEFT)) {
        scrollbar->interaction = false;
    }
    if (CheckCollisionPointRec(mouse, scrollbar->inner_scrollbar) && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        scrollbar->interaction = true;
    }

    if (CheckCollisionPointRec(mouse, scrollbar->base) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        scrollbar->interaction = true;
    }

    if (scrollbar->interaction) {
        float offset_height = scrollbar->inner_scrollbar.height / 2;
        float sb_center_y = scrollbar->inner_scrollbar.y + offset_height;

        if (mouse.y - offset_height > sb_center_y) {

            if (*top_interaction_box < items_count - screen_items) {
                *top_interaction_box += 1;
            }

        } else if (mouse.y + offset_height < sb_center_y) {
            if (*top_interaction_box > 0) {
                *top_interaction_box -= 1;
            }
        }
    }

    if (CheckCollisionPointRec(mouse, outer_container)) {
        // With Alt held the wheel belongs to the scene camera, not the list.
        if (!tkbc_alt_is_down() && GetMouseWheelMove()) {
            if (GetMouseWheelMoveV().y < 0) {
                if (*top_interaction_box < items_count - screen_items) {
                    *top_interaction_box += 1;
                }
            } else {
                if (*top_interaction_box > 0) {
                    *top_interaction_box -= 1;
                }
            }
        }
    }
}

/**
 * @brief This function checks if the name input of any script or audio menu
 * row is currently active (the user is renaming a script or a track). While
 * that is the case neither menu must steal editing keys like delete or
 * ctrl+a from the text input, which handles them for its own editing (e.g.
 * its own select-all on ctrl+a), and ESC must not close a menu on top of the
 * edit. Both menus can be open at the same time, so this guard is shared:
 * the script menu runs first each frame and would otherwise act on keys
 * meant for an audio rename that only gets handled afterwards.
 *
 * @param env The global state of the application.
 * @return True if a name input is active, otherwise false.
 */
static bool tkbc_script_menu_name_input_active(Env *env) {
    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (env->scripts.elements[i].name_input.is_active) {
            return true;
        }
    }
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        if (env->music_tracks.elements[i].name_input.is_active) {
            return true;
        }
    }
    return false;
}

/**
 * @brief This function applies the click modifiers of the script menu to the
 * multi selection of the scripts. A plain click starts a new selection that
 * only contains the clicked row, a ctrl click toggles the clicked row and a
 * shift click marks the complete range between the anchor and the clicked row.
 *
 * @param env The global state of the application.
 * @param box The row of the script menu that got clicked.
 */
static void tkbc_script_menu_apply_click_selection(Env *env, size_t box) {
    bool ctrl_down = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    bool shift_down = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);

    if (shift_down) {
        size_t first = box;
        size_t last = box;
        ssize_t anchor = env->script_menu_selection_anchor;
        if (anchor >= 0 && (size_t) anchor < env->scripts.count) {
            first = (size_t) anchor < box ? (size_t) anchor : box;
            last = (size_t) anchor < box ? box : (size_t) anchor;
        }
        for (size_t i = first; i <= last && i < env->scripts.count; ++i) {
            env->scripts.elements[i].selected = true;
        }
        // The anchor only moves on plain and ctrl clicks, so consecutive
        // shift clicks all extend the same range.
        if (anchor == -1) {
            env->script_menu_selection_anchor = (ssize_t) box;
        }
        return;
    }

    // Both remaining click kinds define the origin of the next shift click.
    env->script_menu_selection_anchor = (ssize_t) box;

    if (ctrl_down) {
        env->scripts.elements[box].selected = !env->scripts.elements[box].selected;
        return;
    }

    // A plain click activates exactly one row, so all previous marks go away.
    for (size_t i = 0; i < env->scripts.count; ++i) {
        env->scripts.elements[i].selected = false;
    }
}

/**
 * @brief This function checks if the script menu has something the delete
 * button and the delete key can remove. That is either a marked row of the
 * multi selection or, as a fallback, the currently activated row.
 *
 * @param env The global state of the application.
 * @return True if at least one script would get deleted, otherwise false.
 */
static bool tkbc_script_menu_has_selected_target(Env *env) {
    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (env->scripts.elements[i].selected) {
            return true;
        }
    }
    return env->script_menu_mouse_interaction && env->script_menu_mouse_interaction_box >= 0 &&
           (size_t) env->script_menu_mouse_interaction_box < env->scripts.count;
}

/**
 * @brief Clears the selection flag of every script in the script menu.
 *
 * @param env The global state of the application.
 */
static void tkbc_script_menu_remove_all_selected_targets(Env *env) {
    for (size_t i = 0; i < env->scripts.count; ++i) {
        env->scripts.elements[i].selected = false;
    }
}

/**
 * @brief Selects the script under the mouse interaction box if no other script
 * is currently selected.
 *
 * @param env The global state of the application.
 */
static void
tkbc_script_menu_add__script_menu_mouse_interaction_box__to_selected_scripts_if_not_other_selection_exists(Env *env) {
    bool some_script_other_than_the_current_mouse_interaction_box_selection_is_selected = false;
    if (env->script_menu_mouse_interaction_box != -1) {
        for (size_t i = 0; i < env->scripts.count; ++i) {
            if (i == (size_t) env->script_menu_mouse_interaction_box) {
                continue;
            }
            if (env->scripts.elements[i].selected) {
                some_script_other_than_the_current_mouse_interaction_box_selection_is_selected = true;
                break;
            }
        }
    }

    if (!some_script_other_than_the_current_mouse_interaction_box_selection_is_selected &&
        env->script_menu_mouse_interaction_box != -1) {
        env->scripts.elements[env->script_menu_mouse_interaction_box].selected = true;
    }
}

/**
 * @brief This function deletes all scripts that are marked in the script menu
 * at once. When nothing is marked the activated row is the target, so the
 * delete button and the delete key always act on a row the user can see.
 *
 * @param env The global state of the application.
 * @return The number of scripts that got deleted.
 */
static size_t tkbc_script_menu_delete_selected(Env *env) {
    tkbc_script_menu_add__script_menu_mouse_interaction_box__to_selected_scripts_if_not_other_selection_exists(env);

    size_t deleted = 0;
    bool deleted_running_script = false;
    for (;;) {
        ssize_t marked_box = -1;
        // This way ensures that no bad behavior can happen when deleting and iterating at the same time.
        // So first search for the next selection and then delete it.
        for (size_t i = 0; i < env->scripts.count; ++i) {
            if (env->scripts.elements[i].selected) {
                marked_box = (ssize_t) i;
                break;
            }
        }
        if (marked_box == -1) {
            break;
        }

        // The unload below frees the script's space and shrinks the array, so
        // the id is taken before and every further iteration searches from
        // scratch again.
        UUID deleted_script_id = env->scripts.elements[marked_box].id;
        // Only deleting an executing script may switch the view. Deleting
        // any other script must not unload a script that is currently
        // displayed/executing.
        if (tkbc_script_id_is_executing(env, deleted_script_id)) {
            deleted_running_script = true;
        }
        // tkbc_delete_script() unloads locally and queues the deletion for
        // MESSAGE_SCRIPT_DELETE; new_script_selected is re-applied from the
        // accumulated flag after the loop, since it covers every deletion.
        tkbc_delete_script(env, deleted_script_id);
        deleted += 1;
    }

    if (deleted > 0) {
        // Queue the execution switch only when an executing script was
        // removed (its execution stops with the deletion). It is sent
        // immediately while the menu stays open.
        if (deleted_running_script) {
            env->new_script_selected = true;
        }
        env->script_menu_mouse_interaction_box = -1;
        env->script_menu_mouse_interaction = false;
        env->script_menu_selection_anchor = -1;
    }
    return deleted;
}

/**
 * @brief This function applies the click modifiers of the audio menu to the
 * multi selection of the audio tracks. A plain click starts a new selection
 * that only contains the clicked row, a ctrl click toggles the clicked row
 * and a shift click marks the complete range between the anchor and the
 * clicked row. Exactly like tkbc_script_menu_apply_click_selection().
 *
 * @param env The global state of the application.
 * @param box The row of the audio menu that got clicked.
 */
static void tkbc_audio_menu_apply_click_selection(Env *env, size_t box) {
    bool ctrl_down = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    bool shift_down = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);

    if (shift_down) {
        size_t first = box;
        size_t last = box;
        ssize_t anchor = env->audio_menu_selection_anchor;
        if (anchor >= 0 && (size_t) anchor < env->music_tracks.count) {
            first = (size_t) anchor < box ? (size_t) anchor : box;
            last = (size_t) anchor < box ? box : (size_t) anchor;
        }
        for (size_t i = first; i <= last && i < env->music_tracks.count; ++i) {
            env->music_tracks.elements[i].selected = true;
        }
        // The anchor only moves on plain and ctrl clicks, so consecutive
        // shift clicks all extend the same range.
        if (anchor == -1) {
            env->audio_menu_selection_anchor = (ssize_t) box;
        }
        return;
    }

    // Both remaining click kinds define the origin of the next shift click.
    env->audio_menu_selection_anchor = (ssize_t) box;

    if (ctrl_down) {
        env->music_tracks.elements[box].selected = !env->music_tracks.elements[box].selected;
        return;
    }

    // A plain click activates exactly one row, so all previous marks go away.
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        env->music_tracks.elements[i].selected = false;
    }
}

/**
 * @brief This function checks if the audio menu has something the delete
 * button and the delete key can remove, or the download and confirm buttons
 * can act on. That is either a marked row of the multi selection or, as a
 * fallback, the currently activated row.
 *
 * @param env The global state of the application.
 * @return True if at least one track would get targeted, otherwise false.
 */
static bool tkbc_audio_menu_has_selected_target(Env *env) {
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        if (env->music_tracks.elements[i].selected) {
            return true;
        }
    }
    return env->audio_menu_mouse_interaction && env->audio_menu_mouse_interaction_box >= 0 &&
           (size_t) env->audio_menu_mouse_interaction_box < env->music_tracks.count;
}

/**
 * @brief Clears the selection flag of every track in the audio menu.
 *
 * @param env The global state of the application.
 */
static void tkbc_audio_menu_remove_all_selected_targets(Env *env) {
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        env->music_tracks.elements[i].selected = false;
    }
}

/**
 * @brief Selects the track under the mouse interaction box if no other track
 * is currently selected.
 *
 * @param env The global state of the application.
 */
static void
tkbc_audio_menu_add__audio_menu_mouse_interaction_box__to_selected_tracks_if_not_other_selection_exists(Env *env) {
    bool some_track_other_than_the_current_mouse_interaction_box_selection_is_selected = false;
    if (env->audio_menu_mouse_interaction_box != -1) {
        for (size_t i = 0; i < env->music_tracks.count; ++i) {
            if (i == (size_t) env->audio_menu_mouse_interaction_box) {
                continue;
            }
            if (env->music_tracks.elements[i].selected) {
                some_track_other_than_the_current_mouse_interaction_box_selection_is_selected = true;
                break;
            }
        }
    }

    if (!some_track_other_than_the_current_mouse_interaction_box_selection_is_selected &&
        env->audio_menu_mouse_interaction_box != -1 &&
        (size_t) env->audio_menu_mouse_interaction_box < env->music_tracks.count) {
        env->music_tracks.elements[env->audio_menu_mouse_interaction_box].selected = true;
    }
}

/**
 * @brief This function deletes all tracks that are marked in the audio menu
 * at once. When nothing is marked the activated row is the target, so the
 * delete button and the delete key always act on a row the user can see.
 *
 * @param env The global state of the application.
 * @return The number of tracks that got deleted.
 */
static size_t tkbc_audio_menu_delete_selected(Env *env) {
    tkbc_audio_menu_add__audio_menu_mouse_interaction_box__to_selected_tracks_if_not_other_selection_exists(env);

    size_t deleted = 0;
    for (;;) {
        ssize_t marked_box = -1;
        // This way ensures that no bad behavior can happen when deleting and iterating at the same time.
        // So first search for the next selection and then delete it.
        for (size_t i = 0; i < env->music_tracks.count; ++i) {
            if (env->music_tracks.elements[i].selected) {
                marked_box = (ssize_t) i;
                break;
            }
        }
        if (marked_box == -1) {
            break;
        }

        // tkbc_music_remove() frees the track's space and shifts the array,
        // so the id is taken before and every further iteration searches
        // from scratch again. The deletion is queued for the server like
        // the delete button of a track's timeline.
        UUID deleted_track_id = env->music_tracks.elements[marked_box].id;
        tkbc_music_remove(env, deleted_track_id, true);
        deleted += 1;
    }

    if (deleted > 0) {
        env->audio_menu_mouse_interaction_box = -1;
        env->audio_menu_mouse_interaction = false;
        env->audio_menu_selection_anchor = -1;
    }
    return deleted;
}

/**
 * @brief Adds new timelines for the selected tracks without touching the
 * timelines that are already loaded: marked tracks (or, when nothing is
 * marked, the activated row) get timeline hidden cleared, so their bottom
 * bar is newly drawn, while every track that was not selected keeps its
 * current state exactly — already loaded timelines stay loaded and hidden
 * ones stay hidden. The NO AUDIO button is the way to unload all timelines
 * again. A double click instead adds exactly the double-clicked row, like
 * the script menu's CONFIRM loads its row.
 *
 * @param env The global state of the application.
 * @param only_activated True to add only the activated row (double click).
 */
static void tkbc_audio_menu_confirm_selected_timelines(Env *env, bool only_activated) {
    if (!only_activated) {
        tkbc_audio_menu_add__audio_menu_mouse_interaction_box__to_selected_tracks_if_not_other_selection_exists(env);
    }
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        bool add_timeline = only_activated ? ((ssize_t) i == env->audio_menu_mouse_interaction_box) : track->selected;
        // Announce only actual changes: an already shown timeline is known
        // to the server already, a newly shown one reaches every client.
        if (add_timeline && !track->timeline_visible) {
            tkbc_music_set_timeline_visible(track, true, true);
        }
    }
    tkbc_audio_menu_remove_all_selected_targets(env);
    env->audio_menu_mouse_interaction_box = -1;
    env->audio_menu_mouse_interaction = false;
    env->audio_menu_selection_anchor = -1;
}

/**
 * @brief Hides the timeline of every loaded track, mirroring the script
 * menu's NO SCRIPT button: the tracks stay in the list and can be loaded
 * again with CONFIRM, only their bottom bars disappear.
 *
 * @param env The global state of the application.
 */
static void tkbc_audio_menu_hide_all_timelines(Env *env) {
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        // Only announce tracks that actually change to hidden; the setter
        // also cancels any in-progress drag on the bar being hidden.
        if (track->timeline_visible) {
            tkbc_music_set_timeline_visible(track, false, true);
        }
    }
}

/**
 * @brief Allows digits, a sign and a decimal separator in the live editor's
 * value fields, so negative angles and fractional durations can be typed in.
 * Both '.' and ',' are accepted because ',' is the decimal separator on
 * e.g. German keyboard layouts; it is normalized to '.' when parsed.
 */
static bool tkbc_live_editor_number_codepoint(int codepoint) {
    return (codepoint >= '0' && codepoint <= '9') || codepoint == '.' || codepoint == ',' || codepoint == '-' ||
           codepoint == '+';
}

/**
 * @brief Checks whether any numeric field of the live editor owns the current
 * key input. ESC must then leave the field instead of closing the editor.
 */
static bool tkbc_live_editor_inputs_active(const Live_Editor *editor) {
    const Text_Input *inputs[] = {
        &editor->duration_input,
        &editor->x_input,
        &editor->y_input,
        &editor->angle_input,
        &editor->rotation_duration_input,
        &editor->p1x_input,
        &editor->p1y_input,
        &editor->p2x_input,
        &editor->p2y_input,
        &editor->p3x_input,
        &editor->p3y_input,
        &editor->p4x_input,
        &editor->p4y_input,
    };
    for (size_t i = 0; i < ARRAY_LENGTH(inputs); ++i) {
        if (inputs[i]->is_active) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Resets all numeric fields to their defaults without changing the
 * selected action kind.
 */
static void tkbc_live_editor_reset_current_inputs(Env *env) {
    Live_Editor *editor = &env->live_editor;
    tkbc_text_input_set_text(&editor->duration_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_DURATION);
    tkbc_text_input_set_text(&editor->x_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->y_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->angle_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->rotation_duration_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->p1x_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->p1y_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->p2x_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->p2y_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->p3x_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->p3y_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->p4x_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_set_text(&editor->p4y_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
}

/**
 * @brief Sets up the value text fields of the live editor the first time it is
 * opened. The font is only known after the environment has been initialized.
 */
static void tkbc_live_editor_init_inputs(Env *env) {
    Live_Editor *editor = &env->live_editor;
    if (editor->initialized) {
        return;
    }
    tkbc_text_input_init(&editor->duration_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_DURATION);
    tkbc_text_input_init(&editor->x_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->y_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->angle_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->rotation_duration_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->p1x_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->p1y_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->p2x_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->p2y_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->p3x_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->p3y_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->p4x_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);
    tkbc_text_input_init(&editor->p4y_input, &editor->input_space, TKBC_LIVE_EDITOR_DEFAULT_VALUE);

    Text_Input *inputs[] = {
        &editor->duration_input,
        &editor->x_input,
        &editor->y_input,
        &editor->angle_input,
        &editor->rotation_duration_input,
        &editor->p1x_input,
        &editor->p1y_input,
        &editor->p2x_input,
        &editor->p2y_input,
        &editor->p3x_input,
        &editor->p3y_input,
        &editor->p4x_input,
        &editor->p4y_input,
    };
    for (size_t i = 0; i < ARRAY_LENGTH(inputs); ++i) {
        Text_Input *input = inputs[i];
        input->shadow_text = "";
        input->char_allowed = tkbc_live_editor_number_codepoint;
        input->font_size = TKBC_LIVE_EDITOR_INPUT_FONT_SIZE;
        input->spacing = TKBC_LIVE_EDITOR_TEXT_SPACING;
        input->font = env->font;
        input->text_color = TKBC_UI_BLACK;
        input->selection_start = SIZE_MAX;
        input->max_char = 32;
    }
    editor->initialized = true;
}

/**
 * @brief Loads a live script into the editor window and closes the script menu.
 */
static void tkbc_script_menu_open_live_editor(Env *env, UUID script_id) {
    tkbc_live_editor_init_inputs(env);
    Live_Editor *editor = &env->live_editor;
    bool same_script = editor->actions_loaded && tkbc_uuid_equals(editor->script_id, script_id);
    editor->active = true;
    editor->script_id = script_id;
    editor->selected_action = -1;
    editor->selection_anchor = -1;
    tkbc_live_editor_clear_kite_marks(env);
    editor->last_clicked_kind = -1;
    editor->top_action = 0;
    editor->top_kite = 0;
    editor->middle_top = 0;
    editor->kite_scrollbar.interaction = false;
    editor->middle_scrollbar.interaction = false;
    editor->drag_action_index = -1;
    editor->action_drag_active = false;
    editor->drag_target_index = -1;
    editor->kind = ACTION_KITE_WAIT;
    editor->bezier_kind = LIVE_BEZIER_NONE;
    editor->join_set = false;
    editor->tip = LEFT_TIP;
    if (!same_script) {
        tkbc_live_editor_load_actions(env);
    }

    tkbc_live_editor_reset_current_inputs(env);

    // The menus are one unit: opening the modal editor hides both, and
    // reset both menus' transient selection state while at it.
    tkbc_ui_close_menus(env);
    env->script_menu_mouse_interaction = false;
    env->script_menu_mouse_interaction_box = -1;
    env->script_menu_selection_anchor = -1;
    tkbc_script_menu_remove_all_selected_targets(env);
    env->audio_menu_mouse_interaction = false;
    env->audio_menu_mouse_interaction_box = -1;
    env->audio_menu_selection_anchor = -1;
    tkbc_audio_menu_remove_all_selected_targets(env);
}

/**
 * @brief Queues all selected scripts for an explicit re-send. Scripts the
 * server already knows are queued for deletion first, so the server broadcasts
 * the deletion and then accepts the same id as a new script.
 */
static void tkbc_script_menu_send_selected(Env *env) {
    tkbc_script_menu_add__script_menu_mouse_interaction_box__to_selected_scripts_if_not_other_selection_exists(env);
    for (size_t i = 0; i < env->scripts.count; ++i) {
        Script *script = &env->scripts.elements[i];
        if (!script->selected) {
            continue;
        }
        if (script->was_send) {
            tkbc_dap(&env->pending_script_deletes, script->id);
        }
        tkbc_dap(&env->pending_script_updates, script->id);
    }
    tkbc_script_menu_remove_all_selected_targets(env);
    env->script_menu_mouse_interaction_box = -1;
    env->script_menu_mouse_interaction = false;
    env->script_menu_selection_anchor = -1;
}

/**
 * @brief Hides the script and audio menus together.
 *
 * The two menus share the single env->menus_interaction flag, so clearing it
 * here hides both at once. Every button that auto-hides its menu (NO SCRIPT,
 * NO AUDIO, CONFIRM, opening the live editor, any future button) must close
 * through this helper instead of clearing a flag of its own — that is what
 * keeps the menus behaving as one unit as more menus/buttons are added.
 *
 * @param env The global state of the application.
 */
void tkbc_ui_close_menus(Env *env) {
    env->menus_interaction = false;
}

/**
 * @brief Shows the script and audio menus together (see tkbc_ui_close_menus).
 *
 * @param env The global state of the application.
 */
void tkbc_ui_open_menus(Env *env) {
    env->menus_interaction = true;
}

/**
 * @brief Handles the shared visibility keys of the script and audio menus
 * once per frame: the toggle keybind (TAB by default) flips both menus
 * together and ESC hides both together.
 *
 * This runs centrally in tkbc_draw_ui() before either menu is drawn, never
 * inside an individual menu: with one shared flag, a per-menu toggle would
 * flip it twice in the same frame (once per menu) and cancel itself out.
 * ESC stays consumed while a name edit is active in either menu (the text
 * input deactivates itself in the row loops), so cancelling a rename does
 * not also close the menus. Opening the keymaps menu force-closes the menus
 * like it always closed the script menu. Toggling resets both menus'
 * activated row and multi-selection anchor, like the per-menu toggles did.
 *
 * @param env The global state of the application.
 */
void tkbc_ui_menus_handle_keys(Env *env) {
    bool esc_consumed_by_edit_field = IsKeyPressed(KEY_ESCAPE) && tkbc_script_menu_name_input_active(env);
    if (!esc_consumed_by_edit_field &&
        (IsKeyPressed(KEY_ESCAPE) ||
         tkbc_check_keymaps_full(env->keymaps, KMH_CHANGE_KEY_MAPPINGS, KEY_MAP_CHECK_KEY_PRESSED))) {
        tkbc_ui_close_menus(env);
        return;
    }

    if (tkbc_check_keymaps_full(env->keymaps, KMH_SWITCHES_NEXT_SCRIPT, KEY_MAP_CHECK_KEY_PRESSED)) {
        env->menus_interaction = !env->menus_interaction;
        env->script_menu_mouse_interaction = false;
        env->script_menu_mouse_interaction_box = -1;
        env->script_menu_selection_anchor = -1;
        env->audio_menu_mouse_interaction = false;
        env->audio_menu_mouse_interaction_box = -1;
        env->audio_menu_selection_anchor = -1;
    }
}

/**
 * @brief The height of the heading band above the rows of the script,
 * audio and keybinds menus. Half a box row: the rows start half a row
 * below the top of the menu, in the space the title band takes up.
 */
static float tkbc_ui_menu_title_height(Env *env) {
    return env->box_height * 0.5f;
}

/**
 * @brief The amount of list rows the script and audio menus can show. The
 * button area at the bottom (circle row plus button row) keeps the
 * position it had before the heading existed, anchored at the last full
 * box row of the window; the rows that fit between the half-row title
 * band and that button area are shown, which is one entry less than
 * without a title and leaves the other half row as a gap above the
 * button area.
 */
static size_t tkbc_ui_menu_screen_items(Env *env) {
    if (env->box_height == 0) {
        return 0;
    }
    size_t title_height = (size_t) tkbc_ui_menu_title_height(env);
    size_t box_rows = env->window_height / env->box_height;
    if (box_rows < 2) {
        return 0;
    }
    // Top of the bottom button area: one box row below it is the last row
    // of the window, minus the button row itself.
    size_t bottom_top = (box_rows - 1) * env->box_height;
    if (bottom_top <= title_height) {
        return 0;
    }
    return (bottom_top - title_height) / env->box_height;
}

/**
 * @brief Draws the static heading above the rows of a menu ("Script Menu"
 * on the left, "Music Menu" on the right, "Keybinds" in the keymaps menu).
 * The heading box hugs the title text with a little inner padding around
 * it and is centered over the same content width the rows and buttons use
 * (menu width minus scrollbar and padding) within the title band. The
 * heading is purely decorative: it takes no clicks, and the rows of the
 * list start below it (see tkbc_ui_menu_title_height()).
 *
 * @param env The global state of the application.
 * @param menu_base The bounding box of the complete menu.
 * @param scrollbar_width The width of the menu's scrollbar, calculated by
 * tkbc_scrollbar() earlier in the same frame.
 * @param padding The menu padding, also used to inset the rows; half of it
 * becomes the inner padding between the heading box and its text.
 * @param title The heading text.
 */
static void tkbc_ui_draw_menu_title(Env *env, Rectangle menu_base, float scrollbar_width, float padding,
                                    const char *title) {
    const float title_height = tkbc_ui_menu_title_height(env);
    const float inner_padding = padding * 0.5f;
    Rectangle title_area = {
        .x = menu_base.x + padding,
        .y = menu_base.y,
        .width = menu_base.width - scrollbar_width - 2 * padding,
        .height = title_height,
    };

    const float spacing = 2;
    int font_size = 26;
    // Fit the text into the title band reduced by the inner padding, so
    // the padded box still fits into the band.
    Rectangle fit_area = {
        .x = title_area.x + inner_padding,
        .y = title_area.y + inner_padding,
        .width = fmaxf(title_area.width - 2 * inner_padding, 0.0f),
        .height = fmaxf(title_area.height - 2 * inner_padding, 0.0f),
    };
    Vector2 text_size = tkbc_reduce_str_to_fit_box(env->font, title, &font_size, spacing, fit_area);

    // The box hugs the title text instead of spanning the whole title band.
    Rectangle title_box = {
        .x = title_area.x + (title_area.width - (text_size.x + 2 * inner_padding)) * 0.5f,
        .y = title_area.y + (title_area.height - (text_size.y + 2 * inner_padding)) * 0.5f,
        .width = text_size.x + 2 * inner_padding,
        .height = text_size.y + 2 * inner_padding,
    };

    DrawRectangleRounded(title_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);

    Vector2 p = {
        .x = title_box.x + inner_padding,
        .y = title_box.y + inner_padding,
    };
    tkbc_BeginScissorMode(title_box);
    DrawTextEx(env->font, title, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();
}

/**
 * @brief This function is responsible for displaying all in memory loaded
 * scripts as a list below the "Script Menu" heading. The user can then
 * choose a script that should be executed.
 *
 * @param env The global state of the application.
 * @return Always false; the shared visibility is handled centrally by
 * tkbc_ui_menus_handle_keys()/tkbc_ui_close_menus().
 */
bool tkbc_ui_script_menu(Env *env) {
    // The row that took part in the last double click. The value is only
    // needed while the menu is drawn, but it has to survive the frames in
    // which rows get removed, so it lives at function scope.
    static ssize_t is_the_same_box_as_last_double_click = -1;
    // Visibility (TAB toggle, ESC hide) is handled centrally for both menus
    // by tkbc_ui_menus_handle_keys() before this runs; an ESC consumed by an
    // active name input only deactivates that input in the row loop below.
    if (!env->menus_interaction) {
        for (size_t i = 0; i < env->scripts.count; ++i) {
            env->scripts.elements[i].name_input.is_active = false;
            env->scripts.elements[i].name_input.selection_start = SIZE_MAX;
            env->scripts.elements[i].selected = false;
        }
        env->script_menu_selection_anchor = -1;
        is_the_same_box_as_last_double_click = -1;
        return false;
    }

    // The delete key removes the marked rows of the multi selection (or just
    // the activated one when nothing is marked) without leaving the menu. The
    // name input owns its own editing keys, so it must not be active here.
    if (!env->text_input_active && !tkbc_script_menu_name_input_active(env) &&
        (IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE))) {
        if (tkbc_script_menu_delete_selected(env) > 0) {
            is_the_same_box_as_last_double_click = -1;
        }
    }

    // Ctrl+A marks every row of the multi selection without leaving the menu.
    // Like the delete key above it stays suppressed while a name input is
    // active, which uses ctrl+a for its own select-all.
    if (!env->text_input_active && !tkbc_script_menu_name_input_active(env) &&
        (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_A)) {
        for (size_t i = 0; i < env->scripts.count; ++i) {
            env->scripts.elements[i].selected = true;
        }
    }

    env->script_menu_base = (Rectangle){0, 0, env->window_width * 0.4, env->window_height};

    size_t scripts_count = env->scripts.count;
    float padding = 10;
    // The half-row heading band sits above the list; the rows and the
    // scrollbar start below it. The circle and button rows at the bottom
    // are anchored independently of the title height (see their y
    // positions below), so they keep their exact previous position and
    // the list shows one entry less.
    const float title_height = tkbc_ui_menu_title_height(env);
    Rectangle script_box = {
        .x = env->script_menu_base.x + padding,
        .y = env->script_menu_base.y + title_height + padding / 2,
        .width = env->script_menu_base.width - env->script_menu_scrollbar.base.width - 2 * padding,
        .height = env->box_height - padding,
    };
    Rectangle outer_script_box = {
        .x = env->script_menu_base.x,
        .y = env->script_menu_base.y + title_height,
        .width = env->script_menu_base.width - env->script_menu_scrollbar.base.width,
        .height = env->box_height,
    };

    env->screen_items = tkbc_ui_menu_screen_items(env);
    Rectangle script_list_base = env->script_menu_base;
    script_list_base.y += title_height;
    script_list_base.height -= title_height;
    tkbc_scrollbar(&env->script_menu_scrollbar, script_list_base, env->box_height, scripts_count, env->screen_items,
                   &env->script_menu_top_interaction_box);

    BeginScissorMode(env->script_menu_base.x, env->script_menu_base.y,
                     env->script_menu_base.width - env->script_menu_scrollbar.base.width, env->script_menu_base.height);

    int font_size = 22;
    Vector2 text_size;
    Vector2 mouse = GetMousePosition();
    bool double_click_confirm = false;
    bool tooltip_deletion_x = false;
    bool tooltip_new_live_script = false;
    bool tooltip_edit_script = false;
    bool tooltip_send_scripts = false;
    bool tooltip_client_live_script = false;

    tkbc_ui_draw_menu_title(env, env->script_menu_base, env->script_menu_scrollbar.base.width, padding, "Script Menu");

    for (size_t box = env->script_menu_top_interaction_box;
         box < env->screen_items + env->script_menu_top_interaction_box && box < scripts_count; ++box) {

        // The delete circle belongs to the row, so its geometry is needed
        // before the click on the row itself gets handled.
        const float delete_circle_radius = script_box.height / 2.0;
        const Vector2 circle_center = {
            .x = script_box.x + script_box.width - delete_circle_radius,
            .y = script_box.y + delete_circle_radius,
        };

        // The row band is rounded like the hovering band of the keybinds list.
        if (CheckCollisionPointRec(mouse, outer_script_box) && !env->script_menu_mouse_interaction) {
            DrawRectangleRounded(outer_script_box, 0.25, 10, TKBC_UI_TEAL_ALPHA);
        }
        if (env->script_menu_mouse_interaction && (ssize_t) box == env->script_menu_mouse_interaction_box) {
            DrawRectangleRounded(outer_script_box, 0.25, 10, TKBC_UI_TEAL_ALPHA);
        }
        if (env->scripts.elements[box].selected) {
            // The marked rows of the multi selection get a full width band so
            // they stay recognizable independent of the activated row.
            DrawRectangleRounded(outer_script_box, 0.25, 10, TKBC_UI_PURPLE_ALPHA);
        }

        DrawRectangleRounded(script_box, 1, 10, TKBC_UI_GRAY_ALPHA);

        if (CheckCollisionPointRec(mouse, script_box)) {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
                env->script_menu_mouse_interaction = true;
                env->script_menu_mouse_interaction_box = box;
            }

            // The delete circle is part of the row, a click on it only
            // removes that row and must not change the multi selection.
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
                !CheckCollisionPointCircle(mouse, circle_center, delete_circle_radius)) {
                tkbc_script_menu_apply_click_selection(env, box);
            }

            if (!env->script_menu_mouse_interaction) {
                DrawRectangleRounded(script_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
            }
        }

        if (env->script_menu_mouse_interaction && (ssize_t) box == env->script_menu_mouse_interaction_box) {

            DrawRectangleRounded(script_box, 1, 10, TKBC_UI_PURPLE_ALPHA);
            if (is_mouse_double_click(MOUSE_LEFT_BUTTON) && (ssize_t) box == is_the_same_box_as_last_double_click &&
                CheckCollisionPointRec(mouse, script_box)) {
                is_the_same_box_as_last_double_click = -1;
                double_click_confirm = true;
            } else if (IsMouseButtonReleased(MOUSE_LEFT_BUTTON)) {
                is_the_same_box_as_last_double_click = box;
            }
        }

        {
            tkbc_draw_circle_with_x(circle_center, delete_circle_radius, TKBC_UI_GRAY_ALPHA);
            if (CheckCollisionPointCircle(mouse, circle_center, delete_circle_radius)) {
                tooltip_deletion_x = true;
                if (env->script_menu_mouse_interaction) {
                    DrawCircleV(circle_center, delete_circle_radius, TKBC_UI_DARKPURPLE_ALPHA);
                } else {
                    DrawCircleV(circle_center, delete_circle_radius, TKBC_UI_PURPLE_ALPHA);
                }

                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    DrawCircleV(circle_center, delete_circle_radius, TKBC_UI_PURPLE_ALPHA);

                    UUID deleted_script_id = env->scripts.elements[box].id;

                    // Same deletion the timeline delete button uses: unload
                    // locally, queue MESSAGE_SCRIPT_DELETE for the client
                    // (dropped offline) and, for the running script, queue
                    // the immediate switch to the non-script view. The
                    // client sends that switch while this menu is still
                    // open. Deleting another script leaves the current view
                    // untouched.
                    tkbc_delete_script(env, deleted_script_id);
                    env->script_menu_mouse_interaction_box = -1;
                    env->script_menu_mouse_interaction = false;
                    // The rows below the deleted one moved up, so the anchor
                    // of the multi selection would point at the wrong row.
                    env->script_menu_selection_anchor = -1;
                    is_the_same_box_as_last_double_click = -1;
                    if (env->script_menu_top_interaction_box > 0) {
                        env->script_menu_top_interaction_box -= 1;
                    }
                    // The unload above freed the script's space and shrunk the
                    // array. You can't  modify the scripts count in place because the scrollbar is already calculated.
                    // The menu redraws next frame.
                    break;
                }
            }
        }

        const float spacing = 2;
        Script *script = &env->scripts.elements[box];
        const char *name = tkbc_text_input_cstr(&script->name_input);
        text_size = tkbc_reduce_str_to_fit_box(env->font, name, &font_size, spacing, script_box);

        {
            Rectangle text_element_box = script_box;
            text_element_box.width -= delete_circle_radius * 2;
            text_element_box.width -= 2 * padding;
            text_element_box.x += padding;

            script->name_input.box = text_element_box;
            script->name_input.font_size = font_size;

            tkbc_handle_text_input(&script->name_input, &script->space);
            env->text_input_active |= script->name_input.is_active;
        }

        script_box.y += script_box.height + padding;
        outer_script_box.y += env->box_height;
    }

    /* ------------------------- Buttons ------------------------------------- */

    const size_t interaction_buttons_count = 4;
    outer_script_box.width =
        (outer_script_box.width - (padding * interaction_buttons_count)) / interaction_buttons_count;
    outer_script_box.height = env->box_height * 0.5;
    // Anchored at screen_items + 1 rows, not at the title band: the button
    // row keeps the position it had before the heading existed.
    outer_script_box.y = env->box_height * (env->screen_items + 1) + env->box_height / 2.f;

    const float spacing = 2;
    Vector2 p;

    // Subtract that to be consistent in the adding for all buttons this way they are easy to reorder.
    outer_script_box.x -= outer_script_box.width;

    /* ------------------------- Delete key ---------------------------------- */
    outer_script_box.x += padding + outer_script_box.width;

    // Without a delete target the button is drawn inactive, because the
    // deletion always needs a marked row or at least an activated one.
    bool deletable = tkbc_script_menu_has_selected_target(env);
    if (!deletable) {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_GRAY_ALPHA);
    } else if (CheckCollisionPointRec(mouse, outer_script_box)) {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_TEAL_ALPHA);
    }

    if (deletable && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, outer_script_box)) {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_PURPLE_ALPHA);

        if (tkbc_script_menu_delete_selected(env) > 0) {
            // The rows shifted, so a remembered double click row is meaningless.
            is_the_same_box_as_last_double_click = -1;
        }
    }

    const char *delete_script = "DELETE";
    text_size = tkbc_reduce_str_to_fit_box(env->font, delete_script, &font_size, spacing, outer_script_box);
    p.x = outer_script_box.x + outer_script_box.width * 0.5 - text_size.x * 0.5;
    p.y = outer_script_box.y + outer_script_box.height * 0.5 - text_size.y * 0.5;
    tkbc_BeginScissorMode(outer_script_box);
    DrawTextEx(env->font, delete_script, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    /* ------------------------- Download key --------------------------------- */
    outer_script_box.x += padding + outer_script_box.width;

    bool downloadable = tkbc_script_menu_has_selected_target(env);
    if (!downloadable) {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_GRAY_ALPHA);
    } else if (CheckCollisionPointRec(mouse, outer_script_box)) {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_TEAL_ALPHA);
    }

    if (env->script_menu_mouse_interaction) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, outer_script_box)) {
            DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_PURPLE_ALPHA);
            assert(env->script_menu_mouse_interaction_box != -1);
            assert(env->scripts.count >= (size_t) env->script_menu_mouse_interaction_box);

            // The format popup takes over from here: it downloads every
            // selected script in the picked format (and clears the
            // selection there), so the selection is only gathered now.
            tkbc_script_menu_add__script_menu_mouse_interaction_box__to_selected_scripts_if_not_other_selection_exists(
                env);
            tkbc_script_download_popup_open(env);
        }
    }

    const char *download = "DOWNLOAD";
    text_size = tkbc_reduce_str_to_fit_box(env->font, download, &font_size, spacing, outer_script_box);
    p.x = outer_script_box.x + outer_script_box.width * 0.5 - text_size.x * 0.5;
    p.y = outer_script_box.y + outer_script_box.height * 0.5 - text_size.y * 0.5;
    tkbc_BeginScissorMode(outer_script_box);
    DrawTextEx(env->font, download, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    /* ------------------------- NO_SCRIPT KEY -------------------------------- */
    outer_script_box.x += padding + outer_script_box.width;

    if (CheckCollisionPointRec(mouse, outer_script_box)) {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_TEAL_ALPHA);
    }

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, outer_script_box)) {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_PURPLE_ALPHA);

        // NO SCRIPT stops every executing script (like NO AUDIO hides every
        // music timeline). Offline the executions are cleared locally;
        // online the clear is queued for the server, which broadcasts it to
        // every client.
        if (!offline_mode) {
            tkbc_queue_script_execution_clear(env);
        }
        tkbc_clear_script_executions(env);
        // The server broadcasts the unload as well, but drop the local ghosts
        // right away so no dimmed copy of the just unloaded script kites can
        // be drawn while those messages are still in flight.
        tkbc_clear_ghost_kites(env);
        env->script_menu_mouse_interaction_box = -1;
        env->keymaps_interaction = false;
        env->color_picker_interaction = false;
        tkbc_ui_close_menus(env);
        env->new_script_selected = true;
    }

    const char *no_script = "NO SCRIPT";
    text_size = tkbc_reduce_str_to_fit_box(env->font, no_script, &font_size, spacing, outer_script_box);
    p.x = outer_script_box.x + outer_script_box.width * 0.5 - text_size.x * 0.5;
    p.y = outer_script_box.y + outer_script_box.height * 0.5 - text_size.y * 0.5;
    tkbc_BeginScissorMode(outer_script_box);
    DrawTextEx(env->font, no_script, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    /* ------------------------- Confirm key --------------------------------- */

    outer_script_box.x += padding + outer_script_box.width;

    if (CheckCollisionPointRec(mouse, outer_script_box)) {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_TEAL_ALPHA);
    }

    if (env->script_menu_mouse_interaction) {
        if ((IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, outer_script_box)) ||
            double_click_confirm) {
            DrawRectangleRounded(outer_script_box, 1, 10, TKBC_UI_PURPLE_ALPHA);
            assert(env->script_menu_mouse_interaction_box != -1);
            assert(env->scripts.count >= (size_t) env->script_menu_mouse_interaction_box);

            // TODO: Display an icon on the left of the selection that does not reset
            // it if clicked.

            // CONFIRM adds every marked script to the execution list (the
            // activated row when nothing is marked) without unloading the
            // scripts that are already executing; a double click adds just
            // its row, keeping the current positions instead of a fresh
            // load. Offline the executions start locally, online they are
            // queued for the server, which broadcasts execution changes to
            // every client.
            if (double_click_confirm) {
                UUID target_id = env->scripts.elements[env->script_menu_mouse_interaction_box].id;
                if (offline_mode) {
                    tkbc_add_script_execution(env, target_id, false);
                } else {
                    tkbc_queue_script_execution_add(env, target_id);
                }
            } else {
                tkbc_script_menu_add__script_menu_mouse_interaction_box__to_selected_scripts_if_not_other_selection_exists(
                    env);
                UUIDs targets = {0};
                for (size_t si = 0; si < env->scripts.count; ++si) {
                    if (env->scripts.elements[si].selected) {
                        tkbc_dap(&targets, env->scripts.elements[si].id);
                    }
                }
                for (size_t ti = 0; ti < targets.count; ++ti) {
                    if (offline_mode) {
                        tkbc_add_script_execution(env, targets.elements[ti], true);
                    } else {
                        tkbc_queue_script_execution_add(env, targets.elements[ti]);
                    }
                }
                free(targets.elements);
            }
            tkbc_ui_close_menus(env);
            env->keymaps_interaction = false;
            env->color_picker_interaction = false;
            env->new_script_selected = true;
        }
    }

    const char *confirm = "CONFIRM";
    text_size = tkbc_reduce_str_to_fit_box(env->font, confirm, &font_size, spacing, outer_script_box);
    p.x = outer_script_box.x + outer_script_box.width * 0.5 - text_size.x * 0.5;
    p.y = outer_script_box.y + outer_script_box.height * 0.5 - text_size.y * 0.5;
    tkbc_BeginScissorMode(outer_script_box);
    DrawTextEx(env->font, confirm, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    EndScissorMode();

    /* --------------- New live script / edit / send buttons ------------------ */

    const float circle_radius = fminf(env->box_height * 0.2f, 18.0f);
    // Same anchor as the button row below: screen_items + 1 rows.
    const float circle_center_y = env->box_height * (float) (env->screen_items + 1) + env->box_height * 0.25f;
    // Center on the complete menu width, just like the button row below.
    const float buttons_center_x = env->script_menu_base.x + env->script_menu_base.width / 2;
    const float circle_spacing = 2 * circle_radius + padding;
    const Vector2 live_kite_center = {buttons_center_x - 2 * circle_spacing, circle_center_y};
    const Vector2 plus_center = {buttons_center_x - circle_spacing, circle_center_y};
    const Vector2 edit_center = {buttons_center_x, circle_center_y};
    const Vector2 send_center = {buttons_center_x + circle_spacing, circle_center_y};
    bool can_send = tkbc_script_menu_has_selected_target(env);

    tkbc_draw_circle_with_plus(plus_center, circle_radius,
                               CheckCollisionPointCircle(mouse, plus_center, circle_radius) ? TKBC_UI_PURPLE_ALPHA
                                                                                            : TKBC_UI_TEAL_ALPHA);
    if (CheckCollisionPointCircle(mouse, plus_center, circle_radius)) {
        tooltip_new_live_script = true;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            DrawCircleV(plus_center, circle_radius, TKBC_UI_PURPLE_ALPHA);
            tkbc_draw_circle_with_plus(plus_center, circle_radius, TKBC_UI_PURPLE_ALPHA);
            UUID new_id = tkbc_create_live_script(env);
            if (!tkbc_uuid_is_nil(new_id)) {
                tkbc_script_menu_remove_all_selected_targets(env);
                env->script_menu_mouse_interaction = false;
                env->script_menu_mouse_interaction_box = -1;
                env->script_menu_selection_anchor = -1;
                if (env->scripts.count > env->screen_items) {
                    env->script_menu_top_interaction_box = env->scripts.count - env->screen_items;
                }
                is_the_same_box_as_last_double_click = -1;
            }
        }
    }

    // The kite-in-circle left of the plus creates the "Live Script" owning
    // every connection's kite (offline: the default kite) and starts its
    // execution, so its timeline shows right away for recording. The menus
    // close like CONFIRM so the timeline and the activated input handlers
    // are usable immediately.
    tkbc_draw_circle_with_kite(env, live_kite_center, circle_radius,
                               CheckCollisionPointCircle(mouse, live_kite_center, circle_radius) ? TKBC_UI_PURPLE_ALPHA
                                                                                                 : TKBC_UI_TEAL_ALPHA);
    if (CheckCollisionPointCircle(mouse, live_kite_center, circle_radius)) {
        tooltip_client_live_script = true;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            DrawCircleV(live_kite_center, circle_radius, TKBC_UI_PURPLE_ALPHA);
            tkbc_draw_circle_with_kite(env, live_kite_center, circle_radius, TKBC_UI_PURPLE_ALPHA);
            UUID new_id = tkbc_create_client_live_script(env, offline_mode);
            if (!tkbc_uuid_is_nil(new_id)) {
                tkbc_script_menu_remove_all_selected_targets(env);
                env->script_menu_mouse_interaction = false;
                env->script_menu_mouse_interaction_box = -1;
                env->script_menu_selection_anchor = -1;
                is_the_same_box_as_last_double_click = -1;
                tkbc_ui_close_menus(env);
                env->keymaps_interaction = false;
                env->color_picker_interaction = false;
                env->new_script_selected = true;
            }
        }
    }

    // Opens the editor for the primary selection, exactly like CONFIRM, and
    // ignores any additional rows of a multi selection.
    tkbc_draw_circle_with_pen(edit_center, circle_radius,
                              !can_send ? TKBC_UI_GRAY_ALPHA
                                        : (CheckCollisionPointCircle(mouse, edit_center, circle_radius)
                                               ? TKBC_UI_DARKPURPLE_ALPHA
                                               : TKBC_UI_TEAL_ALPHA));
    if (CheckCollisionPointCircle(mouse, edit_center, circle_radius)) {
        tooltip_edit_script = true;
        if (can_send && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            DrawCircleV(edit_center, circle_radius, TKBC_UI_PURPLE_ALPHA);
            tkbc_draw_circle_with_pen(edit_center, circle_radius, TKBC_UI_PURPLE_ALPHA);
            if (env->script_menu_mouse_interaction_box >= 0 &&
                (size_t) env->script_menu_mouse_interaction_box < env->scripts.count) {
                tkbc_script_menu_open_live_editor(env,
                                                  env->scripts.elements[env->script_menu_mouse_interaction_box].id);
            }
            is_the_same_box_as_last_double_click = -1;
        }
    }

    tkbc_draw_circle_with_arrow(send_center, circle_radius,
                                !can_send ? TKBC_UI_GRAY_ALPHA
                                          : (CheckCollisionPointCircle(mouse, send_center, circle_radius)
                                                 ? TKBC_UI_DARKPURPLE_ALPHA
                                                 : TKBC_UI_TEAL_ALPHA));
    if (CheckCollisionPointCircle(mouse, send_center, circle_radius)) {
        tooltip_send_scripts = true;
        if (can_send && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            DrawCircleV(send_center, circle_radius, TKBC_UI_PURPLE_ALPHA);
            tkbc_draw_circle_with_arrow(send_center, circle_radius, TKBC_UI_PURPLE_ALPHA);
            tkbc_script_menu_send_selected(env);
            is_the_same_box_as_last_double_click = -1;
        }
    }

    if (tooltip_deletion_x) {  // tooltip for the delete X circles
        const char *tooltip_text = "delete";
        const int font_size = 18;
        const float spacing = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size, spacing,
                           padding / 2);
    }
    if (tooltip_new_live_script) {
        const char *tooltip_text = "new live script";
        const int font_size = 18;
        const float spacing = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size, spacing,
                           padding / 2);
    }
    if (tooltip_edit_script) {
        const char *tooltip_text = "edit script";
        const int font_size = 18;
        const float spacing = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size, spacing,
                           padding / 2);
    }
    if (tooltip_send_scripts) {
        const char *tooltip_text = "send selected scripts";
        const int font_size = 18;
        const float spacing = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size, spacing,
                           padding / 2);
    }
    if (tooltip_client_live_script) {
        const char *tooltip_text = "new live script from client kites";
        const int font_size = 18;
        const float spacing = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size, spacing,
                           padding / 2);
    }

    return false;
}

/**
 * @brief This function is responsible for displaying all loaded audio tracks
 * as a list below the "Music Menu" heading, mirroring tkbc_ui_script_menu()
 * exactly: same rows, same
 * ctrl/shift multi selection, same right-click rename of the name, same
 * delete circles and the same DELETE / DOWNLOAD / NO AUDIO / CONFIRM button
 * row. The differences are the ones the audio domain imposes: the menu sits
 * on the right side of the screen so it can be open together with the script
 * menu (both are toggled by the same keybind, TAB by default), CONFIRM adds
 * new bottom timelines for the selected tracks without unloading the ones
 * that are already loaded, DOWNLOAD writes the encoded audio bytes to
 * tkbc_dir, and the one circle below the buttons is a microphone-recording
 * plus (like the script menu's new-script plus): it opens the microphone
 * selection popup, and picking a device creates a new placeholder timeline
 * that can record a fresh soundtrack (see tkbc-ui.c's tkbc_ui_mic_popup()
 * and tkbc-mic-recorder.c). There is no live-editor/send circle because
 * audio has neither.
 *
 * @param env The global state of the application.
 * @return Always false; the shared visibility is handled centrally by
 * tkbc_ui_menus_handle_keys()/tkbc_ui_close_menus().
 */
bool tkbc_ui_audio_menu(Env *env) {
    // The row that took part in the last double click, like in the script menu.
    static ssize_t is_the_same_box_as_last_double_click = -1;
    // Visibility (TAB toggle, ESC hide) is handled centrally for both menus
    // by tkbc_ui_menus_handle_keys() before this runs.
    if (!env->menus_interaction) {
        for (size_t i = 0; i < env->music_tracks.count; ++i) {
            env->music_tracks.elements[i].name_input.is_active = false;
            env->music_tracks.elements[i].name_input.selection_start = SIZE_MAX;
            env->music_tracks.elements[i].selected = false;
        }
        env->audio_menu_selection_anchor = -1;
        is_the_same_box_as_last_double_click = -1;
        return false;
    }

    // The delete key removes the marked rows of the multi selection (or just
    // the activated one when nothing is marked) without leaving the menu. The
    // name inputs of both menus own their editing keys, so none of them must
    // be active here.
    if (!env->text_input_active && !tkbc_script_menu_name_input_active(env) &&
        (IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE))) {
        if (tkbc_audio_menu_delete_selected(env) > 0) {
            is_the_same_box_as_last_double_click = -1;
        }
    }

    // Ctrl+A marks every row of the multi selection without leaving the menu.
    if (!env->text_input_active && !tkbc_script_menu_name_input_active(env) &&
        (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_A)) {
        for (size_t i = 0; i < env->music_tracks.count; ++i) {
            env->music_tracks.elements[i].selected = true;
        }
    }

    // Right side of the screen, opposite of the script menu, so both menus
    // fit next to each other when TAB opens them together.
    env->audio_menu_base =
        (Rectangle){env->window_width - env->window_width * 0.4, 0, env->window_width * 0.4, env->window_height};

    size_t tracks_count = env->music_tracks.count;
    float padding = 10;
    // The half-row heading band sits above the list; the rows and the
    // scrollbar start below it. The button row at the bottom is anchored
    // independently of the title height (see its y position below), so it
    // keeps its exact previous position and the list shows one entry less.
    const float title_height = tkbc_ui_menu_title_height(env);
    Rectangle audio_box = {
        .x = env->audio_menu_base.x + padding,
        .y = env->audio_menu_base.y + title_height + padding / 2,
        .width = env->audio_menu_base.width - env->audio_menu_scrollbar.base.width - 2 * padding,
        .height = env->box_height - padding,
    };
    Rectangle outer_audio_box = {
        .x = env->audio_menu_base.x,
        .y = env->audio_menu_base.y + title_height,
        .width = env->audio_menu_base.width - env->audio_menu_scrollbar.base.width,
        .height = env->box_height,
    };

    env->screen_items = tkbc_ui_menu_screen_items(env);
    Rectangle audio_list_base = env->audio_menu_base;
    audio_list_base.y += title_height;
    audio_list_base.height -= title_height;
    tkbc_scrollbar(&env->audio_menu_scrollbar, audio_list_base, env->box_height, tracks_count, env->screen_items,
                   &env->audio_menu_top_interaction_box);

    BeginScissorMode(env->audio_menu_base.x, env->audio_menu_base.y,
                     env->audio_menu_base.width - env->audio_menu_scrollbar.base.width, env->audio_menu_base.height);

    int font_size = 22;
    Vector2 text_size;
    Vector2 mouse = GetMousePosition();
    bool double_click_confirm = false;
    bool tooltip_deletion_x = false;
    bool tooltip_new_mic_recording = false;

    tkbc_ui_draw_menu_title(env, env->audio_menu_base, env->audio_menu_scrollbar.base.width, padding, "Music Menu");

    for (size_t box = env->audio_menu_top_interaction_box;
         box < env->screen_items + env->audio_menu_top_interaction_box && box < tracks_count; ++box) {

        // The delete circle belongs to the row, so its geometry is needed
        // before the click on the row itself gets handled.
        const float delete_circle_radius = audio_box.height / 2.0;
        const Vector2 circle_center = {
            .x = audio_box.x + audio_box.width - delete_circle_radius,
            .y = audio_box.y + delete_circle_radius,
        };

        // The row band is rounded like the hovering band of the keybinds list.
        if (CheckCollisionPointRec(mouse, outer_audio_box) && !env->audio_menu_mouse_interaction) {
            DrawRectangleRounded(outer_audio_box, 0.25, 10, TKBC_UI_TEAL_ALPHA);
        }
        if (env->audio_menu_mouse_interaction && (ssize_t) box == env->audio_menu_mouse_interaction_box) {
            DrawRectangleRounded(outer_audio_box, 0.25, 10, TKBC_UI_TEAL_ALPHA);
        }
        if (env->music_tracks.elements[box].selected) {
            // The marked rows of the multi selection get a full width band so
            // they stay recognizable independent of the activated row.
            DrawRectangleRounded(outer_audio_box, 0.25, 10, TKBC_UI_PURPLE_ALPHA);
        }

        DrawRectangleRounded(audio_box, 1, 10, TKBC_UI_GRAY_ALPHA);

        if (CheckCollisionPointRec(mouse, audio_box)) {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
                env->audio_menu_mouse_interaction = true;
                env->audio_menu_mouse_interaction_box = box;
            }

            // The delete circle is part of the row, a click on it only
            // removes that row and must not change the multi selection.
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
                !CheckCollisionPointCircle(mouse, circle_center, delete_circle_radius)) {
                tkbc_audio_menu_apply_click_selection(env, box);
            }

            if (!env->audio_menu_mouse_interaction) {
                DrawRectangleRounded(audio_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
            }
        }

        if (env->audio_menu_mouse_interaction && (ssize_t) box == env->audio_menu_mouse_interaction_box) {

            DrawRectangleRounded(audio_box, 1, 10, TKBC_UI_PURPLE_ALPHA);
            if (is_mouse_double_click(MOUSE_LEFT_BUTTON) && (ssize_t) box == is_the_same_box_as_last_double_click &&
                CheckCollisionPointRec(mouse, audio_box)) {
                is_the_same_box_as_last_double_click = -1;
                double_click_confirm = true;
            } else if (IsMouseButtonReleased(MOUSE_LEFT_BUTTON)) {
                is_the_same_box_as_last_double_click = box;
            }
        }

        {
            tkbc_draw_circle_with_x(circle_center, delete_circle_radius, TKBC_UI_GRAY_ALPHA);
            if (CheckCollisionPointCircle(mouse, circle_center, delete_circle_radius)) {
                tooltip_deletion_x = true;
                if (env->audio_menu_mouse_interaction) {
                    DrawCircleV(circle_center, delete_circle_radius, TKBC_UI_DARKPURPLE_ALPHA);
                } else {
                    DrawCircleV(circle_center, delete_circle_radius, TKBC_UI_PURPLE_ALPHA);
                }

                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    DrawCircleV(circle_center, delete_circle_radius, TKBC_UI_PURPLE_ALPHA);

                    UUID deleted_track_id = env->music_tracks.elements[box].id;

                    // Same deletion the timeline delete button uses: remove
                    // the track locally and queue MESSAGE_MUSIC_DELETE for
                    // the network layer (dropped offline).
                    tkbc_music_remove(env, deleted_track_id, true);
                    env->audio_menu_mouse_interaction_box = -1;
                    env->audio_menu_mouse_interaction = false;
                    // The rows below the deleted one moved up, so the anchor
                    // of the multi selection would point at the wrong row.
                    env->audio_menu_selection_anchor = -1;
                    is_the_same_box_as_last_double_click = -1;
                    if (env->audio_menu_top_interaction_box > 0) {
                        env->audio_menu_top_interaction_box -= 1;
                    }
                    // The remove above freed the track's space and shrunk the
                    // array. You can't modify the tracks count in place because the scrollbar is already calculated.
                    // The menu redraws next frame.
                    break;
                }
            }
        }

        const float spacing = 2;
        Music_Track *track = &env->music_tracks.elements[box];
        // Right-click rename like script names: the shared activate callback
        // only accepts right clicks here (a left click selects the row for
        // CONFIRM/DOWNLOAD and must not start editing).
        tkbc_music_track_init_name_input(track);
        track->name_input.activate = tkbc_activate_script_text_input;
        track->name_input.user_data = env;
        track->name_input.font = env->font;
        track->name_input.text_color = TKBC_UI_BLACK;
        track->name_input.spacing = spacing;
        track->name_input.max_char = 255;
        const char *name = tkbc_text_input_cstr(&track->name_input);
        text_size = tkbc_reduce_str_to_fit_box(env->font, name, &font_size, spacing, audio_box);

        {
            Rectangle text_element_box = audio_box;
            text_element_box.width -= delete_circle_radius * 2;
            text_element_box.width -= 2 * padding;
            text_element_box.x += padding;

            track->name_input.box = text_element_box;
            track->name_input.font_size = font_size;

            tkbc_handle_text_input(&track->name_input, &track->space);
            // Keep file_name (timeline label, network load, download) on the
            // edited name, which may have been reallocated while typing.
            tkbc_music_track_sync_file_name(track);
            env->text_input_active |= track->name_input.is_active;
        }

        // A mic placeholder has no audio yet: mark its row with a small dot
        // (red while recording, teal while paused, gray before the first
        // take) so it is recognizable as a recording timeline in the list.
        if (track->is_mic_recording_track) {
            Vector2 dot_center = {
                audio_box.x + audio_box.width - delete_circle_radius * 2 - padding,
                audio_box.y + audio_box.height / 2,
            };
            Color dot_color = TKBC_UI_GRAY;
            if (track->mic_rec_state == MIC_REC_RECORDING) {
                dot_color = TKBC_UI_RED;
            } else if (track->mic_rec_state == MIC_REC_PAUSED) {
                dot_color = TKBC_UI_TEAL;
            }
            DrawCircleV(dot_center, 4.0f, dot_color);
        }

        audio_box.y += audio_box.height + padding;
        outer_audio_box.y += env->box_height;
    }

    /* ------------------------- Buttons ------------------------------------- */

    const size_t interaction_buttons_count = 4;
    outer_audio_box.width = (outer_audio_box.width - (padding * interaction_buttons_count)) / interaction_buttons_count;
    outer_audio_box.height = env->box_height * 0.5;
    // Anchored at screen_items + 1 rows, not at the title band: the button
    // row keeps the position it had before the heading existed.
    outer_audio_box.y = env->box_height * (env->screen_items + 1) + env->box_height / 2.f;

    const float spacing = 2;
    Vector2 p;

    // Subtract that to be consistent in the adding for all buttons this way they are easy to reorder.
    outer_audio_box.x -= outer_audio_box.width;

    /* ------------------------- Delete key ---------------------------------- */
    outer_audio_box.x += padding + outer_audio_box.width;

    // Without a delete target the button is drawn inactive, because the
    // deletion always needs a marked row or at least an activated one.
    bool deletable = tkbc_audio_menu_has_selected_target(env);
    if (!deletable) {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_GRAY_ALPHA);
    } else if (CheckCollisionPointRec(mouse, outer_audio_box)) {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_TEAL_ALPHA);
    }

    if (deletable && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, outer_audio_box)) {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_PURPLE_ALPHA);

        if (tkbc_audio_menu_delete_selected(env) > 0) {
            // The rows shifted, so a remembered double click row is meaningless.
            is_the_same_box_as_last_double_click = -1;
        }
    }

    const char *delete_track = "DELETE";
    text_size = tkbc_reduce_str_to_fit_box(env->font, delete_track, &font_size, spacing, outer_audio_box);
    p.x = outer_audio_box.x + outer_audio_box.width * 0.5 - text_size.x * 0.5;
    p.y = outer_audio_box.y + outer_audio_box.height * 0.5 - text_size.y * 0.5;
    tkbc_BeginScissorMode(outer_audio_box);
    DrawTextEx(env->font, delete_track, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    /* ------------------------- Download key --------------------------------- */
    outer_audio_box.x += padding + outer_audio_box.width;

    bool downloadable = tkbc_audio_menu_has_selected_target(env);
    if (!downloadable) {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_GRAY_ALPHA);
    } else if (CheckCollisionPointRec(mouse, outer_audio_box)) {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_TEAL_ALPHA);
    }

    // Gate on having a target instead of on an activated row, so a selection
    // made without clicking a row first (Ctrl+A) can be downloaded too; the
    // add-fallback below then simply finds nothing extra to mark.
    if (tkbc_audio_menu_has_selected_target(env)) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, outer_audio_box)) {
            DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_PURPLE_ALPHA);

            tkbc_make_dir_recursive_if_not_existis(env->tkbc_dir);
            tkbc_audio_menu_add__audio_menu_mouse_interaction_box__to_selected_tracks_if_not_other_selection_exists(
                env);
            tkbc_download_all_selected_music_tracks(env);

            tkbc_audio_menu_remove_all_selected_targets(env);
            env->audio_menu_mouse_interaction_box = -1;
            env->audio_menu_mouse_interaction = false;
            env->audio_menu_selection_anchor = -1;
        }
    }

    const char *download = "DOWNLOAD";
    text_size = tkbc_reduce_str_to_fit_box(env->font, download, &font_size, spacing, outer_audio_box);
    p.x = outer_audio_box.x + outer_audio_box.width * 0.5 - text_size.x * 0.5;
    p.y = outer_audio_box.y + outer_audio_box.height * 0.5 - text_size.y * 0.5;
    tkbc_BeginScissorMode(outer_audio_box);
    DrawTextEx(env->font, download, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    /* ------------------------- NO AUDIO KEY --------------------------------- */
    outer_audio_box.x += padding + outer_audio_box.width;

    if (CheckCollisionPointRec(mouse, outer_audio_box)) {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_TEAL_ALPHA);
    }

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, outer_audio_box)) {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_PURPLE_ALPHA);

        tkbc_audio_menu_hide_all_timelines(env);
        env->audio_menu_mouse_interaction_box = -1;
        tkbc_ui_close_menus(env);
    }

    const char *no_audio = "NO AUDIO";
    text_size = tkbc_reduce_str_to_fit_box(env->font, no_audio, &font_size, spacing, outer_audio_box);
    p.x = outer_audio_box.x + outer_audio_box.width * 0.5 - text_size.x * 0.5;
    p.y = outer_audio_box.y + outer_audio_box.height * 0.5 - text_size.y * 0.5;
    tkbc_BeginScissorMode(outer_audio_box);
    DrawTextEx(env->font, no_audio, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    /* ------------------------- Confirm key --------------------------------- */

    outer_audio_box.x += padding + outer_audio_box.width;

    if (CheckCollisionPointRec(mouse, outer_audio_box)) {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_TEAL_ALPHA);
    }

    if (tkbc_audio_menu_has_selected_target(env) || double_click_confirm) {
        if ((IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, outer_audio_box)) ||
            double_click_confirm) {
            DrawRectangleRounded(outer_audio_box, 1, 10, TKBC_UI_PURPLE_ALPHA);

            // Add new audio timelines for the selected tracks. Timelines
            // that are already loaded stay loaded; CONFIRM never unloads.
            tkbc_audio_menu_confirm_selected_timelines(env, double_click_confirm);
            tkbc_ui_close_menus(env);
        }
    }

    const char *confirm = "CONFIRM";
    text_size = tkbc_reduce_str_to_fit_box(env->font, confirm, &font_size, spacing, outer_audio_box);
    p.x = outer_audio_box.x + outer_audio_box.width * 0.5 - text_size.x * 0.5;
    p.y = outer_audio_box.y + outer_audio_box.height * 0.5 - text_size.y * 0.5;
    tkbc_BeginScissorMode(outer_audio_box);
    DrawTextEx(env->font, confirm, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    EndScissorMode();

    /* --------- Plus button: new microphone recording ---------------------- */

    // Same circle geometry and anchor as the script menu's new-script plus
    // button, centered on the audio menu: clicking it opens the small
    // microphone selection popup instead of creating the track right away.
    const float circle_radius = fminf(env->box_height * 0.2f, 18.0f);
    const float circle_center_y = env->box_height * (float) (env->screen_items + 1) + env->box_height * 0.25f;
    const Vector2 plus_center = {env->audio_menu_base.x + env->audio_menu_base.width / 2, circle_center_y};

    tkbc_draw_circle_with_plus(plus_center, circle_radius,
                               CheckCollisionPointCircle(mouse, plus_center, circle_radius) ? TKBC_UI_PURPLE_ALPHA
                                                                                            : TKBC_UI_TEAL_ALPHA);
    if (CheckCollisionPointCircle(mouse, plus_center, circle_radius)) {
        tooltip_new_mic_recording = true;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            DrawCircleV(plus_center, circle_radius, TKBC_UI_PURPLE_ALPHA);
            tkbc_draw_circle_with_plus(plus_center, circle_radius, TKBC_UI_PURPLE_ALPHA);
            tkbc_mic_popup_open(env);
        }
    }

    if (tooltip_deletion_x) {  // tooltip for the delete X circles
        const char *tooltip_text = "delete";
        const int font_size = 18;
        const float spacing = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size, spacing,
                           padding / 2);
    }
    if (tooltip_new_mic_recording) {
        const char *tooltip_text = "record microphone";
        const int font_size = 18;
        const float spacing = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size, spacing,
                           padding / 2);
    }

    return false;
}

/**
 * @brief Intersects a box with the middle column viewport
 * (env.live_editor.middle_viewport, set while the palette, values and the
 * buttons below them are drawn and zero-sized outside that section).
 * Returns a zero-sized box when they do not overlap. A zero-sized
 * viewport leaves the box unchanged.
 */
static Rectangle tkbc_live_editor_clip_to_middle_viewport(const Env *env, Rectangle box) {
    Rectangle viewport = env->live_editor.middle_viewport;
    if (viewport.width <= 0.0f || viewport.height <= 0.0f) {
        return box;
    }
    float x0 = fmaxf(box.x, viewport.x);
    float y0 = fmaxf(box.y, viewport.y);
    float x1 = fminf(box.x + box.width, viewport.x + viewport.width);
    float y1 = fminf(box.y + box.height, viewport.y + viewport.height);
    if (x1 <= x0 || y1 <= y0) {
        return (Rectangle){0};
    }
    return (Rectangle){x0, y0, x1 - x0, y1 - y0};
}

/**
 * @brief Draws a labeled button of the live editor.
 *
 * @return True when the button was clicked in this frame.
 */
static bool tkbc_live_editor_button(Env *env, Rectangle box, const char *label, bool enabled, bool active) {
    box = tkbc_live_editor_clip_to_middle_viewport(env, box);
    if (box.width <= 0.0f || box.height <= 0.0f) {
        return false;
    }
    Vector2 mouse = GetMousePosition();
    bool hovered = CheckCollisionPointRec(mouse, box);
    if (!enabled) {
        DrawRectangleRounded(box, TKBC_LIVE_EDITOR_PANEL_ROUNDNESS, TKBC_LIVE_EDITOR_PANEL_CORNER_SEGMENTS,
                             TKBC_UI_GRAY_ALPHA);
    } else if (hovered) {
        DrawRectangleRounded(box, TKBC_LIVE_EDITOR_PANEL_ROUNDNESS, TKBC_LIVE_EDITOR_PANEL_CORNER_SEGMENTS,
                             TKBC_UI_DARKPURPLE_ALPHA);
    } else if (active) {
        DrawRectangleRounded(box, TKBC_LIVE_EDITOR_PANEL_ROUNDNESS, TKBC_LIVE_EDITOR_PANEL_CORNER_SEGMENTS,
                             TKBC_UI_PURPLE_ALPHA);
    } else {
        DrawRectangleRounded(box, TKBC_LIVE_EDITOR_PANEL_ROUNDNESS, TKBC_LIVE_EDITOR_PANEL_CORNER_SEGMENTS,
                             TKBC_UI_TEAL_ALPHA);
    }

    bool clicked = enabled && hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (clicked) {
        DrawRectangleRounded(box, TKBC_LIVE_EDITOR_PANEL_ROUNDNESS, TKBC_LIVE_EDITOR_PANEL_CORNER_SEGMENTS,
                             TKBC_UI_PURPLE_ALPHA);
    }

    int font_size = TKBC_LIVE_EDITOR_BUTTON_FONT_SIZE;
    const float spacing = TKBC_LIVE_EDITOR_TEXT_SPACING;
    Vector2 text_size = tkbc_reduce_str_to_fit_box(env->font, label, &font_size, spacing, box);
    Vector2 p = {
        .x = box.x + box.width * 0.5f - text_size.x * 0.5f,
        .y = box.y + box.height * 0.5f - text_size.y * 0.5f,
    };
    tkbc_BeginScissorMode(box);
    DrawTextEx(env->font, label, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();
    return clicked;
}

/**
 * @brief Measures the rendered height of a text with the given font settings.
 */
static float tkbc_live_editor_text_height(Env *env, const char *text, int font_size, float spacing) {
    return MeasureTextEx(env->font, text, font_size, spacing).y;
}

/**
 * @brief Measures the height of a live editor field label.
 */
static float tkbc_live_editor_field_label_height(Env *env, const char *label) {
    return tkbc_live_editor_text_height(env, label, TKBC_LIVE_EDITOR_LABEL_FONT_SIZE, TKBC_LIVE_EDITOR_LABEL_SPACING);
}

/**
 * @brief Gap between a field label and its input box, derived from the box.
 */
static float tkbc_live_editor_label_gap(float field_height) {
    return field_height * TKBC_LIVE_EDITOR_LABEL_GAP_RATIO;
}

/**
 * @brief Draws the label and the box of a numeric live editor text field.
 */
static void tkbc_live_editor_draw_field(Env *env, Text_Input *input, Rectangle box, const char *label) {
    box = tkbc_live_editor_clip_to_middle_viewport(env, box);
    if (box.width <= 0.0f || box.height <= 0.0f) {
        return;
    }
    float label_height = tkbc_live_editor_field_label_height(env, label);
    float label_gap = tkbc_live_editor_label_gap(box.height);
    float label_y = box.y - label_gap - label_height;
    // The scissor must cover the label above the box, not just the box
    // itself, or the label (drawn at label_y < box.y) is clipped away.
    Rectangle labeled_box = {box.x, label_y, box.width, label_height + label_gap + box.height};
    tkbc_BeginScissorMode(labeled_box);
    DrawTextEx(env->font, label, (Vector2){box.x, label_y}, TKBC_LIVE_EDITOR_LABEL_FONT_SIZE,
               TKBC_LIVE_EDITOR_LABEL_SPACING, TKBC_UI_WHITE);
    EndScissorMode();
    DrawRectangleRounded(box, TKBC_LIVE_EDITOR_PANEL_ROUNDNESS, TKBC_LIVE_EDITOR_PANEL_CORNER_SEGMENTS,
                         TKBC_UI_LIGHTGRAY_ALPHA);
    input->box = box;
    tkbc_handle_text_input(input, &env->live_editor.input_space);
    env->text_input_active |= input->is_active;
}

/**
 * @brief Returns the short BASIC API style name of an action kind.
 */
static const char *tkbc_live_editor_action_name(Action_Kind kind) {
    switch (kind) {
    case ACTION_KITE_QUIT: return "KITE_QUIT";
    case ACTION_KITE_WAIT: return "KITE_WAIT";
    case ACTION_KITE_MOVE: return "KITE_MOVE";
    case ACTION_KITE_MOVE_ADD: return "KITE_MOVE_ADD";
    case ACTION_KITE_ROTATION: return "KITE_ROTATION";
    case ACTION_KITE_ROTATION_ADD: return "KITE_ROTATION_ADD";
    case ACTION_KITE_TIP_ROTATION: return "KITE_TIP_ROTATION";
    case ACTION_KITE_TIP_ROTATION_ADD: return "KITE_TIP_ROTATION_ADD";
    case ACTION_KIND_NULL:
    case ACTION_KIND_COUNT: break;
    }
    return "UNKNOWN";
}

/**
 * @brief Returns the short API name of a Bezier curve action.
 */
static const char *tkbc_live_editor_bezier_name(Live_Bezier_Kind kind) {
    switch (kind) {
    case LIVE_BEZIER_QUADRATIC: return "BEZIER_QUADRATIC";
    case LIVE_BEZIER_CUBIC: return "BEZIER_CUBIC";
    case LIVE_BEZIER_QUADRATIC_ADD: return "BEZIER_QUADRATIC_ADD";
    case LIVE_BEZIER_CUBIC_ADD: return "BEZIER_CUBIC_ADD";
    case LIVE_BEZIER_NONE: break;
    }
    return "UNKNOWN";
}

/**
 * @brief Formats one action of the live script for its list row.
 */
static void tkbc_live_editor_action_text(const Live_Action *action, char *buffer, size_t buffer_size) {
    // No text indentation: the nesting depth is shown by indenting the
    // whole row box (and its connector lines), not the label text.
    char set_buf[24];
    snprintf(set_buf, sizeof(set_buf), "%s", action->same_set_as_previous ? "SET " : "");
    const char *set = set_buf;
    size_t kite_count = action->kite_ids.count;

    if (action->bezier_kind != LIVE_BEZIER_NONE) {
        const char *name = tkbc_live_editor_bezier_name(action->bezier_kind);
        switch (action->bezier_kind) {
        case LIVE_BEZIER_QUADRATIC:
            snprintf(buffer, buffer_size, "%s%s k:%zu p3:(%g,%g) %gs", set, name, kite_count, action->p3.x,
                     action->p3.y, action->duration);
            break;
        case LIVE_BEZIER_CUBIC:
            snprintf(buffer, buffer_size, "%s%s k:%zu p4:(%g,%g) %gs", set, name, kite_count, action->p4.x,
                     action->p4.y, action->duration);
            break;
        case LIVE_BEZIER_QUADRATIC_ADD:
            snprintf(buffer, buffer_size, "%s%s k:%zu p3:(%g,%g) %gs", set, name, kite_count, action->p3.x,
                     action->p3.y, action->duration);
            break;
        case LIVE_BEZIER_CUBIC_ADD:
            snprintf(buffer, buffer_size, "%s%s k:%zu p4:(%g,%g) %gs", set, name, kite_count, action->p4.x,
                     action->p4.y, action->duration);
            break;
        case LIVE_BEZIER_NONE: break;
        }
        return;
    }

    switch (action->kind) {
    case ACTION_KITE_MOVE:
    case ACTION_KITE_MOVE_ADD:
        snprintf(buffer, buffer_size, "%s%s k:%zu x:%g y:%g %gs", set, tkbc_live_editor_action_name(action->kind),
                 kite_count, action->x, action->y, action->duration);
        break;
    case ACTION_KITE_ROTATION:
    case ACTION_KITE_ROTATION_ADD:
        snprintf(buffer, buffer_size, "%s%s k:%zu %g\u00b0 %gs", set, tkbc_live_editor_action_name(action->kind),
                 kite_count, action->angle, action->duration);
        break;
    case ACTION_KITE_TIP_ROTATION:
    case ACTION_KITE_TIP_ROTATION_ADD:
        snprintf(buffer, buffer_size, "%s%s k:%zu %g\u00b0 %s %gs", set, tkbc_live_editor_action_name(action->kind),
                 kite_count, action->angle, action->tip == LEFT_TIP ? "left" : "right", action->duration);
        break;
    case ACTION_KITE_QUIT:
    case ACTION_KITE_WAIT:
        snprintf(buffer, buffer_size, "%s%s %gs", set, tkbc_live_editor_action_name(action->kind), action->duration);
        break;
    case ACTION_KIND_NULL:
    case ACTION_KIND_COUNT: snprintf(buffer, buffer_size, "UNKNOWN"); break;
    }
}

/**
 * @brief Reads a float from a text input, falling back to a default for empty
 * or malformed input.
 */
static float tkbc_live_editor_input_float(const Text_Input *input, float fallback) {
    const char *text = tkbc_text_input_cstr(input);
    if (!text || text[0] == '\0') {
        return fallback;
    }
    // Normalize a typed decimal comma (German layout) to the '.' strtof
    // expects in the C locale, so "1,5" parses as 1.5 like "1.5".
    char buffer[64];
    if (strlen(text) >= sizeof(buffer)) {
        return fallback;
    }
    strcpy(buffer, text);
    for (size_t i = 0; buffer[i] != '\0'; ++i) {
        if (buffer[i] == ',') {
            buffer[i] = '.';
        }
    }
    char *end = NULL;
    float value = strtof(buffer, &end);
    if (end == buffer || (end && *end != '\0')) {
        return fallback;
    }
    return value;
}

/**
 * @brief Copies the current field values and kite selection into an action.
 */
static void tkbc_live_editor_action_from_inputs(Env *env, Live_Action *action) {
    Live_Editor *editor = &env->live_editor;
    tkbc_live_editor_copy_kite_ids(&editor->actions_space, &editor->kite_selection, &action->kite_ids);
    action->kind = tkbc_is_valid_action_kind(editor->kind) ? editor->kind : ACTION_KITE_WAIT;
    action->bezier_kind = editor->bezier_kind;
    action->same_set_as_previous =
        editor->join_set && (editor->selected_action > 0 || (editor->selected_action < 0 && editor->actions.count > 0));
    action->duration = tkbc_live_editor_input_float(&editor->duration_input, 0);
    action->x = tkbc_live_editor_input_float(&editor->x_input, 0);
    action->y = tkbc_live_editor_input_float(&editor->y_input, 0);
    action->angle = tkbc_live_editor_input_float(&editor->angle_input, 0);
    action->rotation_duration = tkbc_live_editor_input_float(&editor->rotation_duration_input, 0);
    action->p1 = (Vector2){tkbc_live_editor_input_float(&editor->p1x_input, 0),
                           tkbc_live_editor_input_float(&editor->p1y_input, 0)};
    action->p2 = (Vector2){tkbc_live_editor_input_float(&editor->p2x_input, 0),
                           tkbc_live_editor_input_float(&editor->p2y_input, 0)};
    action->p3 = (Vector2){tkbc_live_editor_input_float(&editor->p3x_input, 0),
                           tkbc_live_editor_input_float(&editor->p3y_input, 0)};
    action->p4 = (Vector2){tkbc_live_editor_input_float(&editor->p4x_input, 0),
                           tkbc_live_editor_input_float(&editor->p4y_input, 0)};
    // TIP has no zero value, so never let a stale editor state reach a frame.
    action->tip = tkbc_is_valid_tip(editor->tip) ? editor->tip : LEFT_TIP;
    if (action->duration < 0) {
        action->duration = 0;
    }
    if (action->rotation_duration < 0) {
        action->rotation_duration = 0;
    }
}

/**
 * @brief Loads an existing action into the numeric fields for editing.
 */
static void tkbc_live_editor_inputs_from_action(Env *env, const Live_Action *action) {
    Live_Editor *editor = &env->live_editor;
    char buffer[32];
#define SET_LIVE_INPUT(input, value)                                                                                   \
    snprintf(buffer, sizeof(buffer), "%.6g", (value));                                                                 \
    tkbc_text_input_set_text(&(input), &editor->input_space, buffer)
    SET_LIVE_INPUT(editor->duration_input, action->duration);
    SET_LIVE_INPUT(editor->x_input, action->x);
    SET_LIVE_INPUT(editor->y_input, action->y);
    SET_LIVE_INPUT(editor->angle_input, action->angle);
    SET_LIVE_INPUT(editor->rotation_duration_input, action->rotation_duration);
    SET_LIVE_INPUT(editor->p1x_input, action->p1.x);
    SET_LIVE_INPUT(editor->p1y_input, action->p1.y);
    SET_LIVE_INPUT(editor->p2x_input, action->p2.x);
    SET_LIVE_INPUT(editor->p2y_input, action->p2.y);
    SET_LIVE_INPUT(editor->p3x_input, action->p3.x);
    SET_LIVE_INPUT(editor->p3y_input, action->p3.y);
    SET_LIVE_INPUT(editor->p4x_input, action->p4.x);
    SET_LIVE_INPUT(editor->p4y_input, action->p4.y);
#undef SET_LIVE_INPUT

    tkbc_live_editor_copy_kite_ids(&editor->actions_space, &action->kite_ids, &editor->kite_selection);
    editor->kind = tkbc_is_valid_action_kind(action->kind) ? action->kind : ACTION_KITE_WAIT;
    // Non-tip actions carry no meaningful tip (zero), which is not a valid TIP.
    editor->tip = (editor->kind == ACTION_KITE_TIP_ROTATION || editor->kind == ACTION_KITE_TIP_ROTATION_ADD) &&
                          tkbc_is_valid_tip(action->tip)
                      ? action->tip
                      : LEFT_TIP;
    editor->bezier_kind = action->bezier_kind;
    editor->join_set = action->same_set_as_previous;
}

/**
 * @brief Adds or updates the action currently described by the input fields.
 */
static void tkbc_live_editor_store_current_action(Env *env) {
    Live_Editor *editor = &env->live_editor;
    Live_Action action = {0};
    tkbc_live_editor_action_from_inputs(env, &action);

    bool updated_existing = false;
    if (editor->selected_action >= 0 && (size_t) editor->selected_action < editor->actions.count) {
        size_t index = (size_t) editor->selected_action;
        bool was_selected = editor->actions.elements[index].selected;
        int old_depth = editor->actions.elements[index].nesting_depth;
        int old_seq_group = editor->actions.elements[index].sequence_group;
        int old_seq_depth = editor->actions.elements[index].sequence_depth;
        Action_Kind old_kind = editor->actions.elements[index].kind;
        editor->actions.elements[index] = action;
        editor->actions.elements[index].selected = was_selected;
        // Editing values must not flatten a loaded nested/sequential row.
        editor->actions.elements[index].nesting_depth = old_depth;
        if (action.bezier_kind == LIVE_BEZIER_NONE && old_seq_group != 0 && action.kind == old_kind) {
            editor->actions.elements[index].sequence_group = old_seq_group;
            editor->actions.elements[index].sequence_depth = old_seq_depth;
        }
        if (index == 0) {
            editor->actions.elements[index].same_set_as_previous = false;
        }
        updated_existing = true;
    } else {
        space_dap(&editor->actions_space, &editor->actions, action);
        editor->selected_action = -1;
    }
    editor->actions_changed = true;
    tkbc_live_editor_apply_actions(env);
    // Keep an updated row chosen so the fields keep editing that action. A
    // newly added action is not selected unless the user picks it in the list.
    if (updated_existing && editor->selected_action >= 0 && (size_t) editor->selected_action < editor->actions.count) {
        editor->join_set = editor->actions.elements[(size_t) editor->selected_action].same_set_as_previous;
    }
}

/**
 * @brief Removes one action from the editor state without rebuilding the
 * script. Callers that delete several actions apply the result once afterwards.
 */
static void tkbc_live_editor_remove_action_at(Live_Editor *editor, size_t index) {
    if (index >= editor->actions.count) {
        return;
    }
    for (size_t i = index; i + 1 < editor->actions.count; ++i) {
        editor->actions.elements[i] = editor->actions.elements[i + 1];
    }
    editor->actions.count -= 1;
    if (index == 0 && editor->actions.count > 0) {
        editor->actions.elements[0].same_set_as_previous = false;
    }
    if (editor->selected_action >= (ssize_t) editor->actions.count) {
        editor->selected_action = -1;
    }
    if (editor->selection_anchor < 0 || (size_t) editor->selection_anchor == index) {
        editor->selection_anchor = -1;
    } else if ((size_t) editor->selection_anchor > index) {
        editor->selection_anchor -= 1;
    }
    editor->actions_changed = true;
}

/**
 * @brief Removes one action and repairs the SET flag of the following one.
 */
static void tkbc_live_editor_remove_action(Env *env, size_t index) {
    tkbc_live_editor_remove_action_at(&env->live_editor, index);
    tkbc_live_editor_apply_actions(env);
}

/**
 * @brief Removes every marked action of the action list at once. When nothing
 * is marked the currently edited row is removed, so Delete/Backspace always act
 * on a row the user can see. The script is rebuilt only once for the whole
 * batch instead of once per removed action.
 *
 * @param env The global state of the application.
 * @return The number of actions that got deleted.
 */
static size_t tkbc_live_editor_delete_selected_actions(Env *env) {
    Live_Editor *editor = &env->live_editor;
    if (editor->actions.count == 0) {
        return 0;
    }

    bool any_marked = false;
    for (size_t i = 0; i < editor->actions.count; ++i) {
        any_marked = any_marked || editor->actions.elements[i].selected;
    }
    if (!any_marked && editor->selected_action >= 0 && (size_t) editor->selected_action < editor->actions.count) {
        editor->actions.elements[(size_t) editor->selected_action].selected = true;
    }

    bool removed_active = editor->selected_action >= 0 && (size_t) editor->selected_action < editor->actions.count &&
                          editor->actions.elements[(size_t) editor->selected_action].selected;

    size_t deleted = 0;
    for (;;) {
        ssize_t marked_action = -1;
        // Search from the start on every round: removing an action shifts all
        // following rows, so indices saved from an earlier pass go stale.
        for (size_t i = 0; i < editor->actions.count; ++i) {
            if (editor->actions.elements[i].selected) {
                marked_action = (ssize_t) i;
                break;
            }
        }
        if (marked_action < 0) {
            break;
        }
        tkbc_live_editor_remove_action_at(editor, (size_t) marked_action);
        deleted += 1;
    }

    if (deleted > 0) {
        if (removed_active) {
            editor->selected_action = -1;
        }
        editor->drag_action_index = -1;
        editor->action_drag_active = false;
        editor->drag_target_index = -1;
        tkbc_live_editor_apply_actions(env);
    }
    return deleted;
}

/**
 * @brief Applies the script menu click modifiers to the action list. A plain
 * click starts a new single selection, a ctrl click toggles the clicked row and
 * a shift click selects the range from the anchor to the clicked row.
 */
static void tkbc_live_editor_apply_click_selection(Live_Editor *editor, size_t index) {
    if (index >= editor->actions.count) {
        return;
    }
    bool ctrl_down = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    bool shift_down = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);

    if (shift_down) {
        size_t first = index;
        size_t last = index;
        ssize_t anchor = editor->selection_anchor;
        if (anchor >= 0 && (size_t) anchor < editor->actions.count) {
            first = (size_t) anchor < index ? (size_t) anchor : index;
            last = (size_t) anchor < index ? index : (size_t) anchor;
        }
        for (size_t i = first; i <= last && i < editor->actions.count; ++i) {
            editor->actions.elements[i].selected = true;
        }
        if (anchor == -1) {
            editor->selection_anchor = (ssize_t) index;
        }
        return;
    }

    editor->selection_anchor = (ssize_t) index;
    if (ctrl_down) {
        editor->actions.elements[index].selected = !editor->actions.elements[index].selected;
        return;
    }

    for (size_t i = 0; i < editor->actions.count; ++i) {
        editor->actions.elements[i].selected = false;
    }
    editor->actions.elements[index].selected = true;
}

/**
 * @brief Drops the action multi selection and its shift range.
 */
static void tkbc_live_editor_clear_selection(Live_Editor *editor) {
    for (size_t i = 0; i < editor->actions.count; ++i) {
        editor->actions.elements[i].selected = false;
    }
    editor->selection_anchor = -1;
}

/**
 * @brief Applies the click modifiers to the kite list. The rows are passed in
 * display order so shift clicks always mark the visible range between the
 * anchor and the clicked kite. A plain click starts a new single selection, a
 * ctrl click toggles only the clicked kite.
 */
static void tkbc_live_editor_apply_kite_click_selection(Env *env, const Id *kite_ids, size_t count, size_t index) {
    if (index >= count) {
        return;
    }
    Live_Editor *editor = &env->live_editor;
    bool ctrl_down = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    bool shift_down = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);

    if (shift_down) {
        size_t first = index;
        size_t last = index;
        ssize_t anchor = editor->kite_mark_anchor;
        if (anchor >= 0 && (size_t) anchor < count) {
            first = (size_t) anchor < index ? (size_t) anchor : index;
            last = (size_t) anchor < index ? index : (size_t) anchor;
        }
        for (size_t i = first; i <= last && i < count; ++i) {
            tkbc_live_editor_set_kite_mark(env, kite_ids[i], true);
        }
        // Consecutive shift clicks keep extending the same range.
        if (anchor < 0) {
            editor->kite_mark_anchor = (ssize_t) index;
        }
        return;
    }

    if (ctrl_down) {
        bool marked = tkbc_contains_id(editor->marked_kites, kite_ids[index]);
        editor->kite_mark_anchor = (ssize_t) index;
        tkbc_live_editor_set_kite_mark(env, kite_ids[index], !marked);
        return;
    }

    tkbc_live_editor_clear_kite_marks(env);
    editor->kite_mark_anchor = (ssize_t) index;
    tkbc_live_editor_set_kite_mark(env, kite_ids[index], true);
}

/**
 * @brief Draws a tooltip for a live editor control under the mouse.
 */
static void tkbc_live_editor_control_tooltip(Env *env, Vector2 mouse, float padding, const char *text) {
    const int font_size = TKBC_LIVE_EDITOR_LABEL_FONT_SIZE;
    const float spacing = TKBC_LIVE_EDITOR_TEXT_SPACING;
    Vector2 text_size = MeasureTextEx(env->font, text, font_size, spacing);
    tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, text, font_size, spacing,
                       padding / 2);
}

/**
 * @brief Checks whether an action is part of the SET group of its predecessor.
 */
static bool tkbc_live_editor_joins_previous(const Live_Editor *editor, size_t index) {
    if (index == 0) {
        return false;
    }
    const Live_Action *action = &editor->actions.elements[index];
    // Bezier rows may be group members too: their chain runs inside the SET.
    return action->same_set_as_previous;
}

/**
 * @brief Finds the first action of the SET group containing index.
 */
static size_t tkbc_live_editor_group_start(const Live_Editor *editor, size_t index) {
    while (tkbc_live_editor_joins_previous(editor, index)) {
        --index;
    }
    return index;
}

/**
 * @brief Finds the last action of the SET group containing index.
 */
static size_t tkbc_live_editor_group_end(const Live_Editor *editor, size_t index) {
    size_t end = index;
    while (end + 1 < editor->actions.count && tkbc_live_editor_joins_previous(editor, end + 1)) {
        ++end;
    }
    return end;
}

/**
 * @brief Returns the SET nesting depth at which a row is rebuilt: its
 * loaded nesting depth wins, then an explicit SET join, then being the
 * first row of a SET group whose following row joins it. Mirrors
 * live_item_effective_depth() in tkbc-script-handler.c, which decides
 * where the row lands in the rebuilt Frames tree; keep the two in sync.
 */
static int tkbc_live_editor_row_depth(const Live_Editor *editor, size_t index) {
    const Live_Action *row = &editor->actions.elements[index];
    if (row->nesting_depth > 0) {
        return row->nesting_depth;
    }
    if (tkbc_live_editor_joins_previous(editor, index)) {
        return 1;
    }
    if (index + 1 < editor->actions.count) {
        const Live_Action *next = &editor->actions.elements[index + 1];
        if (tkbc_live_editor_joins_previous(editor, index + 1) && next->nesting_depth == 0 &&
            next->sequence_group == 0) {
            return 1;
        }
    }
    return 0;
}

/**
 * @brief Finds the contiguous run of rows at least `depth` deep around
 * index, bounded by its flat SET group [flat_start, flat_end]. For every
 * depth level up to a row's own depth this is the subgroup whose connector
 * line links the row inside the surrounding groups.
 */
static void tkbc_live_editor_depth_group_range(const Live_Editor *editor, size_t index, int depth, size_t flat_start,
                                               size_t flat_end, size_t *range_start, size_t *range_end) {
    size_t start = index;
    size_t end = index;
    while (start > flat_start && tkbc_live_editor_row_depth(editor, start - 1) >= depth) {
        --start;
    }
    while (end < flat_end && tkbc_live_editor_row_depth(editor, end + 1) >= depth) {
        ++end;
    }
    *range_start = start;
    *range_end = end;
}

/**
 * @brief Moves the dragged action, or the complete marked selection when the
 * dragged row belongs to it. Dropping on the middle of a row joins the hovered
 * SET group; dropping on a row edge only reorders and makes the moved actions
 * independent.
 */
static void tkbc_live_editor_move_action(Env *env, size_t from, size_t target, bool group_target, bool insert_before) {
    Live_Editor *editor = &env->live_editor;
    const size_t old_count = editor->actions.count;
    if (from == target || from >= old_count || target >= old_count) {
        return;
    }

    bool move_selection = editor->actions.elements[from].selected;
    size_t move_count = move_selection ? 0 : 1;
    if (move_selection) {
        for (size_t i = 0; i < old_count; ++i) {
            if (editor->actions.elements[i].selected) {
                ++move_count;
            }
        }
    }
    if (move_count == 0) {
        return;
    }

    size_t *indices = space_malloc(&editor->actions_space, move_count * sizeof(*indices));
    Live_Action *moved = space_malloc(&editor->actions_space, move_count * sizeof(*moved));
    if (!indices || !moved) {
        return;
    }

    size_t source_pos = 0;
    size_t n = 0;
    if (move_selection) {
        for (size_t i = 0; i < old_count; ++i) {
            if (!editor->actions.elements[i].selected) {
                continue;
            }
            if (i == from) {
                source_pos = n;
            }
            indices[n] = i;
            moved[n] = editor->actions.elements[i];
            ++n;
        }
    } else {
        indices[0] = from;
        moved[0] = editor->actions.elements[from];
    }

    // A drop on a row that is part of the moved block has no effect.
    for (size_t i = 0; i < move_count; ++i) {
        if (indices[i] == target) {
            return;
        }
    }

    size_t removed_before_target = 0;
    for (size_t i = 0; i < move_count; ++i) {
        if (indices[i] < target) {
            ++removed_before_target;
        }
    }
    const size_t target_after_remove = target - removed_before_target;
    const size_t insert = group_target || !insert_before ? target_after_remove + 1 : target_after_remove;
    const size_t new_count = old_count - move_count;

    // The shift anchor follows its action when that action is moved. An anchor
    // outside the selection keeps its relative position in the remaining list.
    ssize_t new_anchor = -1;
    ssize_t old_anchor = editor->selection_anchor;
    if (old_anchor >= 0 && (size_t) old_anchor < old_count) {
        size_t anchor = (size_t) old_anchor;
        bool anchor_moved = false;
        size_t anchor_pos = 0;
        for (size_t i = 0; i < move_count; ++i) {
            if (indices[i] == anchor) {
                anchor_moved = true;
                anchor_pos = i;
                break;
            }
        }
        if (anchor_moved) {
            new_anchor = (ssize_t) (insert + anchor_pos);
        } else {
            size_t removed_before_anchor = 0;
            for (size_t i = 0; i < move_count; ++i) {
                if (indices[i] < anchor) {
                    ++removed_before_anchor;
                }
            }
            size_t after_remove = anchor - removed_before_anchor;
            new_anchor = (ssize_t) (after_remove + (after_remove >= insert ? move_count : 0));
        }
    }

    size_t next_moved = 0;
    size_t write = 0;
    for (size_t read = 0; read < old_count; ++read) {
        if (next_moved < move_count && indices[next_moved] == read) {
            ++next_moved;
            continue;
        }
        if (write != read) {
            editor->actions.elements[write] = editor->actions.elements[read];
        }
        ++write;
    }
    editor->actions.count = new_count;

    for (size_t i = new_count; i > insert; --i) {
        editor->actions.elements[i] = editor->actions.elements[i - 1];
    }
    for (size_t i = 0; i < move_count; ++i) {
        size_t index = insert + i;
        if (i == 0) {
            moved[i].same_set_as_previous = group_target && index > 0;
        } else if (indices[i] != indices[i - 1] + 1) {
            moved[i].same_set_as_previous = false;
        }
        moved[i].selected = true;
        editor->actions.elements[index] = moved[i];
    }
    editor->actions.count = old_count;
    if (insert + move_count < old_count) {
        editor->actions.elements[insert + move_count].same_set_as_previous = false;
    }
    tkbc_live_editor_normalize_set_flags(editor);

    size_t active = insert + source_pos;
    editor->selected_action = (ssize_t) active;
    editor->selection_anchor = new_anchor;
    editor->join_set = editor->actions.elements[active].same_set_as_previous;
    tkbc_live_editor_copy_kite_ids(&editor->actions_space, &editor->actions.elements[active].kite_ids,
                                   &editor->kite_selection);
    editor->actions_changed = true;
    tkbc_live_editor_apply_actions(env);
}

/**
 * @brief Returns the action row under the mouse, or -1 when the pointer is
 * outside the visible part of the action list.
 */
static ssize_t tkbc_live_editor_hovered_action(Rectangle list, float row_height, size_t top, size_t count,
                                               size_t screen_items, Vector2 mouse) {
    if (!CheckCollisionPointRec(mouse, list)) {
        return -1;
    }
    size_t visible_row = (size_t) ((mouse.y - list.y) / row_height);
    if (visible_row >= screen_items) {
        return -1;
    }
    size_t index = top + visible_row;
    return index < count ? (ssize_t) index : -1;
}

/**
 * @brief Advances an in-progress action drag, applying the reorder when the
 * right mouse button is released.
 */
static void tkbc_live_editor_update_action_drag(Env *env, Rectangle list, float row_height, size_t screen_items,
                                                Vector2 mouse) {
    Live_Editor *editor = &env->live_editor;
    if (editor->drag_action_index < 0) {
        return;
    }

    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        if (!editor->action_drag_active) {
            Vector2 delta = {mouse.x - editor->drag_start.x, mouse.y - editor->drag_start.y};
            const float drag_threshold = row_height * 0.2f;
            if (sqrtf(delta.x * delta.x + delta.y * delta.y) >= drag_threshold) {
                editor->action_drag_active = true;
            }
        }
        if (!editor->action_drag_active) {
            return;
        }

        ssize_t hovered = tkbc_live_editor_hovered_action(list, row_height, editor->top_action, editor->actions.count,
                                                          screen_items, mouse);
        bool drag_source_selected = (size_t) editor->drag_action_index < editor->actions.count &&
                                    editor->actions.elements[(size_t) editor->drag_action_index].selected;
        // Dropping a marked block on one of its own rows can never change the
        // order, so those rows are skipped while looking for a valid target.
        if (hovered < 0 || (drag_source_selected && editor->actions.elements[(size_t) hovered].selected)) {
            editor->drag_target_index = -1;
            editor->drag_group_target = false;
            return;
        }

        size_t visible_row = (size_t) hovered - editor->top_action;
        Rectangle row = {list.x, list.y + visible_row * row_height, list.width, row_height - 4.0f};
        float row_fraction = (mouse.y - row.y) / row.height;
        const float group_edge_fraction = 0.25f;
        editor->drag_target_index = hovered;
        editor->drag_group_target = row_fraction >= group_edge_fraction && row_fraction <= 1.0f - group_edge_fraction;
        editor->drag_insert_before = row_fraction < 0.5f;
        return;
    }

    if (IsMouseButtonUp(MOUSE_BUTTON_RIGHT)) {
        if (editor->action_drag_active && editor->drag_target_index >= 0 &&
            editor->drag_target_index != editor->drag_action_index) {
            tkbc_live_editor_move_action(env, (size_t) editor->drag_action_index, (size_t) editor->drag_target_index,
                                         editor->drag_group_target, editor->drag_insert_before);
        }
        editor->drag_action_index = -1;
        editor->action_drag_active = false;
        editor->drag_target_index = -1;
        editor->drag_group_target = false;
    }
}

/**
 * @brief Compares kite ids for the ascending order of the live editor's kite
 * list. Sorting by id keeps each kite at a stable row even when the underlying
 * script or action arrays change their order.
 */
static int tkbc_live_editor_compare_kite_ids(const void *lhs, const void *rhs) {
    Id left = *(const Id *) lhs;
    Id right = *(const Id *) rhs;
    return (left > right) - (left < right);
}

/**
 * @brief Collects the unique ids of the kites owned or referenced by the
 * edited script, sorted by id. Kites that only exist in the global kite array
 * stay hidden unless they are selected for the action currently being edited.
 */
static void tkbc_live_editor_script_kites(Live_Editor *editor, const Script *script, Kite_Ids *result) {
    *result = (Kite_Ids){0};
    // The current selection belongs to the action being assembled, even before
    // it has been stored as an action row.
    for (size_t i = 0; i < editor->kite_selection.count; ++i) {
        Id kite_id = editor->kite_selection.elements[i];
        if (!tkbc_contains_id(*result, kite_id)) {
            space_dap(&editor->ui_space, result, kite_id);
        }
    }
    if (script) {
        for (size_t i = 0; i < script->owned_kite_ids.count; ++i) {
            Id kite_id = script->owned_kite_ids.elements[i];
            if (!tkbc_contains_id(*result, kite_id)) {
                space_dap(&editor->ui_space, result, kite_id);
            }
        }
    }
    for (size_t i = 0; i < editor->actions.count; ++i) {
        const Kite_Ids *action_ids = &editor->actions.elements[i].kite_ids;
        for (size_t k = 0; k < action_ids->count; ++k) {
            Id kite_id = action_ids->elements[k];
            if (!tkbc_contains_id(*result, kite_id)) {
                space_dap(&editor->ui_space, result, kite_id);
            }
        }
    }
    if (result->count > 1) {
        qsort(result->elements, result->count, sizeof(*result->elements), tkbc_live_editor_compare_kite_ids);
    }
}

/**
 * @brief Draws and handles the modal window that assembles the actions of a
 * live script.
 *
 * @param env The global state of the application.
 */
void tkbc_ui_live_script_editor(Env *env) {
    Live_Editor *editor = &env->live_editor;
    if (!editor->active) {
        return;
    }
    tkbc_live_editor_init_inputs(env);
    space_reset_space(&editor->ui_space);

    Vector2 mouse = GetMousePosition();
    // The shared double-click detector advances only when it is called. Poll it
    // once per frame so a second release over the action list is not missed
    // just because no palette or script-menu box claimed the click.
    const bool double_click_left = is_mouse_double_click(MOUSE_LEFT_BUTTON);
    const float padding = 12.0f;
    const float row_height = 40.0f;
    const float overlay_alpha = 0.9f;
    const float panel_roundness = TKBC_LIVE_EDITOR_PANEL_ROUNDNESS;
    const float panel_corner_segments = TKBC_LIVE_EDITOR_PANEL_CORNER_SEGMENTS;
    const float width = (float) env->window_width;
    const float height = (float) env->window_height;

    /* Header parameters. */
    const char *header_title = "LIVE SCRIPT EDITOR";
    const float header_height = env->box_height * 0.7f;
    const float header_title_height = tkbc_live_editor_text_height(env, header_title, TKBC_LIVE_EDITOR_HEADER_FONT_SIZE,
                                                                   TKBC_LIVE_EDITOR_TEXT_SPACING);
    const float header_title_offset = header_title_height + padding;
    const float close_radius = header_height * 0.3f;
    const float create_width = fminf(width * 0.2f, 220.0f);
    const float name_box_height = 30.0f;
    const char *name_label = "script name";
    const float name_label_height = tkbc_live_editor_field_label_height(env, name_label);
    const float name_label_gap = tkbc_live_editor_label_gap(name_box_height);
    const float name_box_y = padding + header_title_offset + name_label_height + name_label_gap;
    const float title_section_gap = 2 * padding;

    /* Section title parameters. */
    const char *section_title = "ACTIONS";
    const float section_title_height = tkbc_live_editor_text_height(
        env, section_title, TKBC_LIVE_EDITOR_SECTION_FONT_SIZE, TKBC_LIVE_EDITOR_TEXT_SPACING);
    const float section_title_offset = section_title_height + padding;

    /* Palette and value field parameters. */
    static const Action_Kind palette[] = {
        ACTION_KITE_QUIT,         ACTION_KITE_WAIT,     ACTION_KITE_MOVE_ADD,         ACTION_KITE_MOVE,
        ACTION_KITE_ROTATION_ADD, ACTION_KITE_ROTATION, ACTION_KITE_TIP_ROTATION_ADD, ACTION_KITE_TIP_ROTATION,
    };
    static const Live_Bezier_Kind bezier_palette[] = {
        LIVE_BEZIER_QUADRATIC,
        LIVE_BEZIER_CUBIC,
        LIVE_BEZIER_QUADRATIC_ADD,
        LIVE_BEZIER_CUBIC_ADD,
    };
    const size_t palette_entry_count = ARRAY_LENGTH(palette) + ARRAY_LENGTH(bezier_palette);
    const float palette_button_height = row_height - 4.0f;
    const float palette_cell_gap = 4.0f;
    const float palette_row_step = palette_button_height + palette_cell_gap;
    const size_t palette_rows = (palette_entry_count + 1) / 2;

    const float field_height = row_height - 2 * 4.0f;
    const float label_height = tkbc_live_editor_field_label_height(env, "duration");
    const float label_gap = tkbc_live_editor_label_gap(field_height);
    const float value_row_step = field_height + label_height + 2 * label_gap;

    const size_t kite_label_capacity = 32;
    const size_t action_label_capacity = 256;

    DrawRectangle(0, 0, width, height, Fade(BLACK, overlay_alpha));

    /* ------------------------------- header -------------------------------- */
    DrawTextEx(env->font, header_title, (Vector2){padding, padding}, TKBC_LIVE_EDITOR_HEADER_FONT_SIZE,
               TKBC_LIVE_EDITOR_TEXT_SPACING, TKBC_UI_WHITE);

    const Vector2 close_center = {width - padding - close_radius, padding + header_height / 2};
    const Rectangle create_box = {
        .x = close_center.x - close_radius - padding - create_width,
        .y = padding + header_height / 2 - row_height / 2,
        .width = create_width,
        .height = row_height,
    };

    Script *script = tkbc_find_script_by_id(env, editor->script_id);
    bool esc_consumed_by_input = IsKeyPressed(KEY_ESCAPE) &&
                                 (tkbc_live_editor_inputs_active(editor) || (script && script->name_input.is_active));

    /* The two lists share one quarter of the usable width each and the action
     * editor takes the other half. Subtract the two gaps first so the three
     * sections end up perfectly centered and the lists are exactly equal. */
    const float content_width = width - 2 * padding;
    const float sections_width = fmaxf(content_width - 2 * padding, 0.0f);
    const float list_width = sections_width * 0.25f;
    const float middle_width = sections_width * 0.5f;

    if (script) {
        Rectangle name_box = {
            .x = (width - middle_width) * 0.5f,
            .y = name_box_y,
            .width = middle_width,
            .height = name_box_height,
        };
        char *old_name = space_malloc(&editor->ui_space, strlen(tkbc_script_name(script)) + 1);
        if (old_name) {
            strcpy(old_name, tkbc_script_name(script));
        }
        int name_font_size = TKBC_LIVE_EDITOR_TITLE_FONT_SIZE;
        (void) tkbc_reduce_str_to_fit_box(env->font, tkbc_script_name(script), &name_font_size,
                                          TKBC_LIVE_EDITOR_TITLE_SPACING, name_box);
        Rectangle name_label_box = {name_box.x, name_box.y - name_label_gap - name_label_height, name_box.width,
                                    name_label_height + name_label_gap + name_box.height};
        tkbc_BeginScissorMode(name_label_box);
        DrawTextEx(env->font, name_label, (Vector2){name_box.x, name_label_box.y}, TKBC_LIVE_EDITOR_LABEL_FONT_SIZE,
                   TKBC_LIVE_EDITOR_LABEL_SPACING, TKBC_UI_WHITE);
        EndScissorMode();
        DrawRectangleRounded(name_box, panel_roundness, panel_corner_segments, TKBC_UI_LIGHTGRAY_ALPHA);
        script->name_input.box = name_box;
        script->name_input.font_size = name_font_size;
        script->name_input.spacing = TKBC_LIVE_EDITOR_TITLE_SPACING;
        script->name_input.font = env->font;
        script->name_input.text_color = TKBC_UI_BLACK;
        tkbc_handle_text_input(&script->name_input, &script->space);
        env->text_input_active |= script->name_input.is_active;
        if (old_name && strcmp(old_name, tkbc_script_name(script)) != 0) {
            script->was_send = false;
        }
    }

    if (tkbc_live_editor_button(env, create_box, "CREATE SCRIPT", script != NULL, false)) {
        if (script) {
            script->name_input.is_active = false;
        }
        tkbc_live_editor_finalize(env);
        return;
    }
    bool close_hovered = CheckCollisionPointCircle(mouse, close_center, close_radius);
    tkbc_draw_circle_with_x(close_center, close_radius, close_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA);
    if (close_hovered && !editor->action_drag_active) {
        tkbc_live_editor_control_tooltip(env, mouse, padding, "close live editor");
    }
    if (close_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        DrawCircleV(close_center, close_radius, TKBC_UI_PURPLE_ALPHA);
        tkbc_draw_circle_with_x(close_center, close_radius, TKBC_UI_PURPLE_ALPHA);
        if (script) {
            script->name_input.is_active = false;
        }
        editor->active = false;
        editor->drag_action_index = -1;
        editor->action_drag_active = false;
        editor->drag_target_index = -1;
        tkbc_live_editor_clear_selection(editor);
        tkbc_live_editor_clear_kite_marks(env);
        tkbc_ui_open_menus(env);
        return;
    }

    /* ------------------------------- columns -------------------------------- */
    const float content_y = name_box_y + name_box_height + title_section_gap;
    Rectangle content = {
        .x = padding,
        .y = content_y,
        .width = content_width,
        .height = fmaxf(height - content_y - padding, 0.0f),
    };
    Rectangle left = {content.x, content.y, list_width, content.height};
    Rectangle middle = {left.x + left.width + padding, content.y, middle_width, content.height};
    Rectangle right = {middle.x + middle.width + padding, content.y, list_width, content.height};
    DrawRectangleRounded(left, 0, panel_corner_segments, TKBC_UI_BLACK_ALPHA);
    DrawRectangleRounded(middle, 0, panel_corner_segments, TKBC_UI_BLACK_ALPHA);
    DrawRectangleRounded(right, 0, panel_corner_segments, TKBC_UI_BLACK_ALPHA);

    /* -------------------------------- kites --------------------------------- */
    const char *kites_title = "KITES";
    DrawTextEx(env->font, kites_title, (Vector2){left.x + padding, left.y + padding},
               TKBC_LIVE_EDITOR_SECTION_FONT_SIZE, TKBC_LIVE_EDITOR_TEXT_SPACING, TKBC_UI_WHITE);
    const float kite_button_gap = padding;
    const float kite_button_width = fmaxf((left.width - 2 * padding - kite_button_gap) * 0.5f, 0.0f);
    Rectangle add_kite_box = {left.x + padding, left.y + padding + section_title_offset, kite_button_width, row_height};
    if (tkbc_live_editor_button(env, add_kite_box, "ADD KITE", script != NULL, false)) {
        tkbc_live_editor_add_kite(env);
        script = tkbc_find_script_by_id(env, editor->script_id);
    }
    Rectangle delete_kites_box = {add_kite_box.x + kite_button_width + kite_button_gap, add_kite_box.y,
                                  kite_button_width, row_height};
    bool has_marked_kites = script != NULL && editor->marked_kites.count > 0;
    if (tkbc_live_editor_button(env, delete_kites_box, "DELETE KITES", has_marked_kites, false)) {
        tkbc_live_editor_delete_marked_kites(env);
        script = tkbc_find_script_by_id(env, editor->script_id);
    }

    const float kite_list_y = add_kite_box.y + add_kite_box.height + padding;
    Rectangle kite_list_base = {
        .x = left.x + padding,
        .y = kite_list_y,
        .width = left.width - 2 * padding,
        .height = fmaxf(left.y + left.height - padding - kite_list_y, 0.0f),
    };
    size_t kite_screen_items = (size_t) (kite_list_base.height / row_height);
    Kite_Ids kite_ids = {0};
    if (script) {
        tkbc_live_editor_script_kites(editor, script, &kite_ids);
    }
    size_t kite_count = kite_ids.count;
    tkbc_scrollbar(&editor->kite_scrollbar, kite_list_base, row_height, kite_count, kite_screen_items,
                   &editor->top_kite);
    Rectangle kite_content = {
        kite_list_base.x,
        kite_list_base.y,
        fmaxf(kite_list_base.width - editor->kite_scrollbar.base.width - padding, 0.0f),
        kite_list_base.height,
    };

    if (script) {
        BeginScissorMode(kite_content.x, kite_content.y, kite_content.width, kite_content.height);
        for (size_t i = editor->top_kite; i < kite_count && i < editor->top_kite + kite_screen_items; ++i) {
            Rectangle kite_box = {
                kite_content.x,
                kite_content.y + (i - editor->top_kite) * row_height,
                kite_content.width,
                row_height - 4.0f,
            };
            Id kite_id = kite_ids.elements[i];
            bool owned = script && tkbc_contains_id(script->owned_kite_ids, kite_id);
            bool marked = tkbc_contains_id(editor->marked_kites, kite_id);
            float check_radius = kite_box.height * 0.35f;
            Vector2 check_center = {kite_box.x + padding + check_radius, kite_box.y + kite_box.height / 2};
            bool check_hovered = CheckCollisionPointCircle(mouse, check_center, check_radius);
            const float x_radius = kite_box.height * 0.4f;
            Vector2 x_center = {kite_box.x + kite_box.width - x_radius - 4.0f, kite_box.y + kite_box.height / 2};
            bool remove_hovered = owned && CheckCollisionPointCircle(mouse, x_center, x_radius);
            bool row_hovered = CheckCollisionPointRec(mouse, kite_box);

            if (marked || row_hovered) {
                DrawRectangleRounded(kite_box, panel_roundness, panel_corner_segments, TKBC_UI_DARKPURPLE_ALPHA);
            } else {
                DrawRectangleRounded(kite_box, panel_roundness, panel_corner_segments, TKBC_UI_GRAY_ALPHA);
            }
            if (marked) {
                DrawRectangleRoundedLinesEx(kite_box, panel_roundness, panel_corner_segments, 2, TKBC_UI_PURPLE);
            }

            tkbc_draw_circle_with_check_box(check_center, check_radius,
                                            tkbc_contains_id(editor->kite_selection, kite_id), TKBC_UI_WHITE);
            if (check_hovered && !editor->action_drag_active) {
                tkbc_live_editor_control_tooltip(env, mouse, padding, "toggle kite for action");
            }
            if (check_hovered && !editor->action_drag_active && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                editor->kite_list_focused = true;
                tkbc_live_editor_toggle_marked_kite_selection(env, kite_id);
            }

            char label[kite_label_capacity];
            snprintf(label, sizeof(label), "Kite %zu", (size_t) kite_id);
            Rectangle label_box = {
                .x = check_center.x + check_radius + padding,
                .y = kite_box.y,
                .width = kite_box.width - 2 * check_radius - 3 * padding,
                .height = kite_box.height,
            };
            int kite_font = TKBC_LIVE_EDITOR_BUTTON_FONT_SIZE;
            Vector2 text_size =
                tkbc_reduce_str_to_fit_box(env->font, label, &kite_font, TKBC_LIVE_EDITOR_TEXT_SPACING, label_box);
            tkbc_BeginScissorMode(label_box);
            DrawTextEx(env->font, label, (Vector2){label_box.x, kite_box.y + kite_box.height / 2 - text_size.y / 2},
                       kite_font, TKBC_LIVE_EDITOR_TEXT_SPACING, TKBC_UI_BLACK);
            EndScissorMode();

            // A plain row click marks the kite, checkbox and remove clicks keep
            // their own roles and never change the multi selection.
            if (!editor->action_drag_active && row_hovered && !check_hovered && !remove_hovered &&
                IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                editor->kite_list_focused = true;
                tkbc_live_editor_apply_kite_click_selection(env, kite_ids.elements, kite_count, i);
            }

            // Only kites the script owns can be removed from it.
            if (owned) {
                tkbc_draw_circle_with_x(x_center, x_radius, TKBC_UI_LIGHTGRAY_ALPHA);
                if (remove_hovered && !editor->action_drag_active) {
                    tkbc_live_editor_control_tooltip(env, mouse, padding, "remove kite from script");
                }
                if (remove_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    tkbc_live_editor_remove_kite(env, kite_id);
                    script = tkbc_find_script_by_id(env, editor->script_id);
                    break;
                }
            }
        }
        EndScissorMode();
    }

    /* ----------------- middle column (scrollable) ------------------------- */
    /* Everything between the script name field and the bottom buttons lives
     * in this column. Its content has a fixed height (the value rows are
     * reserved for every action kind), so in a smaller window the bottom
     * buttons would fall below the panel. Scroll the column in row_height
     * rows like the two lists next to it: tkbc_scrollbar() owns the wheel
     * and drag handling, and every y below is offset by the scroll amount
     * and clipped to the viewport. */
    // tkbc_scrollbar() sizes its base to 2.5% of the outer container width,
    // so pass a list-sized outer container (the kite/action lists use
    // list_width - 2*padding) to give the middle column the same scrollbar
    // width as the lists, with its right edge on the middle column's edge.
    const float middle_scroll_outer_width = fmaxf(list_width - 2 * padding, 0.0f);
    const float middle_scrollbar_width = middle_scroll_outer_width * 0.025f;
    const float middle_content_width = fmaxf(middle.width - middle_scrollbar_width, 0.0f);
    const Rectangle middle_viewport = {middle.x, middle.y + padding, middle_content_width,
                                       fmaxf(middle.height - 2 * padding, 0.0f)};
    const char *values_title = "VALUES";
    const float values_title_height = tkbc_live_editor_text_height(env, values_title, TKBC_LIVE_EDITOR_TITLE_FONT_SIZE,
                                                                   TKBC_LIVE_EDITOR_TITLE_SPACING);
    const float values_title_y_base =
        middle.y + padding + section_title_offset + palette_rows * palette_row_step + padding;
    const float values_y_base = values_title_y_base + values_title_height + label_height + 2 * label_gap;
    const float middle_content_height = (values_y_base + 8 * value_row_step + field_height) - (middle.y + padding);
    const size_t middle_items = (size_t) ceilf(middle_content_height / row_height);
    size_t middle_screen_items = (size_t) (middle_viewport.height / row_height);
    if (middle_screen_items == 0) {
        middle_screen_items = 1;
    }
    const Rectangle middle_scroll_outer = {middle.x + middle.width - middle_scroll_outer_width, middle_viewport.y,
                                           middle_scroll_outer_width, middle_viewport.height};
    tkbc_scrollbar(&editor->middle_scrollbar, middle_scroll_outer, row_height, middle_items, middle_screen_items,
                   &editor->middle_top);
    const float middle_scroll = editor->middle_top * row_height;
    const float middle_content_top = middle.y + padding - middle_scroll;

    editor->middle_viewport = middle_viewport;
    tkbc_BeginScissorMode(middle_viewport);

    /* ----------------------------- action palette --------------------------- */
    DrawTextEx(env->font, section_title, (Vector2){middle.x + padding, middle_content_top},
               TKBC_LIVE_EDITOR_SECTION_FONT_SIZE, TKBC_LIVE_EDITOR_TEXT_SPACING, TKBC_UI_WHITE);

    float palette_column_width = 0;
    if (middle_content_width > 2 * padding) {
        palette_column_width = (middle_content_width - 2 * padding) / 2;
    }
    for (size_t i = 0; i < palette_entry_count; ++i) {
        size_t column = i % 2;
        size_t row = i / 2;
        Rectangle box = {
            .x = middle.x + padding + column * palette_column_width,
            .y = middle_content_top + section_title_offset + row * palette_row_step,
            .width = palette_column_width - palette_cell_gap,
            .height = palette_button_height,
        };
        const char *label;
        bool active;
        if (i < ARRAY_LENGTH(palette)) {
            label = tkbc_live_editor_action_name(palette[i]);
            active = editor->bezier_kind == LIVE_BEZIER_NONE && editor->kind == palette[i];
        } else {
            Live_Bezier_Kind bezier = bezier_palette[i - ARRAY_LENGTH(palette)];
            label = tkbc_live_editor_bezier_name(bezier);
            active = editor->bezier_kind == bezier;
        }
        if (tkbc_live_editor_button(env, box, label, true, active)) {
            editor->last_clicked_kind = (ssize_t) i;
            editor->selected_action = -1;
            if (i < ARRAY_LENGTH(palette)) {
                editor->kind = palette[i];
                editor->bezier_kind = LIVE_BEZIER_NONE;
            } else {
                editor->bezier_kind = bezier_palette[i - ARRAY_LENGTH(palette)];
                editor->kind = ACTION_KITE_MOVE;
            }
            tkbc_live_editor_reset_current_inputs(env);
        }
        if ((ssize_t) i == editor->last_clicked_kind && double_click_left && CheckCollisionPointRec(mouse, box)) {
            tkbc_live_editor_store_current_action(env);
            editor->last_clicked_kind = -1;
        }
    }

    /* ------------------------------- values --------------------------------- */
    const float values_title_y = values_title_y_base - middle_scroll;
    const float field_left_x = middle.x + padding;
    const float field_width = (middle_content_width - 3 * padding) / 2;
    const float right_field_x = field_left_x + field_width + padding;

    DrawTextEx(env->font, values_title, (Vector2){field_left_x, values_title_y}, TKBC_LIVE_EDITOR_TITLE_FONT_SIZE,
               TKBC_LIVE_EDITOR_TITLE_SPACING, TKBC_UI_WHITE);

    const float values_y = values_title_y + values_title_height + label_height + 2 * label_gap;
    bool is_bezier = editor->bezier_kind != LIVE_BEZIER_NONE;
    bool is_move = !is_bezier && (editor->kind == ACTION_KITE_MOVE || editor->kind == ACTION_KITE_MOVE_ADD);
    bool is_rotation =
        !is_bezier && (editor->kind == ACTION_KITE_ROTATION || editor->kind == ACTION_KITE_ROTATION_ADD ||
                       editor->kind == ACTION_KITE_TIP_ROTATION || editor->kind == ACTION_KITE_TIP_ROTATION_ADD);
    bool is_tip =
        !is_bezier && (editor->kind == ACTION_KITE_TIP_ROTATION || editor->kind == ACTION_KITE_TIP_ROTATION_ADD);
    bool show_p1 =
        is_bezier && (editor->bezier_kind == LIVE_BEZIER_QUADRATIC || editor->bezier_kind == LIVE_BEZIER_CUBIC);
    bool show_p2 = is_bezier;
    bool show_p3 = is_bezier;
    bool show_p4 =
        is_bezier && (editor->bezier_kind == LIVE_BEZIER_CUBIC || editor->bezier_kind == LIVE_BEZIER_CUBIC_ADD);

    // Field labels name the action property each input writes (see
    // tkbc_live_editor_action_from_inputs()): absolute vs. added values and
    // Bezier point roles differ per selected kind.
    bool is_move_add = !is_bezier && editor->kind == ACTION_KITE_MOVE_ADD;
    bool is_rotation_add =
        !is_bezier && (editor->kind == ACTION_KITE_ROTATION_ADD || editor->kind == ACTION_KITE_TIP_ROTATION_ADD);
    bool bezier_add =
        is_bezier && (editor->bezier_kind == LIVE_BEZIER_QUADRATIC_ADD || editor->bezier_kind == LIVE_BEZIER_CUBIC_ADD);
    const char *duration_label = is_bezier ? "move duration (s)" : "duration (s)";
    const char *angle_label = is_bezier         ? "rotation angle (\u00b0)"
                              : is_rotation_add ? "angle added (\u00b0)"
                                                : "angle (\u00b0)";
    const char *x_label = is_move_add ? "x offset" : "x position";
    const char *y_label = is_move_add ? "y offset" : "y position";
    const char *p2_x_label = bezier_add ? "P2 control offset x" : "P2 control x";
    const char *p2_y_label = bezier_add ? "P2 control offset y" : "P2 control y";
    const char *p3_x_label = editor->bezier_kind == LIVE_BEZIER_QUADRATIC       ? "P3 end x"
                             : editor->bezier_kind == LIVE_BEZIER_QUADRATIC_ADD ? "P3 end offset x"
                             : bezier_add                                       ? "P3 control offset x"
                                                                                : "P3 control x";
    const char *p3_y_label = editor->bezier_kind == LIVE_BEZIER_QUADRATIC       ? "P3 end y"
                             : editor->bezier_kind == LIVE_BEZIER_QUADRATIC_ADD ? "P3 end offset y"
                             : bezier_add                                       ? "P3 control offset y"
                                                                                : "P3 control y";
    const char *p4_x_label = bezier_add ? "P4 end offset x" : "P4 end x";
    const char *p4_y_label = bezier_add ? "P4 end offset y" : "P4 end y";

    tkbc_live_editor_draw_field(env, &editor->duration_input,
                                (Rectangle){field_left_x, values_y, field_width, field_height}, duration_label);
    if (is_rotation || is_bezier) {
        tkbc_live_editor_draw_field(env, &editor->angle_input,
                                    (Rectangle){right_field_x, values_y, field_width, field_height}, angle_label);
    }
    if (is_move) {
        float row_y = values_y + value_row_step;
        tkbc_live_editor_draw_field(env, &editor->x_input, (Rectangle){field_left_x, row_y, field_width, field_height},
                                    x_label);
        tkbc_live_editor_draw_field(env, &editor->y_input, (Rectangle){right_field_x, row_y, field_width, field_height},
                                    y_label);
    }
    if (show_p1) {
        float row_y = values_y + 2 * value_row_step;
        tkbc_live_editor_draw_field(env, &editor->p1x_input,
                                    (Rectangle){field_left_x, row_y, field_width, field_height}, "P1 start x");
        tkbc_live_editor_draw_field(env, &editor->p1y_input,
                                    (Rectangle){right_field_x, row_y, field_width, field_height}, "P1 start y");
    }
    if (show_p2) {
        float row_y = values_y + 3 * value_row_step;
        tkbc_live_editor_draw_field(env, &editor->p2x_input,
                                    (Rectangle){field_left_x, row_y, field_width, field_height}, p2_x_label);
        tkbc_live_editor_draw_field(env, &editor->p2y_input,
                                    (Rectangle){right_field_x, row_y, field_width, field_height}, p2_y_label);
    }
    if (show_p3) {
        float row_y = values_y + 4 * value_row_step;
        tkbc_live_editor_draw_field(env, &editor->p3x_input,
                                    (Rectangle){field_left_x, row_y, field_width, field_height}, p3_x_label);
        tkbc_live_editor_draw_field(env, &editor->p3y_input,
                                    (Rectangle){right_field_x, row_y, field_width, field_height}, p3_y_label);
    }
    if (show_p4) {
        float row_y = values_y + 5 * value_row_step;
        tkbc_live_editor_draw_field(env, &editor->p4x_input,
                                    (Rectangle){field_left_x, row_y, field_width, field_height}, p4_x_label);
        tkbc_live_editor_draw_field(env, &editor->p4y_input,
                                    (Rectangle){right_field_x, row_y, field_width, field_height}, p4_y_label);
    }
    if (is_bezier) {
        float row_y = values_y + 6 * value_row_step;
        tkbc_live_editor_draw_field(env, &editor->rotation_duration_input,
                                    (Rectangle){field_left_x, row_y, field_width, field_height},
                                    "rotation duration (s)");
    }

    /* Reserve this row for every action kind so the buttons below never move. */
    const float controls_y = values_y + 7 * value_row_step;
    Rectangle set_box = {
        field_left_x,
        controls_y,
        is_tip ? field_width : middle_content_width - 2 * padding,
        field_height,
    };
    if (tkbc_live_editor_button(env, set_box, "SET WITH PREVIOUS", true, editor->join_set)) {
        editor->join_set = !editor->join_set;
        if (editor->selected_action >= 0 && (size_t) editor->selected_action < editor->actions.count) {
            size_t index = (size_t) editor->selected_action;
            editor->actions.elements[index].same_set_as_previous = index > 0 && editor->join_set;
            editor->actions_changed = true;
            tkbc_live_editor_apply_actions(env);
        }
    }

    if (is_tip) {
        const float tip_button_width = (field_width - padding) / 2;
        Rectangle left_tip_box = {right_field_x, controls_y, tip_button_width, field_height};
        Rectangle right_tip_box = {right_field_x + tip_button_width + padding, controls_y, tip_button_width,
                                   field_height};
        if (tkbc_live_editor_button(env, left_tip_box, "LEFT TIP", true, editor->tip == LEFT_TIP)) {
            editor->tip = LEFT_TIP;
        }
        if (tkbc_live_editor_button(env, right_tip_box, "RIGHT TIP", true, editor->tip == RIGHT_TIP)) {
            editor->tip = RIGHT_TIP;
        }
    }

    const float action_row_y = values_y + 8 * value_row_step;
    Rectangle add_action_box = {field_left_x, action_row_y, field_width, field_height};
    Rectangle new_action_box = {right_field_x, action_row_y, field_width, field_height};
    if (tkbc_live_editor_button(env, add_action_box, editor->selected_action >= 0 ? "UPDATE ACTION" : "ADD ACTION",
                                script != NULL, false)) {
        tkbc_live_editor_store_current_action(env);
        script = tkbc_find_script_by_id(env, editor->script_id);
    }
    if (tkbc_live_editor_button(env, new_action_box, "NEW ACTION", true, false)) {
        editor->selected_action = -1;
        editor->join_set = false;
        tkbc_live_editor_reset_current_inputs(env);
    }

    EndScissorMode();
    editor->middle_viewport = (Rectangle){0};

    // Ctrl+A marks every action like it does in the script menu. Active text
    // inputs keep their own select-all shortcut.
    if (!env->text_input_active && !tkbc_live_editor_inputs_active(editor) &&
        !(script && script->name_input.is_active) && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) &&
        IsKeyPressed(KEY_A)) {
        for (size_t i = 0; i < editor->actions.count; ++i) {
            editor->actions.elements[i].selected = true;
        }
    }

    // Delete/Backspace acts on the list that was clicked last: marked kites in
    // the kite list, or marked actions in the action list. The name and value
    // inputs keep their own editing keys.
    if (!env->text_input_active && !tkbc_live_editor_inputs_active(editor) &&
        !(script && script->name_input.is_active) && !editor->action_drag_active &&
        (IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE))) {
        if (editor->kite_list_focused) {
            tkbc_live_editor_delete_marked_kites(env);
            script = tkbc_find_script_by_id(env, editor->script_id);
        } else {
            tkbc_live_editor_delete_selected_actions(env);
        }
    }

    /* ------------------------------ action list ----------------------------- */
    const char *actions_title = "SCRIPT ACTIONS";
    DrawTextEx(env->font, actions_title, (Vector2){right.x + padding, right.y + padding},
               TKBC_LIVE_EDITOR_SECTION_FONT_SIZE, TKBC_LIVE_EDITOR_TEXT_SPACING, TKBC_UI_WHITE);
    Rectangle list_base = {right.x + padding, right.y + padding + section_title_offset, right.width - 2 * padding,
                           fmaxf(right.height - 2 * padding - section_title_offset, 0.0f)};
    size_t screen_items = (size_t) (list_base.height / row_height);
    tkbc_scrollbar(&editor->scrollbar, list_base, row_height, editor->actions.count, screen_items, &editor->top_action);
    Rectangle list_content = {
        list_base.x,
        list_base.y,
        fmaxf(list_base.width - editor->scrollbar.base.width - padding, 0.0f),
        list_base.height,
    };
    tkbc_live_editor_update_action_drag(env, list_content, row_height, screen_items, mouse);

    tkbc_BeginScissorMode(list_content);
    for (size_t i = editor->top_action; i < editor->actions.count && i < editor->top_action + screen_items; ++i) {
        const int depth = tkbc_live_editor_row_depth(editor, i);
        bool grouped = depth > 0;
        // SET groups are drawn as indented boxes, one step per nesting
        // level (clamped so the box keeps a minimum width at deep levels).
        const float indent_step = padding;
        const float max_indent = fmaxf(list_content.width - 80.0f, 0.0f);
        const float group_indent = fminf(depth * indent_step, max_indent);
        Rectangle row = {
            list_content.x + group_indent,
            list_content.y + (i - editor->top_action) * row_height,
            list_content.width - group_indent,
            row_height - 4.0f,
        };
        bool drag_source = editor->action_drag_active && editor->drag_action_index == (ssize_t) i;
        bool drop_target = editor->action_drag_active && editor->drag_target_index == (ssize_t) i;
        bool row_hovered = CheckCollisionPointRec(mouse, row);
        bool marked = editor->actions.elements[i].selected;
        bool active = (ssize_t) i == editor->selected_action;

        if (active) {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_PURPLE_ALPHA);
        } else if (drop_target && editor->drag_group_target) {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_TEAL_ALPHA);
        } else if (marked || row_hovered) {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_DARKPURPLE_ALPHA);
        } else if (grouped) {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_TEAL_ALPHA);
        } else {
            DrawRectangleRounded(row, panel_roundness, panel_corner_segments, TKBC_UI_GRAY_ALPHA);
        }

        if (grouped) {
            // One connector line per nesting level, in the gutter left of
            // the box indentation for that level. A level links the row to
            // the contiguous subgroup at that depth inside its flat SET
            // group, so deeper rows get inner lines in addition to the
            // outer ones. Levels whose subgroup is this row alone have no
            // sibling to link to and draw nothing.
            const float marker_radius = 3.0f;
            float marker_y = row.y + row.height / 2;
            size_t flat_start = tkbc_live_editor_group_start(editor, i);
            size_t flat_end = tkbc_live_editor_group_end(editor, i);
            for (int level = 1; level <= depth; ++level) {
                size_t range_start;
                size_t range_end;
                tkbc_live_editor_depth_group_range(editor, i, level, flat_start, flat_end, &range_start, &range_end);
                if (range_end <= range_start) {
                    continue;
                }
                float level_indent = fminf(level * indent_step, max_indent);
                float marker_x = list_content.x + level_indent - indent_step * 0.5f;
                if (i > range_start) {
                    DrawLineEx((Vector2){marker_x, row.y}, (Vector2){marker_x, marker_y}, 2, TKBC_UI_PURPLE);
                }
                if (i < range_end) {
                    DrawLineEx((Vector2){marker_x, marker_y}, (Vector2){marker_x, row.y + row.height}, 2,
                               TKBC_UI_PURPLE);
                }
                DrawCircle(marker_x, marker_y, marker_radius, TKBC_UI_PURPLE);
            }
        }
        // The outline keeps the wider selection visible even when the active
        // editing row or a SET group uses a different background color.
        if (marked && !active) {
            DrawRectangleRoundedLinesEx(row, panel_roundness, panel_corner_segments, 2, TKBC_UI_PURPLE);
        }
        if (drop_target) {
            if (editor->drag_group_target) {
                DrawRectangleRoundedLinesEx(row, panel_roundness, panel_corner_segments, 2, TKBC_UI_PURPLE);
            } else {
                float line_y = editor->drag_insert_before ? row.y : row.y + row.height;
                DrawLineEx((Vector2){row.x, line_y}, (Vector2){row.x + row.width, line_y}, 3, TKBC_UI_PURPLE);
            }
        }
        if (drag_source) {
            DrawRectangleRoundedLinesEx(row, panel_roundness, panel_corner_segments, 2, TKBC_UI_WHITE);
        }

        const float x_radius = row.height * 0.4f;
        Vector2 x_center = {row.x + row.width - x_radius - 4.0f, row.y + row.height / 2};
        bool remove_hovered = CheckCollisionPointCircle(mouse, x_center, x_radius);
        if (remove_hovered && !editor->action_drag_active) {
            tkbc_live_editor_control_tooltip(env, mouse, padding, "remove action");
        }
        // Left clicks keep their selection, editing and remove roles. Right
        // clicks are reserved for dragging the clicked row or, when it is
        // marked, the complete selection without changing that selection.
        if (!editor->action_drag_active && row_hovered && !remove_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            editor->kite_list_focused = false;
            tkbc_live_editor_apply_click_selection(editor, i);
            editor->selected_action = (ssize_t) i;
            tkbc_live_editor_copy_kite_ids(&editor->actions_space, &editor->actions.elements[i].kite_ids,
                                           &editor->kite_selection);
            editor->join_set = editor->actions.elements[i].same_set_as_previous;
        }
        // A single click only selects. The action is loaded back into the
        // editor fields on the release that completes a double click, so the
        // UPDATE ACTION button keeps editing that same row.
        if (!editor->action_drag_active && row_hovered && !remove_hovered && IsMouseButtonReleased(MOUSE_BUTTON_LEFT) &&
            double_click_left && (ssize_t) i == editor->selected_action) {
            tkbc_live_editor_inputs_from_action(env, &editor->actions.elements[i]);
        }
        if (!editor->action_drag_active && row_hovered && !remove_hovered && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
            editor->drag_action_index = (ssize_t) i;
            editor->action_drag_active = false;
            editor->drag_target_index = -1;
            editor->drag_group_target = false;
            editor->drag_start = mouse;
        }
        tkbc_draw_circle_with_x(x_center, x_radius, TKBC_UI_LIGHTGRAY_ALPHA);
        if (remove_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            tkbc_live_editor_remove_action(env, i);
            break;
        }

        char label[action_label_capacity];
        tkbc_live_editor_action_text(&editor->actions.elements[i], label, sizeof(label));
        float label_x = row.x + padding;
        Rectangle label_box = {
            label_x,
            row.y,
            row.width - (label_x - row.x) - 2 * x_radius - 2 * 4.0f,
            row.height,
        };
        int label_font_size = TKBC_LIVE_EDITOR_LIST_LABEL_FONT_SIZE;
        Vector2 label_size =
            tkbc_reduce_str_to_fit_box(env->font, label, &label_font_size, TKBC_LIVE_EDITOR_LABEL_SPACING, label_box);

        tkbc_BeginScissorMode(label_box);
        DrawTextEx(env->font, label, (Vector2){label_x, row.y + row.height / 2 - label_size.y / 2}, label_font_size,
                   TKBC_LIVE_EDITOR_LABEL_SPACING, TKBC_UI_BLACK);
        EndScissorMode();
    }
    EndScissorMode();

    if (IsKeyPressed(KEY_ESCAPE) && !esc_consumed_by_input) {
        if (script) {
            script->name_input.is_active = false;
        }
        editor->active = false;
        editor->drag_action_index = -1;
        editor->action_drag_active = false;
        editor->drag_target_index = -1;
        tkbc_live_editor_clear_selection(editor);
        tkbc_live_editor_clear_kite_marks(env);
        tkbc_ui_open_menus(env);
    }
}

static bool kite_speed_sliders_open = false;
static int kite_speed_slider_drag = -1; /* -1 none, 0 turn, 1 fly */
static Rectangle kite_speed_panel_rect = {0};
static Rectangle kite_speed_info_rect = {0};
static bool kite_speed_info_visible = false;

bool tkbc_kite_speed_sliders_captures_mouse(void) {
    Vector2 mouse = GetMousePosition();
    bool alt_down = IsKeyDown(KEY_LEFT_ALT);
    if (kite_speed_info_visible && alt_down && CheckCollisionPointRec(mouse, kite_speed_info_rect)) {
        return true;
    }
    if (!kite_speed_sliders_open) return false;
    return CheckCollisionPointRec(mouse, kite_speed_panel_rect) || kite_speed_slider_drag != -1;
}

static float tkbc_slider_value_from_mouse(Rectangle bar, float min, float max) {
    if (bar.width <= 0) return min;
    float t = (GetMousePosition().x - bar.x) / bar.width;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return min + t * (max - min);
}

static void tkbc_draw_kite_speed_slider(Font font, const char *label, Rectangle row, float *value, float min, float max,
                                        int slider_index) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%s: %.0f", label, *value);
    DrawTextEx(font, buf, (Vector2){row.x, row.y}, 18, 2, TKBC_UI_WHITE);

    Rectangle bar = {row.x, row.y + 26, row.width, 6};
    float t = (max > min) ? (*value - min) / (max - min) : 0.0f;
    if (t < 0) t = 0;
    if (t > 1) t = 1;

    bool active = (kite_speed_slider_drag == slider_index);
    Color color = active ? TKBC_UI_PURPLE : TKBC_UI_TEAL;

    DrawRectangleRec(bar, TKBC_UI_GRAY_ALPHA);
    Rectangle filled = bar;
    filled.width *= t;
    DrawRectangleRec(filled, color);

    float knob_radius = fmaxf(4.0f, bar.height * 0.9f);
    Vector2 knob = {bar.x + t * bar.width, bar.y + bar.height * 0.5f};
    DrawCircleV(knob, knob_radius, color);

    Rectangle hit = {bar.x - knob_radius, bar.y - 8, bar.width + knob_radius * 2, bar.height + 16};
    Vector2 mouse = GetMousePosition();
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, hit)) {
        kite_speed_slider_drag = slider_index;
        *value = tkbc_slider_value_from_mouse(bar, min, max);
    }
    if (kite_speed_slider_drag == slider_index) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            *value = tkbc_slider_value_from_mouse(bar, min, max);
        } else {
            kite_speed_slider_drag = -1;
        }
    }
    if (*value < min) *value = min;
    if (*value > max) *value = max;
}

/**
 * @brief The function is a way of getting information of the first selected
 * kite on the screen. This contains things like fly_speed and turn_speed.
 *
 * @param env The global state of the application.
 */
void tkbc_display_kite_information(Env *env) {
    if (tkbc_check_keymaps_full(env->keymaps, KMH_SHOW_KITE_INFORMATION, KEY_MAP_CHECK_KEY_PRESSED)) {
        env->show_kite_information = !env->show_kite_information;
    }
    if (!env->show_kite_information) {
        kite_speed_sliders_open = false;
        kite_speed_slider_drag = -1;
        kite_speed_info_visible = false;
        return;
    }

    if (kite_speed_sliders_open && IsKeyPressed(KEY_ESCAPE)) {
        kite_speed_sliders_open = false;
        kite_speed_slider_drag = -1;
    }

    for (size_t i = 0; i < env->kite_array.count; ++i) {
        if (env->kite_array.elements[i].is_active && env->kite_array.elements[i].is_kite_input_handler_active) {
            tkbc_display_kite_information_text(env, &env->kite_array.elements[i]);
            return;
        }
    }

    kite_speed_sliders_open = false;
    kite_speed_slider_drag = -1;
    kite_speed_info_visible = false;
}

/**
 * @brief The function displays information about the currently selected kite's
 * speeds (fly and turn speed).
 *
 * @param env The global state of the application.
 * @param kite_state The kite state to display information for.
 */
void tkbc_display_kite_information_text(Env *env, Kite_State *kite_state) {
    char buf[128] = {0};
    long wraps = kite_state->kite->angle / 360;
    sprintf(buf, "Turn Speed: %.0f \t Fly Speed: %.0f \t Line Wraps %ld", kite_state->kite->turn_speed,
            kite_state->kite->fly_speed, wraps);
    Vector2 pos = {10, 10};
    float font_size = 20;
    float spacing = 2;
    DrawTextEx(env->font, buf, pos, font_size, spacing, TKBC_UI_TEAL);

    Vector2 text_size = MeasureTextEx(env->font, buf, font_size, spacing);
    Rectangle info_rect = {pos.x - 4, pos.y - 4, text_size.x + 8, text_size.y + 8};
    kite_speed_info_rect = info_rect;
    kite_speed_info_visible = true;

    bool alt_down = IsKeyDown(KEY_LEFT_ALT);
    Vector2 mouse = GetMousePosition();
    if (alt_down && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, info_rect)) {
        kite_speed_sliders_open = !kite_speed_sliders_open;
        kite_speed_slider_drag = -1;
    }

    if (!kite_speed_sliders_open) {
        return;
    }

    const float panel_w = 300;
    const float panel_h = 150;
    const float panel_x = pos.x;
    const float panel_y = pos.y + text_size.y + 12;
    const float padding = 12.0f;
    const float roundness = 0.1f;
    const float panel_corner_segments = 10.0f;
    kite_speed_panel_rect = (Rectangle){panel_x, panel_y, panel_w, panel_h};

    DrawRectangleRounded(kite_speed_panel_rect, roundness, panel_corner_segments, TKBC_UI_BLACK_ALPHA);
    DrawRectangleRoundedLinesEx(kite_speed_panel_rect, roundness, panel_corner_segments, 2, TKBC_UI_WHITE);

    DrawTextEx(env->font, "KITE SPEED", (Vector2){panel_x + padding, panel_y + 10}, 22, 2, TKBC_UI_WHITE);

    Rectangle turn_row = {panel_x + padding, panel_y + 44, panel_w - 2 * padding, 40};
    Rectangle fly_row = {panel_x + padding, panel_y + 92, panel_w - 2 * padding, 40};

    tkbc_draw_kite_speed_slider(env->font, "Turn Speed", turn_row, &kite_state->kite->turn_speed, 0, 100, 0);
    tkbc_draw_kite_speed_slider(env->font, "Fly Speed", fly_row, &kite_state->kite->fly_speed, 0, 100, 1);

    // Close the panel when clicking outside of it (without starting a slider drag).
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(mouse, kite_speed_panel_rect) &&
        !CheckCollisionPointRec(mouse, info_rect)) {
        // Don't close on the same click that was used to toggle; that click is already handled above.
        // This condition only runs when the click wasn't on info_rect, so it's safe.
        kite_speed_sliders_open = false;
        kite_speed_slider_drag = -1;
    }
}

/**
 * @brief The function determines if the given key can be represented as a hex
 * digit.
 *
 * @param key The value of the key pressed on the keyboard.
 * @return True if the given key would pass the isxdigit() function, otherwise
 * false.
 */
/**
 * @brief The function checks if a key is a valid hexadecimal digit.
 *
 * @param key The key code to check.
 * @return True if the key is a valid hex digit (0-9, A-F, a-f), otherwise
 * false.
 */
bool is_key_valid_part_of_hex_number(int key) {
    return (key >= KEY_ZERO && key <= KEY_NINE) || (key >= KEY_A && key <= KEY_F);
}

/**
 * @brief The function writes the textual representation of the color into the
 * given text.
 *
 * @param text The pointer where the string result should be stored.
 * @param color The structured value that should be represented as a string.
 */
/**
 * @brief The function converts a color to a hexadecimal string representation
 * and updates the input text. The allocation happens directly in the given
 * space, no extra buffer is involved.
 *
 * @param input The text input to update.
 * @param space The Space owning the input's text buffer.
 * @param color The color to convert to hex string.
 */
void tkbc_set_input_text_to_hex_color(Text_Input *input, Space *space, Color color) {
    if (!input) {
        return;
    }
    char buf[HEX_COLOR_LENGTH + 1];
    snprintf(buf, sizeof(buf), "%0" STR(HEX_COLOR_LENGTH) "X", tkbc_color_to_uint32_t(color));
    tkbc_text_input_set_text(input, space, buf);
}

/**
 * @brief The function draws a shadow effect around a rectangle with multiple
 * layered opacity levels.
 *
 * @param shadow The rectangle to draw the shadow around. This is the displayed
 * size of the texture, independent of its source resolution.
 * @return The maximum Rectangle the shadow needs.
 */
Rectangle tkbc_draw_shadow(Rectangle shadow, bool is_dual_line) {
    static float opacities[] = {0.08f,  0.089f, 0.098f, 0.107f, 0.116f, 0.125f, 0.134f, 0.143f, 0.152f, 0.161f,
                                0.170f, 0.179f, 0.188f, 0.197f, 0.206f, 0.215f, 0.224f, 0.233f, 0.242f, 0.251f,
                                0.260f, 0.269f, 0.278f, 0.287f, 0.296f, 0.305f, 0.314f, 0.323f, 0.332f, 0.35f};

    Rectangle orig_shadow = shadow;
    shadow.y += shadow.height / 8;
    shadow.x -= shadow.width * 0.03;
    shadow.width *= 1.06;
    shadow.height *= 1.06;
    Rectangle box = shadow;

    float first_y = shadow.y;
    float max_width = shadow.width;
    for (size_t i = 0; i < 3; ++i) {
        DrawRectangleRounded(shadow, 0.15f, 20, ColorAlpha(BLACK, opacities[i]));
        shadow.y += shadow.height * 0.06;
        shadow.x += shadow.width * 0.015;
        shadow.width *= 0.97;
        shadow.height *= 0.97;
    }

    box.width = max_width;
    box.height = (shadow.y + shadow.height) - first_y;

    Rectangle floor = orig_shadow;
    float old_floor_height = floor.height;
    floor.height *= 0.3;
    floor.y += old_floor_height - floor.height / 2;
    float old_floor_width = floor.width;
    floor.width *= 0.9;
    floor.x -= (floor.width - old_floor_width) / 2;

    Color c = {20, 20, 20, 255};
    Color topLeft = TKBC_UI_GRAY_ALPHA;
    Color bottomRight = TKBC_UI_WHITE_ALPHA;
    Color bottomLeft = ColorAlpha(c, 0.6f);
    Color topRight = ColorAlpha(c, 0.9f);
    DrawRectangleGradientEx(floor, topLeft, bottomLeft, topRight, bottomRight);

    {

        float thickness = 5;
        Vector2 p1, c2, c3, p4;
        p1.x = floor.x;
        p1.y = floor.y + floor.height - thickness / 2.0f;
        p4.x = floor.x + floor.width;
        p4.y = floor.y + thickness / 2.0f;
        c2.x = floor.x + floor.width / 2.0f;
        c2.y = floor.y + floor.height;
        c3.x = floor.x + floor.width / 2.0f;
        c3.y = floor.y;
        DrawSplineSegmentBezierCubic(p1, c2, c3, p4, thickness, ColorAlpha(TEAL, ALPHA_RATIO));

        p1.x = floor.x;
        p1.y = floor.y + floor.height / 2.0f;
        p4.x = floor.x + floor.width / 2.0f;
        p4.y = floor.y + thickness / 2.0f;

        c2.x = floor.x + floor.width / 4.0f;
        c2.y = floor.y + floor.height / 2.0f;

        c3.x = floor.x + floor.width / 4.0f;
        c3.y = floor.y;

        DrawSplineSegmentBezierCubic(p1, c2, c3, p4, thickness, ColorAlpha(TEAL, ALPHA_RATIO));

        p1.x = floor.x + floor.width / 2.0f;
        p1.y = floor.y + floor.height - thickness / 2.0f;

        p4.x = floor.x + floor.width;
        p4.y = floor.y + floor.height / 2.0f;

        c2.x = floor.x + floor.width / 4.0f + floor.width / 2.0f;
        c2.y = floor.y + floor.height;

        c3.x = floor.x + floor.width / 4.0f + floor.width / 2.0f;
        c3.y = floor.y + floor.height / 2.0f;

        DrawSplineSegmentBezierCubic(p1, c2, c3, p4, thickness, ColorAlpha(TEAL, ALPHA_RATIO));
    }

    if (!is_dual_line) {
        float radius = floor.height * 0.35;
        // This factor is just for revolutions CE-NG for other kites it can be different.
        float factor = 0.8825f;
        Vector2 p1 = {
            .x = floor.x + floor.width * factor,
            .y = floor.y + floor.height / 2,
        };
        Vector2 p2 = {
            .x = floor.x + floor.width - floor.width * factor,
            .y = floor.y + floor.height / 2,
        };
        DrawCircleGradient(p1, radius, WHITE, TKBC_UI_GRAY_ALPHA);
        DrawCircleGradient(p2, radius, WHITE, TKBC_UI_GRAY_ALPHA);
    }

    return box;
}

/**
 * @brief The function manages and displays the color picker where the user
 * can select new colors for the currently selected kites.
 *
 * @param env The global state of the application.
 */
void tkbc_ui_color_picker(Env *env) {
    if (env->script_setup) {
        return;
    }

    // KEY_ESCAPE
    if (IsKeyPressed(KEY_ESCAPE) ||
        tkbc_check_keymaps_full(env->keymaps, KMH_CHANGE_KEY_MAPPINGS, KEY_MAP_CHECK_KEY_PRESSED)) {
        env->colorizer = false;
        env->colorizer_111 = false;
    }
    if (!env->color_picker_interaction) {
        // Clear stale focus so a hex field that was active before the picker
        // was closed can not block kite selection (KEY_ONE..NINE) and timeline
        // scrubbing via a stuck text_input_active state.
        env->color_picker_input_mouse_interaction = false;
        return;
    }

    int padding = 10;
    int font_size = 22;
    Rectangle input_box;
    Vector2 text_size;
    Vector2 position;

    float color_picker_width = env->window_width * 0.2;
    env->color_picker_base =
        (Rectangle){env->window_width - color_picker_width, 0, color_picker_width, env->window_height};

    // DrawRectangleRec(env->color_picker_base, TKBC_UI_GRAY_ALPHA);

    tkbc_BeginScissorMode(env->color_picker_base);
    {
        const char *description = "Enter a hex color code.";
        text_size = MeasureTextEx(env->font, description, font_size, 2);
        float description_height = text_size.y + padding;

        input_box.height = env->box_height * 0.5;
        input_box.width = env->color_picker_base.width * 0.8;
        input_box.x = env->color_picker_base.x + env->color_picker_base.width / 2 - input_box.width / 2;
        input_box.y = padding + description_height;

        position.x = input_box.x;
        position.y = env->color_picker_base.y + padding;
        DrawTextEx(env->font, description, position, font_size, 2, TKBC_UI_BLACK);
        DrawRectangleRounded(input_box, 1, 20, TKBC_UI_GRAY_ALPHA);
    }

    Vector2 mouse = GetMousePosition();

    {

        Rectangle text_box = input_box;
        {
            const float hash_width = MeasureTextEx(env->font, "#", font_size, 4).x;
            text_box.x += padding + hash_width;
            text_box.width -= padding + hash_width;

            Vector2 hash_pos = {
                .x = input_box.x + padding,
                .y = input_box.y + input_box.height / 2 - font_size / 2.f,
            };
            DrawTextEx(env->font, "#", hash_pos, font_size, 4, TKBC_UI_BLACK);
        }

        env->color_picker_input.box = text_box;
        env->color_picker_input.font_size = font_size;
        env->color_picker_input.is_active = env->color_picker_input_mouse_interaction;

        tkbc_handle_text_input(&env->color_picker_input, &env->color_picker_input_space);
        if (env->color_picker_input.text.elements) {
            tkbc_strtoupper(env->color_picker_input.text.elements);
        }

        env->text_input_active |= env->color_picker_input.is_active;
        env->color_picker_input_mouse_interaction = env->color_picker_input.is_active;

        if (env->color_picker_input.text.count == HEX_COLOR_LENGTH) {
            env->last_selected_color =
                tkbc_uint32_t_to_color(strtoull(tkbc_text_input_cstr(&env->color_picker_input), NULL, 16));
        }
    }

    Rectangle color_box;
    {

        color_box.height = env->box_height;
        color_box.width = input_box.width;
        color_box.x = input_box.x;
        color_box.y = padding + input_box.y + input_box.height;
        // This is for allowing correct displayment of the alpha.
        DrawRectangleRounded(color_box, 1, 20, WHITE);
        DrawRectangleRounded(color_box, 1, 20, env->last_selected_color);
        DrawRectangleRoundedLinesEx(color_box, 1, 20, 1, BLACK);

        if (CheckCollisionPointRec(mouse, color_box) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            tkbc_set_color_for_selected_kites(env, env->last_selected_color);
            env->favorite_colors.elements[env->current_favorite_colors_index++ % env->favorite_colors.count] =
                env->last_selected_color;
            tkbc_set_input_text_to_hex_color(&env->color_picker_input, &env->color_picker_input_space,
                                             env->last_selected_color);
        }
    }

    float color_circle_radius = color_box.height / 2;
    float left_circle_center = env->color_picker_base.x + color_circle_radius + padding;

    Vector2 color_circle;
    {
        color_circle.x = left_circle_center;
        color_circle.y = color_box.y + color_box.height + padding;

        // Handle favorite colors circles.
        color_circle.y += 2 * color_circle_radius + padding;
        for (size_t i = 0; i < env->favorite_colors.count; i++) {
            if (CheckCollisionPointCircle(mouse, color_circle, color_circle_radius) &&
                IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                env->last_selected_color = env->favorite_colors.elements[i];
                tkbc_set_input_text_to_hex_color(&env->color_picker_input, &env->color_picker_input_space,
                                                 env->last_selected_color);
                tkbc_set_color_for_selected_kites(env, env->last_selected_color);
            }

            DrawCircleV(color_circle, color_circle_radius, WHITE);
            DrawCircleV(color_circle, color_circle_radius, env->favorite_colors.elements[i]);
            DrawCircleLinesV(color_circle, color_circle_radius, BLACK);
            color_circle.x += 2 * color_circle_radius + padding;
        }
    }

    ////////////////////////////////////////////////////////////////////

    Rectangle forward = {
        .x = left_circle_center - color_circle_radius,
        .y = color_circle.y + color_circle_radius + padding + color_circle_radius * 0.5,
        .width = 4 * color_circle_radius,
        .height = color_circle_radius,
    };

    if (env->color_picker_display_designs) {
        // Fit the designs toggle and both colorizer buttons into the sidebar.
        float available_width = env->color_picker_base.x + env->color_picker_base.width - forward.x - 2 * padding;
        if (available_width > 0) {
            forward.width = available_width / 3;
        }
    }

    if (CheckCollisionPointRec(mouse, forward)) {
        if (!env->color_picker_window_picking) {
            DrawRectangleRounded(forward, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
        }
    } else {
        DrawRectangleRounded(forward, 1, 10, TKBC_UI_TEAL_ALPHA);
    }

    if (!env->color_picker_window_picking) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, forward)) {
            DrawRectangleRounded(forward, 1, 10, TKBC_UI_PURPLE_ALPHA);
            env->color_picker_display_designs = !env->color_picker_display_designs;
        }
    }

    if (env->color_picker_display_designs) {
        Rectangle colorizer_button = forward;
        colorizer_button.x += forward.width + padding;

        Rectangle colorizer_111_button = colorizer_button;
        colorizer_111_button.x += colorizer_button.width + padding;

        tkbc_draw_colorizer_button(env, colorizer_button, false, mouse, font_size);
        tkbc_draw_colorizer_button(env, colorizer_111_button, true, mouse, font_size);
    }

    Rectangle colorizer_view_background;
    float colorizer_view_scale = 1;
    {
        const char *designs = NULL;
        if (env->color_picker_display_designs) {
            designs = "COLORS";
        } else {
            designs = "DESIGNS";
        }
        const float spacing = 2;
        text_size = tkbc_reduce_str_to_fit_box(env->font, designs, &font_size, spacing, forward);

        position.x = forward.x + forward.width * 0.5 - text_size.x * 0.5;
        position.y = forward.y + forward.height * 0.5 - text_size.y * 0.5;
        tkbc_BeginScissorMode(forward);
        DrawTextEx(env->font, designs, position, font_size, spacing, TKBC_UI_BLACK);
        EndScissorMode();

        tkbc_draw_pannels(env, env->colorizer_111, &colorizer_view_background, &colorizer_view_scale, color_box);
    }

    bool tooltip_kite_design_selection = false;
    if (env->color_picker_display_designs) {
        // forward.y += forward.height + color_circle_radius * 0.5;

        color_circle.x = left_circle_center;
        color_circle.y += 2 * color_circle_radius + padding;
        color_circle.y += color_circle_radius;

        // Vector2 display_position = {
        //     .x = forward.x,
        //     .y = forward.y,
        // };

        Rectangle kite_designs_container = {
            .x = env->color_picker_base.x,
            .y = color_circle.y,
            .width = env->color_picker_base.width,
            .height = env->window_height - color_circle.y - padding,
        };
        tooltip_kite_design_selection = tkbc_display_kite_designs(env, kite_designs_container, padding);
    }

    if (tkbc_any_colorizer_active(env)) {
        bool is_dual_line = env->colorizer_111;
        Asset *colorizer = tkbc_get_colorizer_asset(is_dual_line);
        tkbc_dispatch_colorizer_mode(env, is_dual_line, colorizer->as.kite_image.normal, colorizer_view_background,
                                     1 / colorizer_view_scale);
    }

    if (!env->color_picker_display_designs) {
        color_circle.x = left_circle_center;
        color_circle.y += 2 * color_circle_radius + padding;
        color_circle.y += color_circle_radius;

        Rectangle palette_container = {
            .x = env->color_picker_base.x,
            .y = color_circle.y,
            .width = env->color_picker_base.width,
            .height = env->window_height - color_circle.y - padding,
        };

        tkbc_display_color_pallet(env, palette_container, color_circle_radius, padding);
    }
    EndScissorMode();

    if (tooltip_kite_design_selection) {  // tooltip for the kite_designs
        const char *tooltip_text = "select and load";
        const int font_size = 18;
        const float spacing = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size, spacing,
                           padding / 2);
    }
}

/**
 * @brief The function can be used to change the color of all currently
 * selected kites to the new specified one.
 *
 * @param env The global state of the application.
 * @param color The new color that should be assigned.
 */
void tkbc_set_color_for_selected_kites(Env *env, Color color) {
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        if (env->kite_array.elements[i].is_kite_input_handler_active) {
            env->kite_array.elements[i].kite->body_color = color;
        }
    }
}

/**
 * @brief The function assignees the given texture pair, containing normal and
 * flipped versions, to the currently selected kites.
 *
 * @param env The global state of the application.
 * @param texture_id The uuid of the asset that represents the kite_texture and
 * is assigned to all the selected kites in the kite array.
 * @param is_texture_new Describes whenever the texture is newly generated
 * right before.
 */
void tkbc_set_texture_for_selected_kites(Env *env, UUID texture_id, bool is_texture_new) {
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        if (env->kite_array.elements[i].is_kite_input_handler_active) {
            tkbc_set_kite_texture_id(env->kite_array.elements[i].kite, texture_id);
            env->kite_array.elements[i].kite->is_texture_new = is_texture_new;
        }
    }
}

/**
 * @brief This function can be used to switch all kites that have a missing texture back to the colorizer texture.
 *
 * @param kite_array The Kite_States that should be checked.
 * @param texture_id The id of the deleted design.
 * @param is_dual_line The type of the deleted design, used to pick the matching colorizer.
 */
void tkbc_set_colorizer_texture_insted_of_texture_id(Kite_States *kite_array, UUID texture_id, bool is_dual_line) {
    UUID colorizer_id = tkbc_get_colorizer_asset(is_dual_line)->id;
    for (size_t i = 0; i < kite_array->count; ++i) {
        if (tkbc_uuid_equals(kite_array->elements[i].kite->texture_id, texture_id)) {
            tkbc_set_kite_texture_id(kite_array->elements[i].kite, colorizer_id);
            kite_array->elements[i].kite->is_texture_new = false;
        }
    }
}

static bool tkbc_ui_script_timeline_visible(Env *env) {
    return !env->script_setup &&
           (env->script_executions.count > 0 || (env->frames && env->script && env->script->count > 0) ||
            (!tkbc_uuid_is_nil(env->server_script_id) && env->server_script_frames_count > 0));
}

/**
 * @brief The amount of script timeline bars drawn: one per execution, or
 * the single legacy script when it has no entry yet.
 */
static size_t tkbc_ui_visible_script_count(Env *env) {
    if (env->script_executions.count > 0) {
        return env->script_executions.count;
    }
    return ((env->frames && env->script && env->script->count > 0) ||
            (!tkbc_uuid_is_nil(env->server_script_id) && env->server_script_frames_count > 0))
               ? 1
               : 0;
}

#define TKBC_UI_BAR_BUTTON_GAP 10.0f
static void tkbc_ui_bottom_bar_layout(Env *env, Rectangle *bar, Vector2 *center, float *radius, size_t slot) {
    const float margin = 10;
    const float gap = 4;

    bar->width = env->window_width / 2.0f;
    bar->height = env->window_height / 42.0f;
    bar->x = (env->window_width - bar->width) / 2.0f;
    bar->y = env->window_height - margin - bar->height - (float) slot * (bar->height + gap);

    *radius = bar->height * 0.5f;
    center->x = bar->x - TKBC_UI_BAR_BUTTON_GAP - *radius;
    center->y = bar->y + bar->height / 2.0f;
}

/**
 * @brief Computes the center of a circular button placed to the right of a
 * bottom bar, using the same padding as the transport button on the left.
 */
static Vector2 tkbc_ui_bottom_bar_right_button_center(Rectangle bar, float radius) {
    return (Vector2){bar.x + bar.width + TKBC_UI_BAR_BUTTON_GAP + radius, bar.y + bar.height / 2.0f};
}

#define TKBC_UI_MUSIC_VOLUME_AREA_RATIO 0.18f
#define TKBC_UI_MUSIC_VOLUME_AREA_MIN 80.0f
#define TKBC_UI_MUSIC_VOLUME_AREA_MAX 180.0f

/**
 * @brief Width reserved at the right end of a music bar for the volume slider.
 */
static float tkbc_ui_music_volume_area_width(Rectangle bar) {
    float width = bar.width * TKBC_UI_MUSIC_VOLUME_AREA_RATIO;
    if (width < TKBC_UI_MUSIC_VOLUME_AREA_MIN) width = TKBC_UI_MUSIC_VOLUME_AREA_MIN;
    if (width > TKBC_UI_MUSIC_VOLUME_AREA_MAX) width = TKBC_UI_MUSIC_VOLUME_AREA_MAX;
    // Never let the volume area swallow the seek bar on a very narrow window.
    if (width > bar.width * 0.45f) width = bar.width * 0.45f;
    return width;
}

/**
 * @brief The part of one music row that is used for seeking.
 */
static Rectangle tkbc_ui_music_seek_rect(Rectangle bar) {
    Rectangle seek = bar;
    seek.width = fmaxf(bar.width - tkbc_ui_music_volume_area_width(bar), bar.width * 0.5f);
    return seek;
}

/**
 * @brief The clickable/draggable slider of the per-track volume control.
 */
static Rectangle tkbc_ui_music_volume_slider_rect(Rectangle bar) {
    float area = tkbc_ui_music_volume_area_width(bar);
    float icon_size = fmaxf(8.0f, fminf(bar.height * 0.6f, 16.0f));
    float left_pad = fmaxf(4.0f, bar.height * 0.18f);
    float right_pad = fmaxf(6.0f, bar.height * 0.28f);
    float left = bar.x + bar.width - area + icon_size + left_pad;
    float right = bar.x + bar.width - right_pad;
    if (right < left + 8.0f) right = left + 8.0f;
    float height = fmaxf(3.0f, bar.height * 0.2f);
    return (Rectangle){left, bar.y + (bar.height - height) * 0.5f, right - left, height};
}

static Vector2 tkbc_ui_music_volume_icon_center(Rectangle bar, Rectangle slider) {
    float icon_size = fmaxf(8.0f, fminf(bar.height * 0.6f, 16.0f));
    float left_pad = fmaxf(4.0f, bar.height * 0.18f);
    return (Vector2){slider.x - left_pad - icon_size * 0.5f, bar.y + bar.height * 0.5f};
}

/**
 * @brief Easy-to-hit area for the volume control.
 *
 * The drawn slider itself is only a few pixels tall, so the whole right end of
 * the music row (icon plus slider) accepts the mouse.
 */
static Rectangle tkbc_ui_music_volume_hit_rect(Rectangle bar) {
    float area = tkbc_ui_music_volume_area_width(bar);
    return (Rectangle){bar.x + bar.width - area, bar.y, area, bar.height};
}

static float tkbc_ui_music_volume_from_mouse(Rectangle slider) {
    if (slider.width <= 0) return 1.0f;
    Vector2 mouse = GetMousePosition();
    return tkbc_clamp((mouse.x - slider.x) / slider.width, 0.0f, 1.0f);
}

static void tkbc_ui_draw_volume_icon(Vector2 center, float size, Color color) {
    Rectangle body = {center.x - size * 0.5f, center.y - size * 0.22f, size * 0.24f, size * 0.44f};
    DrawRectangleRec(body, color);
    DrawTriangle((Vector2){body.x + body.width, center.y - size * 0.42f}, (Vector2){center.x + size * 0.12f, center.y},
                 (Vector2){body.x + body.width, center.y + size * 0.42f}, color);
    float wave = fmaxf(1.0f, size * 0.08f);
    DrawLineEx((Vector2){center.x + size * 0.24f, center.y - size * 0.14f},
               (Vector2){center.x + size * 0.42f, center.y - size * 0.3f}, wave, color);
    DrawLineEx((Vector2){center.x + size * 0.24f, center.y + size * 0.14f},
               (Vector2){center.x + size * 0.42f, center.y + size * 0.3f}, wave, color);
}

/**
 * @brief Draws the volume icon, slider and its filled part for one track.
 */
static void tkbc_ui_draw_music_volume(Music_Track *track, Rectangle bar) {
    Rectangle slider = track->volume_bar;
    Vector2 icon_center = tkbc_ui_music_volume_icon_center(bar, slider);
    float icon_size = fmaxf(8.0f, fminf(bar.height * 0.6f, 16.0f));
    bool active = track->volume_interaction;
    Color color = active ? TKBC_UI_PURPLE : TKBC_UI_TEAL;

    tkbc_ui_draw_volume_icon(icon_center, icon_size, color);

    DrawRectangleRec(slider, TKBC_UI_GRAY_ALPHA);
    Rectangle filled = slider;
    filled.width *= tkbc_clamp(track->volume, 0.0f, 1.0f);
    DrawRectangleRec(filled, color);

    float knob_radius = fmaxf(3.0f, slider.height * 0.9f);
    Vector2 knob = {slider.x + tkbc_clamp(track->volume, 0.0f, 1.0f) * slider.width, slider.y + slider.height * 0.5f};
    DrawCircleV(knob, knob_radius, active ? TKBC_UI_PURPLE : TKBC_UI_TEAL);
}

static bool tkbc_ui_circle_button_hit(Vector2 center, float radius, Vector2 mouse_pos) {
    return CheckCollisionPointCircle(mouse_pos, center, radius);
}

/**
 * @brief Formats a music position as M:SS, or H:MM:SS for long tracks.
 */
static void tkbc_ui_format_time(float seconds, char *buffer, size_t buffer_size) {
    if (!(seconds > 0.0f)) {
        seconds = 0.0f;
    }

    int total_seconds = (int) seconds;
    int hours = total_seconds / 3600;
    int minutes = (total_seconds % 3600) / 60;
    int remaining_seconds = total_seconds % 60;

    if (hours > 0) {
        snprintf(buffer, buffer_size, "%d:%02d:%02d", hours, minutes, remaining_seconds);
    } else {
        snprintf(buffer, buffer_size, "%d:%02d", minutes, remaining_seconds);
    }
}

/**
 * @brief Draws a music time label on top of the seek bar with a subtle shadow
 * so it stays readable over both the played and unplayed parts.
 */
static void tkbc_ui_draw_time(Env *env, const char *text, Vector2 position, int font_size, float spacing) {
    Vector2 shadow_position = {position.x + 1.0f, position.y + 1.0f};
    DrawTextEx(env->font, text, shadow_position, (float) font_size, spacing, TKBC_UI_BLACK);
    DrawTextEx(env->font, text, position, (float) font_size, spacing, TKBC_UI_WHITE);
}

static void tkbc_draw_circle_with_play(Vector2 center, float radius, Color color) {
    DrawCircleV(center, radius, color);
    // Regular triangle pointing right (rotation 0 in raylib points to the right).
    DrawPoly((Vector2){center.x, center.y}, 3, radius * 0.45f, 0.0f, TKBC_UI_BLACK);
}

static void tkbc_draw_circle_with_pause(Vector2 center, float radius, Color color) {
    DrawCircleV(center, radius, color);
    const float inner = radius * 0.45f;
    const float bar_w = inner * 0.35f;
    const float bar_gap = inner * 0.25f;
    float h = inner * 2.0f;
    float y = center.y - inner;
    DrawRectangleRec((Rectangle){.x = center.x - bar_gap / 2.0f - bar_w, .y = y, .width = bar_w, .height = h},
                     TKBC_UI_BLACK);
    DrawRectangleRec((Rectangle){.x = center.x + bar_gap / 2.0f, .y = y, .width = bar_w, .height = h}, TKBC_UI_BLACK);
}

static void tkbc_ui_draw_transport_button(Vector2 center, float radius, bool playing, bool hovered) {
    Color color = hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA;
    if (playing) {
        tkbc_draw_circle_with_pause(center, radius, color);
    } else {
        tkbc_draw_circle_with_play(center, radius, color);
    }
}

// Bracket columns left of the transport buttons: the inner audio and script
// brackets share the column just left of the buttons (stacked over their
// groups), and the outer (all timelines) bracket sits one column further
// left, enclosing both inner brackets.
enum {
    TKBC_UI_BRACKET_INNER_COLUMN = 0,
    TKBC_UI_BRACKET_OUTER_COLUMN = 1,
};
#define TKBC_UI_BRACKET_WIDTH 14.0f
#define TKBC_UI_BRACKET_COLUMN_STEP 19.0f
#define TKBC_UI_BRACKET_BUTTON_OFFSET 18.0f

static Rectangle tkbc_ui_transport_bracket_rect_columns(Vector2 first_center, Vector2 second_center, float radius,
                                                        int columns_left) {
    float x = fminf(first_center.x, second_center.x) - radius - TKBC_UI_BRACKET_BUTTON_OFFSET -
              (float) columns_left * TKBC_UI_BRACKET_COLUMN_STEP;
    float y = fminf(first_center.y, second_center.y) - radius * 0.8f;
    float h = (fabsf(second_center.y - first_center.y)) + radius * 1.6f;
    return (Rectangle){x, y, TKBC_UI_BRACKET_WIDTH, h};
}

static Rectangle tkbc_ui_transport_bracket_rect(Vector2 music_center, Vector2 script_center, float radius) {
    return tkbc_ui_transport_bracket_rect_columns(music_center, script_center, radius, TKBC_UI_BRACKET_OUTER_COLUMN);
}

// Effective bracket state: a group counts as merged when its own bracket or
// the outer bracket is on. The inner brackets therefore show as connected
// while everything is merged by the outer bracket.
static bool tkbc_ui_transport_script_effective(Env *env) {
    return env->transport_linked || env->transport_script_linked;
}

// Clicking a bracket toggles its effective state. Toggling an inner bracket
// while the outer bracket merges everything first splits that group out of
// the joint control (the other group keeps its merged button), instead of
// silently storing an inner flag that would have no visible effect. Turning
// the outer bracket off keeps the stored inner flags, so a previously chosen
// per-group merging comes back.
static void tkbc_ui_transport_toggle_all(Env *env) {
    env->transport_linked = !env->transport_linked;
}

static void tkbc_ui_transport_toggle_audio(Env *env) {
    if (env->transport_linked) {
        env->transport_linked = false;
        env->transport_audio_linked = false;
        env->transport_script_linked = true;
        return;
    }
    env->transport_audio_linked = !env->transport_audio_linked;
}

static void tkbc_ui_transport_toggle_script(Env *env) {
    if (env->transport_linked) {
        env->transport_linked = false;
        env->transport_script_linked = false;
        env->transport_audio_linked = true;
        return;
    }
    env->transport_script_linked = !env->transport_script_linked;
}

static void tkbc_ui_draw_transport_bracket(Rectangle r, bool linked, bool hovered) {
    Color color = hovered ? TKBC_UI_PURPLE_ALPHA : TKBC_UI_DARKPURPLE_ALPHA;
    float thick = 3.0f;
    float x = r.x;
    float top = r.y + 4;
    float bottom = r.y + r.height - 4;
    float mid = r.y + r.height / 2.0f;
    float arm = r.width;

    if (linked) {
        // Connected bracket: one linked control.
        DrawLineEx((Vector2){x, top}, (Vector2){x, bottom}, thick, color);
        DrawLineEx((Vector2){x, top}, (Vector2){x + arm, top}, thick, color);
        DrawLineEx((Vector2){x, bottom}, (Vector2){x + arm, bottom}, thick, color);
        DrawLineEx((Vector2){x, mid}, (Vector2){x + arm * 0.55f, mid}, thick, color);
    } else {
        // Disconnected bracket: split in the middle (separate controls). The
        // split shrinks on the short single-row brackets so the two halves
        // still fit between their arms.
        float split = fminf(8.0f, (bottom - top) * 0.25f);
        DrawLineEx((Vector2){x, top}, (Vector2){x, mid - split}, thick, color);
        DrawLineEx((Vector2){x, bottom}, (Vector2){x, mid + split}, thick, color);
        DrawLineEx((Vector2){x, top}, (Vector2){x + arm, top}, thick, color);
        DrawLineEx((Vector2){x, bottom}, (Vector2){x + arm, bottom}, thick, color);
        DrawLineEx((Vector2){x, mid - split}, (Vector2){x + arm * 0.35f, mid - split}, thick, color);
        DrawLineEx((Vector2){x, mid + split}, (Vector2){x + arm * 0.35f, mid + split}, thick, color);
    }
}

static bool tkbc_ui_transport_bracket_hit(Rectangle r, Vector2 mouse_pos) {
    // Only a small horizontal margin: the bracket columns are one step apart,
    // so wider hit rects of adjacent brackets would overlap and a click
    // could toggle two brackets at once (the timeline and the music bars
    // both handle their own bracket on the same press).
    Rectangle hit = {r.x - 2, r.y - 4, r.width + 4, r.height + 8};
    return CheckCollisionPointRec(mouse_pos, hit);
}

static void tkbc_ui_transport_toggle_music(Env *env, Music_Track *track) {
    (void) env;
    tkbc_music_toggle_playback(track);
}

static bool tkbc_ui_any_music_playing(Env *env) {
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        // Only tracks with a shown timeline drive the transport buttons; a
        // hidden track can keep playing in the background without them.
        if (track->timeline_visible && IsMusicValid(track->music) && IsMusicStreamPlaying(track->music)) {
            return true;
        }
    }
    return false;
}

// Pauses every running track, or starts every track together when @p playing
// is false. Announced through the pending flags like the combined toggle.
static void tkbc_ui_transport_set_all_music_playing(Env *env, bool playing) {
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        if (!IsMusicValid(track->music) || !track->timeline_visible) continue;

        if (playing) {
            // Pause every track that is still running.
            if (IsMusicStreamPlaying(track->music)) {
                float pos = GetMusicTimePlayed(track->music);
                tkbc_music_apply_pause(track, pos);
                track->pending_pause = true;
                track->pending_pause_pos = pos;
                track->pending_play = false;
                track->last_local_action_time = tkbc_get_time();
            }
        } else {
            // Start every paused track together.
            float pos = GetMusicTimePlayed(track->music);
            tkbc_music_apply_play(track, pos);
            track->pending_play = true;
            track->pending_play_pos = pos;
            track->pending_pause = false;
            track->last_local_action_time = tkbc_get_time();
        }
    }
}

// The merged audio button: toggles all music tracks together, based only on
// whether any audio is playing (the script keeps its own state).
static void tkbc_ui_transport_toggle_all_music(Env *env) {
    tkbc_ui_transport_set_all_music_playing(env, tkbc_ui_any_music_playing(env));
}

static void tkbc_ui_transport_toggle_combined(Env *env, bool music_available, bool script_available) {
    bool music_playing = music_available && tkbc_ui_any_music_playing(env);
    bool script_playing = script_available && tkbc_any_script_execution_playing(env);
    bool playing = music_playing || script_playing;

    if (music_available) {
        tkbc_ui_transport_set_all_music_playing(env, playing);
    }

    if (script_available && (!playing || script_playing)) {
        env->script_toggle_pending = true;
    }
}

/**
 * @brief Counts the music tracks that have a valid audio stream (or are mic
 * recording placeholders, which get their timeline before any audio exists)
 * and whose timeline is not hidden by the audio menu. Those are the rows
 * that actually get drawn (and that take up slots below the script
 * timeline).
 */
static size_t tkbc_ui_visible_music_count(Env *env) {
    size_t count = 0;
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        if (track->timeline_visible && (IsMusicValid(track->music) || track->is_mic_recording_track)) {
            count += 1;
        }
    }
    return count;
}

/**
 * @brief Computes the center of a merged transport button placed midway
 * between the two outermost rows of its group (script and bottom music row
 * for the joint button, top and bottom music rows for the audio button).
 */
static Vector2 tkbc_ui_merged_transport_center(Vector2 first_center, Vector2 second_center) {
    return (Vector2){first_center.x, (first_center.y + second_center.y) / 2.0f};
}

/**
 * @brief Returns whether a menu is open that should fully suppress the bottom
 * bars (timelines, transport buttons and bracket).
 *
 * The live editor is modal and already blocks every other UI element before
 * this check is reached.
 */
bool tkbc_ui_bottom_bars_suppressed(Env *env) {
    return env->menus_interaction || env->keymaps_interaction;
}

/**
 * @brief Returns whether any key is currently held down.
 *
 * Raylib only exposes per-key state, so every physical key of the
 * KeyboardKey enum is probed. The letter, digit, function and keypad ranges
 * are contiguous in the enum and are checked as ranges.
 */
static bool tkbc_ui_any_key_down(void) {
    for (int key = KEY_A; key <= KEY_Z; ++key) {
        if (IsKeyDown(key)) {
            return true;
        }
    }
    for (int key = KEY_ZERO; key <= KEY_NINE; ++key) {
        if (IsKeyDown(key)) {
            return true;
        }
    }
    for (int key = KEY_F1; key <= KEY_F12; ++key) {
        if (IsKeyDown(key)) {
            return true;
        }
    }
    for (int key = KEY_KP_0; key <= KEY_KP_EQUAL; ++key) {
        if (IsKeyDown(key)) {
            return true;
        }
    }

    static const int keys[] = {
        KEY_SPACE,
        KEY_ESCAPE,
        KEY_ENTER,
        KEY_TAB,
        KEY_BACKSPACE,
        KEY_INSERT,
        KEY_DELETE,
        KEY_RIGHT,
        KEY_LEFT,
        KEY_DOWN,
        KEY_UP,
        KEY_PAGE_UP,
        KEY_PAGE_DOWN,
        KEY_HOME,
        KEY_END,
        KEY_CAPS_LOCK,
        KEY_SCROLL_LOCK,
        KEY_NUM_LOCK,
        KEY_PRINT_SCREEN,
        KEY_PAUSE,
        KEY_LEFT_SHIFT,
        KEY_LEFT_CONTROL,
        KEY_LEFT_ALT,
        KEY_LEFT_SUPER,
        KEY_RIGHT_SHIFT,
        KEY_RIGHT_CONTROL,
        KEY_RIGHT_ALT,
        KEY_RIGHT_SUPER,
        KEY_KB_MENU,
        KEY_APOSTROPHE,
        KEY_COMMA,
        KEY_MINUS,
        KEY_PERIOD,
        KEY_SLASH,
        KEY_SEMICOLON,
        KEY_EQUAL,
        KEY_LEFT_BRACKET,
        KEY_BACKSLASH,
        KEY_RIGHT_BRACKET,
        KEY_GRAVE,
        161 /* GLFW_KEY_WORLD_1 */,
        162 /* GLFW_KEY_WORLD_2 */,
    };
    for (size_t i = 0; i < ARRAY_LENGTH(keys); ++i) {
        if (IsKeyDown(keys[i])) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Returns whether the bottom bars (timelines, transport buttons and
 * bracket) should currently be drawn.
 *
 * While any key is held down the bars stay hidden immediately and are not
 * hoverable at all (not even inside their usual hover grace period), so
 * flying kites with the keyboard never pops the timelines up under an idle
 * mouse. The draw functions also drop their interaction flags on this path,
 * so a scrub or seek drag started before the key press does not continue
 * invisibly.
 */
static bool tkbc_ui_bottom_bars_visible(Env *env) {
    return !tkbc_ui_any_key_down() && tkbc_get_time() < env->bottom_bars_visible_until;
}

/**
 * @brief Keeps bottom-bar hover state alive for a short grace period after
 * hover or interaction, so the UI only hides after the user stopped using it.
 */
static void tkbc_ui_bottom_bars_hold_visible(Env *env) {
    const double hide_delay = 1.0;
    env->bottom_bars_visible_until = tkbc_get_time() + hide_delay;
}

/**
 * @brief Computes the hover state of every bottom-bar element once per frame
 * and refreshes the shared visibility deadline.
 *
 * The timeline, music bar, their transport buttons and the bracket all use the
 * same deadline, so they hide and reappear together. Hovering any element (or
 * dragging a bar) keeps the complete set visible.
 *
 * While any key is held down, nothing counts as hovered: the deadline is not
 * refreshed and tkbc_ui_bottom_bars_visible() hides the bars right away.
 *
 * This function also handles the toggle keybind of the combined transport
 * button (play/pause all timelines together), so it takes effect in the same
 * frame the button state is drawn.
 */
void tkbc_ui_bottom_bars_update_visibility(Env *env) {
    if (tkbc_ui_bottom_bars_suppressed(env)) {
        env->timeline_interaction = false;
        for (size_t i = 0; i < env->script_executions.count; ++i) {
            env->script_executions.elements[i].bar_interaction = false;
        }
        for (size_t i = 0; i < env->music_tracks.count; ++i) {
            env->music_tracks.elements[i].bar_interaction = false;
            env->music_tracks.elements[i].volume_interaction = false;
        }
        return;
    }

    // KEY_N (default): press the combined transport button. Play/pauses every
    // available timeline together, like clicking the merged button, without
    // changing the bracket merge state. The color picker text input owns the
    // keyboard while it is active, so it wins over this keybind.
    if (!env->color_picker_input.is_active &&
        tkbc_check_keymaps_full(env->keymaps, KMH_TOGGLE_COMBINED_TIMELINES, KEY_MAP_CHECK_KEY_PRESSED)) {
        tkbc_ui_transport_toggle_combined(env, tkbc_ui_visible_music_count(env) > 0,
                                          tkbc_ui_script_timeline_visible(env));
    }

    if (tkbc_ui_any_key_down()) {
        return;
    }

    Vector2 mouse_pos = GetMousePosition();
    bool any_hover = env->timeline_interaction;

    bool script_visible = tkbc_ui_script_timeline_visible(env);
    size_t visible_music_count = tkbc_ui_visible_music_count(env);
    bool linked = env->transport_linked && visible_music_count > 0 && script_visible;
    bool audio_linked = !linked && env->transport_audio_linked && visible_music_count > 0;

    size_t music_slot = 0;
    bool music_visible = false;
    Vector2 bottom_music_center = {0};
    Vector2 top_music_center = {0};
    float any_music_radius = 0;

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        if ((!IsMusicValid(track->music) && !track->is_mic_recording_track) || !track->timeline_visible) continue;

        music_visible = true;
        any_hover = any_hover || track->bar_interaction;
        any_hover = any_hover || track->volume_interaction;
        // A mic placeholder timeline is where the recording controls live:
        // keep the bottom bars up while one is shown, so the recording can
        // be started/paused/stopped without first hunting for the hover
        // grace period to surface the bar again.
        any_hover = any_hover || track->is_mic_recording_track;

        Rectangle music_bar = {0};
        Vector2 music_center = {0};
        float music_radius = 0;
        tkbc_ui_bottom_bar_layout(env, &music_bar, &music_center, &music_radius, music_slot);
        if (music_slot == 0) {
            bottom_music_center = music_center;
        }
        top_music_center = music_center;
        any_music_radius = music_radius;
        music_slot += 1;

        Rectangle volume_bar = tkbc_ui_music_volume_hit_rect(music_bar);
        any_hover = any_hover || CheckCollisionPointRec(mouse_pos, music_bar);
        any_hover = any_hover || CheckCollisionPointRec(mouse_pos, volume_bar);
        Vector2 delete_center = tkbc_ui_bottom_bar_right_button_center(music_bar, music_radius);
        any_hover = any_hover || tkbc_ui_circle_button_hit(delete_center, music_radius, mouse_pos);
        if (!linked && !audio_linked) {
            any_hover = any_hover || tkbc_ui_circle_button_hit(music_center, music_radius, mouse_pos);
        }
    }

    // One script bar per execution above the music bars: the first
    // execution sits closest to the music rows, later ones stack above it.
    size_t script_count = tkbc_ui_visible_script_count(env);
    bool script_merged = !linked && script_visible && script_count > 1 && tkbc_ui_transport_script_effective(env);
    Vector2 first_script_center = {0};
    Vector2 last_script_center = {0};
    float script_radius = 0;
    for (size_t i = 0; i < script_count; ++i) {
        if (env->script_executions.elements[i].bar_interaction) {
            any_hover = true;
        }
        // An active kite recording on this script keeps the bottom bars up,
        // so its pause/stop buttons stay reachable (like a mic placeholder).
        any_hover =
            any_hover || (env->kite_recorder.active &&
                          tkbc_uuid_equals(env->kite_recorder.script_id, env->script_executions.elements[i].script_id));
        Rectangle script_bar = {0};
        Vector2 script_center = {0};
        float radius = 0;
        tkbc_ui_bottom_bar_layout(env, &script_bar, &script_center, &radius, music_slot + i);
        if (i == 0) {
            first_script_center = script_center;
        }
        last_script_center = script_center;
        script_radius = radius;
        any_hover = any_hover || CheckCollisionPointRec(mouse_pos, script_bar);
        Vector2 script_delete_center = tkbc_ui_bottom_bar_right_button_center(script_bar, radius);
        any_hover = any_hover || tkbc_ui_circle_button_hit(script_delete_center, radius, mouse_pos);
        if (!linked && !script_merged) {
            any_hover = any_hover || tkbc_ui_circle_button_hit(script_center, radius, mouse_pos);
        }
    }

    if (music_visible && script_visible) {
        // The outer bracket spans both sub-brackets: bottom music bar to
        // top script bar (same geometry as tkbc_ui_timeline draws).
        Rectangle bracket = tkbc_ui_transport_bracket_rect(bottom_music_center, last_script_center, script_radius);
        any_hover = any_hover || tkbc_ui_transport_bracket_hit(bracket, mouse_pos);
    }
    if (music_visible) {
        Rectangle audio_bracket = tkbc_ui_transport_bracket_rect_columns(
            top_music_center, bottom_music_center, any_music_radius, TKBC_UI_BRACKET_INNER_COLUMN);
        any_hover = any_hover || tkbc_ui_transport_bracket_hit(audio_bracket, mouse_pos);
    }
    if (script_visible) {
        Rectangle script_bracket = tkbc_ui_transport_bracket_rect_columns(first_script_center, last_script_center,
                                                                          script_radius, TKBC_UI_BRACKET_INNER_COLUMN);
        any_hover = any_hover || tkbc_ui_transport_bracket_hit(script_bracket, mouse_pos);
    }

    if (linked) {
        Vector2 merged_center = tkbc_ui_merged_transport_center(last_script_center, bottom_music_center);
        any_hover = any_hover || tkbc_ui_circle_button_hit(merged_center, script_radius, mouse_pos);
    } else {
        if (audio_linked) {
            Vector2 merged_audio_center = tkbc_ui_merged_transport_center(top_music_center, bottom_music_center);
            any_hover = any_hover || tkbc_ui_circle_button_hit(merged_audio_center, any_music_radius, mouse_pos);
        }
        if (script_merged) {
            Vector2 merged_script_center = tkbc_ui_merged_transport_center(first_script_center, last_script_center);
            any_hover = any_hover || tkbc_ui_circle_button_hit(merged_script_center, script_radius, mouse_pos);
        }
    }

    if (any_hover) {
        tkbc_ui_bottom_bars_hold_visible(env);
    }
}

/**
 * @brief Resolves the script timestamp at one timeline index of one
 * execution.
 *
 * Offline (and on the server) the execution's own script frame durations
 * are summed. For a server-mirrored execution the server-reported times
 * are used when the requested index is the one the server reported; for
 * every other index (the scrub hover preview) the times are taken from the
 * script copy this side received, whose authored blocks are mapped onto
 * the server's upscaled index. The server-reported duration scaled by the
 * index fraction is the last resort when neither the local copy nor an
 * exact server index is available.
 *
 * @param env The global state of the application.
 * @param execution The execution whose timeline is resolved.
 * @param frames_index The timeline index whose start time is requested.
 *        An index at or past frames_index_count reports the total duration.
 * @param frames_index_count The total amount of timeline indices.
 * @param elapsed Receives the seconds before frames_index.
 * @param duration Receives the total script seconds.
 * @return True when a timestamp could be resolved, otherwise false.
 */
static bool tkbc_ui_script_time_at(Env *env, Script_Execution *execution, size_t frames_index,
                                   size_t frames_index_count, float *elapsed, float *duration) {
    *elapsed = 0.0f;
    *duration = 0.0f;

    Script *script = execution ? tkbc_find_script_by_id(env, execution->script_id) : env->script;
    if (!script && !execution) {
        script = env->script;
    }

    if (!execution || !execution->mirror_only) {
        if (!script) {
            return false;
        }
        tkbc_script_timeline_times(script, frames_index, elapsed, duration);
        return true;
    }

    float local_duration = 0.0f;
    if (script) {
        if (script->count == frames_index_count) {
            // The local copy is already stored as the timeline the server
            // index addresses (e.g. all blocks needed no upscaling).
            tkbc_script_timeline_times(script, frames_index, elapsed, duration);
            return true;
        }
        float mapped_elapsed = 0.0f;
        if (tkbc_script_upscaled_timeline_times(script, frames_index, frames_index_count, TARGET_FPS, &mapped_elapsed,
                                                &local_duration)) {
            *elapsed = mapped_elapsed;
            *duration = local_duration;
            return true;
        }
    }

    if (execution->times_valid) {
        *duration = execution->duration;
        if (frames_index == execution->frames_index) {
            *elapsed = execution->elapsed;
        } else if (frames_index_count > 0) {
            float progress = tkbc_clamp((float) frames_index / (float) frames_index_count, 0.0f, 1.0f);
            *elapsed = (*duration) * progress;
        }
        return true;
    }

    if (local_duration > 0.0f && frames_index_count > 0) {
        float progress = tkbc_clamp((float) frames_index / (float) frames_index_count, 0.0f, 1.0f);
        *elapsed = local_duration * progress;
        *duration = local_duration;
        return true;
    }

    return false;
}

/**
 * @brief Draws the timeline bar of one script execution and handles its
 * transport button, X button and scrub arming. Bars stack above the music
 * bars in execution order. The brackets and merged transport buttons are
 * only drawn/handled by the first script timeline (first_timeline), so a
 * click toggles them exactly once per frame.
 *
 * @param env The global state of the application.
 * @param execution The execution whose bar is drawn (may be a temporary
 * legacy mirror built by the caller).
 * @param slot_index Bar slot of this execution, snapshotted at frame start
 * (see tkbc_draw_ui) so a mid-frame removal cannot shift the next bar
 * under the still-pressed mouse button.
 * @param first_timeline True for the bottom-most script bar.
 * @return True when the X button removed this execution, otherwise false.
 */
bool tkbc_ui_timeline(Env *env, Script_Execution *execution, size_t slot_index, bool first_timeline) {
    if (env->script_setup) {
        return false;
    }
    if (!execution) {
        return false;
    }

    size_t frames_index = execution->frames_index;
    size_t frames_index_count = execution->frames_count;
    if (frames_index_count == 0) {
        return false;
    }
    if (tkbc_ui_bottom_bars_suppressed(env)) {
        env->timeline_interaction = false;
        execution->bar_interaction = false;
        return false;
    }
    if (!tkbc_ui_bottom_bars_visible(env)) {
        env->timeline_interaction = false;
        execution->bar_interaction = false;
        return false;
    }

    // Whether this execution is a real list entry (vs. the caller's legacy
    // mirror) decides where pending toggles/drags go.
    bool in_list = env->script_executions.count > 0 && execution >= &env->script_executions.elements[0] &&
                   execution < &env->script_executions.elements[env->script_executions.count];
    Script_Execution *focused_execution = tkbc_focused_script_execution(env);
    bool is_focused =
        in_list && focused_execution && tkbc_uuid_equals(focused_execution->script_id, execution->script_id);

    size_t music_slots = tkbc_ui_visible_music_count(env);
    bool music_visible = music_slots > 0;
    bool linked = env->transport_linked && music_visible;
    size_t script_count = tkbc_ui_visible_script_count(env);
    bool script_merged = !linked && script_count > 1 && tkbc_ui_transport_script_effective(env);

    Vector2 script_center = {0};
    float script_radius = 0;
    tkbc_ui_bottom_bar_layout(env, &execution->bar_base, &script_center, &script_radius, music_slots + slot_index);

    // The right end of the bar is reserved for the kite recording buttons,
    // at the same position (and with the same area width) as the audio
    // volume slider / microphone recording controls on the music bars.
    // The seekable part of the script bar shrinks by that area.
    Rectangle seek_rect = execution->bar_base;
    seek_rect.width = fmaxf(execution->bar_base.width - tkbc_ui_music_volume_area_width(execution->bar_base),
                            execution->bar_base.width * 0.5f);
    Rectangle rec_area = {seek_rect.x + seek_rect.width, execution->bar_base.y,
                          execution->bar_base.x + execution->bar_base.width - (seek_rect.x + seek_rect.width),
                          execution->bar_base.height};
    // Mouse scrubbing maps over the seekable part only; the recording
    // buttons own the right-hand area. tkbc_scrub_frames() reads this.
    execution->bar_seek = seek_rect;

    // The outer bracket spans from the bottom-most music row to the script
    // timelines, so it links every audio row with every script at once.
    // Inside it, the script bracket (drawn here) spans only the script rows
    // and the audio bracket (drawn by the music bars) spans only the music
    // rows.
    Rectangle music_bar = {0};
    Vector2 music_center = {0};
    float music_radius = 0;
    if (music_visible) {
        tkbc_ui_bottom_bar_layout(env, &music_bar, &music_center, &music_radius, 0);
    }

    // First/last script bar centers drive the brackets and merged buttons.
    Vector2 first_script_center = script_center;
    Vector2 last_script_center = script_center;
    float first_radius = script_radius;
    if (script_count > 1) {
        Rectangle layout_bar = {0};
        tkbc_ui_bottom_bar_layout(env, &layout_bar, &first_script_center, &first_radius, music_slots);
        tkbc_ui_bottom_bar_layout(env, &layout_bar, &last_script_center, &script_radius,
                                  music_slots + script_count - 1);
    }

    execution->bar_front.height = execution->bar_base.height;
    execution->bar_front.x = execution->bar_base.x;
    execution->bar_front.y = execution->bar_base.y;
    if (is_focused || !in_list) {
        // The legacy scrub mapping uses the seekable part of the bar, so
        // the teal indicator ends up exactly under the mouse/vertical line.
        env->timeline_base = seek_rect;
        env->timeline_front = execution->bar_front;
    }

    Vector2 mouse_pos = GetMousePosition();
    // Scrubbing (and its hover preview) only arms on the seekable part;
    // the recording buttons at the right end own their clicks.
    bool bar_hovered = CheckCollisionPointRec(mouse_pos, seek_rect);
    bool bar_dragging = execution->bar_interaction;

    Vector2 merged_center = script_center;
    if (linked) {
        merged_center = tkbc_ui_merged_transport_center(last_script_center, music_center);
    }
    Vector2 merged_script_center = tkbc_ui_merged_transport_center(first_script_center, last_script_center);

    Rectangle bracket = {0};
    bool show_bracket = music_visible;
    bool bracket_hovered = false;
    if (show_bracket) {
        // The outer bracket spans both sub-brackets together: its bottom
        // edge is the audio bracket's bottom edge (bottom music bar) and
        // its top edge is the script bracket's top edge (top script bar).
        bracket = tkbc_ui_transport_bracket_rect(music_center, last_script_center, script_radius);
        bracket_hovered = tkbc_ui_transport_bracket_hit(bracket, mouse_pos);
    }

    // Inner script bracket, just left of the script buttons. It spans every
    // script timeline; while effective (and no outer link merges the
    // scripts with the music) one merged script button replaces the
    // per-execution buttons.
    Rectangle script_bracket = tkbc_ui_transport_bracket_rect_columns(first_script_center, last_script_center,
                                                                      first_radius, TKBC_UI_BRACKET_INNER_COLUMN);
    bool script_bracket_hovered = tkbc_ui_transport_bracket_hit(script_bracket, mouse_pos);
    bool script_bracket_linked = tkbc_ui_transport_script_effective(env);

    bool script_button_hovered = false;
    bool merged_hovered = false;
    bool merged_script_hovered = false;
    if (linked) {
        merged_hovered = tkbc_ui_circle_button_hit(merged_center, first_radius, mouse_pos);
    } else if (script_merged) {
        merged_script_hovered = tkbc_ui_circle_button_hit(merged_script_center, first_radius, mouse_pos);
    } else {
        script_button_hovered = tkbc_ui_circle_button_hit(script_center, script_radius, mouse_pos);
    }

    // Remove button on the right side of the bar, mirroring the music rows.
    // It stops just this execution (like the script menu's NO SCRIPT stops
    // all), without removing the script from memory or the script list.
    UUID script_unload_id = execution->script_id;
    Vector2 delete_center = tkbc_ui_bottom_bar_right_button_center(execution->bar_base, script_radius);
    bool x_button_hovered =
        !tkbc_uuid_is_nil(script_unload_id) && tkbc_ui_circle_button_hit(delete_center, script_radius, mouse_pos);

    if (IsMouseButtonUp(MOUSE_BUTTON_LEFT)) {
        execution->bar_interaction = false;
        env->timeline_interaction = false;
        bar_dragging = false;
    }

    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && first_timeline && bracket_hovered && show_bracket) {
        tkbc_ui_transport_toggle_all(env);
        env->timeline_interaction = false;
    } else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && first_timeline && script_bracket_hovered) {
        tkbc_ui_transport_toggle_script(env);
        env->timeline_interaction = false;
    } else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && first_timeline && linked && merged_hovered) {
        tkbc_ui_transport_toggle_combined(env, music_visible, true);
        env->timeline_interaction = false;
    } else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && first_timeline && script_merged && merged_script_hovered) {
        // The merged script button toggles every execution together.
        env->script_toggle_pending = true;
        env->timeline_interaction = false;
    } else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !linked && !script_merged && script_button_hovered) {
        if (in_list) {
            execution->pending_toggle = true;
            tkbc_focus_script_execution(env, execution->script_id);
            execution = tkbc_find_script_execution(env, script_unload_id);
        } else {
            env->script_toggle_pending = true;
        }
        env->timeline_interaction = false;
    } else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && x_button_hovered) {
        // Stop just this execution: offline it is removed locally, online
        // the removal is queued for the server, which broadcasts it by
        // SCRIPT_META_DATA (executing=false) to every client. The script
        // itself stays in memory and in the script list, and the other
        // executions keep running.
        if (!offline_mode) {
            tkbc_queue_script_execution_remove(env, script_unload_id);
        }
        tkbc_remove_script_execution(env, script_unload_id);
        env->script_menu_mouse_interaction_box = -1;
        env->timeline_interaction = false;
        env->new_script_selected = true;
        return true;
    } else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && bar_hovered) {
        // Arm scrubbing only on the initial press inside the bar. With
        // IsMouseButtonDown a drag that started elsewhere (e.g. in the
        // scene) would start scrubbing as soon as it passes over the bar,
        // even though the user never clicked the timeline. Once armed, the
        // interaction stays set until release (see above), so dragging
        // outside the bar keeps scrubbing as before. Only one bar scrubs
        // at a time.
        // @Speed This should not be handled like this.
        // Scrubbing is armed even while a kite input handler is active; the
        // kite input dispatch is gated during the interaction (see
        // tkbc_sync_timeline_input_handlers), so the mouse cannot fly the
        // kite while scrubbing, and the handler flag itself is not switched.
        for (size_t i = 0; i < env->script_executions.count; ++i) {
            env->script_executions.elements[i].bar_interaction = false;
        }
        if (in_list) {
            execution->bar_interaction = true;
            bar_dragging = true;
            tkbc_focus_script_execution(env, execution->script_id);
            // Focusing may have reallocated the execution list while
            // capturing the previous legacy view: re-resolve this bar.
            Script_Execution *refound = tkbc_find_script_execution(env, script_unload_id);
            if (refound && refound != execution) {
                execution = refound;
                execution->bar_interaction = true;
                bar_dragging = true;
            }
        }
        env->timeline_interaction = true;
    }

    size_t segments = frames_index + 1;
    if (is_focused || !in_list) {
        env->timeline_segments = segments;
    }

    assert(frames_index_count != 0);
    assert(segments <= frames_index_count);

    float segment_width = seek_rect.width / (float) frames_index_count;
    float segments_width = segment_width * (float) segments;

    // The inner box reflects the script position (segment-quantized).
    // Deriving it from the mouse on hover filled it completely as soon as
    // the mouse passed the right edge (e.g. over the delete button), even
    // without a click on the timeline. Only a finished timeline fills the
    // whole bar; clamp so float rounding can never draw past the base.
    // While this bar is actually being dragged, the front follows the
    // mouse exactly instead: the scrub target is sent/applied over the
    // network or through the legacy views with a frame of latency, and
    // the segment quantization alone would leave the teal end visibly
    // behind the vertical scrub line at the mouse. On release it snaps
    // back to the end of the frame under the mouse (at most one segment).
    if (bar_dragging && seek_rect.width > 0) {
        float drag_progress = tkbc_clamp((mouse_pos.x - seek_rect.x) / seek_rect.width, 0.0f, 1.0f);
        execution->bar_front.width = drag_progress * seek_rect.width;
        segments_width = execution->bar_front.width;
    } else if (segments >= frames_index_count) {
        execution->bar_front.width = seek_rect.width;
    } else if (segments > 0) {
        execution->bar_front.width = fminf(segments_width, seek_rect.width);
    } else {
        execution->bar_front.width = 0;
    }
    if (is_focused || !in_list) {
        env->timeline_front = execution->bar_front;
        env->timeline_segment_width = segment_width;
        env->timeline_segments_width = segments_width;
    }

    bool script_playing = !execution->finished;
    // Always draw when timeline exists (don't hide status/progress).
    DrawRectangleRec(execution->bar_base, TKBC_UI_GRAY);
    if (env->rendering) {
        DrawRectangleRec(execution->bar_front, TKBC_UI_RED);
    } else {
        DrawRectangleRec(execution->bar_front, TKBC_UI_TEAL);
    }

    // Script timestamps like on the music bars: the elapsed time at the
    // beginning and the total duration at the end of the bar. Both are summed
    // from the frame durations, offline and online alike.
    int time_font_size = (int) fmaxf(10.0f, floorf(execution->bar_base.height * 0.62f));
    const float time_spacing = 1.0f;
    float script_elapsed = 0.0f;
    float script_duration = 0.0f;
    bool has_script_times =
        tkbc_ui_script_time_at(env, execution, frames_index, frames_index_count, &script_elapsed, &script_duration);
    if (has_script_times) {
        char current_time_text[32] = {0};
        char total_time_text[32] = {0};
        tkbc_ui_format_time(script_elapsed, current_time_text, sizeof(current_time_text));
        // While this script is being recorded into, the right-hand time
        // shows the already captured recording length instead of the
        // script duration its (still unchanged) timeline reports.
        if (env->kite_recorder.active && tkbc_uuid_equals(env->kite_recorder.script_id, script_unload_id)) {
            tkbc_ui_format_time((float) env->kite_recorder.recorded_seconds, total_time_text, sizeof(total_time_text));
        } else {
            tkbc_ui_format_time(script_duration, total_time_text, sizeof(total_time_text));
        }

        float time_padding = fmaxf(4.0f, execution->bar_base.height * 0.18f);
        Vector2 current_size = MeasureTextEx(env->font, current_time_text, (float) time_font_size, time_spacing);
        Vector2 total_size = MeasureTextEx(env->font, total_time_text, (float) time_font_size, time_spacing);
        Vector2 current_position = {
            .x = execution->bar_base.x + time_padding,
            .y = execution->bar_base.y + (execution->bar_base.height - current_size.y) * 0.5f,
        };
        Vector2 total_position = {
            .x = seek_rect.x + seek_rect.width - time_padding - total_size.x,
            .y = execution->bar_base.y + (execution->bar_base.height - total_size.y) * 0.5f,
        };

        tkbc_ui_draw_time(env, current_time_text, current_position, time_font_size, time_spacing);
        tkbc_ui_draw_time(env, total_time_text, total_position, time_font_size, time_spacing);
    }

    Script *timeline_script = tkbc_find_script_by_id(env, script_unload_id);
    if (!timeline_script && tkbc_uuid_is_nil(env->server_script_id)) {
        timeline_script = env->script;
    }
    const char *script_name = tkbc_script_name(timeline_script);
    if (script_name[0] != '\0') {
        Vector2 script_name_size = MeasureTextEx(env->font, script_name, (float) time_font_size, time_spacing);
        Vector2 script_name_position = {
            .x = seek_rect.x + (seek_rect.width - script_name_size.x) * 0.5f,
            .y = execution->bar_base.y + (execution->bar_base.height - script_name_size.y) * 0.5f,
        };
        tkbc_ui_draw_time(env, script_name, script_name_position, time_font_size, time_spacing);
    }

    if (first_timeline) {
        if (show_bracket) {
            tkbc_ui_draw_transport_bracket(bracket, linked, bracket_hovered);
        }
        tkbc_ui_draw_transport_bracket(script_bracket, script_bracket_linked, script_bracket_hovered);
    }

    if (linked) {
        if (first_timeline) {
            // Merged button (drawn once; timeline draws it so it's above the music
            // rows visually too). It reflects whether any linked stream is running.
            tkbc_ui_draw_transport_button(merged_center, first_radius,
                                          tkbc_any_script_execution_playing(env) || tkbc_ui_any_music_playing(env),
                                          merged_hovered);
        }
    } else if (script_merged) {
        if (first_timeline) {
            tkbc_ui_draw_transport_button(merged_script_center, first_radius, tkbc_any_script_execution_playing(env),
                                          merged_script_hovered);
        }
    } else {
        tkbc_ui_draw_transport_button(script_center, script_radius, script_playing, script_button_hovered);
    }

    // While hovering or dragging, preview the script time at the mouse like
    // the music seek bars preview their seek position. The mouse fraction is
    // mapped onto the timeline index first, because blocks of different
    // durations make the fraction alone meaningless as a time. The tooltip
    // itself is only drawn at the end of this function, after the X button,
    // so the button cannot paint over it; its text is kept here because
    // seek_time_text is scoped to the hover block.
    char seek_tooltip_text[32] = {0};
    Vector2 seek_tooltip_size = {0};
    bool has_seek_tooltip = false;
    if (has_script_times && seek_rect.width > 0 && (bar_hovered || bar_dragging)) {
        float seek_progress = tkbc_clamp((mouse_pos.x - seek_rect.x) / seek_rect.width, 0.0f, 1.0f);
        size_t hover_index =
            seek_progress >= 1.0f ? frames_index_count : (size_t) (seek_progress * (float) frames_index_count);

        float hover_elapsed = 0.0f;
        float hover_duration = 0.0f;
        if (tkbc_ui_script_time_at(env, execution, hover_index, frames_index_count, &hover_elapsed, &hover_duration)) {
            char seek_time_text[32] = {0};
            tkbc_ui_format_time(hover_elapsed, seek_time_text, sizeof(seek_time_text));

            float seek_x = seek_rect.x + seek_progress * seek_rect.width;
            DrawLineEx((Vector2){seek_x, execution->bar_base.y},
                       (Vector2){seek_x, execution->bar_base.y + execution->bar_base.height}, 1.0f,
                       TKBC_UI_WHITE_ALPHA);

            seek_tooltip_size = MeasureTextEx(env->font, seek_time_text, (float) time_font_size, time_spacing);
            snprintf(seek_tooltip_text, sizeof(seek_tooltip_text), "%s", seek_time_text);
            has_seek_tooltip = true;
        }
    }

    // X button on the right side of the bar, mirroring the padding of
    // the transport button on the left. It shares the bottom-bar visibility
    // and keeps the bars visible while hovered.
    if (!tkbc_uuid_is_nil(script_unload_id)) {
        tkbc_draw_circle_with_x(delete_center, script_radius,
                                x_button_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA);
    }

    // Kite recording controls at the right end of the bar, mirroring the
    // microphone recording buttons on the music timelines: start (red
    // dot), pause/resume and stop (finish + splice into this script).
    // Every script timeline carries them; only one session runs at a time,
    // so while another script records, this one's start stays disabled.
    {
        float btn_w = rec_area.width / 3.0f;
        float btn_r = fminf(btn_w * 0.30f, execution->bar_base.height * 0.34f);
        Vector2 start_center = {rec_area.x + btn_w * 0.5f, execution->bar_base.y + execution->bar_base.height / 2.0f};
        Vector2 pause_center = {rec_area.x + btn_w * 1.5f, execution->bar_base.y + execution->bar_base.height / 2.0f};
        Vector2 stop_center = {rec_area.x + btn_w * 2.5f, execution->bar_base.y + execution->bar_base.height / 2.0f};

        Kite_Rec_Session *rec_session = &env->kite_recorder;
        bool rec_mine = rec_session->active && tkbc_uuid_equals(rec_session->script_id, script_unload_id);
        bool can_start = !rec_session->active;
        bool can_pause = rec_mine;
        bool can_stop = rec_mine;

        bool start_hovered = tkbc_ui_circle_button_hit(start_center, btn_r, mouse_pos);
        bool pause_hovered = tkbc_ui_circle_button_hit(pause_center, btn_r, mouse_pos);
        bool stop_hovered = tkbc_ui_circle_button_hit(stop_center, btn_r, mouse_pos);

        DrawCircleV(start_center, btn_r,
                    !can_start && !rec_mine ? TKBC_UI_GRAY_ALPHA
                                            : (start_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA));
        DrawCircleV(start_center, btn_r * 0.45f, can_start || rec_mine ? TKBC_UI_RED : TKBC_UI_GRAY);

        Color pause_color =
            !can_pause ? TKBC_UI_GRAY_ALPHA : (pause_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA);
        if (rec_mine && rec_session->state == KITE_REC_PAUSED) {
            tkbc_draw_circle_with_play(pause_center, btn_r, pause_color);
        } else {
            tkbc_draw_circle_with_pause(pause_center, btn_r, pause_color);
        }

        DrawCircleV(stop_center, btn_r,
                    !can_stop ? TKBC_UI_GRAY_ALPHA : (stop_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA));
        float stop_side = btn_r * 0.8f;
        DrawRectangleRec(
            (Rectangle){stop_center.x - stop_side / 2.0f, stop_center.y - stop_side / 2.0f, stop_side, stop_side},
            TKBC_UI_BLACK);

        if (!has_seek_tooltip) {
            const char *rec_tooltip = NULL;
            if (start_hovered) {
                rec_tooltip = can_start ? "start recording" : "recording not available";
            } else if (pause_hovered) {
                rec_tooltip = !rec_mine                               ? "recording not available"
                              : rec_session->state == KITE_REC_PAUSED ? "resume recording"
                                                                      : "pause recording";
            } else if (stop_hovered) {
                rec_tooltip = can_stop ? "finish recording" : "recording not available";
            }
            if (rec_tooltip != NULL) {
                seek_tooltip_size = MeasureTextEx(env->font, rec_tooltip, 18, 2);
                snprintf(seek_tooltip_text, sizeof(seek_tooltip_text), "%s", rec_tooltip);
                has_seek_tooltip = true;
            }
        }

        if (can_start && start_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            tkbc_kite_start_recording(env, script_unload_id);
        }
        if (can_pause && pause_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            tkbc_kite_toggle_recording_pause(env, script_unload_id);
        }
        if (can_stop && stop_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            // Stopping reloads the script (splice + scrub), which may
            // reallocate the execution list: return without touching
            // this execution again, like the microphone stop does.
            tkbc_kite_stop_recording(env, script_unload_id);
            return false;
        }
    }

    // Drawn last, after every timeline element above, so the tooltip is
    // always in the foreground.
    if (has_seek_tooltip) {
        float tooltip_padding = 6.0f;
        tkbc_draw_tool_tip(env, env->font, mouse_pos, seek_tooltip_size.x + tooltip_padding, seek_tooltip_size.y,
                           seek_tooltip_text, time_font_size, time_spacing, tooltip_padding / 2);
    }
    return false;
}

/**
 * @brief Draws one seek bar per loaded sound file below the script timeline
 * and arms mouse dragging for the bar under the cursor.
 *
 * When the outer bracket links script and audio, the timeline draws the
 * single merged transport button. When only the inner audio bracket links
 * the music rows, one merged audio button (drawn after the rows, midway
 * between the topmost and bottommost row) replaces the per-track buttons.
 * The per-track delete buttons stay available so any individual sound file
 * can still be removed.
 */
void tkbc_ui_music_bar(Env *env) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("music bar");
    if (env->music_tracks.count == 0) {
        tkbc_profiler_end(prof);
        return;
    }
    if (tkbc_ui_bottom_bars_suppressed(env) || !tkbc_ui_bottom_bars_visible(env)) {
        for (size_t i = 0; i < env->music_tracks.count; ++i) {
            env->music_tracks.elements[i].bar_interaction = false;
            env->music_tracks.elements[i].volume_interaction = false;
        }
        tkbc_profiler_end(prof);
        return;
    }

    bool script_visible = tkbc_ui_script_timeline_visible(env);
    bool linked = env->transport_linked && script_visible && tkbc_ui_visible_music_count(env) > 0;
    bool audio_linked = !linked && env->transport_audio_linked && tkbc_ui_visible_music_count(env) > 0;

    Vector2 mouse_pos = GetMousePosition();
    size_t slot = 0;
    Vector2 bottom_music_center = {0};
    Vector2 top_music_center = {0};
    float music_radius = 0;

    // The hover tooltip (mic recording buttons, seek preview, volume) is
    // only drawn at the very end of this function, after every row, its
    // transport/X buttons and the merged audio button, so none of them can
    // paint over it -- the rows above the hovered one are drawn after it in
    // the loop. Its text is copied here because the seek/volume text
    // buffers are scoped to their blocks below. If more than one tooltip
    // triggers in a frame (e.g. a seek drag passing another row), the last
    // one wins, like the later draw calls did before.
    char tooltip_text[32] = {0};
    Vector2 tooltip_size = {0};
    int tooltip_font_size = 0;
    float tooltip_spacing = 0.0f;
    float tooltip_padding = 0.0f;
    bool has_tooltip = false;

    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        Music_Track *track = &env->music_tracks.elements[i];
        // Hidden tracks (via NO AUDIO, this bar's X button, or a synced
        // remote state) keep playing and syncing in the background, they
        // just get no timeline row here. Mic placeholders have no stream
        // yet but still get their recording timeline row.
        bool is_mic_track = track->is_mic_recording_track;
        if ((!IsMusicValid(track->music) && !is_mic_track) || !track->timeline_visible) {
            track->bar_interaction = false;
            track->volume_interaction = false;
            continue;
        }

        Rectangle bar = {0};
        Vector2 center = {0};
        float radius = 0;
        tkbc_ui_bottom_bar_layout(env, &bar, &center, &radius, slot);
        if (slot == 0) {
            bottom_music_center = center;
        }
        top_music_center = center;
        music_radius = radius;
        slot += 1;

        Rectangle seek_rect = tkbc_ui_music_seek_rect(bar);
        Rectangle volume_rect = tkbc_ui_music_volume_slider_rect(bar);
        Rectangle volume_hit_rect = tkbc_ui_music_volume_hit_rect(bar);
        track->bar_base = seek_rect;
        track->volume_bar = volume_rect;
        Vector2 delete_center = tkbc_ui_bottom_bar_right_button_center(bar, radius);

        // A placeholder has no stream: its "played" time is the already
        // captured recording time and there is no total length yet.
        float length = is_mic_track ? 0.0f : GetMusicTimeLength(track->music);
        float played = is_mic_track ? (float) track->mic_recorded_seconds : GetMusicTimePlayed(track->music);
        float progress = length > 0 ? tkbc_clamp(played / length, 0, 1) : 0;

        track->bar_front.x = seek_rect.x;
        track->bar_front.y = seek_rect.y;
        track->bar_front.height = seek_rect.height;
        track->bar_front.width = progress * seek_rect.width;

        bool bar_hovered = CheckCollisionPointRec(mouse_pos, seek_rect);
        bool volume_hovered = !is_mic_track && CheckCollisionPointRec(mouse_pos, volume_hit_rect);
        bool x_button_hovered = tkbc_ui_circle_button_hit(delete_center, radius, mouse_pos);
        bool music_button_hovered = !linked && !audio_linked && tkbc_ui_circle_button_hit(center, radius, mouse_pos);

        // Volume: apply locally while dragging and announce the final value to
        // the server on release. This keeps the live playback smooth and still
        // syncs every other client in online mode.
        if (!is_mic_track && ((IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && volume_hovered) ||
                              (track->volume_interaction && IsMouseButtonDown(MOUSE_BUTTON_LEFT)))) {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                for (size_t j = 0; j < env->music_tracks.count; ++j) {
                    env->music_tracks.elements[j].volume_interaction = (j == i);
                    env->music_tracks.elements[j].bar_interaction = false;
                }
            }
            float volume = tkbc_ui_music_volume_from_mouse(volume_rect);
            tkbc_music_set_volume(track, volume, false);
            track->last_local_action_time = tkbc_get_time();
        }
        if (!is_mic_track && track->volume_interaction && IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
            float volume = tkbc_ui_music_volume_from_mouse(volume_rect);
            tkbc_music_set_volume(track, volume, true);
            track->volume_interaction = false;
            track->last_local_action_time = tkbc_get_time();
        }

        // NOTE: The interaction flag is not cleared on IsMouseButtonUp() here.
        // tkbc_input_music_handler() runs after drawing and needs to see the
        // flag on the release frame to commit the final seek position.
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && x_button_hovered) {
            // Remove only this timeline bar: hide it (announced to the server
            // like NO AUDIO, so other clients hide it too), but keep the track
            // loaded and listed in the audio menu, where CONFIRM can bring
            // its timeline back. Deleting the track itself stays with the
            // audio menu's X/DELETE. Hiding mutates no array, so the
            // remaining rows can simply continue.
            tkbc_music_set_timeline_visible(track, false, true);
            continue;
        }
        if (!is_mic_track && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && music_button_hovered) {
            tkbc_ui_transport_toggle_music(env, track);
        } else if (!is_mic_track && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && bar_hovered &&
                   !track->volume_interaction) {
            // Arm seeking only on the initial press inside the bar, like the
            // script timeline: with IsMouseButtonDown a drag that started
            // elsewhere would start seeking as soon as it passes over the
            // bar, even though the user never clicked the audio timeline.
            // Once armed, bar_interaction stays set until release (see
            // NOTE above; tkbc_input_music_handler commits on release),
            // so dragging outside the bar keeps seeking as before. Only
            // one seek bar can be dragged at a time.
            for (size_t j = 0; j < env->music_tracks.count; ++j) {
                env->music_tracks.elements[j].bar_interaction = (j == i);
                env->music_tracks.elements[j].volume_interaction = false;
            }
        }

        bool music_playing = !is_mic_track && IsMusicStreamPlaying(track->music);

        DrawRectangleRec(bar, TKBC_UI_GRAY);
        DrawRectangleRec(track->bar_front, DARKPURPLE);

        // Mic placeholder controls in place of the volume slider: start
        // (red dot), pause/resume and stop. The normal transport play
        // button on the left stays disabled (gray) until stopping the
        // recording finalizes this track into a regular playable one.
        // Stopping replaces the track in the array, so the loop must break
        // right after it without touching the track again.
        if (is_mic_track) {
            Rectangle rec_area = {seek_rect.x + seek_rect.width, bar.y, bar.width - seek_rect.width, bar.height};
            float btn_w = rec_area.width / 3.0f;
            float btn_r = fminf(btn_w * 0.30f, bar.height * 0.34f);
            Vector2 start_center = {rec_area.x + btn_w * 0.5f, bar.y + bar.height / 2.0f};
            Vector2 pause_center = {rec_area.x + btn_w * 1.5f, bar.y + bar.height / 2.0f};
            Vector2 stop_center = {rec_area.x + btn_w * 2.5f, bar.y + bar.height / 2.0f};

            Mic_Rec_State rec_state = track->mic_rec_state;
            bool busy_other =
                env->mic_recorder.process != NULL && !tkbc_uuid_equals(env->mic_recorder.track_id, track->id);
            bool can_start = rec_state == MIC_REC_READY && !busy_other;
            bool can_pause = rec_state == MIC_REC_RECORDING || rec_state == MIC_REC_PAUSED;
            bool can_stop = can_pause;

            bool start_hovered = tkbc_ui_circle_button_hit(start_center, btn_r, mouse_pos);
            bool pause_hovered = tkbc_ui_circle_button_hit(pause_center, btn_r, mouse_pos);
            bool stop_hovered = tkbc_ui_circle_button_hit(stop_center, btn_r, mouse_pos);

            DrawCircleV(start_center, btn_r,
                        !can_start ? TKBC_UI_GRAY_ALPHA
                                   : (start_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA));
            DrawCircleV(start_center, btn_r * 0.45f, can_start ? TKBC_UI_RED : TKBC_UI_GRAY);

            Color pause_color =
                !can_pause ? TKBC_UI_GRAY_ALPHA : (pause_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA);
            if (rec_state == MIC_REC_PAUSED) {
                tkbc_draw_circle_with_play(pause_center, btn_r, pause_color);
            } else {
                tkbc_draw_circle_with_pause(pause_center, btn_r, pause_color);
            }

            DrawCircleV(stop_center, btn_r,
                        !can_stop ? TKBC_UI_GRAY_ALPHA
                                  : (stop_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA));
            float stop_side = btn_r * 0.8f;
            DrawRectangleRec(
                (Rectangle){stop_center.x - stop_side / 2.0f, stop_center.y - stop_side / 2.0f, stop_side, stop_side},
                TKBC_UI_BLACK);

            const char *rec_tooltip = NULL;
            if (start_hovered) {
                rec_tooltip = can_start ? "start recording" : "recording not available";
            } else if (pause_hovered) {
                rec_tooltip = rec_state == MIC_REC_PAUSED      ? "resume recording"
                              : rec_state == MIC_REC_RECORDING ? "pause recording"
                                                               : "recording not available";
            } else if (stop_hovered) {
                rec_tooltip = can_stop ? "stop recording" : "recording not available";
            }
            if (rec_tooltip != NULL) {
                // Deferred to the end of the function, like the other
                // tooltips (see has_tooltip above).
                tooltip_size = MeasureTextEx(env->font, rec_tooltip, 18, 2);
                snprintf(tooltip_text, sizeof(tooltip_text), "%s", rec_tooltip);
                tooltip_font_size = 18;
                tooltip_spacing = 2;
                tooltip_padding = 3.0f;
                has_tooltip = true;
            }

            if (can_start && start_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                tkbc_mic_start_recording(env, track);
            }
            if (can_pause && pause_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                tkbc_mic_toggle_pause(env, track);
            }
            if (can_stop && stop_hovered && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                tkbc_mic_stop_recording(env, track);
                break;
            }
        }

        // Current position at the beginning and total duration at the end of
        // the seek area. The file name is centered in the seek area.
        char current_time_text[32] = {0};
        char total_time_text[32] = {0};
        tkbc_ui_format_time(played, current_time_text, sizeof(current_time_text));
        tkbc_ui_format_time(length, total_time_text, sizeof(total_time_text));
        if (is_mic_track) {
            // No total yet: show the last recording status, or the
            // placeholder for one while everything is fine.
            snprintf(total_time_text, sizeof(total_time_text), "%.*s", (int) sizeof(total_time_text) - 1,
                     track->mic_status[0] != '\0' ? track->mic_status : "--:--");
        }

        int time_font_size = (int) fmaxf(10.0f, floorf(bar.height * 0.62f));
        const float time_spacing = 1.0f;
        float time_padding = fmaxf(4.0f, bar.height * 0.18f);

        Vector2 current_size = MeasureTextEx(env->font, current_time_text, (float) time_font_size, time_spacing);
        Vector2 total_size = MeasureTextEx(env->font, total_time_text, (float) time_font_size, time_spacing);
        Vector2 current_position = {
            .x = seek_rect.x + time_padding,
            .y = bar.y + (bar.height - current_size.y) * 0.5f,
        };
        Vector2 total_position = {
            .x = seek_rect.x + seek_rect.width - time_padding - total_size.x,
            .y = bar.y + (bar.height - total_size.y) * 0.5f,
        };

        const char *file_name = track->file_name ? track->file_name : "music";
        Vector2 file_name_size = MeasureTextEx(env->font, file_name, (float) time_font_size, time_spacing);
        Vector2 file_name_position = {
            .x = seek_rect.x + (seek_rect.width - file_name_size.x) * 0.5f,
            .y = bar.y + (bar.height - file_name_size.y) * 0.5f,
        };

        tkbc_ui_draw_time(env, current_time_text, current_position, time_font_size, time_spacing);
        tkbc_ui_draw_time(env, total_time_text, total_position, time_font_size, time_spacing);
        tkbc_ui_draw_time(env, file_name, file_name_position, time_font_size, time_spacing);

        if (is_mic_track) {
            // Input level meter along the bottom of the seek area, so a
            // silent/wrong microphone is visible while recording.
            float meter_h = fmaxf(2.0f, bar.height * 0.10f);
            Rectangle meter = {seek_rect.x + time_padding, bar.y + bar.height - meter_h - 2.0f,
                               fmaxf(seek_rect.width - 2 * time_padding, 0.0f), meter_h};
            DrawRectangleRec(meter, TKBC_UI_GRAY_ALPHA);
            Rectangle meter_fill = meter;
            meter_fill.width *= tkbc_clamp(track->mic_level, 0.0f, 1.0f);
            DrawRectangleRec(meter_fill, track->mic_rec_state == MIC_REC_RECORDING ? TKBC_UI_RED : TKBC_UI_TEAL);
        } else {
            tkbc_ui_draw_music_volume(track, bar);
        }

        // While hovering or dragging, preview the position the mouse would
        // seek to.
        if (length > 0 && (bar_hovered || track->bar_interaction)) {
            float seek_progress = tkbc_clamp((mouse_pos.x - seek_rect.x) / seek_rect.width, 0, 1);
            float seek_time = seek_progress * length;

            char seek_time_text[32] = {0};
            tkbc_ui_format_time(seek_time, seek_time_text, sizeof(seek_time_text));

            float seek_x = seek_rect.x + seek_progress * seek_rect.width;
            DrawLineEx((Vector2){seek_x, bar.y}, (Vector2){seek_x, bar.y + bar.height}, 1.0f, TKBC_UI_WHITE_ALPHA);

            tooltip_size = MeasureTextEx(env->font, seek_time_text, (float) time_font_size, time_spacing);
            float seek_tooltip_padding = 6.0f;
            snprintf(tooltip_text, sizeof(tooltip_text), "%s", seek_time_text);
            tooltip_font_size = time_font_size;
            tooltip_spacing = time_spacing;
            tooltip_padding = seek_tooltip_padding / 2;
            has_tooltip = true;
        }

        if (volume_hovered || track->volume_interaction) {
            char volume_text[32] = {0};
            snprintf(volume_text, sizeof(volume_text), "Volume %d%%", (int) lroundf(track->volume * 100.0f));
            tooltip_size = MeasureTextEx(env->font, volume_text, 18, 2);
            float volume_tooltip_padding = 6.0f;
            snprintf(tooltip_text, sizeof(tooltip_text), "%s", volume_text);
            tooltip_font_size = 18;
            tooltip_spacing = 2;
            tooltip_padding = volume_tooltip_padding / 2;
            has_tooltip = true;
        }

        // The merged transport buttons are drawn by the timeline (all
        // timelines) and after the rows (all audio rows) when linked.
        if (!linked && !audio_linked) {
            if (is_mic_track) {
                // Nothing to play yet: the normal play button is shown
                // disabled until the recording is stopped/finalized.
                tkbc_draw_circle_with_play(center, radius, TKBC_UI_GRAY_ALPHA);
            } else {
                tkbc_ui_draw_transport_button(center, radius, music_playing, music_button_hovered);
            }
        }

        // X button on the right side of the bar, mirroring the padding of
        // the transport button on the left. It shares the bottom-bar
        // visibility and keeps the bars visible while hovered.
        tkbc_draw_circle_with_x(delete_center, radius,
                                x_button_hovered ? TKBC_UI_DARKPURPLE_ALPHA : TKBC_UI_TEAL_ALPHA);
    }

    // Inner audio bracket spanning only the music rows, plus the merged
    // audio button when it (or the outer bracket, which then draws the joint
    // button in the timeline instead) links all tracks. Snapshot the
    // effective state before handling clicks, like the timeline does, so the
    // buttons drawn above and below do not disagree on the click frame.
    if (slot > 0) {
        // Linked when the joint button or the merged audio button is the one
        // in effect above; without a script timeline the outer bracket links
        // nothing, so only the audio bracket itself merges the tracks then.
        bool audio_bracket_linked = linked || audio_linked;
        Rectangle audio_bracket = tkbc_ui_transport_bracket_rect_columns(top_music_center, bottom_music_center,
                                                                         music_radius, TKBC_UI_BRACKET_INNER_COLUMN);
        bool audio_bracket_hovered = tkbc_ui_transport_bracket_hit(audio_bracket, mouse_pos);
        Vector2 merged_audio_center = tkbc_ui_merged_transport_center(top_music_center, bottom_music_center);
        bool audio_button_hovered =
            audio_linked && tkbc_ui_circle_button_hit(merged_audio_center, music_radius, mouse_pos);

        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && audio_bracket_hovered) {
            tkbc_ui_transport_toggle_audio(env);
        } else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && audio_button_hovered) {
            tkbc_ui_transport_toggle_all_music(env);
        }

        tkbc_ui_draw_transport_bracket(audio_bracket, audio_bracket_linked, audio_bracket_hovered);
        if (audio_linked) {
            tkbc_ui_draw_transport_button(merged_audio_center, music_radius, tkbc_ui_any_music_playing(env),
                                          audio_button_hovered);
        }
    }

    // Drawn last, after every row, button and bracket above, so the
    // tooltip is always in the foreground. Every deferred tooltip above
    // measured its text with a padding of twice its tooltip_padding, so
    // the box width is tooltip_size.x + 2 * tooltip_padding in all cases.
    if (has_tooltip) {
        tkbc_draw_tool_tip(env, env->font, mouse_pos, tooltip_size.x + 2 * tooltip_padding, tooltip_size.y,
                           tooltip_text, tooltip_font_size, tooltip_spacing, tooltip_padding);
    }
    tkbc_profiler_end(prof);
}

/**
 * @brief The function sets the dest_key and it's corresponding string when
 * the given key is not equal to KEY_DELETE. For that case the keybind is
 * deleted.
 *
 * @param dest_key The key to sets is value to key_value.
 * @param dest_str The key str that holds the string representation of the
 * key.
 * @param key_value The value that the dest_key should be set to.
 */
void tkbc_set_key_or_delete(int *dest_key, const char **dest_str, int key_value) {
    if (key_value == KEY_DELETE) {
        *dest_key = KEY_NULL;
    } else {
        *dest_key = key_value;
    }
    *dest_str = tkbc_key_to_str(*dest_key);
}

/**
 * @brief The function sets the new keybinding corresponding to the given
 * rectangle. The handling of the drawing of the text and the box color is
 * also dynamically changed.
 *
 * @param env The global state of the application.
 * @param rectangle The rectangle of the key box that should be handled.
 * @param iteration The number of the key box within a keymap.
 * @param cur_major_box The base rectangle number of a single keymap.
 */
void tkbc_draw_key_box(Env *env, Rectangle rectangle, Key_Box iteration, size_t cur_major_box) {
    DrawRectangleRounded(rectangle, 1, 10, TKBC_UI_GRAY_ALPHA);

    if (CheckCollisionPointRec(GetMousePosition(), rectangle)) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            env->keymaps_mouse_interaction = true;
            env->keymaps_mouse_interaction_box = cur_major_box;
            env->keymaps_interaction_rec_number = iteration;
        }

        if (!env->keymaps_mouse_interaction) {
            DrawRectangleRounded(rectangle, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
        }
    }

    if (env->keymaps_mouse_interaction && cur_major_box == env->keymaps_mouse_interaction_box &&
        env->keymaps_interaction_rec_number == iteration) {
        DrawRectangleRounded(rectangle, 1, 10, TKBC_UI_PURPLE_ALPHA);
    }

    if (!env->keymaps_mouse_interaction) {
        goto key_change_skip;
    }

    int key = GetKeyPressed();
    if (key == 0) {
        goto key_change_skip;
    }
    // NOTE: This KEY_ESCAPE disables the ability to set KEY_ESCAPE for any
    // keymap.
    if (key != KEY_ESCAPE) {
        Key_Map *km = &env->keymaps.elements[env->keymaps_mouse_interaction_box];
        switch (env->keymaps_interaction_rec_number) {
        case BOX_KEY: tkbc_set_key_or_delete(&km->key, &km->key_str, key); break;
        case BOX_MOD_KEY: tkbc_set_key_or_delete(&km->mod_key, &km->mod_key_str, key); break;
        case BOX_SELECTION_KEY: tkbc_set_key_or_delete(&km->selection_key, &km->selection_key_str, key); break;
        default: assert(0 && "UNREACHABLE tkbc_draw_key_box()");
        }

        if (km->hash == KMH_QUIT_PROGRAM) {
            SetExitKey(tkbc_hash_to_key(env->keymaps, KMH_QUIT_PROGRAM));
        }

        env->keymaps_mouse_interaction = false;
        env->keymaps_interaction_rec_number = -1;
    }

key_change_skip:
    {
    }
    Vector2 text_size = {0};
    int font_size = 18;

    const char *str = "null";
    switch (iteration) {
    case BOX_KEY: str = env->keymaps.elements[cur_major_box].key_str; break;
    case BOX_MOD_KEY: str = env->keymaps.elements[cur_major_box].mod_key_str; break;
    case BOX_SELECTION_KEY: str = env->keymaps.elements[cur_major_box].selection_key_str; break;
    default: assert(0 && "UNREACHABLE tkbc_draw_key_box()");
    }

    if (strcmp(str, tkbc_key_to_str(KEY_NULL)) == 0) {
        str = "---";
    }

    const float spacing = 2;
    text_size = tkbc_reduce_str_to_fit_box(env->font, str, &font_size, spacing, rectangle);
    Vector2 p;
    p.x = rectangle.x + rectangle.width * 0.5 - text_size.x * 0.5;
    p.y = rectangle.y + rectangle.height * 0.5 - text_size.y * 0.5;
    tkbc_BeginScissorMode(rectangle);
    DrawTextEx(env->font, str, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();
}

/**
 * @brief The function displays the keymaps settings below the "Keybinds"
 * heading and handles the interaction with it. That includes loading and
 * saving them to a file as well as setting all the new defined keybinds
 * from the user or even resetting them to the defaults.
 *
 * @param env The global state of the application.
 */
void tkbc_ui_keymaps(Env *env) {
    if (IsKeyPressed(KEY_ESCAPE) && (env->keymaps_mouse_interaction || env->keymaps_search_input.is_active)) {
        if (env->keymaps_mouse_interaction) {
            env->keymaps_mouse_interaction = false;
        } else if (env->keymaps_search_input.is_active) {
            if (env->keymaps_search_input.selection_start != SIZE_MAX) {
                env->keymaps_search_input.selection_start = SIZE_MAX;
                return;
            }
            env->keymaps_search_input.is_active = false;
            env->keymaps_search_input.text.count = 0;
            // This is needed in case the input was not yet used and therefore still NULL.
            if (env->keymaps_search_input.text.elements) {
                env->keymaps_search_input.text.elements[0] = '\0';
            }
            for (size_t i = 0; i < env->keymaps.count; ++i) {
                env->keymaps.elements[i].search_excluded = false;
            }
        }

        return;
    }

    // This will ensure that the settings can always be left regardless to which
    // keybinding is set. For opening and closing.
    if (IsKeyPressed(KEY_ESCAPE) && tkbc_hash_to_key(env->keymaps, KMH_CHANGE_KEY_MAPPINGS) != KEY_ESCAPE) {
        env->keymaps_interaction = false;
        env->color_picker_interaction = false;
    }
    // KEY_ESCAPE
    if (tkbc_check_keymaps_full(env->keymaps, KMH_CHANGE_KEY_MAPPINGS, KEY_MAP_CHECK_KEY_PRESSED)) {
        env->keymaps_interaction = !env->keymaps_interaction;
        env->keymaps_mouse_interaction = false;
        if (env->keymaps_interaction) {
            env->color_picker_interaction = true;
        } else {
            env->color_picker_interaction = false;
        }
    }
    if (!env->keymaps_interaction) {
        return;
    }

    Vector2 mouse = GetMousePosition();
    env->keymaps_base = (Rectangle){0, 0, env->window_width * 0.4, env->window_height};

    // -1 Row for the buttons and -1 for the search bar. The half-row title
    // band above the list needs no extra row here: the search bar already
    // sits half a row below the list, so the rows between the title band
    // and the search bar keep their previous count and position, and the
    // search bar and buttons below keep theirs as well.
    env->screen_items = (env->window_height / env->box_height) - 1 - 1;

    size_t displayed_items_count = 0;
    for (size_t i = 0; i < env->keymaps.count; ++i) {
        if (env->keymaps.elements[i].hide) continue;
        if (env->keymaps.elements[i].search_excluded) continue;
        displayed_items_count += 1;
    }
    // The scrollbar and the scroll offset below work on the amount of items
    // that are actually shown. Otherwise hidden entries would leave empty rows
    // and allow the offset to grow past the last visible entry. Its track
    // starts below the title band, aligned with the rows.
    Rectangle keymaps_list_base = env->keymaps_base;
    keymaps_list_base.y += tkbc_ui_menu_title_height(env);
    keymaps_list_base.height -= tkbc_ui_menu_title_height(env);
    tkbc_scrollbar(&env->keymaps_scrollbar, keymaps_list_base, env->box_height, displayed_items_count,
                   env->screen_items, &env->keymaps_top_interaction_box);

    BeginScissorMode(env->keymaps_base.x, env->keymaps_base.y,
                     env->keymaps_base.width - env->keymaps_scrollbar.base.width, env->keymaps_base.height);
    // DrawRectangleRec(env->keymaps_base, TKBC_UI_GRAY_ALPHA);

    // The display key bind boxes.
    int padding = 10;
    tkbc_ui_draw_menu_title(env, env->keymaps_base, env->keymaps_scrollbar.base.width, padding, "Keybinds");
    env->keymaps_base.height = env->box_height;
    env->keymaps_base.width -= env->keymaps_scrollbar.base.width;
    env->keymaps_base.y += tkbc_ui_menu_title_height(env);

    // `keymaps_top_interaction_box` counts visible entries, so every hidden
    // entry is skipped before it. The loop stops after `screen_items` rows are
    // drawn, which keeps the list from overflowing at the bottom no matter how
    // many hidden entries exist.
    size_t no_hidden_entries_index = 0;
    size_t drawn_items = 0;
    Vector2 text_size;
    for (size_t box = 0; box < env->keymaps.count && drawn_items < env->screen_items; ++box) {
        if (env->keymaps.elements[box].hide || env->keymaps.elements[box].search_excluded) {
            continue;
        }
        if (no_hidden_entries_index < env->keymaps_top_interaction_box) {
            no_hidden_entries_index += 1;
            continue;
        }
        no_hidden_entries_index += 1;
        drawn_items += 1;

        static_assert(KEY_MODE_STORAGE_OPTION_COUNT == 3, "Amount has changed");
        size_t key_box_count = KEY_MODE_STORAGE_OPTION_COUNT;
        Rectangle key_box = {
            .x = env->keymaps_base.x + padding,
            .y = env->keymaps_base.y + env->box_height / 2.0,

            .width = (env->keymaps_base.width - (padding * (key_box_count + 1))) / key_box_count,
            .height = env->box_height / 2.0 - padding,
        };

        if (CheckCollisionPointRec(mouse, env->keymaps_base) && !env->keymaps_mouse_interaction) {
            DrawRectangleRounded(env->keymaps_base, 0.25, 10, TKBC_UI_TEAL_ALPHA);
        }
        if (env->keymaps_mouse_interaction && box == env->keymaps_mouse_interaction_box) {
            DrawRectangleRounded(env->keymaps_base, 0.25, 10, TKBC_UI_TEAL_ALPHA);
        }

        int font_size = 22;
        const char *text = env->keymaps.elements[box].description;

        Vector2 p;
        p.x = env->keymaps_base.x + padding;
        p.y = env->keymaps_base.y + padding;
        Rectangle bounding_box = {
            .x = p.x,
            .y = p.y,
            .width = env->keymaps_base.width - env->keymaps_scrollbar.base.width,
            .height = env->box_height,
        };

        const float spacing = 2;
        text_size = tkbc_reduce_str_to_fit_box(env->font, text, &font_size, spacing, bounding_box);

        tkbc_BeginScissorMode(bounding_box);
        DrawTextEx(env->font, text, p, font_size, spacing, TKBC_UI_BLACK);
        EndScissorMode();

        for (size_t i = 0; i < key_box_count; ++i) {
            // BOX_MOD_KEY
            // BOX_SELECTION_KEY
            // BOX_KEY
            tkbc_draw_key_box(env, key_box, i, box);

            key_box.x += key_box.width + padding;
        }

        env->keymaps_base.y += env->box_height;
    }

    env->keymaps_base.height = env->box_height * 0.5;
    env->keymaps_base.x += padding;
    // No title_height term: the search bar is anchored at the end of the
    // list rows alone, so its half-row offset below the rows absorbs the
    // half-row title band and the bar keeps its previous position.
    env->keymaps_base.y = env->box_height * env->screen_items + env->keymaps_base.height;
    int font_size = env->keymaps_base.height * 0.75;

    bool tooltip_case_insensitive = false;
    {
        env->keymaps_search_input.font_size = font_size;
        env->keymaps_search_input.box = env->keymaps_base;
        env->keymaps_search_input.box.width = env->keymaps_base.width - padding;

        tkbc_reduce_str_to_fit_box(env->font, env->keymaps_search_input.text.elements,
                                   &env->keymaps_search_input.font_size, env->keymaps_search_input.spacing,
                                   env->keymaps_search_input.box);

        DrawRectangleRounded(env->keymaps_search_input.box, 1, 10, TKBC_UI_GRAY_ALPHA);
        env->keymaps_search_input.box.x += padding;
        env->keymaps_search_input.box.width -= 2 * padding;

        float case_insensitive_circle_radius = env->keymaps_search_input.box.height / 2;
        {

            Vector2 case_insensitive_circle = {
                .x = env->keymaps_search_input.box.x + padding + env->keymaps_search_input.box.width -
                     case_insensitive_circle_radius,
                .y = env->keymaps_search_input.box.y + env->keymaps_search_input.box.height / 2,
            };

            tkbc_draw_circle_with_check_box(case_insensitive_circle, case_insensitive_circle_radius,
                                            env->case_insensitive_search, TKBC_UI_GRAY_ALPHA);

            if (CheckCollisionPointCircle(mouse, case_insensitive_circle, case_insensitive_circle_radius)) {
                tkbc_draw_circle_with_check_box(case_insensitive_circle, case_insensitive_circle_radius,
                                                env->case_insensitive_search, TKBC_UI_DARKPURPLE_ALPHA);
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    tkbc_draw_circle_with_check_box(case_insensitive_circle, case_insensitive_circle_radius,
                                                    env->case_insensitive_search, TKBC_UI_PURPLE_ALPHA);
                    env->case_insensitive_search = !env->case_insensitive_search;
                }
                tooltip_case_insensitive = true;
            }
        }

        env->keymaps_search_input.box.width -= 2 * case_insensitive_circle_radius;
        tkbc_handle_text_input(&env->keymaps_search_input, &env->keymaps_search_input_space);
        env->text_input_active |= env->keymaps_search_input.is_active;

        if (env->keymaps_search_input.is_active) {
            if (env->keymaps_search_input.text.count) {
                static size_t last_search_count = 0;
                bool is_equal = env->keymaps_search_input.text.count == last_search_count;
                if (!is_equal) {
                    last_search_count = env->keymaps_search_input.text.count;
                    space_init_capacity(space_get_tspace(), 1024);
                    tkbc_search_in_keymaps(&env->keymaps, env->keymaps_search_input.text.elements,
                                           env->case_insensitive_search, space_get_tspace());
                    space_reset_tspace();
                }
            } else {
                for (size_t i = 0; i < env->keymaps.count; ++i) {
                    env->keymaps.elements[i].search_excluded = false;
                }
            }
        }
    }

    //
    // Display of the load, reset and save buttons.
    const size_t interaction_buttons_count = 3;
    env->keymaps_base.width =
        (env->keymaps_base.width - (padding * (interaction_buttons_count * 1))) / interaction_buttons_count;
    // Add more space to the buttons.
    env->keymaps_base.y += env->box_height;

    if (CheckCollisionPointRec(GetMousePosition(), env->keymaps_base)) {
        DrawRectangleRounded(env->keymaps_base, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(env->keymaps_base, 1, 10, TKBC_UI_TEAL_ALPHA);
    }
    if (!env->keymaps_mouse_interaction) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(GetMousePosition(), env->keymaps_base)) {
            DrawRectangleRounded(env->keymaps_base, 1, 10, TKBC_UI_PURPLE_ALPHA);
            tkbc_load_keymaps_from_file(&env->keymaps, env->tkbc_keymaps_path);
            tkbc_setup_keymaps_strs(&env->keymaps);
            SetExitKey(tkbc_hash_to_key(env->keymaps, KMH_QUIT_PROGRAM));
        }
    }
    const float spacing = 2;
    const char *load = "LOAD";
    text_size = tkbc_reduce_str_to_fit_box(env->font, load, &font_size, spacing, env->keymaps_base);

    Vector2 p;
    p.x = env->keymaps_base.x + env->keymaps_base.width * 0.5 - text_size.x * 0.5;
    p.y = env->keymaps_base.y + env->keymaps_base.height * 0.5 - text_size.y * 0.5;
    tkbc_BeginScissorMode(env->keymaps_base);
    DrawTextEx(env->font, load, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    env->keymaps_base.x += padding + env->keymaps_base.width;
    if (CheckCollisionPointRec(GetMousePosition(), env->keymaps_base)) {
        DrawRectangleRounded(env->keymaps_base, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(env->keymaps_base, 1, 10, TKBC_UI_TEAL_ALPHA);
    }
    if (!env->keymaps_mouse_interaction) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(GetMousePosition(), env->keymaps_base)) {
            DrawRectangleRounded(env->keymaps_base, 1, 10, TKBC_UI_PURPLE_ALPHA);
            tkbc_set_keymaps_defaults(&env->keymaps);
            SetExitKey(tkbc_hash_to_key(env->keymaps, KMH_QUIT_PROGRAM));
        }
    }
    const char *reset = "RESET";
    text_size = tkbc_reduce_str_to_fit_box(env->font, reset, &font_size, spacing, env->keymaps_base);
    p.x = env->keymaps_base.x + env->keymaps_base.width * 0.5 - text_size.x * 0.5,
    p.y = env->keymaps_base.y + env->keymaps_base.height * 0.5 - text_size.y * 0.5,
    tkbc_BeginScissorMode(env->keymaps_base);
    DrawTextEx(env->font, reset, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    env->keymaps_base.x += padding + env->keymaps_base.width;
    if (CheckCollisionPointRec(GetMousePosition(), env->keymaps_base)) {
        DrawRectangleRounded(env->keymaps_base, 1, 10, TKBC_UI_DARKPURPLE_ALPHA);
    } else {
        DrawRectangleRounded(env->keymaps_base, 1, 10, TKBC_UI_TEAL_ALPHA);
    }
    if (!env->keymaps_mouse_interaction) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(GetMousePosition(), env->keymaps_base)) {
            DrawRectangleRounded(env->keymaps_base, 1, 10, TKBC_UI_PURPLE_ALPHA);
            tkbc_make_dir_recursive_if_not_existis(env->tkbc_dir);
            tkbc_save_keymaps_to_file(env->keymaps, env->tkbc_keymaps_path);
        }
    }
    const char *save = "SAVE";
    text_size = tkbc_reduce_str_to_fit_box(env->font, save, &font_size, spacing, env->keymaps_base);
    p.x = env->keymaps_base.x + env->keymaps_base.width * 0.5 - text_size.x * 0.5,
    p.y = env->keymaps_base.y + env->keymaps_base.height * 0.5 - text_size.y * 0.5,
    tkbc_BeginScissorMode(env->keymaps_base);
    DrawTextEx(env->font, save, p, font_size, spacing, TKBC_UI_BLACK);
    EndScissorMode();

    EndScissorMode();

    if (tooltip_case_insensitive) {
        // tooltip case insensitive check mark
        int font_size = 18;
        const float spacing = 2;
        const char *tooltip_text = "switch case insensitive off";
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        if (!env->case_insensitive_search) {
            tooltip_text = "switch case insensitive on";
        }
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, font_size, tooltip_text, font_size, 2,
                           padding / 2);
    }
}

/**
 * @brief Draws the text cursor at the end of the measured text inside a text
 * box.
 *
 * @param text_box The text box that contains the text.
 * @param text_size The measured size of the text before the cursor.
 * @param padding The horizontal padding between the text and the cursor.
 */
void tkbc_draw_cursor(Rectangle text_box, Vector2 text_size, size_t padding) {
    Rectangle cursor = text_box;
    cursor.width = 2;
    float cursor_height_scaling = 1.5;
    cursor.height = fminf(text_size.y * cursor_height_scaling, text_box.height * 0.9);
    cursor.y = text_box.y + text_box.height / 2 - cursor.height / 2;

    int padding_from_letter = 1;
    cursor.x = text_box.x + padding + text_size.x + padding_from_letter;
    DrawRectangleRec(cursor, TKBC_UI_BLACK);
}

/**
 * @brief Returns the byte size of the UTF-8 codepoint starting at text[pos].
 */
static size_t tkbc_utf8_next_size(const char *text, size_t len, size_t pos) {
    if (pos >= len) {
        return 0;
    }
    int next = 0;
    GetCodepointNext(&text[pos], &next);
    if (next <= 0) {
        next = 1;
    }
    if (pos + (size_t) next > len) {
        next = (int) (len - pos);
    }
    return (size_t) next;
}

/**
 * @brief Returns the byte size of the UTF-8 codepoint ending at text[pos].
 */
static size_t tkbc_utf8_prev_size(const char *text, size_t pos) {
    if (pos == 0) {
        return 0;
    }
    int prev = 0;
    GetCodepointPrevious(&text[pos], &prev);
    if (prev <= 0) {
        prev = 1;
    }
    if ((size_t) prev > pos) {
        prev = (int) pos;
    }
    return (size_t) prev;
}

static bool tkbc_text_input_is_word_boundary_char(const char *text, size_t pos) {
    unsigned char c = (unsigned char) text[pos];
    if (c >= 128) {
        // Treat non-ASCII UTF-8 lead/continuation bytes as word characters so
        // umlauts and other layout characters are not split into tiny words.
        return false;
    }
    return isspace(c) || ispunct(c);
}

/**
 * @brief Returns the byte index within the text of the input that is located
 * closest to the given x position in relation to the text box.
 *
 * @param input The input that holds the text.
 * @param mouse_x The absolute x position of the mouse.
 * @return size_t The byte index that matches the given position.
 */
static size_t tkbc_get_char_at_x_pos(Text_Input *input, float mouse_x) {
    size_t char_amount = input->text.count;
    const char *cstr = tkbc_text_input_cstr(input);
    if (char_amount == 0) {
        return 0;
    }

    float text_x = input->box.x + input->spacing - input->scroll_offset;
    float prev_width = 0;

    for (size_t i = 0; i < char_amount;) {
        size_t next = i + tkbc_utf8_next_size(cstr, char_amount, i);
        float cur = tkbc_measure_text_sized_ex(input->font, cstr, (int) next, input->font_size, input->spacing).x;
        float char_center = prev_width + (cur - prev_width) / 2.0f;
        if (mouse_x < text_x + char_center) {
            return i;
        }
        prev_width = cur;
        i = next;
    }
    return char_amount;
}

/**
 * @brief Returns true when the input has an active text selection.
 *
 * @param input The input that may hold a selection.
 * @return bool Whether a selection is active.
 */
static bool tkbc_has_selection(Text_Input *input) {
    return input->selection_start != SIZE_MAX && input->selection_start != input->cursor_pos;
}

/**
 * @brief Returns the sorted start and end index of an active selection.
 *
 * @param input The input that holds the selection.
 * @param start [out] The lower selection bound.
 * @param end [out] The upper selection bound.
 */
static void tkbc_get_selection_bounds(Text_Input *input, size_t *start, size_t *end) {
    if (input->selection_start < input->cursor_pos) {
        *start = input->selection_start;
        *end = input->cursor_pos;
    } else {
        *start = input->cursor_pos;
        *end = input->selection_start;
    }
}

/**
 * @brief Draws a highlight rectangle over the selected text range of an input.
 *
 * @param input The input that holds the selected text.
 */
static void tkbc_draw_selection(Text_Input *input) {
    if (!tkbc_has_selection(input)) {
        return;
    }

    size_t start;
    size_t end;
    tkbc_get_selection_bounds(input, &start, &end);

    const char *input_cstr = tkbc_text_input_cstr(input);
    Vector2 start_size = tkbc_measure_text_sized_ex(input->font, input_cstr, start, input->font_size, input->spacing);
    Vector2 end_size = tkbc_measure_text_sized_ex(input->font, input_cstr, end, input->font_size, input->spacing);

    Rectangle highlight = input->box;
    highlight.x = input->box.x + input->spacing + start_size.x - input->scroll_offset;
    highlight.width = end_size.x - start_size.x;
    highlight.y = input->box.y + input->box.height / 2 - input->font_size / 2.f;
    highlight.height = input->font_size;

    DrawRectangleRec(highlight, TKBC_UI_DARKPURPLE_ALPHA);
}

/**
 * @brief Finds the cursor position at the beginning of the previous word.
 *
 * @param input The text input whose cursor is moved.
 * @return The new cursor position.
 */
static size_t tkbc_find_word_left(Text_Input *input) {
    size_t pos = input->cursor_pos;
    if (pos == 0) return 0;
    const char *input_cstr = tkbc_text_input_cstr(input);

    size_t prev = tkbc_utf8_prev_size(input_cstr, pos);
    pos -= prev;
    while (pos > 0 && tkbc_text_input_is_word_boundary_char(input_cstr, pos)) {
        prev = tkbc_utf8_prev_size(input_cstr, pos);
        pos -= prev;
    }
    while (pos > 0) {
        prev = tkbc_utf8_prev_size(input_cstr, pos);
        size_t prev_pos = pos - prev;
        if (tkbc_text_input_is_word_boundary_char(input_cstr, prev_pos)) {
            break;
        }
        pos = prev_pos;
    }
    return pos;
}

/**
 * @brief Finds the cursor position at the end of the next word.
 *
 * @param input The text input whose cursor is moved.
 * @return The new cursor position.
 */
static size_t tkbc_find_word_right(Text_Input *input) {
    size_t pos = input->cursor_pos;
    size_t len = input->text.count;
    const char *cstr = tkbc_text_input_cstr(input);

    while (pos < len && tkbc_text_input_is_word_boundary_char(cstr, pos)) {
        pos += tkbc_utf8_next_size(cstr, len, pos);
    }
    while (pos < len && !tkbc_text_input_is_word_boundary_char(cstr, pos)) {
        pos += tkbc_utf8_next_size(cstr, len, pos);
    }
    return pos;
}

/**
 * @brief Deletes the currently selected text and collapses the cursor to the
 * start of the former selection.
 *
 * @param input The text input that holds the selection.
 */
static void tkbc_delete_selection(Text_Input *input) {
    if (!tkbc_has_selection(input)) {
        return;
    }

    size_t start;
    size_t end;
    tkbc_get_selection_bounds(input, &start, &end);
    size_t char_amount = input->text.count;
    char *elements = input->text.elements;

    memmove(&elements[start], &elements[end], (char_amount - end + 1) * sizeof(*elements));
    input->text.count = char_amount - (end - start);
    input->cursor_pos = start;
    input->selection_start = SIZE_MAX;
}

/**
 * @brief Handles mouse, keyboard and clipboard input for a text input.
 * The owning Space is passed explicitly so inputs store no allocator pointer.
 *
 * @param input The input to handle.
 * @param space The Space owning the text buffer, grown via space_realloc.
 */
void tkbc_handle_text_input(Text_Input *input, Space *space) {
    if (!input) {
        return;
    }
    // Maintain NUL invariant for freshly initialized or externally aliased inputs.
    if (!input->text.elements) {
        input->text.count = 0;
        input->text.capacity = 0;
    } else if (!tkbc_text_input_reserve(space, &input->text, input->text.count)) {
        return;
    }
    size_t initial_char_amount = input->text.count;
    const char *cstr = tkbc_text_input_cstr(input);

    // Measure the text at its configured font size. The text does not get
    // shrunk to fit the box, instead it is scrolled horizontally when the
    // cursor leaves the visible area.
    Vector2 text_size =
        tkbc_measure_text_sized_ex(input->font, cstr, (int) initial_char_amount, input->font_size, input->spacing);

    if ((IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) &&
        !CheckCollisionPointRec(GetMousePosition(), input->box)) {
        input->is_active = false;
        input->selection_start = SIZE_MAX;
    }

    if (IsKeyPressed(KEY_ENTER)) {
        input->is_active = false;
    }

    if (input->activate
            ? input->activate(input, input->user_data)
            : (CheckCollisionPointRec(GetMousePosition(), input->box) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))) {
        input->cursor_pos = tkbc_get_char_at_x_pos(input, GetMousePosition().x);
        input->selection_start = input->cursor_pos;
        input->is_active = true;
    }

    if (input->is_active) {
        size_t char_amount = input->text.count;
        if (input->cursor_pos > char_amount) {
            input->cursor_pos = char_amount;
        }
        if (input->selection_start != SIZE_MAX && input->selection_start > char_amount) {
            input->selection_start = char_amount;
        }

        if (IsKeyPressed(KEY_ESCAPE)) {
            input->is_active = false;
            input->selection_start = SIZE_MAX;
        }

        // Drag the mouse with the button pressed down to extend the selection.
        // Continue even when the mouse leaves the box; the selection ends on
        // button release (cursor/anchor stay as in standard text fields).
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && input->selection_start != SIZE_MAX) {
            input->cursor_pos = tkbc_get_char_at_x_pos(input, GetMousePosition().x);
        }

        bool shift_down = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);

        if (!tkbc_alt_is_down() && (IsKeyPressedRepeat(KEY_RIGHT) || IsKeyPressed(KEY_RIGHT))) {
            if (shift_down) {
                if (input->selection_start == SIZE_MAX) {
                    input->selection_start = input->cursor_pos;
                }
            } else if (tkbc_has_selection(input)) {
                input->cursor_pos =
                    input->selection_start > input->cursor_pos ? input->selection_start : input->cursor_pos;
                input->selection_start = SIZE_MAX;
            } else {
                // Drop a stale anchor (e.g. from click placement) so it can
                // not become a phantom selection after the cursor moves.
                input->selection_start = SIZE_MAX;
            }
            if (input->cursor_pos < char_amount) {
                input->cursor_pos += tkbc_utf8_next_size(tkbc_text_input_cstr(input), char_amount, input->cursor_pos);
            }
        }
        if (!tkbc_alt_is_down() && (IsKeyPressedRepeat(KEY_LEFT) || IsKeyPressed(KEY_LEFT))) {
            if (shift_down) {
                if (input->selection_start == SIZE_MAX) {
                    input->selection_start = input->cursor_pos;
                }
            } else if (tkbc_has_selection(input)) {
                input->cursor_pos =
                    input->selection_start < input->cursor_pos ? input->selection_start : input->cursor_pos;
                input->selection_start = SIZE_MAX;
            } else {
                // Drop a stale anchor (e.g. from click placement) so it can
                // not become a phantom selection after the cursor moves.
                input->selection_start = SIZE_MAX;
            }
            if (input->cursor_pos > 0) {
                input->cursor_pos -= tkbc_utf8_prev_size(tkbc_text_input_cstr(input), input->cursor_pos);
            }
        }

        if (IsKeyPressed(KEY_HOME)) {
            if (shift_down) {
                if (input->selection_start == SIZE_MAX) {
                    input->selection_start = input->cursor_pos;
                }
            } else if (tkbc_has_selection(input)) {
                input->cursor_pos =
                    input->selection_start < input->cursor_pos ? input->selection_start : input->cursor_pos;
                input->selection_start = SIZE_MAX;
            } else {
                // Drop a stale anchor (e.g. from click placement) so it can
                // not become a phantom selection after the cursor moves.
                input->selection_start = SIZE_MAX;
            }
            input->cursor_pos = 0;
        }
        if (IsKeyPressed(KEY_END)) {
            if (shift_down) {
                if (input->selection_start == SIZE_MAX) {
                    input->selection_start = input->cursor_pos;
                }
            } else if (tkbc_has_selection(input)) {
                input->cursor_pos =
                    input->selection_start > input->cursor_pos ? input->selection_start : input->cursor_pos;
                input->selection_start = SIZE_MAX;
            } else {
                // Drop a stale anchor (e.g. from click placement) so it can
                // not become a phantom selection after the cursor moves.
                input->selection_start = SIZE_MAX;
            }
            input->cursor_pos = input->text.count;
            char_amount = input->text.count;
        }

        bool ctrl_down = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);

        if (!tkbc_alt_is_down() && ctrl_down && (IsKeyPressed(KEY_LEFT))) {
            if (shift_down) {
                if (input->selection_start == SIZE_MAX) {
                    input->selection_start = input->cursor_pos;
                }
            } else if (tkbc_has_selection(input)) {
                input->cursor_pos =
                    input->selection_start < input->cursor_pos ? input->selection_start : input->cursor_pos;
                input->selection_start = SIZE_MAX;
            } else {
                // Drop a stale anchor (e.g. from click placement) so it can
                // not become a phantom selection after the cursor moves.
                input->selection_start = SIZE_MAX;
            }
            input->cursor_pos = tkbc_find_word_left(input);
        }
        if (!tkbc_alt_is_down() && ctrl_down && (IsKeyPressed(KEY_RIGHT))) {
            if (shift_down) {
                if (input->selection_start == SIZE_MAX) {
                    input->selection_start = input->cursor_pos;
                }
            } else if (tkbc_has_selection(input)) {
                input->cursor_pos =
                    input->selection_start > input->cursor_pos ? input->selection_start : input->cursor_pos;
                input->selection_start = SIZE_MAX;
            } else {
                // Drop a stale anchor (e.g. from click placement) so it can
                // not become a phantom selection after the cursor moves.
                input->selection_start = SIZE_MAX;
            }
            input->cursor_pos = tkbc_find_word_right(input);
        }

        bool is_spcial_action = false;

        if ((IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_A)) {
            is_spcial_action = true;
            char_amount = input->text.count;
            input->selection_start = 0;
            input->cursor_pos = char_amount;
            if (char_amount == 0) {
                input->selection_start = SIZE_MAX;
            }
        }

        if (IsKeyPressedRepeat(KEY_BACKSPACE) || IsKeyPressed(KEY_BACKSPACE)) {
            char_amount = input->text.count;
            char *elements = input->text.elements;
            if (tkbc_has_selection(input)) {
                tkbc_delete_selection(input);
            } else if (ctrl_down) {
                size_t word_pos = tkbc_find_word_left(input);
                if (word_pos < input->cursor_pos) {
                    size_t removed = input->cursor_pos - word_pos;
                    memmove(&elements[word_pos], &elements[input->cursor_pos],
                            (char_amount - input->cursor_pos + 1) * sizeof(*elements));
                    input->text.count = char_amount - removed;
                    input->cursor_pos = word_pos;
                    input->selection_start = SIZE_MAX;
                }
            } else if (input->cursor_pos > 0) {
                size_t prev = tkbc_utf8_prev_size(tkbc_text_input_cstr(input), input->cursor_pos);
                size_t n = char_amount - input->cursor_pos + 1;
                memmove(&elements[input->cursor_pos - prev], &elements[input->cursor_pos], n * sizeof(*elements));
                input->text.count = char_amount - prev;
                input->cursor_pos -= prev;
                input->selection_start = SIZE_MAX;
            }
        }

        if (IsKeyPressedRepeat(KEY_DELETE) || IsKeyPressed(KEY_DELETE)) {
            char_amount = input->text.count;
            char *elements = input->text.elements;
            if (tkbc_has_selection(input)) {
                tkbc_delete_selection(input);
            } else if (ctrl_down) {
                size_t word_pos = tkbc_find_word_right(input);
                if (word_pos > input->cursor_pos) {
                    memmove(&elements[input->cursor_pos], &elements[word_pos],
                            (char_amount - word_pos + 1) * sizeof(*elements));
                    input->text.count = char_amount - (word_pos - input->cursor_pos);
                    input->selection_start = SIZE_MAX;
                }
            } else if (input->cursor_pos < char_amount) {
                size_t next = tkbc_utf8_next_size(tkbc_text_input_cstr(input), char_amount, input->cursor_pos);
                size_t n = char_amount - input->cursor_pos - next + 1;
                memmove(&elements[input->cursor_pos], &elements[input->cursor_pos + next], n * sizeof(*elements));
                input->text.count = char_amount - next;
                input->selection_start = SIZE_MAX;
            }
        }

        if ((IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_C)) {
            is_spcial_action = true;
            cstr = tkbc_text_input_cstr(input);
            if (tkbc_has_selection(input)) {
                size_t start;
                size_t end;
                tkbc_get_selection_bounds(input, &start, &end);
                size_t len = end - start;
                char *clipboard = malloc(len + 1);
                if (clipboard) {
                    memcpy(clipboard, &cstr[start], len);
                    clipboard[len] = '\0';
                    SetClipboardText(clipboard);
                    free(clipboard);
                }
            } else {
                SetClipboardText(cstr);
            }
        }

        if ((IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_X)) {
            is_spcial_action = true;
            cstr = tkbc_text_input_cstr(input);
            if (tkbc_has_selection(input)) {
                size_t start;
                size_t end;
                tkbc_get_selection_bounds(input, &start, &end);
                size_t len = end - start;
                char *clipboard = malloc(len + 1);
                if (clipboard) {
                    memcpy(clipboard, &cstr[start], len);
                    clipboard[len] = '\0';
                    SetClipboardText(clipboard);
                    free(clipboard);
                }
                tkbc_delete_selection(input);
            } else {
                SetClipboardText(cstr);

                input->selection_start = SIZE_MAX;
                input->cursor_pos = 0;
                input->text.count = 0;
                if (input->text.elements) {
                    input->text.elements[0] = '\0';
                }
            }
        }

        if ((IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_V)) {
            is_spcial_action = true;
            tkbc_delete_selection(input);
            // Deleting (or not finding) a selection must not leave a stale
            // anchor behind for the inserted text to turn into a selection.
            input->selection_start = SIZE_MAX;
            char_amount = input->text.count;
            const char *clipboard_text = GetClipboardText();
            if (clipboard_text) {
                size_t length = strlen(clipboard_text);
                if (input->max_char != 0) {
                    size_t free_space = char_amount >= input->max_char ? 0 : input->max_char - char_amount;
                    if (length > free_space) {
                        length = free_space;
                    }
                }
                if (length > 0 && tkbc_text_input_reserve(space, &input->text, char_amount + length)) {
                    char *elements = input->text.elements;
                    memmove(&elements[input->cursor_pos + length], &elements[input->cursor_pos],
                            (char_amount - input->cursor_pos + 1) * sizeof(*elements));
                    memcpy(&elements[input->cursor_pos], clipboard_text, length * sizeof(*elements));
                    input->text.count = char_amount + length;
                    input->cursor_pos += length;
                }
            }
        }

        if (!is_spcial_action) {
            int codepoint = GetCharPressed();
            while (codepoint > 0) {
                if (codepoint >= 32 && (!input->char_allowed || input->char_allowed(codepoint))) {
                    if (tkbc_has_selection(input)) {
                        tkbc_delete_selection(input);
                    }
                    input->selection_start = SIZE_MAX;
                    char_amount = input->text.count;

                    int utf8_size = 0;
                    const char *utf8 = CodepointToUTF8(codepoint, &utf8_size);
                    if (utf8 && utf8_size > 0 &&
                        (input->max_char == 0 || char_amount + (size_t) utf8_size <= input->max_char) &&
                        tkbc_text_input_reserve(space, &input->text, char_amount + (size_t) utf8_size)) {
                        char *elements = input->text.elements;
                        size_t n = char_amount - input->cursor_pos + 1;
                        memmove(&elements[input->cursor_pos + (size_t) utf8_size], &elements[input->cursor_pos],
                                n * sizeof(*elements));
                        memcpy(&elements[input->cursor_pos], utf8, (size_t) utf8_size);
                        input->text.count = char_amount + (size_t) utf8_size;
                        input->cursor_pos += (size_t) utf8_size;
                        input->selection_start = SIZE_MAX;
                    }
                }
                codepoint = GetCharPressed();
            }
        } else {
            while (GetCharPressed() > 0) {
            }
        }
    } else {
        input->selection_start = SIZE_MAX;
    }

    cstr = tkbc_text_input_cstr(input);
    if (input->text.count != initial_char_amount) {
        // The text changed during the input handling, so the size has to be
        // measured again for the scroll amount.
        text_size =
            tkbc_measure_text_sized_ex(input->font, cstr, (int) input->text.count, input->font_size, input->spacing);
    }

    // Scroll the text horizontally inside the box so that the cursor stays
    // visible: move right when the cursor passes the right edge and back to the
    // beginning when the cursor is moved to the left. The text that would
    // overshoot the bounding box gets clipped away.
    const float visible_width = input->box.width - 2 * input->spacing;
    float max_scroll = text_size.x - visible_width;
    if (max_scroll < 0) {
        max_scroll = 0;
    }

    if (input->is_active) {
        float cursor_width =
            tkbc_measure_text_sized_ex(input->font, cstr, input->cursor_pos, input->font_size, input->spacing).x;
        float desired_offset = input->scroll_offset;
        if (cursor_width < input->scroll_offset) {
            desired_offset = cursor_width;
        } else if (cursor_width > input->scroll_offset + visible_width) {
            desired_offset = cursor_width - visible_width;
        }
        input->scroll_offset = tkbc_clamp(desired_offset, 0, max_scroll);
    } else {
        input->scroll_offset = tkbc_clamp(input->scroll_offset, 0, max_scroll);
    }

    const Vector2 input_text_pos = {
        .x = input->box.x + input->spacing - input->scroll_offset,
        .y = input->box.y + input->box.height / 2 - input->font_size / 2.f,
    };

    tkbc_BeginScissorMode(input->box);

    tkbc_draw_selection(input);
    DrawTextEx(input->font, cstr, input_text_pos, text_size.y, input->spacing, input->text_color);

    if (cstr[0] == '\0') {
        DrawTextEx(input->font, input->shadow_text, input_text_pos, input->font_size, input->spacing,
                   TKBC_UI_LIGHTGRAY);
        // Rest so the cursor does not add the text_size, when the shadow text is
        // displayed.
        text_size.x = 0;
        if (input->is_active) {
            input->spacing = 0;
        }
    }

    if (input->is_active) {
        Vector2 cursor_pos_text_size =
            tkbc_measure_text_sized_ex(input->font, cstr, input->cursor_pos, input->font_size, input->spacing);

        Rectangle cursor_box = input->box;
        cursor_box.x -= input->scroll_offset;
        tkbc_draw_cursor(cursor_box, cursor_pos_text_size, input->spacing);
        input->spacing = 4;
    }

    EndScissorMode();
}

/**
 * @brief Computes the vertical stride used to lay out a kite design in the
 * color picker.
 *
 * @param env The global state of the application.
 * @param design_width The width of the kite design in pixels.
 * @param design_height The height of the kite design in pixels.
 * @param scale_factor The scale relative to the color picker base width.
 * @param padding The outer padding.
 * @param actual_padding The additional padding.
 * @return The height of the scaled design plus the padding.
 */
static float tkbc_kite_design_stride(Env *env, int design_width, int design_height, float scale_factor, float padding,
                                     float actual_padding) {
    float scale = env->color_picker_base.width * scale_factor / design_width;
    return design_height * scale + padding + actual_padding;
}

bool tkbc_import_kite_design_from_file(const char *file_path, bool is_dual_line) {
    bool ok = false;
    unsigned char *png = NULL;
    if (file_path == NULL) {
        return ok;
    }

    Image image = LoadImage(file_path);
    if (!IsImageValid(image)) {
        tkbc_fprintf(stderr, "ERROR", "Could not load dropped kite design image: %s\n", file_path);
        return ok;
    }
    if (image.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8) {
        ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    }

    // Scale to the target colorizer dimensions so imported designs are compatible.
    Asset *target_colorizer = tkbc_get_colorizer_asset(is_dual_line);
    if (target_colorizer != NULL) {
        int target_w = target_colorizer->as.kite_image.normal.width;
        int target_h = target_colorizer->as.kite_image.normal.height;
        if (target_w > 0 && target_h > 0 && (image.width != target_w || image.height != target_h)) {
            ImageResize(&image, target_w, target_h);
        }
    }

    int png_size = 0;
    uint64_t hash = 0;
    png = tkbc_export_image_png_fast_with_hash(image, &png_size, &hash);
    if (png == NULL || png_size <= 0) {
        tkbc_fprintf(stderr, "ERROR", "Could not encode dropped kite design image: %s\n", file_path);
        check_return(false);
    }

    UUID existing_id = tkbc_uuid_nil();
    if (tkbc_image_already_exitst_in_assets_with_hash(image, hash, &existing_id)) {
        tkbc_fprintf(stdout, "INFO", "Dropped kite design already exists: %s\n", file_path);
        check_return(true);
    }

    UUID new_id = tkbc_append_compressed_kite_image_with_id(png, png_size, image.width, image.height, hash,
                                                            tkbc_uuid_generate(), is_dual_line);
    if (tkbc_uuid_is_nil(new_id)) {
        tkbc_fprintf(stderr, "ERROR", "Could not append dropped kite design: %s\n", file_path);
        check_return(false);
    }

    Kite_Image upload = {
        .normal = image,
        .compressed_size = 0,
        .content_hash = hash,
    };
    tkbc_load_kite_texture_from_kite_image(upload, new_id);

    tkbc_fprintf(stdout, "INFO", "Imported kite design: %s\n", file_path);

check:
    UnloadImage(image);
    free(png);
    return ok;
}

static bool tkbc_download_kite_design_png(Env *env, Asset *design_asset) {
    bool ok = false;
    if (design_asset == NULL || design_asset->type != ASSETS_KITE_DESIGN) {
        return ok;
    }

    char *name = tkbc_generate_name_with_time_stamp("kite_design_", ".png");
    if (name == NULL) {
        tkbc_fprintf(stderr, "ERROR", "Could not generate kite design download name.\n");
        return ok;
    }
    const char *filepath = space_tprintf("%s%s", env->tkbc_dir, name);
    free(name);

    Image stored = design_asset->as.kite_image.normal;
    if (stored.format == TKBC_IMAGE_FORMAT_COMPRESSED_PNG) {
        if (stored.data == NULL || design_asset->as.kite_image.compressed_size <= 0) {
            check_return(false);
        }
        int err = tkbc_write_file(filepath, stored.data, (size_t) design_asset->as.kite_image.compressed_size);
        if (err != 0) {
            tkbc_fprintf(stderr, "ERROR", "Could not write kite design png: %s\n", filepath);
            check_return(false);
        }
        tkbc_fprintf(stdout, "INFO", "Downloaded kite design to %s\n", filepath);
        check_return(true);
    }

    if (!IsImageValid(stored)) check_return(false);

    ok = ExportImage(stored, filepath);
    if (!ok) {
        tkbc_fprintf(stderr, "ERROR", "Could not export kite design png: %s\n", filepath);
    } else {
        tkbc_fprintf(stdout, "INFO", "Downloaded kite design to %s\n", filepath);
    }

check:
    space_reset_tspace();
    return ok;
}

/**
 * @brief Draws the kite design gallery and handles selection, deletion and
 * tooltips.
 *
 * @param env The global state of the application.
 * @param display_box The area available for the gallery.
 * @param padding The spacing used for the layout.
 * @return True if the mouse hovers a design and a tooltip should be shown,
 * otherwise false.
 */
bool tkbc_display_kite_designs(Env *env, Rectangle display_box, float padding) {
    bool tooltip_kite_design_selection = false;
    Rectangle base = display_box;
    base.width -= padding / 2;  // for the scrollbar
    display_box.x += 2 * padding;
    display_box.y += 2 * padding;
    display_box.width -= 2 * padding;
    display_box.height -= 2 * padding;
    display_box.width -= padding / 2;  // for the scrollbar

    size_t total_amount = tkbc_get_current_kite_design_count();
    // Subtract Quadline colorizer and Dualline colorizer.
    size_t scrollable_amount = total_amount - 1 - 1;

    float actual_padding = padding * 3;

    Asset *active_colorizer = tkbc_get_colorizer_asset(env->colorizer_111);
    Texture2D t = tkbc_get_kite_texture(active_colorizer);
    const float scale_factor = 0.7;
    float scale = env->color_picker_base.width * scale_factor / t.width;

    float ring_box_x_width = t.width * scale * 0.05;
    float ring_box_y_width = t.height * scale * 0.05;
    display_box.y += ring_box_y_width;
    display_box.height -= ring_box_y_width;

    display_box.width -= ring_box_x_width;
    display_box.x += ring_box_x_width;

    float colorizer_stride = tkbc_kite_design_stride(env, t.width, t.height, scale_factor, padding, actual_padding);

    // The largest row stride is used so that no design can ever reach past the
    // bottom of the display box.
    float max_row_stride = colorizer_stride;
    for (size_t i = KITE_DEFAULT_DESIGNS_BEGIN; i < assets.count; ++i) {
        if (_tkbc_get_asset(i).type != ASSETS_KITE_DESIGN) {
            continue;
        }
        // Image dimensions come from the PNG header; using them here avoids
        // decoding every design just to compute the row layout.
        Image design = _tkbc_get_asset_kite_design(i).as.kite_image.normal;
        float stride = tkbc_kite_design_stride(env, design.width, design.height, scale_factor, padding, actual_padding);
        if (stride > max_row_stride) {
            max_row_stride = stride;
        }
    }

    // The visible rows depend on the remaining height below the always
    // displayed KITE_COLORIZER.
    size_t visible_rows = 1;
    float scrollable_space = (base.y + base.height) - (display_box.y + colorizer_stride);
    if (scrollable_space > 0) {
        visible_rows = (size_t) (scrollable_space / max_row_stride);
    }

    size_t max_top_box = scrollable_amount > visible_rows ? scrollable_amount - visible_rows : 0;
    if (env->kite_designs_top_interaction_box > max_top_box) {
        env->kite_designs_top_interaction_box = max_top_box;
    }
    size_t top_box = env->kite_designs_top_interaction_box;

    Rectangle shadow;
    bool tooltip_upload = false;
    tkbc_BeginScissorMode(base);
    {
        shadow.x = display_box.x;
        shadow.y = display_box.y;
        shadow.width = t.width * scale;
        shadow.height = t.height * scale;
        tkbc_draw_shadow(shadow, active_colorizer->as.is_dual_line);
        DrawTextureEx(t, (Vector2){.x = display_box.x, .y = display_box.y}, 0, scale, WHITE);

        shadow.y -= ring_box_y_width;
        shadow.x -= ring_box_x_width;
        shadow.width *= 1.1;
        shadow.height *= 1.35;
        DrawRectangleRoundedLinesEx(shadow, 0.25, 20, 3, TKBC_UI_BLACK);

        Rectangle colorizer_collision = shadow;
        colorizer_collision.y = display_box.y;
        colorizer_collision.height = shadow.height + (shadow.y - display_box.y);

        // Upload button on the right side of the displayed colorizer.
        {
            float shadow_thick_x = (display_box.x - (shadow.x));
            float ring_box_difference_to_shadow_box = ring_box_x_width;
            float remaing_width_in_container = display_box.width - (shadow.width - shadow_thick_x) -
                                               env->kite_designs_scrollbar.base.width -
                                               ring_box_difference_to_shadow_box;
            float radius = (remaing_width_in_container - 2 * padding) * 0.75f;
            if (radius > 0) {
                Vector2 upload_center = {
                    .x = base.x + base.width - padding - env->kite_designs_scrollbar.base.width - radius,
                    .y = colorizer_collision.y + colorizer_collision.height * 0.5f,
                };
                tkbc_draw_circle_with_up_arrow(upload_center, radius, BLANK);
                DrawCircleLinesV(upload_center, radius, TKBC_UI_BLACK);
                if (CheckCollisionPointCircle(GetMousePosition(), upload_center, radius)) {
                    tkbc_draw_circle_with_up_arrow(upload_center, radius, TKBC_UI_DARKPURPLE_ALPHA);
                    tooltip_upload = true;
                    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                        tkbc_draw_circle_with_up_arrow(upload_center, radius, TKBC_UI_PURPLE_ALPHA);
                        env->kite_design_upload_mode = !env->kite_design_upload_mode;
                    }
                }
            }
        }

        if (!env->color_picker_window_picking) {
            Vector2 mouse = GetMousePosition();
            if (CheckCollisionPointRec(mouse, shadow)) {
                tooltip_kite_design_selection = true;
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    Image reference =
                        _tkbc_get_asset_image(tkbc_colorizer_filled_panel_id(env->colorizer_111)).as.image;
                    Asset a = *active_colorizer;
                    UUID new_id = active_colorizer->id;

                    if (!tkbc_is_same_image(a.as.kite_image.normal, reference)) {
                        // Encode and hash in one pass over the 84 MB image. Doing
                        // the hash separately would add another full scan.
                        int png_size = 0;
                        uint64_t hash = 0;
                        unsigned char *png =
                            tkbc_export_image_png_fast_with_hash(a.as.kite_image.normal, &png_size, &hash);
                        if (png != NULL && png_size > 0) {
                            UUID existing_id = tkbc_uuid_nil();
                            if (tkbc_image_already_exitst_in_assets_with_hash(a.as.kite_image.normal, hash,
                                                                              &existing_id)) {
                                new_id = existing_id;
                            } else {
                                Image image = a.as.kite_image.normal;
                                new_id = tkbc_append_compressed_kite_image_with_id(
                                    png, png_size, image.width, image.height, hash, tkbc_uuid_generate(),
                                    a.as.is_dual_line);
                                if (!tkbc_uuid_is_nil(new_id)) {
                                    // Upload the original pixels directly instead
                                    // of decoding the PNG again.
                                    Kite_Image upload = {
                                        .normal = image,
                                        .compressed_size = 0,
                                        .content_hash = hash,
                                    };
                                    tkbc_load_kite_texture_from_kite_image(upload, new_id);
                                }
                            }
                            free(png);
                        }
                    }

                    tkbc_set_texture_for_selected_kites(env, new_id, true);
                    tkbc_set_color_for_selected_kites(env, BLANK);
                }
            }
        }
    }

    // The scrollable designs are displayed below the always visible KITE_COLORIZER.
    display_box.y += colorizer_stride;
    display_box.height -= colorizer_stride;

    if (env->kite_design_upload_mode) {
        // Keep the drop zone at a fixed position/size (based on the bigger colorizer)
        // so it doesn't jump when switching between quad/dual colorizer.
        float fixed_colorizer_stride = colorizer_stride;
        {
            Asset *quad = tkbc_get_colorizer_asset(false);
            Asset *dual = tkbc_get_colorizer_asset(true);
            Texture2D tq = tkbc_get_kite_texture(quad);
            Texture2D td = tkbc_get_kite_texture(dual);
            float q_stride = tkbc_kite_design_stride(env, tq.width, tq.height, scale_factor, padding, actual_padding);
            float d_stride = tkbc_kite_design_stride(env, td.width, td.height, scale_factor, padding, actual_padding);
            fixed_colorizer_stride = q_stride > d_stride ? q_stride : d_stride;
        }
        float drop_gap = padding;
        Rectangle drop_zone = {
            .x = display_box.x - ring_box_x_width,
            .y = (display_box.y - colorizer_stride) + fixed_colorizer_stride + drop_gap,
            .width = base.width - 2 * padding,
            .height = fixed_colorizer_stride,
        };
        Color drop_bg = TKBC_UI_DARKPURPLE_ALPHA;
        drop_bg.a = 55;
        DrawRectangleRounded(drop_zone, 0.15f, 20, drop_bg);
        DrawRectangleRoundedLinesEx(drop_zone, 0.15f, 20, 2, TKBC_UI_BLACK);

        const char *line1 = "Drop image(s) here";
        const char *line2 = env->colorizer_111 ? "as dual line kite design" : "as quad line kite design";
        int font_size = 18;
        float spacing = 2;
        Vector2 s1 = tkbc_reduce_str_to_fit_box(env->font, line1, &font_size, spacing, drop_zone);
        Vector2 s2 = tkbc_reduce_str_to_fit_box(env->font, line2, &font_size, spacing, drop_zone);
        float cx = drop_zone.x + drop_zone.width * 0.5f;
        float cy = drop_zone.y + drop_zone.height * 0.5f;
        tkbc_BeginScissorMode(drop_zone);
        DrawTextEx(env->font, line1, (Vector2){cx - s1.x * 0.5f, cy - s1.y - 4}, font_size, 2, TKBC_UI_BLACK);
        DrawTextEx(env->font, line2, (Vector2){cx - s2.x * 0.5f, cy + 4}, font_size, 2, TKBC_UI_BLACK);
        EndScissorMode();

        EndScissorMode();

        if (tooltip_upload) {
            const char *tooltip_text = "upload (cancel)";
            const int font_size = 18;
            const float spacing_t = 2;
            Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing_t);
            tkbc_draw_tool_tip(env, env->font, GetMousePosition(), text_size.x + padding, text_size.y, tooltip_text,
                               font_size, spacing_t, padding / 2);
        }

        return tooltip_kite_design_selection;
    }

    bool tooltip_deletion_x = false;
    bool tooltip_download = false;
    Vector2 mouse = GetMousePosition();
    // The newest designs are appended at the end of the assets so the loop
    // iterates backwards to display them first.
    for (size_t i = assets.count, row = 0; i-- > KITE_DEFAULT_DESIGNS_BEGIN;) {
        if (_tkbc_get_asset(i).type != ASSETS_KITE_DESIGN) {
            continue;
        }

        if (row < top_box) {
            row++;
            continue;
        }
        if (row - top_box >= visible_rows) {
            break;
        }

        t = tkbc_get_kite_texture(&_tkbc_get_asset_kite_design(i));
        scale = env->color_picker_base.width * scale_factor / t.width;

        if (display_box.y + t.height * scale > base.y + base.height) {
            break;
        }

        shadow.x = display_box.x;
        shadow.y = display_box.y;
        shadow.width = t.width * scale;
        shadow.height = t.height * scale;
        Rectangle shadow_box = tkbc_draw_shadow(shadow, _tkbc_get_asset(i).as.is_dual_line);
        DrawTextureEx(t, (Vector2){.x = display_box.x, .y = display_box.y}, 0, scale, WHITE);

        float shadow_thick_y = (shadow_box.y - display_box.y);
        Rectangle collision_rectangle = shadow_box;
        collision_rectangle.y = display_box.y;
        collision_rectangle.height = shadow_box.height + shadow_thick_y;

        {
            float shadow_thick_x = (display_box.x - shadow_box.x);
            float ring_box_difference_to_shadow_box = ring_box_x_width;
            float remaing_width_in_container = display_box.width - (shadow_box.width - shadow_thick_x) -
                                               env->kite_designs_scrollbar.base.width -
                                               ring_box_difference_to_shadow_box;

            float radius = (remaing_width_in_container - 2 * padding) * 0.75;
            float button_gap = padding * 0.5f;
            float group_height = radius * 4.0f + button_gap;
            float group_top = collision_rectangle.y + (collision_rectangle.height - group_height) * 0.5f;
            float button_center_x = base.x + base.width - padding - env->kite_designs_scrollbar.base.width - radius;

            Vector2 delete_center = {
                .x = button_center_x,
                .y = group_top + radius,
            };
            Vector2 download_center = {
                .x = button_center_x,
                .y = delete_center.y + radius * 2.0f + button_gap,
            };

            // Rectangle right_section = {
            //     .x = collision_rectangle.x + collision_rectangle.width + ring_box_difference_to_shadow_box,
            //     .y = collision_rectangle.y,
            //     .width = remaing_width_in_container,
            //     .height = collision_rectangle.height,
            // };

            tkbc_draw_circle_with_x(delete_center, radius, BLANK);
            DrawCircleLinesV(delete_center, radius, TKBC_UI_BLACK);

            if (CheckCollisionPointCircle(mouse, delete_center, radius)) {
                tkbc_draw_circle_with_x(delete_center, radius, TKBC_UI_DARKPURPLE_ALPHA);
                tooltip_deletion_x = true;
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    tkbc_draw_circle_with_x(delete_center, radius, TKBC_UI_PURPLE_ALPHA);
                    UUID uuid = _tkbc_get_asset_kite_design(i).id;

                    tkbc_set_colorizer_texture_insted_of_texture_id(&env->kite_array, uuid,
                                                                    _tkbc_get_asset(i).as.is_dual_line);
                    tkbc_removed_asset_by_id(uuid);
                    break;
                }
            }

            tkbc_draw_circle_with_down_arrow(download_center, radius, BLANK);
            DrawCircleLinesV(download_center, radius, TKBC_UI_BLACK);

            if (CheckCollisionPointCircle(mouse, download_center, radius)) {
                tkbc_draw_circle_with_down_arrow(download_center, radius, TKBC_UI_DARKPURPLE_ALPHA);
                tooltip_download = true;
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    tkbc_draw_circle_with_down_arrow(download_center, radius, TKBC_UI_PURPLE_ALPHA);
                    tkbc_download_kite_design_png(env, &_tkbc_get_asset_kite_design(i));
                }
            }
        }

        //
        // Update to the next display position so that continue will work
        // correctly.
        //
        // This can not be done in the for(;; advance) advance part because the
        // short-circuiting for not kite designs should not increase the
        // display.
        display_box.y += tkbc_kite_design_stride(env, t.width, t.height, scale_factor, padding, actual_padding);
        row++;

        if (env->color_picker_window_picking) {
            continue;
        }

        if (CheckCollisionPointRec(mouse, collision_rectangle)) {
            tooltip_kite_design_selection = true;
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                tkbc_set_texture_for_selected_kites(env, _tkbc_get_asset_kite_design(i).id, false);

                // Note just for the kites designed by the colorizer
                // The other ones do not fit because thy are blury and you kinda
                // want to preserve that. Also thy don't have a skeleton, they are
                // just perfectly blended.
                if (!tkbc_is_default_kite_design(&assets, assets.elements[i].id)) {
                    bool design_dual = _tkbc_get_asset(i).as.is_dual_line;
                    tkbc_activate_colorizer(env, design_dual);
                    Asset *target_colorizer = tkbc_get_colorizer_asset(design_dual);

                    Asset *design = &_tkbc_get_asset_kite_design(i);
                    Image stored = design->as.kite_image.normal;
                    Image im = stored;
                    bool temporary_decode = false;
                    if (stored.format == TKBC_IMAGE_FORMAT_COMPRESSED_PNG) {
                        // Colorizer designs are stored as PNG bytes. Decode
                        // once, use it for both the CPU buffer and the texture,
                        // then release it again.
                        im = LoadImageFromMemory(".png", stored.data, design->as.kite_image.compressed_size);
                        if (!IsImageValid(im)) {
                            tkbc_fprintf(stderr, "ERROR", "Could not decode the selected kite design.\n");
                            tkbc_set_color_for_selected_kites(env, BLANK);
                            continue;
                        }
                        if (im.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8) {
                            ImageFormat(&im, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                        }
                        temporary_decode = true;
                    }
                    assert(im.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                    assert(im.width == target_colorizer->as.kite_image.normal.width);
                    assert(im.height == target_colorizer->as.kite_image.normal.height);

                    // Copy the selected design into the matching colorizer
                    // image. One bulk memcpy plus a cheap alpha-only pass is
                    // much faster than branching on every single RGBA pixel.
                    Image colorizer_image = target_colorizer->as.kite_image.normal;
                    assert(colorizer_image.format == PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);

                    unsigned char *dst = (unsigned char *) colorizer_image.data;
                    const unsigned char *src = (const unsigned char *) im.data;
                    const size_t pixel_count = (size_t) im.width * im.height;
                    memcpy(dst, src, pixel_count * 4);

                    // Transparent source pixels become BLANK (all zero) so an
                    // already existing design loads back into the colorizer
                    // exactly as it was saved.
                    for (size_t pixel = 0; pixel < pixel_count; ++pixel) {
                        if (src[pixel * 4 + 3] == 0) {
                            memset(dst + pixel * 4, 0, 4);
                        }
                    }

                    tkbc_update_kite_texture(&target_colorizer->as.kite_texture, target_colorizer->as.kite_image);
                    if (temporary_decode) {
                        UnloadImage(im);
                    }
                }
                tkbc_set_color_for_selected_kites(env, BLANK);
            }
        }
    }

    EndScissorMode();

    // The scrollbar base should span all kites that are displayed: the
    // KITE_COLORIZER plus every visible scrollable design.
    size_t displayed_scrollable = scrollable_amount < visible_rows ? scrollable_amount : visible_rows;
    float scrolled_content_height = colorizer_stride;
    for (size_t i = assets.count, row = 0; i-- > KITE_DEFAULT_DESIGNS_BEGIN && row < top_box + displayed_scrollable;) {
        if (_tkbc_get_asset(i).type != ASSETS_KITE_DESIGN) {
            continue;
        }
        if (row >= top_box) {
            Image design = _tkbc_get_asset_kite_design(i).as.kite_image.normal;
            scrolled_content_height +=
                tkbc_kite_design_stride(env, design.width, design.height, scale_factor, padding, actual_padding);
        }
        row++;
    }

    float scrollbar_row_step = (scrolled_content_height + 2 * padding) / visible_rows;
    tkbc_scrollbar(&env->kite_designs_scrollbar, base, scrollbar_row_step, scrollable_amount, visible_rows,
                   &env->kite_designs_top_interaction_box);

    if (tooltip_upload) {
        const char *tooltip_text = env->kite_design_upload_mode ? "upload (cancel)" : "upload";
        const int font_size = 18;
        const float spacing_t = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing_t);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size,
                           spacing_t, padding / 2);
    }

    if (tooltip_deletion_x) {  // tooltip for the delete X circles
        const char *tooltip_text = "delete";
        const int font_size = 18;
        const float spacing = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size, spacing,
                           padding / 2);
    }

    if (tooltip_download) {
        const char *tooltip_text = "download";
        const int font_size = 18;
        const float spacing = 2;
        Vector2 text_size = MeasureTextEx(env->font, tooltip_text, font_size, spacing);
        tkbc_draw_tool_tip(env, env->font, mouse, text_size.x + padding, text_size.y, tooltip_text, font_size, spacing,
                           padding / 2);
    }

    return tooltip_kite_design_selection;
}

/**
 * @brief Draws the default color palette and applies the clicked color to the
 * selected kites.
 *
 * @param env The global state of the application.
 * @param display_box The area available for the palette.
 * @param circle_radius The radius of each color circle.
 * @param padding The spacing between the circles.
 */
void tkbc_display_color_pallet(Env *env, Rectangle display_box, float circle_radius, float padding) {

    float left_circle_center = display_box.x + circle_radius + padding;
    float row_height = 2 * circle_radius + padding;

    // Handle default colors circles.
    static Color colors[] = {
        ICAREX_white,    ICAREX_hellgrau,   ICAREX_dunkelgrau, ICAREX_schwarz,
        ICAREX_rot,      ICAREX_orange,     ICAREX_gold,       ICAREX_gelb,
        ICAREX_green,    ICAREX_cedar,      ICAREX_teal,       ICAREX_caribbean,
        ICAREX_slate,    ICAREX_hellblau,   ICAREX_blau,       ICAREX_dunkelblau,
        ICAREX_plum,     ICAREX_aubergin,   ICAREX_milkalila1, ICAREX_milkalila2,
        ICAREX_lila,     ICAREX_rasberry,   ICAREX_zartrosa,   ICAREX_brown,
        ICAREX_neongelb, ICAREX_neonorange, ICAREX_neongreen,  TEAL,
    };
    const size_t color_count = ARRAY_LENGTH(colors);
    size_t circles_per_row = (display_box.width - env->color_picker_scrollbar.base.width) / row_height;
    if (circles_per_row < 1) {
        circles_per_row = 1;
    }
    size_t total_rows = ((color_count - 1) / circles_per_row) + 1;
    size_t visible_rows = (display_box.height / row_height);
    if (visible_rows < 1) {
        visible_rows = 1;
    }

    Rectangle base = display_box;
    base.width -= padding / 2;  // for the scrollbar
    tkbc_scrollbar(&env->color_picker_scrollbar, base, row_height, total_rows, visible_rows,
                   &env->color_picker_top_interaction_box);

    // Keep the scroll offset in sync with the current row layout.
    size_t max_top_box = total_rows > visible_rows ? total_rows - visible_rows : 0;
    if (env->color_picker_top_interaction_box > max_top_box) {
        env->color_picker_top_interaction_box = max_top_box;
    }
    size_t top_box = env->color_picker_top_interaction_box;

    tkbc_BeginScissorMode(base);
    Vector2 mouse = GetMousePosition();
    for (size_t i = 0; i < color_count; ++i) {
        size_t row = i / circles_per_row;
        if (row < top_box) {
            continue;
        }
        float row_offset = (row - top_box) * row_height;
        Vector2 position = {
            .x = left_circle_center + (i % circles_per_row) * row_height,
            .y = display_box.y + circle_radius + padding + row_offset,
        };
        if (position.y + circle_radius >= display_box.y + display_box.height) {
            break;
        }

        DrawCircleV(position, circle_radius, WHITE);
        DrawCircleV(position, circle_radius, colors[i]);
        DrawCircleLinesV(position, circle_radius, BLACK);

        if (CheckCollisionPointCircle(mouse, position, circle_radius)) {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                env->last_selected_color = colors[i];
                tkbc_set_input_text_to_hex_color(&env->color_picker_input, &env->color_picker_input_space,
                                                 env->last_selected_color);
                tkbc_set_color_for_selected_kites(env, env->last_selected_color);
            }
        }
    }
    EndScissorMode();
}

/**
 * @brief Draws a filled circle with an X inside it.
 *
 * @param center The center of the circle.
 * @param radius The radius of the circle.
 * @param color The fill color of the circle.
 */
void tkbc_draw_circle_with_x(Vector2 center, float radius, Color color) {
    DrawCircleV(center, radius, color);
    float inner_padding_both_sides = 2 * radius * 0.4;
    float inner_padding = inner_padding_both_sides / 2.0;
    {
        Vector2 start_position = {
            .x = center.x - radius + inner_padding,
            .y = center.y - radius + inner_padding,
        };
        Vector2 end_position = {
            .x = center.x + radius - inner_padding,
            .y = center.y + radius - inner_padding,
        };

        DrawLineEx(start_position, end_position, 3, TKBC_UI_BLACK);
    }
    {
        Vector2 start_position = {
            .x = center.x - radius + inner_padding,
            .y = center.y + radius - inner_padding,
        };
        Vector2 end_position = {
            .x = center.x + radius - inner_padding,
            .y = center.y - radius + inner_padding,
        };
        DrawLineEx(start_position, end_position, 3, TKBC_UI_BLACK);
    }
}

/**
 * @brief Draws a filled circle with a downward arrow inside it.
 *
 * @param center The center of the circle.
 * @param radius The radius of the circle.
 * @param color The fill color of the circle.
 */
void tkbc_draw_circle_with_down_arrow(Vector2 center, float radius, Color color) {
    DrawCircleV(center, radius, color);

    const float inner = radius * 0.45f;
    const float shaft_half = inner * 0.22f;
    const float head_half_width = inner * 0.70f;
    const float top = center.y - inner;
    const float bottom = center.y + inner;
    const float shaft_bottom = center.y + inner * 0.10f;

    // Arrow shaft.
    DrawRectangleV((Vector2){.x = center.x - shaft_half, .y = top},
                   (Vector2){.x = shaft_half * 2.0f, .y = shaft_bottom - top}, TKBC_UI_BLACK);
    // Arrow head.
    Vector2 head_left = {.x = center.x - head_half_width, .y = shaft_bottom};
    Vector2 head_right = {.x = center.x + head_half_width, .y = shaft_bottom};
    Vector2 head_tip = {.x = center.x, .y = bottom};
    DrawTriangle(head_left, head_tip, head_right, TKBC_UI_BLACK);
}

/**
 * @brief Draws a filled circle with an upward arrow inside it.
 *
 * @param center The center of the circle.
 * @param radius The radius of the circle.
 * @param color The fill color of the circle.
 */
void tkbc_draw_circle_with_up_arrow(Vector2 center, float radius, Color color) {
    DrawCircleV(center, radius, color);

    const float inner = radius * 0.45f;
    const float shaft_half = inner * 0.22f;
    const float head_half_width = inner * 0.70f;
    const float top = center.y - inner;
    const float bottom = center.y + inner;
    const float shaft_top = center.y - inner * 0.10f;

    // Arrow shaft.
    DrawRectangleV((Vector2){.x = center.x - shaft_half, .y = shaft_top},
                   (Vector2){.x = shaft_half * 2.0f, .y = bottom - shaft_top}, TKBC_UI_BLACK);
    // Arrow head.
    Vector2 head_left = {.x = center.x - head_half_width, .y = shaft_top};
    Vector2 head_right = {.x = center.x + head_half_width, .y = shaft_top};
    Vector2 head_tip = {.x = center.x, .y = top};
    DrawTriangle(head_right, head_tip, head_left, TKBC_UI_BLACK);
}

/**
 * @brief Draws a filled circle with a plus inside it.
 *
 * @param center The center of the circle.
 * @param radius The radius of the circle.
 * @param color The fill color of the circle.
 */
void tkbc_draw_circle_with_plus(Vector2 center, float radius, Color color) {
    DrawCircleV(center, radius, color);
    const float inner = radius * 0.4f;
    DrawLineEx((Vector2){center.x - inner, center.y}, (Vector2){center.x + inner, center.y}, 3, TKBC_UI_BLACK);
    DrawLineEx((Vector2){center.x, center.y - inner}, (Vector2){center.x, center.y + inner}, 3, TKBC_UI_BLACK);
}

/**
 * @brief Draws a filled circle with a diagonal pen inside it.
 *
 * @param center The center of the circle.
 * @param radius The radius of the circle.
 * @param color The fill color of the circle.
 */
void tkbc_draw_circle_with_pen(Vector2 center, float radius, Color color) {
    DrawCircleV(center, radius, color);
    const float inner = radius * 0.42f;
    const Vector2 nib = {center.x - inner, center.y + inner};
    const Vector2 end = {center.x + inner, center.y - inner};
    DrawLineEx(nib, end, 3, TKBC_UI_BLACK);
    const float nib_size = radius * 0.18f;
    DrawTriangle((Vector2){nib.x - nib_size, nib.y + nib_size}, (Vector2){nib.x + nib_size, nib.y - nib_size * 0.4f},
                 (Vector2){nib.x + nib_size * 0.2f, nib.y + nib_size}, TKBC_UI_BLACK);
}

/**
 * @brief Draws a filled circle with a right pointing arrow inside it.
 *
 * @param center The center of the circle.
 * @param radius The radius of the circle.
 * @param color The fill color of the circle.
 */
void tkbc_draw_circle_with_arrow(Vector2 center, float radius, Color color) {
    DrawCircleV(center, radius, color);
    const float inner = radius * 0.45f;
    const float head = inner * 0.55f;
    const Vector2 tip = {center.x + inner, center.y};
    DrawLineEx((Vector2){center.x - inner, center.y}, tip, 3, TKBC_UI_BLACK);
    DrawLineEx(tip, (Vector2){tip.x - head, tip.y - head}, 3, TKBC_UI_BLACK);
    DrawLineEx(tip, (Vector2){tip.x - head, tip.y + head}, 3, TKBC_UI_BLACK);
}

/**
 * @brief Draws a filled circle with the actual vanilla kite (env->vanilla_kite:
 * its left/right body triangles in the body color and its leading edge in the
 * top color, drawn like a color kite in the scene) scaled down to fit inside
 * the circle.
 *
 * @param env The global state carrying the vanilla kite template.
 * @param center The center of the circle.
 * @param radius The radius of the circle.
 * @param color The fill color of the circle.
 */
void tkbc_draw_circle_with_kite(Env *env, Vector2 center, float radius, Color color) {
    DrawCircleV(center, radius, color);
    if (!env || !env->vanilla_kite) {
        return;
    }
    const Kite *kite = env->vanilla_kite;
    // Every corner of the vanilla kite: the two body triangles (indices
    // 0..5) and the leading-edge rectangle (indices 6..9).
    const Vector2 points[] = {
        kite->left.v1,
        kite->left.v2,
        kite->left.v3,
        kite->right.v1,
        kite->right.v2,
        kite->right.v3,
        {kite->rec.x, kite->rec.y},
        {kite->rec.x + kite->rec.width, kite->rec.y},
        {kite->rec.x, kite->rec.y + kite->rec.height},
        {kite->rec.x + kite->rec.width, kite->rec.y + kite->rec.height},
    };
    const size_t point_count = sizeof(points) / sizeof(points[0]);
    Vector2 min = points[0];
    Vector2 max = points[0];
    for (size_t i = 1; i < point_count; ++i) {
        min.x = fminf(min.x, points[i].x);
        min.y = fminf(min.y, points[i].y);
        max.x = fmaxf(max.x, points[i].x);
        max.y = fmaxf(max.y, points[i].y);
    }
    const float width = max.x - min.x;
    const float height = max.y - min.y;
    if (width <= 0.0f || height <= 0.0f || radius <= 0.0f) {
        return;
    }
    const float fit = 2.0f * radius * 0.75f;
    const float scale = fminf(fit / width, fit / height);
    const Vector2 origin = {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f};
    Vector2 mapped[10];
    for (size_t i = 0; i < point_count; ++i) {
        mapped[i] = (Vector2){center.x + (points[i].x - origin.x) * scale, center.y + (points[i].y - origin.y) * scale};
    }
    DrawTriangle(mapped[0], mapped[1], mapped[2], BLACK);
    DrawTriangle(mapped[3], mapped[4], mapped[5], BLACK);
    DrawTriangle(mapped[6], mapped[7], mapped[9], kite->top_color);
    DrawTriangle(mapped[6], mapped[9], mapped[8], kite->top_color);
}

/**
 * @brief Draws a filled circle with a checkbox and shows a check mark when it
 * is enabled.
 *
 * @param center The center of the circle.
 * @param radius The radius of the circle.
 * @param enabled Whether the check mark is drawn.
 * @param color The fill color of the circle.
 */
void tkbc_draw_circle_with_check_box(Vector2 center, float radius, bool enabled, Color color) {
    DrawCircleV(center, radius, color);

    const float distance_center_corner = radius * 0.65;
    Rectangle rectangle = {
        .x = center.x - distance_center_corner,
        .y = center.y - distance_center_corner,
    };
    rectangle.width = center.x + distance_center_corner - rectangle.x;
    rectangle.height = rectangle.width;
    DrawRectangleRoundedLinesEx(rectangle, 0.1, 20, 1, TKBC_UI_BLACK);

    if (enabled) {
        float inner_padding = radius * 0.2;
        Vector2 start_position = {
            .x = rectangle.x + inner_padding,
            .y = rectangle.y + rectangle.height / 3,
        };

        Vector2 middle_position = {
            .x = rectangle.x + rectangle.width / 3,
            .y = rectangle.y + rectangle.height - inner_padding,
        };

        DrawLineEx(start_position, middle_position, 2, TKBC_UI_BLACK);

        Vector2 end_position = {
            .x = rectangle.x + rectangle.width - inner_padding,
            .y = rectangle.y + inner_padding,
        };
        DrawLineEx(middle_position, end_position, 2, TKBC_UI_BLACK);
    }
}

/* The single tooltip requested for the current frame, if any. There is one
 * slot only: a new request overwrites the previous one, so at most one
 * tooltip can be displayed at a time -- the last requested one, which is
 * also the one belonging to the UI element drawn on top. The text is copied
 * because callers pass block-scoped buffers (e.g. the timeline seek texts)
 * that do not outlive their function. */
typedef struct {
    bool valid;
    Font font;
    Vector2 mouse;
    float width;
    float height;
    char text[64];
    int font_size;
    float spacing;
    float padding;
} Tool_Tip_Request;

static Tool_Tip_Request tkbc_pending_tool_tip = {0};

/**
 * @brief Requests a tooltip near the mouse. The tooltip is not drawn right
 * away; tkbc_draw_ui() flushes the request at the end of the frame (see
 * tkbc_flush_tool_tip()), so only one tooltip is displayed at a time and it
 * is drawn on top of every other UI element.
 *
 * @param env The global state of the application.
 * @param font The font used to draw the text.
 * @param mouse The current mouse position.
 * @param width The width of the tooltip box.
 * @param height The height of the tooltip box.
 * @param text The tooltip text.
 * @param font_size The font size of the text.
 * @param spacing The character spacing of the text.
 * @param padding The padding inside and around the tooltip box.
 */
void tkbc_draw_tool_tip(Env *env, Font font, Vector2 mouse, float width, float height, const char *text, int font_size,
                        float spacing, float padding) {
    (void) env;
    tkbc_pending_tool_tip.valid = true;
    tkbc_pending_tool_tip.font = font;
    tkbc_pending_tool_tip.mouse = mouse;
    tkbc_pending_tool_tip.width = width;
    tkbc_pending_tool_tip.height = height;
    snprintf(tkbc_pending_tool_tip.text, sizeof(tkbc_pending_tool_tip.text), "%s", text ? text : "");
    tkbc_pending_tool_tip.font_size = font_size;
    tkbc_pending_tool_tip.spacing = spacing;
    tkbc_pending_tool_tip.padding = padding;
}

/**
 * @brief Draws the tooltip requested via tkbc_draw_tool_tip() during this
 * frame, if any, keeping it inside the window and throttling repeated
 * display. Called by tkbc_draw_ui() on every exit path, after all other UI
 * elements, so no tooltip outlives its frame.
 *
 * @param env The global state of the application.
 */
static void tkbc_flush_tool_tip(Env *env) {
#define TOOLTIP_COOLDOWN 3.0
#define TOOLTIP_CONTINUOUS_THRESHOLD 0.25
    static double last_display_time = -TOOLTIP_COOLDOWN;

    if (!tkbc_pending_tool_tip.valid) {
        return;
    }
    Tool_Tip_Request request = tkbc_pending_tool_tip;
    tkbc_pending_tool_tip.valid = false;

    double current_time = tkbc_get_time();
    double since_last_display = current_time - last_display_time;
    if (since_last_display >= TOOLTIP_CONTINUOUS_THRESHOLD && since_last_display < TOOLTIP_COOLDOWN) {
        return;
    }
    last_display_time = current_time;

    float padding = request.padding;
    Rectangle tooltip_box = {.height = request.height, .width = request.width};
    tooltip_box.x = request.mouse.x + padding;
    tooltip_box.y = request.mouse.y - tooltip_box.height - padding;

    int padding_extra_to_be_outside_the_mouse = 2 * padding;
    bool is_down = false;

    if (tooltip_box.y - tooltip_box.height < 0) {
        tooltip_box.y += 2 * tooltip_box.height;
        is_down = true;
        tooltip_box.x += padding_extra_to_be_outside_the_mouse;
    }

    if (tooltip_box.x + tooltip_box.width > env->window_width) {
        tooltip_box.x -= tooltip_box.width + 2 * padding;
        if (is_down) {
            tooltip_box.x -= padding_extra_to_be_outside_the_mouse;
        }
    }

    DrawRectangleRounded(tooltip_box, 1, 10, TKBC_UI_BLACK_ALPHA);
    DrawRectangleRoundedLinesEx(tooltip_box, 1, 10, 1, TKBC_UI_BLACK);

    Vector2 p = {.x = tooltip_box.x + padding, .y = tooltip_box.y + tooltip_box.height / 2 - request.font_size / 2};

    tkbc_BeginScissorMode(tooltip_box);
    DrawTextEx(request.font, request.text, p, request.font_size, request.spacing, TKBC_UI_WHITE);
    EndScissorMode();
}

/**
 * @brief Begins scissor mode for the given rectangle.
 *
 * @param box The rectangle that clips all following drawing operations.
 */
void tkbc_BeginScissorMode(Rectangle box) {
    BeginScissorMode(box.x, box.y, box.width, box.height);
}
