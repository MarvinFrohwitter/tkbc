#include "raylib.h"
#include "raymath.h"
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../external/profiler/profiler.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include "tkbc-asset-handler.h"
#include "tkbc-input-handler.h"
#include "tkbc-keymaps.h"
#include "tkbc-libtcc-runtime.h"
#include "tkbc-parser.h"
#include "tkbc-script-api.h"
#include "tkbc-script-handler.h"
#include "tkbc-sound-handler.h"
#include "tkbc-ui.h"
#include "tkbc.h"

#include "libtcc.h"

#ifndef TKBC_SERVER
#include "tkbc-script-api-header-string.h"
#endif

extern Assets assets;

/* custom error printer for runtime exceptions. Returning 0 stops backtrace */

/**
 * @brief Callback used by TinyCC to report an error with its source location.
 *
 * @param udata Unused user data.
 * @param pc Unused program counter.
 * @param file The source file in which the error occurred.
 * @param line The source line in which the error occurred.
 * @param func Unused function name.
 * @param msg The error message.
 * @return Always 0 so that only one iteration of the backtrace is reported.
 */
int tkbc_tcc_bt_func(void *udata, void *pc, const char *file, int line, const char *func, const char *msg) {

    (void) udata;
    (void) pc;
    (void) func;
    tkbc_fprintf(stderr, "TCC", "%s:%d: %s\n", file, line, msg);
    return 0;
}

/**
 * @brief Callback used by TinyCC to report a plain error message.
 *
 * @param opaque Unused user data.
 * @param msg The error message.
 */
void tkbc_error_func(void *opaque, const char *msg) {
    (void) opaque;
    tkbc_fprintf(stderr, "TCC", "%s\n", msg);
}

/**
 * @brief Loads a font with an international character set.
 *
 * LoadFont() only loads the default ASCII set (95 glyphs, codepoints
 * 32-126), so characters typed on non-English layouts such as ä, ö or
 * ü are stored correctly via GetCharPressed() but render as the '?'
 * fallback glyph. Loading the Latin, Greek and Cyrillic ranges (plus
 * common punctuation) makes those characters display in every text
 * field regardless of the active keyboard layout. Glyphs the chosen
 * font does not contain are skipped by raylib and fall back to '?'.
 *
 * @param font_path The path of the font file to load.
 * @return The loaded font, invalid when the file could not be loaded.
 */
Font tkbc_load_font_international(const char *font_path) {
    static const int ranges[][2] = {
        {32, 0xFF},        // ASCII + Latin-1 Supplement (ä ö ü ß é ç ñ å ...)
        {0x100, 0x17F},    // Latin Extended-A (ł ő ğ ş ı ...)
        {0x180, 0x24F},    // Latin Extended-B (ș ț ...)
        {0x370, 0x3FF},    // Greek
        {0x400, 0x52F},    // Cyrillic + Cyrillic Supplement
        {0x1EA0, 0x1EF9},  // Latin Extended Additional (Vietnamese)
        {0x2010, 0x2027},  // General punctuation (dashes, quotes, ellipsis)
        {0x20AC, 0x20AC},  // Euro sign
        {0x2122, 0x2122},  // Trade mark sign
    };
    int codepoints[2048];
    int codepoint_count = 0;
    for (size_t i = 0; i < ARRAY_LENGTH(ranges); ++i) {
        for (int codepoint = ranges[i][0]; codepoint <= ranges[i][1]; ++codepoint) {
            if (codepoint_count < (int) ARRAY_LENGTH(codepoints)) {
                codepoints[codepoint_count++] = codepoint;
            }
        }
    }
    // 32 is the base size LoadFont() loads at, keeping the scaling of
    // every DrawTextEx()/MeasureTextEx() call unchanged.
    return LoadFontEx(font_path, 32, codepoints, codepoint_count);
}

/**
 * @brief The function initializes a new Env.
 *
 * @return The new allocated Env.
 */
Env *tkbc_init_env(void) {
    Env *env = malloc(sizeof(*env));
    if (env == NULL) {
        tkbc_fprintf(stderr, "ERROR", "No more memory can be allocated.\n");
        return NULL;
    }
    // This is very important to zero init the complete struct.
    // Most of the computation relies on zero initialization.
    memset(env, 0, sizeof(*env));

    env->vanilla_kite = malloc(sizeof(*env->vanilla_kite));
    if (env->vanilla_kite == NULL) {
        tkbc_fprintf(stderr, "ERROR", "No more memory can be allocated.\n");
        free(env);
        return NULL;
    }
    memset(env->vanilla_kite, 0, sizeof(*env->vanilla_kite));

    tkbc_init_keymaps_defaults(&env->keymaps);

    tkbc_set_kite_defaults(env->vanilla_kite, true);
    env->kite_id_counter = 0;
    env->kite_array.id_index_enabled = true;
    env->script_setup = true;
    env->window_width = tkbc_get_screen_width();
    env->window_height = tkbc_get_screen_height();
    // The camera starts out as an identity transform: the world origin is the
    // screen origin and one world unit is one screen pixel.
    env->camera.target = (Vector2){env->window_width / 2.0f, env->window_height / 2.0f};
    env->camera.offset = (Vector2){env->window_width / 2.0f, env->window_height / 2.0f};
    env->camera.rotation = 0;
    env->camera.zoom = 1.0f;
    // The center of the initial view stays a fixed world position even when
    // the window is resized or the camera is moved around.
    env->grid_center = env->camera.target;
    // At zoom 1 with the target/offset above, the whole window is exactly
    // (0, 0) to (window_width, window_height) in world coordinates.
    env->original_view = (Rectangle){0, 0, (float) env->window_width, (float) env->window_height};
    env->script_finished = true;
    env->fps = TARGET_FPS;
    env->show_kite_information = true;

#define TKBC_DIR "Sky-Step"
#define KEYMAPS_FILE "." TKBC_DIR "-keymaps"
#ifdef _WIN32
    env->tkbc_dir = TKBC_DIR "\\";
    env->tkbc_keymaps_path = TKBC_DIR "\\" KEYMAPS_FILE;
#else
    env->tkbc_dir = TKBC_DIR "/";
    env->tkbc_keymaps_path = TKBC_DIR "/" KEYMAPS_FILE;
#endif

    // const char *font_name = "iosevka-regular.ttf";
    // const char *font_name = "GreatVibes-Regular.ttf";
#ifndef TKBC_SERVER
    env->needs_font_free = false;
    const char *font_path = NULL;
#ifdef _WIN32
    // Common Windows system fonts
    const char *win_fonts[] = {
        "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/SegoeUI.ttf", "C:/Windows/Fonts/arial.ttf",
        "C:/Windows/Fonts/Arial.ttf",   "C:/Windows/Fonts/tahoma.ttf",  "C:/Windows/Fonts/verdana.ttf",
        "C:/Windows/Fonts/calibri.ttf",
    };
    for (size_t i = 0; i < ARRAY_LENGTH(win_fonts); ++i) {
        if (FileExists(win_fonts[i])) {
            font_path = win_fonts[i];
            break;
        }
    }
#else
    // Try to use fontconfig if available
    // NOTE: This starts a shell
    FILE *fc = popen("fc-match -f '%{file}' :family=Sans:style=Regular 2>/dev/null", "r");
    if (fc) {
        static char fc_path[512];
        if (fgets(fc_path, sizeof(fc_path), fc)) {
            // Remove trailing newline
            size_t len = strlen(fc_path);
            if (len > 0 && fc_path[len - 1] == '\n') {
                fc_path[len - 1] = '\0';
            }
            if (fc_path[0] != '\0' && FileExists(fc_path)) {
                font_path = fc_path;
            }
        }
        pclose(fc);
    }
    // Fallback to common Linux fonts
    if (font_path == NULL) {
        const char *linux_fonts[] = {
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
            "/usr/share/fonts/ubuntu-font-family/Ubuntu-R.ttf",
            "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
            "/usr/share/fonts/gnu-free/FreeSans.ttf",
        };
        for (size_t i = 0; i < ARRAY_LENGTH(linux_fonts); ++i) {
            if (FileExists(linux_fonts[i])) {
                font_path = linux_fonts[i];
                break;
            }
        }
    }
#endif
    if (font_path != NULL) {
        env->font = tkbc_load_font_international(font_path);
    }
#endif
    if (!IsFontValid(env->font)) {
        env->font = GetFontDefault();
    } else {
        env->needs_font_free = true;
    }
#ifdef TKBC_SERVER
    env->font = GetFontDefault();
#endif

    env->box_height = 80;
    env->keymaps_interaction_rec_number = -1;
    // The script menu keeps the anchor of its multi selection in this field,
    // -1 denotes that no shift click has an origin yet.
    env->script_menu_selection_anchor = -1;
    // Same for the audio menu on the right side of the screen.
    env->audio_menu_selection_anchor = -1;

    env->case_insensitive_search = true;
    env->keymaps_search_input.selection_start = SIZE_MAX;
    env->keymaps_search_input.shadow_text = "Search:";
    env->keymaps_search_input.spacing = 4;
    env->keymaps_search_input.font = env->font;
    env->keymaps_search_input.text_color = TKBC_UI_BLACK;
    // The color picker text lives directly in its space backed input, no
    // extra allocation.
    env->color_picker_input.selection_start = SIZE_MAX;
    env->color_picker_input.spacing = 4;
    tkbc_text_input_init(&env->color_picker_input, &env->color_picker_input_space, "");
    env->color_picker_input.shadow_text = "008080FF";
    env->color_picker_input.char_allowed = tkbc_is_hex_color_codepoint;
    env->color_picker_input.max_char = HEX_COLOR_LENGTH;
    env->color_picker_input.font = env->font;
    env->color_picker_input.text_color = TKBC_UI_BLACK;

    env->max_favorite_colors = 4;
    for (size_t i = 0; i < env->max_favorite_colors; i++) {
        tkbc_dap(&env->favorite_colors, BLANK);
    }

    env->last_selected_color = tkbc_uint32_t_to_color(0x008080FF);

#define estimated_script_count 10
#define SCIRPT_CREATION_INIT_SIZE (1024 * 1024)

    // space_init_capacity(&env->id_space, SCIRPT_CREATION_INIT_SIZE);

    // Due to upscaling 32MB is not enough any more so there is at least 40MB needed so we set it to 64MB to have plenty
    // of room before the allocations become slower.
    space_init_capacity(&env->scratch_buf_script.space, SCIRPT_CREATION_INIT_SIZE * 64);
    return env;
}

