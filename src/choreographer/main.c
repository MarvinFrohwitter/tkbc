#define TKBC_LOGGING
#define TKBC_LOGGING_ERROR
#define TKBC_LOGGING_INFO
#define TKBC_LOGGING_WARNING

#define WINDOW_SCALE 120
#define SCREEN_WIDTH 16 * WINDOW_SCALE
#define SCREEN_HEIGHT 9 * WINDOW_SCALE

// This order is needed to resolve name collisions with windows.
#include "../../external/space/space.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define _WINUSER_
#define _WINGDI_
#define _IMM_
#define _WINCON_
#include <windows.h>
#endif

#define SPACE_IMPLEMENTATION
#include "../../external/space/space.h"
#undef SPACE_IMPLEMENTATION

#define TKBC_UTILS_IMPLEMENTATION
#include "../global/tkbc-utils.h"
#undef TKBC_UTILS_IMPLEMENTATION

#define ORBIT_IMPLEMENTATION
#include "../../external/orbit/orbit.h"
#undef ORBIT_IMPLEMENTATION

#define PROFILER_IMPLEMENTATION
#include "../../external/profiler/profiler.h"
#undef PROFILER_IMPLEMENTATION
#include "tkbc-asset-handler.h"
#include "tkbc-ffmpeg.h"
#include "tkbc-input-handler.h"
#include "tkbc-keymaps.h"
#include "tkbc-kite-recorder.h"
#include "tkbc-mic-recorder.h"
#include "tkbc-script-api.h"
#include "tkbc-script-handler.h"
#include "tkbc-sound-handler.h"
#include "tkbc-ui.h"
#include "tkbc.h"

#include "raylib.h"
#include <stdbool.h>

#include "../../tkbc_scripts/first.c"

Assets assets = {0};
bool offline_mode = true;

/**
 * @brief The main function that handles the event loop.
 *
 * @return int Returns 0 if no errors occur.
 */
int main(void) {
    const char *title = "Sky Step";

#ifdef _WIN32
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
#else
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT);
#endif

    InitWindow(SCREEN_WIDTH, SCREEN_HEIGHT, title);
    SetWindowMaxSize(SCREEN_WIDTH, SCREEN_HEIGHT);
    SetTargetFPS(TARGET_FPS);
    tkbc_load_assets();

    {

        // Standard Windows icon sizes: 256, 128, 96, 64, 48, 32, 24, 16
        Image images[] = {
            _tkbc_get_asset_image(_16X16_LOGO).as.image,   _tkbc_get_asset_image(_24X24_LOGO).as.image,
            _tkbc_get_asset_image(_32X32_LOGO).as.image,   _tkbc_get_asset_image(_48X48_LOGO).as.image,
            _tkbc_get_asset_image(_64X64_LOGO).as.image,   _tkbc_get_asset_image(_96X96_LOGO).as.image,
            _tkbc_get_asset_image(_128X128_LOGO).as.image, _tkbc_get_asset_image(_256X256_LOGO).as.image,
        };

        SetWindowIcons(images, ARRAY_LENGTH(images));
    }

    srand(time(NULL));
    Env *env = tkbc_init_env();
    if (!env) return 1;

    if (tkbc_load_keymaps_from_file(&env->keymaps, env->tkbc_keymaps_path)) {
        tkbc_fprintf(stderr, "INFO", "No keympas are load from file.\n");
    }
    SetExitKey(tkbc_hash_to_key(env->keymaps, KMH_QUIT_PROGRAM));
    InitAudioDevice();

    while (!WindowShouldClose()) {
        tkbc_update_music_stream(env);
        tkbc_mic_recorder_update(env);
        tkbc_kite_recorder_update(env);
        BeginDrawing();
        ClearBackground(SKYBLUE);

        env->text_input_active = false;

        if (env->script_setup) {
            // For detection if the begin and end is called correctly.
            env->script_setup = false;
            env->default_scripts_setup = true;
            env->default_scripts_seq = 0;
            tkbc__script_input(env);
            env->default_scripts_setup = false;
            env->default_scripts_amount = env->default_scripts_seq;
            env->scripts_parsed = true;

            // Generated kites start hidden; the standalone choreographer
            // flies its working kites manually until a script is loaded.
            tkbc_change_visibility_to_non_script_kites(env);

#ifndef RELEASE
            tkbc_debug_print_and_export_all_scripts(NULL, env, env->tkbc_dir);
#endif  // RELEASE
        }

        tkbc_update_all_script_executions(env);

        tkbc_update_kites_for_resize_window(env);
        tkbc_camera_sync_viewport(&env->camera, tkbc_get_screen_width(), tkbc_get_screen_height());
        BeginMode2D(env->camera);
        tkbc_draw_kite_array(env->kite_array, &env->camera);
        tkbc_draw_grid_lines(env);
        EndMode2D();
        tkbc_draw_ui(env);
        EndDrawing();
        tkbc_ui_post_handler(env);

        tkbc_file_handler(env);
        if (env->live_editor.active || env->keymaps_interaction || env->menus_interaction ||
            env->text_input_active || env->kite_order_popup.active || env->mic_popup.active ||
            env->script_download_popup.active) {
            continue;
        }

        tkbc_input_handler_camera(env);
        tkbc_input_music_handler(env);
        // Standalone choreographer has no network; clear pending flags.
        tkbc_music_clear_pending_network(env);

        {
            bool admin = true;
            if (admin) {
                if (IsKeyDown(KEY_RIGHT_ALT) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    tkbc_remove_kite_by_click_ui(env);
                }
            }
        }

        // While a script plays, no kite input handler is enabled; the script
        // transport below stays usable to stop playback.
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("kite input");
            if (!tkbc_sync_timeline_input_handlers(env, 0, false)) {
                tkbc_input_handler_kite_array(env);
            }
            tkbc_profiler_end(prof);
        }
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("script input");
            tkbc_input_handler_script(env);
            tkbc_profiler_end(prof);
        }

        // The end of the current frame has to be executed so ffmpeg gets the full
        // executed fame.
        {
            Tkbc_Prof_Token prof = tkbc_profiler_begin("ffmpeg");
            tkbc_ffmpeg_handler(env);
            tkbc_profiler_end(prof);
        }
    };

    tkbc_mic_recorder_shutdown(env);
    tkbc_kite_recorder_shutdown(env);
    tkbc_music_destroy_all(env);
    if (env->rendering) {
        tkbc_ffmpeg_end(env, false);
    }
    tkbc_destroy_env(env);
    tkbc_assets_destroy();

    space_free_tspace();
    space_free_space(&assets.space);
    CloseWindow();
    return 0;
}