/**
 * @brief Keeps the camera centered on the current window size. The offset is
 * the screen point the camera target is drawn at, so it has to follow window
 * resizes to keep panning and zooming predictable.
 *
 * @param camera The camera of the kite scene.
 * @param width The current window width.
 * @param height The current window height.
 */
void tkbc_camera_sync_viewport(Camera2D *camera, size_t width, size_t height) {
    assert(camera);
    camera->offset = (Vector2){width / 2.0f, height / 2.0f};
}

/**
 * @brief Converts a screen position into scene coordinates without depending
 * on raylib runtime functions, so this stays usable in server builds.
 *
 * @param screen The position in window pixels.
 * @param camera The camera of the kite scene.
 * @return The corresponding position in scene coordinates.
 */
static Vector2 tkbc_camera_screen_to_world(Vector2 screen, const Camera2D *camera) {
    return (Vector2){
        (screen.x - camera->offset.x) / camera->zoom + camera->target.x,
        (screen.y - camera->offset.y) / camera->zoom + camera->target.y,
    };
}

/**
 * @brief The function allocates the memory for a kite and its corresponding
 * state and gives back the new initialized state structure.
 *
 * @return state The new allocated state.
 */
Kite_State tkbc_init_kite(void) {
    Kite_State state = {0};
    state.kite = malloc(sizeof(*state.kite));
    if (state.kite == NULL) {
        tkbc_fprintf(stderr, "ERROR", "No more memory can be allocated.\n");
        abort();
    }
    memset(state.kite, 0, sizeof(*state.kite));

    tkbc_set_kite_state_defaults(&state);
    // Every new kite starts out respected by the ENTER start position; the
    // user can uncheck it in the kite order popup. This is deliberately not
    // part of tkbc_set_kite_state_defaults() so a hard reset (ENTER) does
    // not silently re-check kites the user unchecked.
    state.is_start_position_selected = true;
    state.is_record_enabled = true;
    tkbc_set_kite_defaults(state.kite, true);

    int viewport_padding = state.kite->width > state.kite->height ? state.kite->width / 2 : state.kite->height;

    Vector2 start_pos = {.y = tkbc_get_screen_height() - 2 * viewport_padding, .x = state.kite->center.x};
    tkbc_kite_update_position(state.kite, &start_pos);

    return state;
}

/**
 * @brief The function frees the memory for the given env state.
 *
 * @param env The global state of the application.
 */
void tkbc_destroy_env(Env *env) {

    if (env->keymaps.elements) {
        free(env->keymaps.elements);
        env->keymaps.elements = NULL;
    }

    space_free_space(&env->keymaps_search_input_space);
    space_free_space(&env->color_picker_input_space);
    free(env->favorite_colors.elements);
    env->favorite_colors.elements = NULL;
    free(env->pending_script_deletes.elements);
    env->pending_script_deletes.elements = NULL;
    env->pending_script_deletes.count = 0;
    env->pending_script_deletes.capacity = 0;
    free(env->pending_script_updates.elements);
    env->pending_script_updates.elements = NULL;
    env->pending_script_updates.count = 0;
    env->pending_script_updates.capacity = 0;
    free(env->script_executions.elements);
    env->script_executions.elements = NULL;
    env->script_executions.count = 0;
    env->script_executions.capacity = 0;
    free(env->pending_script_execution_adds.elements);
    env->pending_script_execution_adds.elements = NULL;
    env->pending_script_execution_adds.count = 0;
    env->pending_script_execution_adds.capacity = 0;
    free(env->pending_script_execution_removes.elements);
    env->pending_script_execution_removes.elements = NULL;
    env->pending_script_execution_removes.count = 0;
    env->pending_script_execution_removes.capacity = 0;
    tkbc_live_editor_clear_actions(env);
    space_free_space(&env->live_editor.actions_space);
    space_free_space(&env->live_editor.ui_space);
    space_free_space(&env->live_editor.input_space);
    // Every track owns its buffers in its per-track space; freeing the space
    // releases the encoded audio, the name and the path in one call.
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        space_free_space(&env->music_tracks.elements[i].space);
    }
    // The elements array itself is owned by the collection space.
    space_free_space(&env->music_tracks.space);
    env->music_tracks.elements = NULL;
    env->music_tracks.count = 0;
    env->music_tracks.capacity = 0;
    free(env->pending_music_deletes.elements);
    env->pending_music_deletes.elements = NULL;
    env->pending_music_deletes.count = 0;
    env->pending_music_deletes.capacity = 0;
    free(env->script_file_name);
    env->script_file_name = NULL;
    free(env->vanilla_kite);
    env->vanilla_kite = NULL;
    tkbc_destroy_kite_array(&env->kite_array);
    tkbc_destroy_kite_array(&env->ghost_kites);

    if (env->needs_font_free) {
        UnloadFont(env->font);
    }
    space_free_space(&env->_id_space);
    space_free_space(&env->scratch_buf_script.space);
    space_free_space(&env->scratch_buf_script.upscale_space);
    for (size_t i = 0; i < env->scripts.count; ++i) {
        space_free_space(&env->scripts.elements[i].space);
        space_free_space(&env->scripts.elements[i].upscale_space);
    }
    space_free_space(&env->_scripts_space);
    space_free_tspace();

    free(env);
    env = NULL;
}

/**
 * @brief The function frees the memory for the given kite state.
 *
 * @param state The current state of a kite.
 */
void tkbc_destroy_kite(Kite_State *state) {
    free(state->kite);
    state->kite = NULL;
    state = NULL;
}

/**
 * @brief The function frees all the kites that are registered in the given
 * kite_array.
 *
 * @param kite_states The given kite array.
 */
void tkbc_destroy_kite_array(Kite_States *kite_states) {
    for (size_t i = 0; i < kite_states->count; ++i) {
        free(kite_states->elements[i].kite);
        kite_states->elements[i].kite = NULL;
    }
    free(kite_states->elements);
    kite_states->elements = NULL;
    orbit_free(&kite_states->id_index);
    kite_states->id_index_enabled = false;
}

/**
 * @brief Rebuilds the kite_id -> elements[] slot hash index from scratch.
 * The first occurrence of an id wins, matching a linear scan from slot 0.
 *
 * @param kite_array The kite array whose index should be rebuilt.
 */
void tkbc_kite_array_index_rebuild(Kite_States *kite_array) {
    if (!kite_array) {
        return;
    }
    // orbit.h only frees through allocator.free; its default alloc has no
    // matching free, so wire both explicitly to avoid leaking table memory.
    if (!kite_array->id_index.allocator.free) {
        kite_array->id_index.allocator.alloc = orbit_alloc;
        kite_array->id_index.allocator.free = orbit_dealloc;
    }
    orbit_free(&kite_array->id_index);
    for (size_t i = 0; i < kite_array->count; ++i) {
        Id kite_id = kite_array->elements[i].kite_id;
        if (orbit_get(&kite_array->id_index, kite_id) == NULL) {
            orbit_put(&kite_array->id_index, kite_id, i);
        }
    }
}

/**
 * @brief Appends a kite state to the array and keeps the id hash index in sync.
 *
 * @param kite_array The kite array to append to.
 * @param state The kite state to append (its kite_id must already be set).
 */
void tkbc_kite_array_append(Kite_States *kite_array, Kite_State state) {
    if (!kite_array) {
        return;
    }
    if (kite_array->id_index_enabled && kite_array->id_index.count != kite_array->count) {
        tkbc_kite_array_index_rebuild(kite_array);
    }
    tkbc_dap(kite_array, state);
    if (kite_array->id_index_enabled) {
        orbit_put(&kite_array->id_index, state.kite_id, kite_array->count - 1);
    }
}

/**
 * @brief Truncates the kite array to new_count and keeps the id hash index in sync.
 *
 * @param kite_array The kite array to truncate.
 * @param new_count The number of elements to keep (must be <= kite_array->count).
 */
void tkbc_kite_array_truncate(Kite_States *kite_array, size_t new_count) {
    if (!kite_array || new_count >= kite_array->count) {
        return;
    }
    kite_array->count = new_count;
    if (kite_array->id_index_enabled) {
        tkbc_kite_array_index_rebuild(kite_array);
    }
}

/**
 * @brief Finds a kite state by id in O(1) using the hash index. For auxiliary
 * arrays without an index (e.g. temporary bake states), or when raw appends
 * made the index go out of sync, it falls back to a linear scan / rebuild.
 *
 * @param kite_array The kite array to search.
 * @param kite_id The id to look up.
 * @return The matching kite state, or NULL when no kite has that id.
 */
Kite_State *tkbc_kite_array_find_by_id(Kite_States *kite_array, Id kite_id) {
    if (!kite_array || !kite_array->elements || kite_array->count == 0) {
        return NULL;
    }
    if (!kite_array->id_index_enabled) {
        for (size_t i = 0; i < kite_array->count; ++i) {
            if (kite_array->elements[i].kite_id == kite_id) {
                return &kite_array->elements[i];
            }
        }
        return NULL;
    }
    if (kite_array->id_index.count != kite_array->count) {
        tkbc_kite_array_index_rebuild(kite_array);
    }
    size_t *slot = orbit_get(&kite_array->id_index, kite_id);
    if (!slot || *slot >= kite_array->count || kite_array->elements[*slot].kite_id != kite_id) {
        return NULL;
    }
    return &kite_array->elements[*slot];
}

/**
 * @brief The function removed all kites that are not script kites except the given kite id. The given kite_id is most
 * likely the client.kite_id.
 *
 * @param kite_array The array that holds all the ktie_states that should be inspected.
 * @param kite_id The kite state that should not be removed.
 */
void tkbc_remove_non_script_kites_except(Kite_States *kite_array, size_t kite_id) {
    if (kite_array == NULL) {
        return;
    }

    for (size_t i = 0; i < kite_array->count;) {
        Kite_State *state = &kite_array->elements[i];
        if (state->is_script_kite || state->kite_id == kite_id) {
            ++i;
            continue;
        }

        Kite_State ks_temp = kite_array->elements[i];
        kite_array->elements[i] = kite_array->elements[kite_array->count - 1];
        kite_array->elements[kite_array->count - 1] = ks_temp;
        free(kite_array->elements[kite_array->count - 1].kite);
        kite_array->elements[kite_array->count - 1].kite = NULL;
        kite_array->count -= 1;
    }
    if (kite_array->id_index_enabled) {
        tkbc_kite_array_index_rebuild(kite_array);
    }
}

/**
 * @brief The function can be used to remove a kite from the given list by the
 * given kite_id with guaranty that the array order stays stable.
 *
 * @param kite_array The list of kite Kite_State that should may contain the
 * kite.
 * @param kite_id The id of the kite that should be removed.
 * @return True if the kite is removed successfully, otherwise false.
 */
bool tkbc_remove_ordered_kite_from_list(Kite_States *kite_array, size_t kite_id) {
    if (kite_array == NULL) {
        return false;
    }
    for (size_t i = 0; i < kite_array->count; ++i) {
        if (kite_array->elements[i].kite_id == kite_id) {
            free(kite_array->elements[i].kite);
            kite_array->elements[i].kite = NULL;

            if (i + 1 < kite_array->count) {
                size_t n = kite_array->count - i - 1;
                memmove(&kite_array->elements[i], &kite_array->elements[i + 1], n * sizeof(*kite_array->elements));
            }

            kite_array->count -= 1;
            if (kite_array->id_index_enabled) {
                tkbc_kite_array_index_rebuild(kite_array);
            }
            return true;
        }
    }
    return false;
}

/**
 * @brief The function can be used to remove a kite from the given list by the
 * given kite_id with no guaranty that the array order stays stable.
 *
 * @param kite_array The list of kite Kite_State that should may contain the
 * kite.
 * @param kite_id The id of the kite that should be removed.
 * @return True if the kite is removed successfully, otherwise false.
 */
bool tkbc_remove_unordered_kite_from_list(Kite_States *kite_array, size_t kite_id) {
    if (kite_array == NULL) {
        return false;
    }
    for (size_t i = 0; i < kite_array->count; ++i) {
        if (kite_array->elements[i].kite_id == kite_id) {
            Kite_State ks_temp = kite_array->elements[i];
            kite_array->elements[i] = kite_array->elements[kite_array->count - 1];
            kite_array->elements[kite_array->count - 1] = ks_temp;
            free(kite_array->elements[kite_array->count - 1].kite);
            kite_array->elements[kite_array->count - 1].kite = NULL;
            kite_array->count -= 1;
            if (kite_array->id_index_enabled) {
                orbit_delete(&kite_array->id_index, kite_id);
                if (i < kite_array->count) {
                    orbit_put(&kite_array->id_index, kite_array->elements[i].kite_id, i);
                }
            }
            return true;
        }
    }
    return false;
}

/**
 * @brief Moves the kite at from_index to to_index, shifting the kites in
 * between by one slot. The relative order of all other kites stays unchanged.
 *
 * @param kite_array The kite array that should be reordered.
 * @param from_index The current index of the kite that should be moved.
 * @param to_index The index the kite should end up at.
 * @return True if the kite was moved (or already sits at to_index), otherwise
 * false for a NULL array or an out of range index.
 */
bool tkbc_kite_array_move(Kite_States *kite_array, size_t from_index, size_t to_index) {
    if (kite_array == NULL || from_index >= kite_array->count || to_index >= kite_array->count) {
        return false;
    }
    if (from_index == to_index) {
        return true;
    }

    Kite_State moved = kite_array->elements[from_index];
    if (from_index < to_index) {
        memmove(&kite_array->elements[from_index], &kite_array->elements[from_index + 1],
                (to_index - from_index) * sizeof(*kite_array->elements));
    } else {
        memmove(&kite_array->elements[to_index + 1], &kite_array->elements[to_index],
                (from_index - to_index) * sizeof(*kite_array->elements));
    }
    kite_array->elements[to_index] = moved;
    if (kite_array->id_index_enabled) {
        tkbc_kite_array_index_rebuild(kite_array);
    }
    return true;
}

/**
 * @brief Applies a complete kite order (as sent over the network or built
 * from the kite order popup) to the given kite array. The kites named in
 * kite_ids end up in exactly that order and receive the matching
 * is_start_position_selected and is_active (visibility) flags. Kites that
 * are not named keep their relative order behind the named ones and keep
 * their current flags, so a slightly outdated list only loses the named
 * order, never a kite. Unknown or duplicated ids in the list are ignored.
 *
 * @param kite_array The kite array that should be reordered.
 * @param kite_ids The kite ids in the new order.
 * @param is_start_position_selected The start-position flag per kite id.
 * @param is_active The visibility flag per kite id.
 * @param count The amount of entries in kite_ids/is_start_position_selected/is_active.
 */
void tkbc_kite_array_apply_order(Kite_States *kite_array, const size_t *kite_ids,
                                 const bool *is_start_position_selected, const bool *is_active, size_t count) {
    if (kite_array == NULL || kite_array->count == 0 || count == 0 || kite_ids == NULL ||
        is_start_position_selected == NULL || is_active == NULL) {
        return;
    }

    const size_t total = kite_array->count;
    Kite_State *reordered = malloc(total * sizeof(*reordered));
    bool *placed = calloc(total, sizeof(*placed));
    if (reordered == NULL || placed == NULL) {
        tkbc_fprintf(stderr, "ERROR", "The allocation has failed in: %s: %d: %s\n", __FILE__, __LINE__,
                     strerror(errno));
        free(reordered);
        free(placed);
        return;
    }

    size_t out = 0;
    for (size_t i = 0; i < count; ++i) {
        for (size_t k = 0; k < total; ++k) {
            if (!placed[k] && kite_array->elements[k].kite_id == kite_ids[i]) {
                placed[k] = true;
                reordered[out] = kite_array->elements[k];
                reordered[out].is_start_position_selected = is_start_position_selected[i];
                reordered[out].is_active = is_active[i];
                out += 1;
                break;
            }
        }
    }
    for (size_t k = 0; k < total; ++k) {
        if (!placed[k]) {
            reordered[out] = kite_array->elements[k];
            out += 1;
        }
    }

    memcpy(kite_array->elements, reordered, total * sizeof(*reordered));
    free(reordered);
    free(placed);
    if (kite_array->id_index_enabled) {
        tkbc_kite_array_index_rebuild(kite_array);
    }
}

/**
 * @brief Counts the kites that tkbc_kite_array_start_position() will place:
 * the active kites whose start-position checkbox is set.
 *
 * @param kite_states The kite array to inspect.
 * @return The amount of kites respected by the start position calculation.
 */
size_t tkbc_get_start_position_kite_count(const Kite_States *kite_states) {
    if (kite_states == NULL) {
        return 0;
    }
    size_t result = 0;
    for (size_t i = 0; i < kite_states->count; ++i) {
        if (kite_states->elements[i].is_active && kite_states->elements[i].is_start_position_selected) {
            result += 1;
        }
    }
    return result;
}

/**
 * @brief The function removes the ghost at the given index from the ghost array.
 *
 * @param env The global state of the application.
 * @param index The index of the ghost that should be removed.
 */
void tkbc_remove_ghost_at(Env *env, size_t index) {
    if (!env || index >= env->ghost_kites.count) {
        return;
    }

    Kite_State temp = env->ghost_kites.elements[index];
    env->ghost_kites.elements[index] = env->ghost_kites.elements[env->ghost_kites.count - 1];
    env->ghost_kites.elements[env->ghost_kites.count - 1] = temp;

    free(env->ghost_kites.elements[env->ghost_kites.count - 1].kite);
    env->ghost_kites.elements[env->ghost_kites.count - 1].kite = NULL;
    env->ghost_kites.count -= 1;
}

/**
 * @brief The function creates or updates the ghost of a remote client edit for
 * the given target kite. Every remote client gets its own ghost.
 *
 * @param env The global state of the application.
 * @param target The original script kite that is mirrored.
 * @param source_kite_id The kite id of the remote client that produced the edit.
 * @param x The remote x value of the kite center.
 * @param y The remote y value of the kite center.
 * @param angle The remote angle of the kite.
 * @return The created or updated ghost state.
 */
Kite_State *tkbc_update_or_create_ghost_kite(Env *env, Kite_State *target, int64_t source_kite_id, float x, float y,
                                             float angle) {
    assert(env);
    assert(target);

    Kite_State *ghost = NULL;
    for (size_t i = 0; i < env->ghost_kites.count; ++i) {
        Kite_State *candidate = &env->ghost_kites.elements[i];
        if (candidate->is_ghost && candidate->ghost_target_kite_id == target->kite_id &&
            candidate->ghost_source_kite_id == source_kite_id) {
            ghost = candidate;
            break;
        }
    }

    if (ghost == NULL) {
        Kite_State new_ghost = tkbc_init_kite();
        new_ghost.is_ghost = true;
        new_ghost.ghost_target_kite_id = target->kite_id;
        new_ghost.ghost_source_kite_id = source_kite_id;
        new_ghost.is_active = true;
        tkbc_dap(&env->ghost_kites, new_ghost);
        ghost = &env->ghost_kites.elements[env->ghost_kites.count - 1];
    }

    // Keep the appearance in sync with the original kite while the position and
    // angle always come from the remote client.
    *ghost->kite = *target->kite;
    ghost->is_kite_reversed = target->is_kite_reversed;
    ghost->is_script_kite = target->is_script_kite;
    ghost->is_active = true;
    ghost->kite->center.x = x;
    ghost->kite->center.y = y;
    ghost->kite->angle = angle;
    tkbc_kite_update_internal(ghost->kite);

    return ghost;
}

/**
 * @brief The function removes all ghost kites.
 *
 * @param env The global state of the application.
 */
void tkbc_clear_ghost_kites(Env *env) {
    if (!env) {
        return;
    }

    while (env->ghost_kites.count > 0) {
        tkbc_remove_ghost_at(env, env->ghost_kites.count - 1);
    }
}

/**
 * @brief The function removes all ghosts that mirror the given target kite.
 *
 * @param env The global state of the application.
 * @param target_kite_id The kite id of the original kite.
 */
void tkbc_clear_ghost_kites_for_target(Env *env, size_t target_kite_id) {
    if (!env) {
        return;
    }

    for (size_t i = env->ghost_kites.count; i > 0; --i) {
        if (env->ghost_kites.elements[i - 1].ghost_target_kite_id == target_kite_id) {
            tkbc_remove_ghost_at(env, i - 1);
        }
    }
}

/**
 * @brief The function removes all ghosts that were produced by the given
 * remote client.
 *
 * @param env The global state of the application.
 * @param source_kite_id The kite id of the remote client.
 */
void tkbc_clear_ghost_kites_for_source(Env *env, int64_t source_kite_id) {
    if (!env) {
        return;
    }

    for (size_t i = env->ghost_kites.count; i > 0; --i) {
        if (env->ghost_kites.elements[i - 1].ghost_source_kite_id == source_kite_id) {
            tkbc_remove_ghost_at(env, i - 1);
        }
    }
}

/**
 * @brief The function removes the ghost that belongs to the given target and
 * remote source pair. Other sources of the same target and other targets stay
 * untouched.
 *
 * @param env The global state of the application.
 * @param target_kite_id The kite id of the original kite.
 * @param source_kite_id The kite id of the remote client.
 */
void tkbc_clear_ghost_kites_for_target_and_source(Env *env, size_t target_kite_id, int64_t source_kite_id) {
    if (!env) {
        return;
    }

    for (size_t i = env->ghost_kites.count; i > 0; --i) {
        Kite_State *ghost = &env->ghost_kites.elements[i - 1];
        if (ghost->ghost_target_kite_id == target_kite_id && ghost->ghost_source_kite_id == source_kite_id) {
            tkbc_remove_ghost_at(env, i - 1);
        }
    }
}

/**
 * @brief This function calculates the start positions for all active kites.
 *
 * @param env The global state of the application.
 * @param kite_states The kite_states to consider.
 * @param window_width The width of the window.
 * @param window_height The height of the window.
 * @return The calculated first position of the kite row.
 */
Vector2 tkbc_calculate_start_position(Env *env, Kite_States *kite_states, size_t window_width, size_t window_height) {
    float kite_width = env->vanilla_kite->width;
    float kite_height = env->vanilla_kite->height;
    float viewport_padding = kite_width > kite_height ? kite_width / 2.0f : kite_height;

    // Only the kites respected by the start position take part in the row,
    // so the row is centered for exactly the kites that will be moved.
    size_t count = tkbc_get_start_position_kite_count(kite_states);

    return (Vector2){
        .x = window_width / 2.0f + count * kite_width - kite_width,
        .y = window_height - 2 * viewport_padding,
    };
}

/**
 * @brief The function computes the spaced start positions for the kite_array
 * and set the kites back to the default state values.
 *
 * @param env The global state of the application.
 * @param kite_states The given kite array.
 * @param window_width The width of the window.
 * @param window_height The height of the window.
 * @param set_defaults If the defaults of a kite should be set.
 */
void tkbc_kite_array_start_position(Env *env, Kite_States *kite_states, size_t window_width, size_t window_height,
                                    bool set_defaults) {
    Vector2 start_pos = tkbc_calculate_start_position(env, kite_states, window_width, window_height);
    for (size_t i = 0; i < kite_states->count; ++i) {
        // Kites whose start-position checkbox is unset are left completely
        // untouched: no reset to defaults and no new position.
        if (kite_states->elements[i].is_active && kite_states->elements[i].is_start_position_selected) {
            if (set_defaults) {
                tkbc_set_kite_state_defaults(&kite_states->elements[i]);
                kite_states->elements[i].is_active = true;
                tkbc_set_kite_defaults(kite_states->elements[i].kite, false);
            }
            tkbc_center_rotation(kite_states->elements[i].kite, &start_pos, 0);
            start_pos.x -= 2 * env->vanilla_kite->width;
        }
    }
}

// This is a little bit UI handling so the server should not use that
#ifndef TKBC_SERVER
/**
 * @brief The function handles the drag and dropped files.
 *
 * @param env The global state of the application.
 */
void tkbc_file_handler(Env *env) {
    bool kite_design_upload_attempted = false;

    if (IsFileDropped()) {
        FilePathList file_path_list = LoadDroppedFiles();
        if (file_path_list.count == 0) {
            return;
        }
        char *file_path;
        for (size_t i = 0; i < file_path_list.count; ++i) {
            file_path = file_path_list.paths[i];
            tkbc_fprintf(stderr, "INFO", "FILE: PATH: %s\n", file_path);
            const char *extension = GetFileExtension(file_path);
            if (extension == NULL) {
                continue;
            }

            if (env->kite_design_upload_mode) {
                // Import every file of this drop as a kite design. Upload
                // mode is only left after the whole batch was processed
                // (see below), so several designs can be dropped at once.
                kite_design_upload_attempted = true;
                tkbc_import_kite_design_from_file(file_path, env->colorizer_111);
                continue;
            }

            if (strcmp(extension, ".kite") == 0) {
                if (env->script_file_name != NULL) {
                    free(env->script_file_name);
                    env->script_file_name = NULL;
                }
                env->script_file_name = strdup(file_path);
                if (env->script_file_name == NULL) {
                    tkbc_fprintf(stderr, "ERROR", "The allocation has failed in: %s: %d: %s\n", __FILE__, __LINE__,
                                 strerror(errno));
                }
                tkbc_script_parser(env);
            } else if (strcmp(extension, ".c") == 0 || strcmp(extension, ".h") == 0) {

                TCCState *tcc = tcc_new();
                // The TCC runtime is embedded in this executable. Extract it
                // once and let this state find it before any other path.
                tkbc_tcc_add_embedded_runtime(tcc);
                tcc_set_backtrace_func(tcc, NULL, tkbc_tcc_bt_func);

                tcc_set_error_func(tcc, NULL, tkbc_error_func);

                int ok = tcc_set_output_type(tcc, TCC_OUTPUT_MEMORY);
                if (ok == -1) {
                    tkbc_fprintf(stderr, "ERROR", "Could not set output type to tcc: %s: %d\n", __FILE__, __LINE__);
                }
                ok = tcc_set_options(tcc, "-Wall -Wextra -std=c11");
                if (ok == -1) {
                    tkbc_fprintf(stderr, "ERROR", "Could not set compiler options for tcc: %s: %d\n", __FILE__,
                                 __LINE__);
                }

                ok = tcc_set_options(tcc, "-Wl,-export-all-symbols");
                if (ok == -1) {
                    tkbc_fprintf(stderr, "ERROR", "Could not set compiler options for tcc: %s: %d\n", __FILE__,
                                 __LINE__);
                }

                ok = tcc_add_library(tcc, "m");
                if (ok == -1) {
                    tkbc_fprintf(stderr, "ERROR", "Could not add math lib: %s: %d\n", __FILE__, __LINE__);
                }

                Content content = {0};
                {
                    tkbc_dapc(&content, global_api_header_string, strlen(global_api_header_string));
                    tkbc_dap(&content, '\n');
                }
                if (tkbc_read_entire_file(file_path, &content) < 0) {
                    tkbc_fprintf(stderr, "ERROR", "Could not read: %s\n", file_path);
                } else {
                    tkbc_dap(&content, '\0');
                    ok = tcc_compile_string(tcc, content.elements);

                    if (ok == -1) {
                        tkbc_fprintf(stderr, "ERROR", "Could not compile: %s in %s: %d\n", file_path, __FILE__,
                                     __LINE__);
                    } else {

#define X(ret, name, ...) tcc_add_symbol(tcc, #name, name);
                        LIST_OF_API
                        LIST_OF_TEAM_API
#undef X

                        ok = tcc_relocate(tcc);
                        if (ok == -1) {
                            tkbc_fprintf(stderr, "ERROR", "Could realloc symbols for: %s in %s: %d\n", file_path,
                                         __FILE__, __LINE__);
                        } else {
                            const char *symbol_name = "tkbc__script_input";
                            void *symbol = tcc_get_symbol(tcc, symbol_name);
                            if (!symbol) {
                                tkbc_fprintf(stderr, "ERROR",
                                             "Could not get entry symbol %s for script: %s in %s: %d\n", symbol_name,
                                             file_path, __FILE__, __LINE__);
                            } else {
                                void (*tkbc__script_input_func)(Env *env) = symbol;
                                tkbc__script_input_func(env);
                            }
                        }
                    }
                }

                if (content.elements) {
                    free(content.elements);
                }
                tcc_delete(tcc);

            } else {
                // Every valid sound file becomes its own track. Load the music
                // into memory so the client can share it over the network and
                // the server can distribute it to every other client.
                tkbc_music_load_from_file(env, file_path);
            }
        }

        if (kite_design_upload_attempted) {
            env->kite_design_upload_mode = false;
        }

        UnloadDroppedFiles(file_path_list);
    }
}
#endif

/**
 * @brief This function checks if the given point intersect with the kite structure.
 *
 * For a dual line kite the point is transformed into the texture's local
 * coordinates (the same axes used to draw the texture) and the texture
 * pixel at that position is tested instead: the point hits only if that
 * pixel's alpha is bigger than 0. Points outside the drawn texture rect
 * therefore miss, even if they are inside the geometric kite structure.
 * If the texture cannot be resolved, the geometric check below is used.
 *
 * @param point The point to check for collision.
 * @param kite The kite that is possibly intersecting.
 * @param is_kite_reversed Whether the kite's texture is drawn mirrored.
 * @return True if the point intersects the kite structure, otherwise false.
 */
bool tkbc_check_collision_point_kite(Vector2 point, Kite *kite, bool is_kite_reversed) {
    if (kite->is_dual_line) {
        Asset *asset = tkbc_find_asset_from_id(kite->texture_id);
        if (asset != NULL && asset->type == ASSETS_KITE_DESIGN) {
            Kite_Image kite_image = asset->as.kite_image;
            Image image = kite_image.normal;

            if (image.width > 0 && image.height > 0 && image.data != NULL && kite->width > 0) {
                const float phi = (PI * kite->angle / 180);
                const float cosphi = cosf(phi);
                const float sinphi = sinf(phi);
                Vector2 rel = {point.x - kite->center.x, point.y - kite->center.y};
                // Local texture axes in world space, as used when drawing:
                // along the leading edge and down towards the bottom.
                float along = rel.x * cosphi - rel.y * sinphi;
                float down = rel.x * sinphi + rel.y * cosphi;

                float drawn_width = kite->width;
                float drawn_height = drawn_width * (float) image.height / (float) image.width;
                if (along < -drawn_width / 2 || along >= drawn_width / 2 || down < 0 || down >= drawn_height) {
                    return false;
                }

                float scale = drawn_width / (float) image.width;
                int pixel_x = (int) tkbc_clamp(floorf((along + drawn_width / 2) / scale), 0, (float) (image.width - 1));
                int pixel_y = (int) tkbc_clamp(floorf(down / scale), 0, (float) (image.height - 1));
                if (is_kite_reversed) {
                    // The texture is drawn mirrored, so mirror the pixel.
                    pixel_x = image.width - 1 - pixel_x;
                }

                bool temporary_decode = false;
                if (image.format == TKBC_IMAGE_FORMAT_COMPRESSED_PNG) {
                    if (kite_image.compressed_size <= 0) {
                        // Cannot decode the texture, fall through to the
                        // geometric check below.
                        goto geometric_check;
                    }
                    image = LoadImageFromMemory(".png", image.data, kite_image.compressed_size);
                    if (!IsImageValid(image)) {
                        goto geometric_check;
                    }
                    temporary_decode = true;
                }

                bool hit = GetImageColor(image, pixel_x, pixel_y).a > 0;
                if (temporary_decode) {
                    UnloadImage(image);
                }
                return hit;
            }
        }
    }

geometric_check:
    return CheckCollisionPointRec(point, kite->rec) ||
           CheckCollisionPointTriangle(point, kite->left.v1, kite->left.v2, kite->left.v3) ||
           CheckCollisionPointTriangle(point, kite->right.v1, kite->right.v2, kite->right.v3);
}

/**
 * @brief The function sets all the internal properties of a kite including
 * position, speed, colors, dimensions, and scale. The internal geometric
 * points are recalculated after setting the values.
 *
 * @param kite The kite to configure.
 * @param fly_speed The flying speed of the kite.
 * @param turn_speed The turning speed of the kite.
 * @param body_color The color of the kite body.
 * @param top_color The color of the kite leading edge.
 * @param overlap The overlap distance between kite parts.
 * @param inner_space The inner space between kite parts.
 * @param spread The overlap of the top leading edge to the side.
 * @param width The base width of the kite.
 * @param height The base height of the kite.
 * @param angle The rotation angle in degrees.
 * @param center The center position of the kite.
 * @param scale The scale factor for the kite.
 */
void tkbc_set_kite_internals(Kite *kite, float fly_speed, float turn_speed, Color body_color, Color top_color,
                             float overlap, float inner_space, float spread, float width, float height, float angle,
                             Vector2 center, float scale) {
    kite->center = center;

    kite->fly_speed = fly_speed;
    kite->turn_speed = turn_speed;
    kite->body_color = body_color;
    kite->top_color = top_color;

    kite->overlap = overlap;
    kite->inner_space = inner_space;
    kite->spread = spread;

    kite->width = width;
    kite->height = height;
    kite->scale = scale;

    kite->overlap *= kite->scale;
    kite->inner_space *= kite->scale;
    kite->spread *= kite->scale;
    kite->width *= kite->scale * 2;

    kite->angle = 0;
    tkbc_kite_update_internal(kite);

    // The computation is correct because of the previous given angle = 0.
    kite->height = fabsf(kite->left.v1.y - kite->left.v2.y);
    kite->angle = angle;
}

/**
 * @brief The function sets all the internal defaults of the kite and computes
 * the internal corner points of the kite.
 *
 * @param kite The kite that is going to be modified.
 * @param is_generated Chooses the information if the function is called by a
 * generator or as a reset of the values.
 */
void tkbc_set_kite_defaults(Kite *kite, bool is_generated) {
    if (is_generated) {
        kite->center.x = tkbc_get_screen_width() / 2.0f;
        kite->center.y = tkbc_get_screen_height() / 2.0f;
    }

    float fly_speed = 30;
    float turn_speed = 30;
    Color top_color = DARKGRAY;
    Color body_color = TEAL;
    float overlap = 8.0f;
    float inner_space = 20.f;

    float spread = 0.2f;

    float width = 20.0f;
    float height = 0.0f;
    float scale = 3.0f;
    float angle = 0;

    Vector2 center;
    if (is_generated) {
        center.x = tkbc_get_screen_width() / 2.0f;
        center.y = tkbc_get_screen_height() / 2.0f;
        tkbc_set_kite_internals(kite, fly_speed, turn_speed, body_color, top_color, overlap, inner_space, spread, width,
                                height, angle, center, scale);
        tkbc_set_kite_texture_id(kite, _tkbc_get_asset_kite_design(IMAGE_CE_NG_1).id);

    } else {
        center = kite->center;
        // All fields in the Kite_Config should not be changed. So the user can manually modify them.
        tkbc_set_kite_internals(kite, fly_speed, turn_speed, kite->body_color, kite->top_color, overlap, inner_space,
                                spread, width, height, angle, center, scale);
    }

    kite->old_center = kite->center;
    kite->old_angle = kite->angle;
}

/**
 * @brief The function sets all the default settings for a kite.
 *
 * @param state The kite state for which the values will be changed to
 * defaults.
 */
void tkbc_set_kite_state_defaults(Kite_State *state) {

    state->is_active = false;
    state->is_kite_input_handler_active = false;
    state->fly_velocity = 10;
    state->turn_velocity = 10;
    state->is_center_rotation = false;
    state->is_fixed_rotation = false;
    state->interrupt_movement = false;
    state->interrupt_smoothness = false;
    state->is_mouse_control = true;
}

// ===========================================================================
// ========================== KITE POSITION ==================================
// ===========================================================================

/**
 * @brief The function updates all the internal geometric values according to
 * the current set position and angle. This can be used to set the internal
 * position and angle and then update the rest of the geometric values that
 * are responsible for the kite shape.
 *
 * @param kite The kite that is going to be modified.
 */
void tkbc_kite_update_internal(Kite *kite) {

    tkbc_center_rotation(kite, NULL, kite->angle);
}

/**
 * @brief The function updates the scale of the kite and recalculates all
 * internal geometric values.
 *
 * @param kite The kite to update.
 * @param scale The new scale factor for the kite.
 */
void tkbc_kite_update_scale(Kite *kite, float scale) {
    tkbc_set_kite_internals(kite, kite->fly_speed, kite->turn_speed, kite->body_color, kite->top_color, kite->overlap,
                            kite->inner_space, kite->spread, kite->width, kite->height, kite->angle, kite->center,
                            scale);
}

/**
 * @brief The function updates all the internal values according to the new
 position with the current angle. This can be used in terms of positioning
 * the kite and for updating the (internal) geometric
 * values that are responsible for the kite shape.
 *
 * @param kite The kite that is going to be modified.
 * @param position The new position for the kite at the center of the leading
 * edge or NULL for internal center position of the kite structure.
 */
void tkbc_kite_update_position(Kite *kite, const Vector2 *position) {
    tkbc_center_rotation(kite, position, kite->angle);
}

/**
 * @brief The function updates all the internal values according to the new
 * angle with the current position. This can be used to update the angle and
 * set the values for the (internal) geometric shape of the kite.
 *
 * @param kite The kite that is going to be modified.
 * @param center_deg_rotation The rotation of the kite that is set to the
 * given rotation.
 */
void tkbc_kite_update_angle(Kite *kite, float center_deg_rotation) {
    tkbc_center_rotation(kite, NULL, center_deg_rotation);
}

/**
 * @brief Returns the distance from the kite's center (the top-center of its
 * texture) down to the bottom-center of the texture for a dual line kite.
 * This is the drawn texture height, i.e. the same height the texture drawing
 * used to be offset by. Falls back to kite->height when the texture asset
 * cannot be resolved. Returns 0 for non dual line kites.
 *
 * @param kite The kite to get the pivot height for.
 * @return The pivot height in world units, 0 for non dual line kites.
 */
float tkbc_dual_line_pivot_height(const Kite *kite) {
    if (!kite->is_dual_line) {
        return 0.0f;
    }

    if (!tkbc_uuid_is_nil(kite->texture_id)) {
        Asset *asset = tkbc_find_asset_from_id(kite->texture_id);
        if (asset != NULL && asset->type == ASSETS_KITE_DESIGN && asset->as.kite_image.normal.width > 0) {
            return kite->width * (float) asset->as.kite_image.normal.height / (float) asset->as.kite_image.normal.width;
        }
    }

    return kite->height;
}

/**
 * @brief Returns the offset from the top-center of a kite to a point height
 * units below it, following the kite's downward direction at the given angle.
 *
 * @param angle_deg The kite angle in degrees.
 * @param height The distance from the top-center in world units.
 * @return The offset vector from the top-center to the point below it.
 */
static Vector2 tkbc_dual_line_down_offset(float angle_deg, float height) {
    const float phi = (PI * angle_deg / 180);
    return (Vector2){height * sinf(phi), height * cosf(phi)};
}

/**
 * @brief Returns the bottom-center of a dual line kite's texture, i.e. the
 * point its tip and center rotations pivot around. For non dual line kites
 * this is the kite's center itself.
 *
 * @param kite The kite to get the bottom-center for.
 * @return The bottom-center of the kite in world coordinates.
 */
Vector2 tkbc_dual_line_bottom_center(const Kite *kite) {
    float height = tkbc_dual_line_pivot_height(kite);
    if (height == 0.0f) {
        return kite->center;
    }

    Vector2 down = tkbc_dual_line_down_offset(kite->angle, height);
    return (Vector2){kite->center.x + down.x, kite->center.y + down.y};
}

/**
 * @brief The function computes all the internal points for the kite and its
 * new position as well as the angle. This can be used in terms of positioning
 * the kite and rotating it or just for updating the (internal) geometric
 * values that are responsible for the kite shape.
 *
 * With an explicit position the kite is placed so that its center (the
 * top-center of the texture) is exactly at that position. With a NULL
 * position the kite only rotates: a non dual line kite rotates around its
 * center, while a dual line kite rotates around the bottom-center of its
 * texture, keeping that bottom point fixed and moving kite->center itself
 * accordingly. kite->center always stays the top-center either way.
 *
 * @param kite The kite that is going to be modified.
 * @param position The new position for the kite at the center of the leading
 * edge or NULL for internal center position of the kite structure.
 * @param center_deg_rotation The rotation of the kite that is set to the
 * given rotation.
 */
void tkbc_center_rotation(Kite *kite, const Vector2 *position, float center_deg_rotation) {
    Vector2 pos = {0};
    if (position != NULL) {
        pos.x = position->x;
        pos.y = position->y;
    } else {
        float dual_height = tkbc_dual_line_pivot_height(kite);
        if (dual_height != 0.0f) {
            // Rotate around the bottom-center: keep the old bottom point
            // fixed and shift the top-center by the change of the downward
            // offset between the old and the new angle.
            Vector2 old_down = tkbc_dual_line_down_offset(kite->angle, dual_height);
            Vector2 new_down = tkbc_dual_line_down_offset(center_deg_rotation, dual_height);
            pos.x = kite->center.x + old_down.x - new_down.x;
            pos.y = kite->center.y + old_down.y - new_down.y;
        } else {
            pos.x = kite->center.x;
            pos.y = kite->center.y;
        }
    }

    kite->center.x = pos.x;
    kite->center.y = pos.y;

    kite->angle = center_deg_rotation;
    const float cw = kite->width / 2.0f;
    const float is = kite->inner_space;
    const float o = kite->overlap;
    float length = cw + kite->spread;
    length = floorf(length);

    // The difference between the angle 0 and the default downward interpolation
    const float angle = 42;
    const float bl_angle = (PI * (360 - (90 - angle)) / 180);
    const float br_angle = (PI * (360 + (90 - angle)) / 180);
    const float phi = (PI * (kite->angle) / 180);

    const float cosphi = cosf(phi);
    const float sinphi = sinf(phi);

    // LEFT Triangle
    kite->left.v1.x = pos.x - cw * cosphi;
    kite->left.v1.y = pos.y + cw * sinphi;
    kite->left.v2.x = pos.x - is * cosf((phi - bl_angle));
    kite->left.v2.y = pos.y + is * sinf((phi - bl_angle));
    kite->left.v3.x = pos.x + o * cosphi;
    kite->left.v3.y = pos.y - o * sinphi;

    // RIGHT Triangle
    kite->right.v1.x = pos.x - o * cosphi;
    kite->right.v1.y = pos.y + o * sinphi;
    kite->right.v2.x = pos.x + is * cosf((phi - br_angle));
    kite->right.v2.y = pos.y - is * sinf((phi - br_angle));
    kite->right.v3.x = pos.x + cw * cosphi;
    kite->right.v3.y = pos.y - cw * sinphi;

    // Just an random suitable height and width that fits the scaling and
    // spread. k->rec.height = 2 * PI * PI * logf(k->spread * k->spread);
    kite->rec.height = 3 * PI * kite->spread;
    // kite->rec.height = 2 * PI * logf(kite->scale);
    kite->rec.width = 2 * length;
    kite->rec.x = pos.x - length * cosphi;
    kite->rec.y = pos.y + length * sinphi;
}

/**
 * @brief The function computes the new position of the kite and its
 * corresponding structure values with a tip rotation.
 *
 * A non dual line kite turns around its top tip. A dual line kite turns
 * around the bottom tip of its texture instead (the top tip shifted down by
 * the pivot height), keeping that bottom tip fixed in the world while
 * kite->center stays the top-center of the texture.
 *
 * @param kite The kite that is going to be modified.
 * @param position The new position for the kite at the center of the leading
 * edge or NULL for internal center position of the kite structure.
 * @param tip_deg_rotation The angle in degrees.
 * angle.
 * @param tip The tip chosen, left or right, where the kite is turning around.
 */
void tkbc_tip_rotation(Kite *kite, const Vector2 *position, float tip_deg_rotation, TIP tip) {

    if (position != NULL) {
        tkbc_kite_update_position(kite, position);
    }

    float length = (kite->width / 2.f + kite->spread);
    length = floorf(length);
    const float phi = (PI * (tip_deg_rotation) / 180);

    // For a dual line kite the pivot is the bottom tip, so shift the fixed
    // tip down by the old downward offset and the new center back up by the
    // new downward offset. Both offsets are zero for non dual line kites.
    const float dual_height = tkbc_dual_line_pivot_height(kite);
    const Vector2 old_down = tkbc_dual_line_down_offset(kite->angle, dual_height);
    const Vector2 new_down = tkbc_dual_line_down_offset(tip_deg_rotation, dual_height);

    Vector2 pos = {0};
    switch (tip) {
    case LEFT_TIP: {

        // Move the rotation position to the left tip.
        pos.x = kite->left.v1.x + old_down.x;
        pos.y = kite->left.v1.y + old_down.y;
        // Then rotate.
        pos.x += length * cosf(phi);
        pos.y -= length * sinf(phi);
        pos.x -= new_down.x;
        pos.y -= new_down.y;

    } break;
    case RIGHT_TIP: {

        // Move the rotation position to the right tip.
        pos.x = kite->right.v3.x + old_down.x;
        pos.y = kite->right.v3.y + old_down.y;
        // Then rotate.
        pos.x -= length * cosf(phi);
        pos.y += length * sinf(phi);
        pos.x -= new_down.x;
        pos.y -= new_down.y;

    } break;
    default: assert(0 && "The chosen TIP is not valid!"); break;
    }

    // Just compute a center rotation instead at the new shifted position.
    tkbc_center_rotation(kite, &pos, tip_deg_rotation);
}

// ===========================================================================
// ========================== KITE DISPLAY ===================================
// ===========================================================================

/**
 * @brief Multiplies the rgb values of the given color by the given factor.
 *
 * @param color The color that should be dimmed.
 * @param factor The dim factor between 0 and 1.
 * @return The dimmed color.
 */
static Color tkbc_dim_color(Color color, float factor) {
    return (Color){
        (unsigned char) (color.r * factor),
        (unsigned char) (color.g * factor),
        (unsigned char) (color.b * factor),
        color.a,
    };
}

/**
 * @brief The function draws all the components of the given kite with the
 * given dim factor.
 *
 * @param state The kite_state that contains the kite that is going to be drawn.
 * @param factor The dim factor between 0 and 1, 1 means no dimming.
 * @param camera The camera of the kite scene, used to clamp to the visible area.
 */
void tkbc_draw_kite_with_factor(Kite_State *state, float factor, const Camera2D *camera) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("draw kite");
    assert(state);
    assert(state->kite);
    if (state->is_kite_input_handler_active) {  // Clamping to the visible scene area
        size_t window_padding = state->kite->width > state->kite->height ? state->kite->width / 2 : state->kite->height;
        float padding = (float) window_padding;
        Vector2 top_left = {0};
        Vector2 bottom_right = {
            (float) tkbc_get_screen_width(),
            (float) tkbc_get_screen_height(),
        };
        if (camera) {
            top_left = tkbc_camera_screen_to_world(top_left, camera);
            bottom_right = tkbc_camera_screen_to_world(bottom_right, camera);
        }

        // With a very small kite and a heavily zoomed in view the padded range
        // can collapse; in that case keep the kite at the center of the range.
        float min_x = top_left.x + padding;
        float max_x = bottom_right.x - padding;
        float min_y = top_left.y + padding;
        float max_y = bottom_right.y - padding;
        if (min_x > max_x) {
            min_x = max_x = (min_x + max_x) / 2.0f;
        }
        if (min_y > max_y) {
            min_y = max_y = (min_y + max_y) / 2.0f;
        }

        state->kite->center.y = tkbc_clamp(state->kite->center.y, min_y, max_y);
        state->kite->center.x = tkbc_clamp(state->kite->center.x, min_x, max_x);
        tkbc_kite_update_internal(state->kite);
    }

    Color tint = tkbc_dim_color(WHITE, factor);

    if (ColorIsEqual(state->kite->body_color, BLANK)) {
        /* texture kite */
        Asset *a = tkbc_find_asset_from_id(state->kite->texture_id);
        Texture texture = tkbc_get_kite_texture(a);
        float scale = state->kite->width / texture.width;
        float len_to_center = (scale * texture.width) / 2.0f;
        len_to_center = floorf(len_to_center);
        float phi = (PI * (state->kite->angle) / 180);
        Vector2 position = state->kite->center;
        position.x -= len_to_center * cosf(phi);
        position.y += len_to_center * sinf(phi);

        // Dual line kites are drawn exactly like non dual line kites, with
        // the top-center of the texture at the kite's center. Their tip and
        // center rotations instead pivot around the bottom of the texture,
        // see tkbc_center_rotation() and tkbc_tip_rotation().
        if (state->is_kite_reversed) {

            Rectangle source = {0, 0, -texture.width, texture.height};
            Rectangle dest = {
                position.x,
                position.y,
                texture.width * scale,
                texture.height * scale,
            };
            DrawTexturePro(texture, source, dest, (Vector2){0}, -state->kite->angle, tint);
        } else {
            DrawTextureEx(texture, position, -state->kite->angle, scale, tint);
        }
    } else {
        /* color kite */
        Vector2 origin = {0};
        Color body_color = tkbc_dim_color(state->kite->body_color, factor);
        Color top_color = tkbc_dim_color(state->kite->top_color, factor);
        // Draw a color-filled triangle (vertex in counter-clockwise order!)
        DrawTriangle(state->kite->left.v1, state->kite->left.v2, state->kite->left.v3, tint);
        DrawTriangle(state->kite->right.v1, state->kite->right.v2, state->kite->right.v3, tint);
        DrawRectanglePro(state->kite->rec, origin, -state->kite->angle, tint);

        DrawTriangle(state->kite->left.v1, state->kite->left.v2, state->kite->left.v3, body_color);
        DrawTriangle(state->kite->right.v1, state->kite->right.v2, state->kite->right.v3, body_color);

        DrawRectanglePro(state->kite->rec, origin, -state->kite->angle, top_color);
    }
    tkbc_profiler_end(prof);
}

/**
 * @brief The function draws all the components of the given kite.
 *
 * @param state The kite_state that contains the kite that is going to be
 * drawn.
 * @param camera The camera of the kite scene.
 */
void tkbc_draw_kite(Kite_State *state, const Camera2D *camera) {
    tkbc_draw_kite_with_factor(state, 1.0f, camera);
}

/**
 * @brief The function draws every kite that is registered in given kite array
 * with its corresponding position on the screen.
 *
 * @param kite_states The given kite array.
 * @param camera The camera of the kite scene.
 */
void tkbc_draw_kite_array(Kite_States kite_states, const Camera2D *camera) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("draw kite array");
    for (size_t i = 0; i < kite_states.count; ++i) {
        if (kite_states.elements[i].is_active) {
            tkbc_draw_kite(&kite_states.elements[i], camera);
        }
    }
    tkbc_profiler_end(prof);
}

/**
 * @brief The function draws every ghost kite with the appearance of its
 * original kite, dimmed so it can be distinguished from the local one.
 *
 * @param env The global state of the application.
 */
void tkbc_draw_ghost_kites(Env *env) {
    if (!env) {
        return;
    }

    for (size_t i = 0; i < env->ghost_kites.count; ++i) {
        Kite_State *ghost = &env->ghost_kites.elements[i];
        if (ghost->is_active) {
            tkbc_draw_kite_with_factor(ghost, TKBC_GHOST_KITE_DIM, &env->camera);
        }
    }
}

/**
 * @brief Assigns a texture to a kite and mirrors the asset's is_dual_line flag
 * onto the kite.
 *
 * The asset is the single source of truth for the flag, so every texture
 * assignment derives the kite value from it. A missing id (or an id that does
 * not belong to a kite design) means there is no dual line information and
 * therefore resets the flag to false.
 *
 * @param kite The kite that receives the texture.
 * @param texture_id The uuid of the kite design asset to assign.
 */
void tkbc_set_kite_texture_id(Kite *kite, UUID texture_id) {
    assert(kite != NULL);

    kite->texture_id = texture_id;

    Asset *asset = tkbc_find_asset_from_id(texture_id);
    kite->is_dual_line = (asset != NULL && asset->type == ASSETS_KITE_DESIGN) ? asset->as.is_dual_line : false;
}

/**
 * @brief The function can be used to move all registered kites from there
 * original position to the new one with the new screen size. It is useful if
 * the screen size changes, than the kites are possible out of the view space
 * and with this function they will be responsive inside the view port.
 *
 * @param env The global state of the application.
 */
void tkbc_update_kites_for_resize_window(Env *env) {
    if (tkbc_any_script_execution_playing(env)) {
        return;
    }

    size_t width = tkbc_get_screen_width();
    size_t height = tkbc_get_screen_height();

    if (width == 0 || height == 0) {
        return;
    }

    if (env->window_width == 0 || env->window_height == 0) {
        env->window_width = width;
        env->window_height = height;
        return;
    }

    if (env->window_width != width || env->window_height != height) {
        for (size_t i = 0; i < env->kite_array.count; ++i) {
            Kite_State *kite_state = &env->kite_array.elements[i];
            if (kite_state->is_script_kite) {
                continue;
            }
            Kite *kite = kite_state->kite;
            kite->center.x = kite->center.x / (float) env->window_width * (float) width;
            kite->center.y = kite->center.y / (float) env->window_height * (float) height;
            kite->old_center.x = kite->old_center.x / (float) env->window_width * (float) width;
            kite->old_center.y = kite->old_center.y / (float) env->window_height * (float) height;
            tkbc_kite_update_internal(kite);
        }
    }
    env->window_width = width;
    env->window_height = height;
}

/**
 * @brief The function returns one of the defined raylib colors.
 *
 * @return color definition from raylib.
 */
Color tkbc_get_random_color(void) {
    Color colors[] = {
        LIGHTGRAY, GRAY, DARKGRAY, YELLOW, GOLD,   ORANGE,     PINK,  RED,   MAROON,    GREEN,   LIME,
        DARKGREEN, BLUE, DARKBLUE, PURPLE, VIOLET, DARKPURPLE, BEIGE, BROWN, DARKBROWN, MAGENTA, TEAL,
    };

    return colors[rand() % ARRAY_LENGTH(colors)];
}

/**
 * @brief Checks if a typed codepoint is valid for a hex color input.
 *
 * @param codepoint The typed Unicode codepoint.
 * @return True if the codepoint is a hexadecimal digit.
 */
bool tkbc_is_hex_color_codepoint(int codepoint) {
    return (codepoint >= '0' && codepoint <= '9') || (codepoint >= 'a' && codepoint <= 'f') ||
           (codepoint >= 'A' && codepoint <= 'F');
}

/**
 * @brief Checks if a typed codepoint is valid for a port number input.
 *
 * @param codepoint The typed Unicode codepoint.
 * @return True if the codepoint is a digit or period.
 */
bool tkbc_is_port_number_codepoint(int codepoint) {
    return (codepoint >= '0' && codepoint <= '9') || codepoint == '.';
}

/**
 * @brief Checks if a typed codepoint is valid for a host name input.
 *
 * In addition to host names this accepts the characters needed for IPv6
 * literals, such as ':' and brackets.
 *
 * @param codepoint The typed Unicode codepoint.
 * @return True if the codepoint is allowed in a host name.
 */
bool tkbc_is_domain_name_codepoint(int codepoint) {
    return (codepoint >= '0' && codepoint <= '9') || (codepoint >= 'a' && codepoint <= 'z') ||
           (codepoint >= 'A' && codepoint <= 'Z') || codepoint == '.' || codepoint == '-' || codepoint == '[' ||
           codepoint == ']' || codepoint == ':';
}

/**
 * @brief Checks if a typed codepoint is printable ASCII.
 *
 * @param codepoint The typed Unicode codepoint.
 * @return True if the codepoint is in the printable ASCII range.
 */
bool tkbc_is_any_ascii_codepoint(int codepoint) {
    return codepoint >= ' ' && codepoint < 127;
}

/**
 * @brief Callback that activates script name editing when the input box is
 * right-clicked. While the live editor is open, left-clicking the title field
 * activates it as well.
 *
 * @param input The text input that gets activated.
 * @param data The global state, used to detect the live editor.
 * @return True when a click that owns the title was pressed inside the box,
 * otherwise false.
 */
bool tkbc_activate_script_text_input(Text_Input *input, void *data) {
    if (!input) {
        return false;
    }
    // In the script menu a left click selects the row for CONFIRM/DOWNLOAD and
    // must not start editing. The modal live editor has no such conflict.
    const Env *env = data;
    bool left_click_allowed = env && env->live_editor.active;
    bool clicked =
        IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) || (left_click_allowed && IsMouseButtonPressed(MOUSE_BUTTON_LEFT));
    return clicked && CheckCollisionPointRec(GetMousePosition(), input->box);
}
