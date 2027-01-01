// ========================== SCRIPT API =====================================

#include "tkbc-script-api.h"
#include "../../external/profiler/profiler.h"
#include "../../external/space/space.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include "raymath.h"
#include "tkbc-script-converter.h"
#include "tkbc-script-handler.h"
#include "tkbc-ui.h"
#include "tkbc.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/**
 * @brief The function is mandatory to wrap every manual script at the
 * beginning.
 *
 * @param env The global state of the application.
 */
void tkbc__script_begin(Env *env) {
    if (!env) {
        return;
    }
    env->script_interrupt = true;
    env->script_setup = true;
    SET(KITE_WAIT(0));
}

/**
 * @brief Returns the name of the script, "" when empty. The name is stored
 * only in name_input.text, there is no separate name field.
 *
 * @param script The script whose name should be returned.
 * @return The NUL terminated name, never NULL.
 */
const char *tkbc_script_name(const Script *script) {
    if (!script || !script->name_input.text.elements) {
        return "";
    }
    return script->name_input.text.elements;
}

/**
 * @brief The function sets the provided name as a name for the given script.
 *
 * @param script The script where the name should be assigned.
 * @param name The new name for the script.
 */
void tkbc_set_script_name(Script *script, char *name) {
    if (!script) {
        return;
    }
    // The name is stored only in name_input.text, owned by script->space.
    tkbc_text_input_set_text(&script->name_input, &script->space, name ? name : "");
}

/**
 * @brief The function sets a default name if the script has no name set yet.
 *
 * @param script The script where the name should be assigned.
 */
void tkbc_set_script_name_if_not_exists(Script *script) {
    if (tkbc_script_name(script)[0] == '\0') {
        char *name = tkbc_generate_name_with_time_stamp("Script: ", NULL);
        // Name is intentionally not checked for NULL.
        tkbc_set_script_name(script, name);
        free(name);
    }
}

/**
 * @brief The function applies the given Kite_Configs to the internal kite
 * states.
 *
 * @param env The global state of the application.
 * @param kis The ids that are associated with the configurations.
 * @param first_config The first mandatory Kite_Config.
 * @return True if the configurations are applied successfully, otherwise false
 * and the kite_ids that failed are set so UINT_MAX.
 */
bool tkbc_configure_kites(Env *env, Kite_Ids kis, Kite_Config first_config, ...) {
    if (kis.count == 0 || !env || env->kite_array.count == 0) {
        assert(false && "ERROR: Something unexpected happened");
    }

    Kite_Config config = first_config;
    bool ok = true;
    Kite_State *state;
    va_list args;
    va_start(args, first_config);

    state = tkbc_get_kite_state_by_id(env, first_config.kite_id);
    if (!state) {
        ok = false;
        bool found = false;
        for (size_t j = 0; j < kis.count; ++j) {
            if (kis.elements[j] == first_config.kite_id) {
                kis.elements[j] = UINT_MAX;
                found = true;
                break;
            }
        }
        if (!found) {
            tkbc_fprintf(stderr, "WARNING", "Could not configure kite id:%zu\n", first_config.kite_id);
            tkbc_fprintf(stderr, "WARNING", "The kite id was not found or is invalid.\n");
        }
    }

    size_t i = 0;
    goto configure;
    for (; i < kis.count; ++i) {
        config = va_arg(args, Kite_Config);

        state = tkbc_get_kite_state_by_id(env, config.kite_id);
        if (!state) {
            ok = false;
            bool found = false;
            for (size_t j = 0; j < kis.count; ++j) {
                if (kis.elements[j] == config.kite_id) {
                    kis.elements[j] = UINT_MAX;
                    found = true;
                    break;
                }
            }
            if (!found) {
                tkbc_fprintf(stderr, "WARNING", "Could not configure kite id:%zu\n", config.kite_id);
                tkbc_fprintf(stderr, "WARNING", "The kite id was not found or is invalid.\n");
            }
            continue;
        }

    configure:
        static_assert(148 == sizeof(Kite), "Possible more config options in the KITE");
        state->kite->body_color = config.body_color;
        state->kite->top_color = config.top_color;
    }

    va_end(args);
    return ok;
}

/**
 * @brief The function is mandatory to wrap every manual script at the end.
 *
 * @param env The global state of the application.
 */
void tkbc__script_end(Env *env) {
    if (!env) {
        return;
    }
    env->script_interrupt = false;

    // To ensure the script begin is called.
    if (!env->script_setup) {
        return;
    }
    env->script_setup = false;

    assert(env->scratch_buf_script.count > 0);

    if (env->default_scripts_setup) {
        // The compiled in default scripts are built in the same order on every
        // client, so derive their uuid from the build-order sequence. The old
        // code used env->scripts.count + 1, which breaks as soon as scripts
        // were already received from the server (e.g. a late joiner while a
        // script is running): the ids shift and the server no longer
        // recognises them as defaults, adding duplicates to the list.
        env->scratch_buf_script.id = tkbc_uuid_from_number(++env->default_scripts_seq);

    } else {
        // This is a script like a dragged in .kite file, it keeps a random uuid
        // so that scripts of different users do not collide.
        env->scratch_buf_script.id = tkbc_uuid_generate();
    }

    tkbc_set_script_name_if_not_exists(&env->scratch_buf_script);
    tkbc_add_script(env, env->scratch_buf_script, true);
}

/**
 * @brief The function can be used to update the script calculation. It
 * switches the internal script buffer to the next script. For the script
 * execution it is mandatory to call this function.
 *
 * @param env The global state of the application.
 */
void tkbc_script_update_frames(Env *env) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("script update frames");
    if (!env || !env->frames) {
        tkbc_profiler_end(prof);
        return;
    }
    tkbc_render_frames_with_dt(env, env->frames, tkbc_get_frame_time());

    // This handles the possibility to quit/ stop a script after a period of
    // time.
    if (env->global_quit.script_quit_duration == 0) {
        env->global_quit.is_script_quit = false;
    } else if (env->global_quit.script_quit_duration < 0) {
        env->script_finished = true;
        env->global_quit.is_script_quit = false;
        env->global_quit.script_quit_duration = 0;
    } else if (env->global_quit.script_quit_duration > 0 && env->global_quit.is_script_quit) {
        env->global_quit.script_quit_duration -= tkbc_get_frame_time();
    }

    if (!tkbc_check_finished_frames(env)) {
        tkbc_profiler_end(prof);
        return;
    }

    if (env->frames->frames_index + 1 >= env->script->count) {
        env->script_finished = true;
        tkbc_fprintf(stderr, "INFO", "The script has finished successfully.\n");
        tkbc_profiler_end(prof);
        return;
    }

    // Overflow protection is just in case the finish detection fails or the
    // manual timeline interaction triggers a state that disables the previous
    // checks.
    assert(env->frames->frames_index + 1 < env->script->count);
    env->frames = &env->script->elements[env->frames->frames_index + 1];

    // This is needed to be able to inject the new positions into a frame that originally has a different position so a
    // live update can happen.
    for (size_t i = 0; i < env->frames->kite_frame_positions.count; ++i) {
        Id id = env->frames->kite_frame_positions.elements[i].kite_id;
        Kite *kite = tkbc_get_kite_by_id(env, id);
        if (!kite) {
            tkbc_fprintf(stderr, "WARNING", "Skipped advancing missing kite %zu.\n", id);
            continue;
        }

        kite->old_angle = kite->angle;
        kite->old_center = kite->center;

        env->frames->kite_frame_positions.elements[i].angle = kite->angle;
        env->frames->kite_frame_positions.elements[i].position = kite->center;
    }
    tkbc_profiler_end(prof);
}

/**
 * @brief The function can be used to check if the currently loaded script has
 * finished.
 *
 * @param env The global state of the application.
 * @return True if the script has finished successfully, otherwise false.
 */
bool tkbc_script_finished(Env *env) {
    if (!env) {
        return false;
    }
    return env->script_finished;
}

// ========================== SCRIPT HANDLER API =============================

/**
 * @brief The function creates a new frame and fills in all the given
 * parameters. It handles all the provided actions. The returned frame can be
 * passed into the register function.
 *
 * @param env The environment that holds the current state of the application.
 * It is passed implicit by the macro call.
 * @param kind The action kind to identify the given raw_action.
 * @param kite_ids The list of kite indizes that are present in the kite
 * array, were the frame action should be applied to.
 * @param raw_action The action that matches the given kind.
 * @param duration The duration the action should take.
 * @return The frame that is constructed to represent the given action or NULL
 * if the frame could not be allocated or the call has happen outside a script
 * declaration.
 */
Frame *tkbc__frame_generate(Env *env, Action_Kind kind, Kite_Ids kite_ids, Action raw_action, float duration) {
    if (!env || !env->script_setup || !tkbc_is_valid_action_kind(kind)) {
        return NULL;
    }
    // A TIP has no zero value. Sanitize it here so scripts built through the
    // API macros can never store a tag that crashes during upscaling/playback.
    if ((kind == ACTION_KITE_TIP_ROTATION || kind == ACTION_KITE_TIP_ROTATION_ADD) &&
        !tkbc_is_valid_tip(raw_action.as_tip_rotation.tip)) {
        raw_action.as_tip_rotation.tip = LEFT_TIP;
    }

    Frame *frame = tkbc_init_frame(&env->scratch_buf_script.space);
    if (!frame) {
        return NULL;
    }

    if (kind != ACTION_KITE_QUIT && kind != ACTION_KITE_WAIT) {
        // An empty action has nothing to copy. Passing a zero count to the
        // dynamic array append would still memcpy into its unallocated buffer.
        //
        // Because the live editor can have actions without kites that are is any action this is needed.
        if (kite_ids.count > 0 && kite_ids.elements) {
            space_dapc(&env->scratch_buf_script.space, &frame->kite_id_array, kite_ids.elements, kite_ids.count);
        }

        if (kite_ids.script_id_append) {
            frame->kite_id_array.script_id_append = true;
        }
    }

    frame->duration = duration;
    frame->original_duration = duration;
    frame->kind = kind;
    frame->action = raw_action;
    return frame;
}

/**
 * @brief Marks one SET collection begin. Every SET evaluation increments the
 * collector depth first (sequenced by the comma operator in the SET macro),
 * so a register call deeper than the outermost one knows it is nested and
 * returns its collection instead of registering a script block.
 *
 * @param env The environment that holds the current state of the application.
 */
void tkbc__set_begin(Env *env) {
    if (env) {
        env->frames_collect_depth += 1;
    }
}

/**
 * @brief The function can be used to collect all given frames into one frame
 * list. Arguments are Frame leaves (from the KITE_* macros) or nested Frames
 * collections (from a nested SET or a bezier builder), discriminated by the
 * node_kind tag both types carry as their first field.
 *
 * At the outermost level the collected parallel collection is registered as
 * a script block. Nested inside another SET the collection is returned and
 * becomes an element of the outer collection, so groups of groups run in
 * parallel. While a bezier/team capture is active the collection is appended
 * to the capture chain instead.
 *
 * @param env The environment that holds the current state of the application.
 * @return The collected collection (registered at the outermost level).
 */
Frames *tkbc__register_frames(Env *env, ...) {
    if (!env) {
        return NULL;
    }
    bool capturing = env->frames_capture_count > 0;
    bool nested = !capturing && env->frames_collect_depth > 1;

    Frames *node = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_PARALLEL);
    if (!node) {
        return NULL;
    }

    va_list args;
    va_start(args, env);
    for (;;) {
        void *arg = va_arg(args, void *);
        if (arg == NULL) {
            break;
        }
        Frame_Node_Kind tag = *(Frame_Node_Kind *) arg;
        if (tag == FRAME_NODE_FRAMES) {
            Frames *child = (Frames *) arg;
            if (child) {
                tkbc_frames_node_push_frames(&env->scratch_buf_script.space, node, child);
            }
            continue;
        }
        Frame *frame = (Frame *) arg;
        Frame f = tkbc_deep_copy_frame(&env->scratch_buf_script.space, frame);
        tkbc_frames_node_push_frame(&env->scratch_buf_script.space, node, f);

        if (frame->kite_id_array.script_id_append) {
            frame->kite_id_array.script_id_append = false;
            space_reset_space(&env->_id_space);
        }
        // This allows the user to create a frame ptr manually and pass it and not
        // use the provided script API that uses the space buffer.
        if (space_find_planet_from_ptr(&env->scratch_buf_script.space, frame).id == 0) {
            free(frame);
        }
    }
    va_end(args);

    if (env->frames_collect_depth > 0) {
        env->frames_collect_depth -= 1;
    }

    if (!nested && node->count > 0) {
        tkbc_register_frames_array(env, node);
    }
    return node;
}

static void tkbc_patch_frames_indexes_and_marks(Env *env, Frames *frames) {
    for (size_t i = 0; i < frames->count; ++i) {
        Frame_Element *element = &frames->elements[i];
        element->index = i;
        if (element->kind == FRAME_NODE_FRAMES) {
            if (element->as.frames) {
                element->as.frames->node_kind = FRAME_NODE_FRAMES;
                tkbc_patch_frames_indexes_and_marks(env, element->as.frames);
            }
            continue;
        }
        Frame *frame = &element->as.frame;
        frame->node_kind = FRAME_NODE_FRAME;
        frame->index = i;
        if (frame->kind == ACTION_KITE_WAIT || frame->kind == ACTION_KITE_QUIT) {
            continue;
        }
        for (size_t j = 0; j < frame->kite_id_array.count; ++j) {
            Kite_State *state = tkbc_get_kite_state_by_id(env, frame->kite_id_array.elements[j]);
            assert(state);
            if (!state) {
                continue;
            }
            state->kite->old_angle = state->kite->angle;
            state->kite->old_center = state->kite->center;
            state->is_script_kite = true;
        }
    }
}

/**
 * @brief The function registers the given frames array into the global env
 * state that holds the script. It is also responsible for patching
 * corresponding block frame positions and frame indices.
 *
 * While a capture is active (bezier/team builders) the collection is
 * appended to the capture chain instead of becoming a script block.
 *
 * @param env The global state of the application.
 * @param frames The collect frames that should be registered as a
 * script.
 */
void tkbc_register_frames_array(Env *env, Frames *frames) {
    assert(frames != NULL);
    if (frames->count == 0) {
        return;
    }
    bool isscratch = (&env->scratch_buf_frames == frames);

    if (env->frames_capture_count > 0) {
        Frames *capture = env->frames_capture_stack[env->frames_capture_count - 1];
        Frames *copy = tkbc_deep_copy_frames_node(&env->scratch_buf_script.space, frames);
        if (copy) {
            tkbc_frames_node_push_frames(&env->scratch_buf_script.space, capture, copy);
        }
        if (isscratch || space_find_planet_from_ptr(&env->scratch_buf_script.space, frames).id != 0) {
            // Scratch/space-owned collections are reset only; their arrays
            // belong to the arena and must not go through free().
            tkbc_reset_frames_internal_data(frames);
        } else {
            tkbc_destroy_frames_internal_data(frames);
        }
        return;
    }

    tkbc_patch_frames_indexes_and_marks(env, frames);

    tkbc_patch_frames_kite_positions(env, frames, &env->scratch_buf_script.space);

    Frames copy_frames = tkbc_deep_copy_frames(&env->scratch_buf_script.space, frames);
    space_dap(&env->scratch_buf_script.space, &env->scratch_buf_script, copy_frames);
    tkbc_reset_frames_internal_data(frames);

    assert((int) env->scratch_buf_script.count - 1 >= 0);
    env->scratch_buf_script.elements[env->scratch_buf_script.count - 1].frames_index =
        env->scratch_buf_script.count - 1;

    if (!isscratch && space_find_planet_from_ptr(&env->scratch_buf_script.space, frames).id == 0) {
        // Only caller-owned (non-arena) collections are destroyed; arena
        // nodes are reset above and freed with the arena.
        tkbc_destroy_frames_internal_data(frames);
    }
}

/**
 * @brief The function is wrapped by a macro! The function can be used to
 * combine the given numbers of kite indices.
 *
 * @param _ The param is ignored just just for variadic function
 * implementation.
 * @return The dynamic array list of kite indices.
 */
Kite_Ids tkbc__indexs_append(Space *space, ...) {
    Kite_Ids ki = {0};

    va_list args;
    va_start(args, space);
    for (;;) {
        // NOTE:(compiler) clang 18.1.8 has a compiler bug that can not use size_t
        // or equivalent unsigned long int in variadic functions. It is related to
        // compiler caching. So the option is to just use unsigned int instead.
        // unsigned int index = va_arg(args, unsigned int);
        Index index = va_arg(args, size_t);
        if (SIZE_MAX != index) {
            space_dap(space, &ki, index);
        } else {
            break;
        }
    }
    va_end(args);

    ki.script_id_append = true;
    return ki;
}

/**
 * @brief The function can be used to create indexes in the given range.
 *
 * @param space Pointer to the Space structure where the allocations should happen.
 * @param start The index where to start, it is inclusive.
 * @param end The index where to end, it is exclusive.
 * @return The list of generated indexes form the given range.
 */
Kite_Ids tkbc_indexs_range_space(Space *space, int start, int end) {
    Kite_Ids ki = {0};
    for (; start < end; ++start) {
        space_dap(space, &ki, start);
    }
    return ki;
}

/**
 * @brief The function can be used to create indexes in the given range.
 *
 * @param start The index where to start, it is inclusive.
 * @param end The index where to end, it is exclusive.
 * @return The list of generated indexes form the given range.
 */
Kite_Ids tkbc_indexs_range(int start, int end) {
    Kite_Ids ki = {0};
    for (; start < end; ++start) {
        tkbc_dap(&ki, start);
    }
    return ki;
}

/**
 * @brief The function initializes the amount of kites that are provided in
 * the arguments and inserts them in the global kite_array. It also sets a
 * different color for each kite, rather than the default color.
 *
 * @param env The global state of the application.
 * @param kite_count The amount of kites that are pushed to the kite array.
 * @return The kite indies that are appended to the kite array.
 */
/**
 * @brief The function initializes the amount of kites that are provided in
 * the arguments and inserts them in the global kite_array. It also sets a
 * different color for each kite, rather than the default color.
 *
 * The new kites are hidden (is_active == false); visibility is applied when
 * a script is loaded (tkbc_load_script_id()) or explicitly for manually
 * flown working kites.
 *
 * @param env The global state of the application.
 * @param kite_count The amount of kites that are pushed to the kite array.
 * @return The kite indies that are appended to the kite array.
 */
Kite_Ids tkbc_kite_array_generate(Env *env, size_t kite_count) {
    if (kite_count <= 0) {
        return (Kite_Ids){0};
    }
    Kite_Ids ids = {0};
    size_t previous_count = env->kite_array.count;
    for (size_t i = 0; i < kite_count; ++i) {
        // The id starts from 0.
        assert(env->kite_id_counter < CLIENT_BASE_ID);
        Id next_kite_id = env->kite_id_counter++;
        Kite_State state = tkbc_init_kite();
        state.kite_id = next_kite_id;
        state.kite->body_color = tkbc_get_random_color();
        state.is_script_kite = true;
        // Generation happens while a script is being built, so remember which
        // script this kite belongs to. This lets stale remote edits be rejected
        // after the view switches to another script.
        state.owner_script_id = env->scratch_buf_script.id;
        tkbc_kite_array_append(&env->kite_array, state);

        // Record ownership on the script currently being built. Generated kites
        // are not necessarily referenced by a frame action (orphans), and
        // positions are geometry only, so this is the authoritative ownership
        // set used for activation, serialization and deletion.
        space_dap(&env->scratch_buf_script.space, &env->scratch_buf_script.owned_kite_ids, next_kite_id);

        tkbc_dap(&ids, next_kite_id);
    }

    // The new kites stay hidden until their script is loaded, but they still
    // need spread-out start positions because scripts bake them at parse
    // time. Center the row as if the new kites were visible, then place
    // every new kite unconditionally. Already existing kites (e.g. the
    // kites of the connected clients on the server) keep their positions;
    // hidden ones reserve no space.
    {
        size_t active_existing = 0;
        for (size_t i = 0; i < previous_count; ++i) {
            if (env->kite_array.elements[i].is_active) {
                active_existing++;
            }
        }
        float kite_width = env->vanilla_kite->width;
        float kite_height = env->vanilla_kite->height;
        float viewport_padding = kite_width > kite_height ? kite_width / 2.0f : kite_height;
        size_t count = active_existing + kite_count;
        Vector2 start_pos = {
            .x = env->window_width / 2.0f - count * kite_width + kite_width,
            .y = env->window_height - 2 * viewport_padding,
        };
        start_pos.x += active_existing * 2 * env->vanilla_kite->width;
        for (size_t i = previous_count; i < env->kite_array.count; ++i) {
            tkbc_center_rotation(env->kite_array.elements[i].kite, &start_pos, 0);
            start_pos.x += 2 * env->vanilla_kite->width;
        }
    }
    return ids;
}

// ===========================================================================
// ========================== BEZIER CURVES ==================================
// ===========================================================================

// A bezier curve is not a primitive the frame system can execute directly, so
// it is approximated by a chain of straight KITE_MOVE segments. The control
// polygon length is used as an upper bound for the curve length and a segment
// target of TKBC_BEZIER_SEGMENT_LENGTH pixels keeps the polyline close to the
// real curve independent of the curve size.
#define TKBC_BEZIER_SEGMENT_LENGTH 25.0f
#define TKBC_BEZIER_MIN_SEGMENTS 8
#define TKBC_BEZIER_MAX_SEGMENTS 256

/**
 * @brief Evaluates a quadratic bezier curve at the parameter t.
 *
 * @param p1 The start point of the curve.
 * @param p2 The single control point of the curve.
 * @param p3 The end point of the curve.
 * @param t The interpolation parameter in the range [0, 1].
 * @return The point on the curve at the given parameter.
 */
static Vector2 tkbc_bezier_quadratic_at(Vector2 p1, Vector2 p2, Vector2 p3, Vector2 p4, float t) {
    (void) p4;
    float u = 1.0f - t;
    return (Vector2){
        .x = u * u * p1.x + 2.0f * u * t * p2.x + t * t * p3.x,
        .y = u * u * p1.y + 2.0f * u * t * p2.y + t * t * p3.y,
    };
}

/**
 * @brief Evaluates a cubic bezier curve at the parameter t.
 *
 * @param p1 The start point of the curve.
 * @param p2 The first control point of the curve.
 * @param p3 The second control point of the curve.
 * @param p4 The end point of the curve.
 * @param t The interpolation parameter in the range [0, 1].
 * @return The point on the curve at the given parameter.
 */
static Vector2 tkbc_bezier_cubic_at(Vector2 p1, Vector2 p2, Vector2 p3, Vector2 p4, float t) {
    float u = 1.0f - t;
    float uu = u * u;
    float tt = t * t;
    return (Vector2){
        .x = uu * u * p1.x + 3.0f * uu * t * p2.x + 3.0f * u * tt * p3.x + tt * t * p4.x,
        .y = uu * u * p1.y + 3.0f * uu * t * p2.y + 3.0f * u * tt * p3.y + tt * t * p4.y,
    };
}

/**
 * @brief Derives the amount of straight segments used to approximate a curve.
 *
 * @param control_polygon_length The summed distance between the points that
 * control the curve, used as an upper bound of the curve length.
 * @return The segment count clamped between TKBC_BEZIER_MIN_SEGMENTS and
 * TKBC_BEZIER_MAX_SEGMENTS.
 */
static size_t tkbc_bezier_segment_count(float control_polygon_length) {
    if (control_polygon_length <= 0.0f) {
        return TKBC_BEZIER_MIN_SEGMENTS;
    }
    size_t segments = (size_t) ceilf(control_polygon_length / TKBC_BEZIER_SEGMENT_LENGTH);
    if (segments < TKBC_BEZIER_MIN_SEGMENTS) {
        segments = TKBC_BEZIER_MIN_SEGMENTS;
    } else if (segments > TKBC_BEZIER_MAX_SEGMENTS) {
        segments = TKBC_BEZIER_MAX_SEGMENTS;
    }
    return segments;
}

/**
 * @brief Emits the frames that trace the given curve and rotate the given kites
 * at the same time.
 *
 * Every segment is registered as its own frame block that moves the kites to
 * the next point on the curve (KITE_MOVE) and, when an angle is provided,
 * rotates them a little further (KITE_ROTATION_ADD) in the same block. Both
 * actions therefore run at the same time. The move progresses over
 * move_duration and the rotation over rotation_duration, split evenly across
 * the segments. Since a block only ends after all of its frames finished, a
 * block takes as long as the slower of its two actions.
 *
 * @param env The global state of the application.
 * @param kite_index_array The kites represented by there kite_id.
 * @param p1 The start point of the curve.
 * @param p2 The control point of a quadratic curve or the first control point
 * of a cubic curve.
 * @param p3 The end point of a quadratic curve or the second control point of
 * a cubic curve.
 * @param p4 The end point (cubic), ignored by the quadratic curve.
 * @param eval The function that evaluates the curve at a given parameter.
 * @param segment_count The amount of straight segments that are emitted.
 * @param move_duration The time that the movement along the curve should take
 * in seconds.
 * @param angle The angle in degrees the kites should rotate while moving.
 * @param rotation_duration The time that the rotation should take in seconds.
 * @param additive When true the curve is interpreted as a displacement from
 * the current position of every kite (the curve must then start at the origin,
 * p1 is ignored) and KITE_MOVE_ADD is used, otherwise the curve points are
 * absolute destinations and KITE_MOVE is used.
 */
static void tkbc_kite_bezier_emit(Env *env, Kite_Ids kite_index_array, Vector2 p1, Vector2 p2, Vector2 p3, Vector2 p4,
                                  Vector2 (*eval)(Vector2, Vector2, Vector2, Vector2, float), size_t segment_count,
                                  float move_duration, float angle, float rotation_duration, bool additive) {
    if (!env || !env->script_setup || kite_index_array.count == 0 || segment_count == 0) {
        return;
    }

    const float move_step_duration = move_duration / (float) segment_count;
    const float rotation_step_duration = rotation_duration > 0.0f ? rotation_duration / (float) segment_count : 0.0f;
    const float rotation_step_angle = angle / (float) segment_count;
    const bool rotate = angle != 0.0f;

    // The additive variant accumulates the displacement of the curve. Every
    // block only owns the delta to the previous sample, because a MOVE_ADD is
    // applied to the position the block starts with.
    Vector2 previous = eval(p1, p2, p3, p4, 0.0f);

    for (size_t i = 1; i <= segment_count; ++i) {
        float t = (float) i / (float) segment_count;
        Vector2 position = eval(p1, p2, p3, p4, t);
        Vector2 target = position;
        if (additive) {
            target = Vector2Subtract(position, previous);
            previous = position;
        }

        if (additive && rotate) {
            SET(KITE_MOVE_ADD(kite_index_array, target.x, target.y, move_step_duration),
                KITE_ROTATION_ADD(kite_index_array, rotation_step_angle, rotation_step_duration));
        } else if (additive) {
            SET(KITE_MOVE_ADD(kite_index_array, target.x, target.y, move_step_duration));
        } else if (rotate) {
            SET(KITE_MOVE(kite_index_array, target.x, target.y, move_step_duration),
                KITE_ROTATION_ADD(kite_index_array, rotation_step_angle, rotation_step_duration));
        } else {
            SET(KITE_MOVE(kite_index_array, target.x, target.y, move_step_duration));
        }
    }
}

/**
 * @brief The function can be used to move the given kites via index along a
 * quadratic bezier curve while rotating them at the same time.
 *
 * The kites follow the absolute curve from p1 to p3. The curve is approximated
 * by straight segments, see tkbc_kite_bezier_emit() for the timing of the
 * movement and the rotation.
 *
 * @param env The global state of the application.
 * @param kite_index_array The kites represented by there kite_id.
 * @param p1 The start point of the curve.
 * @param p2 The control point of the curve.
 * @param p3 The end point of the curve.
 * @param move_duration The time that the movement along the curve should take
 * in seconds.
 * @param angle The angle in degrees the kites should rotate while moving.
 * @param rotation_duration The time that the rotation should take in seconds.
 */
Frames *tkbc_kite_bezier_quadratic_build(Env *env, Kite_Ids kite_index_array, Vector2 p1, Vector2 p2, Vector2 p3,
                                float move_duration, float angle, float rotation_duration) {
    float control_polygon_length = Vector2Distance(p1, p2) + Vector2Distance(p2, p3);
    size_t segment_count = tkbc_bezier_segment_count(control_polygon_length);
    Frames *chain = tkbc_frames_capture_begin(env, FRAMES_SEQUENTIAL);
    tkbc_kite_bezier_emit(env, kite_index_array, p1, p2, p3, (Vector2){0}, tkbc_bezier_quadratic_at, segment_count,
                          move_duration, angle, rotation_duration, false);
    Frames *captured = tkbc_frames_capture_end(env);
    return captured ? captured : chain;
}

static Frames *tkbc_bezier_finish(Env *env, Frames *chain) {
    if (!chain) {
        return NULL;
    }
    if (env && (env->frames_collect_depth > 0 || env->frames_capture_count > 0)) {
        return chain;
    }
    tkbc_emit_frames_chain_as_blocks(env, chain);
    return chain;
}

Frames *tkbc_kite_bezier_quadratic(Env *env, Kite_Ids kite_index_array, Vector2 p1, Vector2 p2, Vector2 p3,
                                   float move_duration, float angle, float rotation_duration) {
    return tkbc_bezier_finish(env, tkbc_kite_bezier_quadratic_build(env, kite_index_array, p1, p2, p3, move_duration,
                                                                    angle, rotation_duration));
}

/**
 * @brief The function can be used to move the given kites via index along a
 * quadratic bezier curve while rotating them at the same time.
 *
 * In contrast to tkbc_kite_bezier_quadratic() the implicit start point p1 is
 * the current position of every kite, so the kites keep their relative
 * formation, and p2 and p3 are given relative to that start point.
 *
 * @param env The global state of the application.
 * @param kite_index_array The kites represented by there kite_id.
 * @param p2 The control point of the curve, relative to the current kite
 * position.
 * @param p3 The end point of the curve, relative to the current kite position.
 * @param move_duration The time that the movement along the curve should take
 * in seconds.
 * @param angle The angle in degrees the kites should rotate while moving.
 * @param rotation_duration The time that the rotation should take in seconds.
 */
Frames *tkbc_kite_bezier_quadratic_add_build(Env *env, Kite_Ids kite_index_array, Vector2 p2, Vector2 p3,
                                            float move_duration, float angle, float rotation_duration) {
    Vector2 p1 = {0};
    float control_polygon_length = Vector2Length(p2) + Vector2Distance(p2, p3);
    size_t segment_count = tkbc_bezier_segment_count(control_polygon_length);
    Frames *chain = tkbc_frames_capture_begin(env, FRAMES_SEQUENTIAL);
    tkbc_kite_bezier_emit(env, kite_index_array, p1, p2, p3, (Vector2){0}, tkbc_bezier_quadratic_at, segment_count,
                          move_duration, angle, rotation_duration, true);
    Frames *captured = tkbc_frames_capture_end(env);
    return captured ? captured : chain;
}

Frames *tkbc_kite_bezier_quadratic_add(Env *env, Kite_Ids kite_index_array, Vector2 p2, Vector2 p3,
                                       float move_duration, float angle, float rotation_duration) {
    return tkbc_bezier_finish(env, tkbc_kite_bezier_quadratic_add_build(env, kite_index_array, p2, p3, move_duration,
                                                                        angle, rotation_duration));
}

/**
 * @brief The function can be used to move the given kites via index along a
 * cubic bezier curve while rotating them at the same time.
 *
 * The kites follow the absolute curve from p1 to p4. The curve is approximated
 * by straight segments, see tkbc_kite_bezier_emit() for the timing of the
 * movement and the rotation.
 *
 * @param env The global state of the application.
 * @param kite_index_array The kites represented by there kite_id.
 * @param p1 The start point of the curve.
 * @param p2 The first control point of the curve.
 * @param p3 The second control point of the curve.
 * @param p4 The end point of the curve.
 * @param move_duration The time that the movement along the curve should take
 * in seconds.
 * @param angle The angle in degrees the kites should rotate while moving.
 * @param rotation_duration The time that the rotation should take in seconds.
 */
Frames *tkbc_kite_bezier_cubic_build(Env *env, Kite_Ids kite_index_array, Vector2 p1, Vector2 p2, Vector2 p3,
                                    Vector2 p4, float move_duration, float angle, float rotation_duration) {
    float control_polygon_length = Vector2Distance(p1, p2) + Vector2Distance(p2, p3) + Vector2Distance(p3, p4);
    size_t segment_count = tkbc_bezier_segment_count(control_polygon_length);
    Frames *chain = tkbc_frames_capture_begin(env, FRAMES_SEQUENTIAL);
    tkbc_kite_bezier_emit(env, kite_index_array, p1, p2, p3, p4, tkbc_bezier_cubic_at, segment_count, move_duration,
                          angle, rotation_duration, false);
    Frames *captured = tkbc_frames_capture_end(env);
    return captured ? captured : chain;
}

Frames *tkbc_kite_bezier_cubic(Env *env, Kite_Ids kite_index_array, Vector2 p1, Vector2 p2, Vector2 p3, Vector2 p4,
                               float move_duration, float angle, float rotation_duration) {
    return tkbc_bezier_finish(env, tkbc_kite_bezier_cubic_build(env, kite_index_array, p1, p2, p3, p4, move_duration,
                                                                angle, rotation_duration));
}

/**
 * @brief The function can be used to move the given kites via index along a
 * cubic bezier curve while rotating them at the same time.
 *
 * In contrast to tkbc_kite_bezier_cubic() the implicit start point p1 is the
 * current position of every kite, so the kites keep their relative formation,
 * and p2, p3 and p4 are given relative to that start point.
 *
 * @param env The global state of the application.
 * @param kite_index_array The kites represented by there kite_id.
 * @param p2 The first control point of the curve, relative to the current kite
 * position.
 * @param p3 The second control point of the curve, relative to the current kite
 * position.
 * @param p4 The end point of the curve, relative to the current kite position.
 * @param move_duration The time that the movement along the curve should take
 * in seconds.
 * @param angle The angle in degrees the kites should rotate while moving.
 * @param rotation_duration The time that the rotation should take in seconds.
 */
Frames *tkbc_kite_bezier_cubic_add_build(Env *env, Kite_Ids kite_index_array, Vector2 p2, Vector2 p3, Vector2 p4,
                                        float move_duration, float angle, float rotation_duration) {
    Vector2 p1 = {0};
    float control_polygon_length = Vector2Length(p2) + Vector2Distance(p2, p3) + Vector2Distance(p3, p4);
    size_t segment_count = tkbc_bezier_segment_count(control_polygon_length);
    Frames *chain = tkbc_frames_capture_begin(env, FRAMES_SEQUENTIAL);
    tkbc_kite_bezier_emit(env, kite_index_array, p1, p2, p3, p4, tkbc_bezier_cubic_at, segment_count, move_duration,
                          angle, rotation_duration, true);
    Frames *captured = tkbc_frames_capture_end(env);
    return captured ? captured : chain;
}

Frames *tkbc_kite_bezier_cubic_add(Env *env, Kite_Ids kite_index_array, Vector2 p2, Vector2 p3, Vector2 p4,
                                   float move_duration, float angle, float rotation_duration) {
    return tkbc_bezier_finish(env, tkbc_kite_bezier_cubic_add_build(env, kite_index_array, p2, p3, p4, move_duration,
                                                                    angle, rotation_duration));
}

// ===========================================================================
// ========================== SCRIPT BY NAME ====================================
// ===========================================================================

/**
 * @brief Expands the script registered under the given name into the script
 * currently being built, like a bezier/team figure: the returned SEQUENTIAL
 * chain holds a deep copy of every authored block of the named script, so
 * the blocks run one after another inside the chain while the chain itself
 * runs in parallel with its siblings inside SET(...). As a statement the
 * blocks are registered as consecutive script blocks instead. Referencing
 * several scripts in one SET therefore plays them all at the same time
 * inside the enclosing new script.
 *
 * Only scripts already finished with script_end() (and thus present in
 * env->scripts) can be referenced; the script currently being built cannot
 * refer to itself. The copies are reset to their authored state, so a named
 * script that already played (durations spent, frames finished) still
 * replays in full, and its kite start positions are re-patched from the live
 * kites when the enclosing block is registered. An unknown or empty name
 * warns and yields an empty chain, so the remaining SET(...) arguments (a
 * NULL would end the variadic registration) still take effect.
 *
 * @param env The global state of the application.
 * @param name The name given to script_begin(...) of the referenced script
 *             (for .kite scripts the file name, e.g. "first.kite").
 * @return The sequential chain, or NULL when env is invalid / out of memory.
 */
Frames *tkbc_script_by_name_build(Env *env, const char *name) {
    if (!env) {
        return NULL;
    }
    Frames *chain = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_SEQUENTIAL);
    if (!chain) {
        return NULL;
    }
    if (!env->script_setup) {
        tkbc_fprintf(stderr, "WARNING", "script_by_name(\"%s\") ignored: no script is being built (script_begin() missing).\n",
                     name ? name : "");
        return chain;
    }
    if (!name || name[0] == '\0') {
        tkbc_fprintf(stderr, "WARNING", "script_by_name() ignored: the script name is empty.\n");
        return chain;
    }

    Script *script = tkbc_find_script_by_name(env, name);
    if (!script) {
        tkbc_fprintf(stderr, "WARNING",
                     "No script named \"%s\" found. Only scripts already finished with script_end() can be referenced by name.\n",
                     name);
        return chain;
    }

    // Copy the authored blocks, not the per-tick upscaled timeline.
    const Frames *blocks = (script->original_elements && script->original_count > 0) ? script->original_elements
                                                                                      : script->elements;
    size_t block_count = (script->original_elements && script->original_count > 0) ? script->original_count
                                                                                   : script->count;
    for (size_t i = 0; i < block_count; ++i) {
        Frames *copy = tkbc_deep_copy_frames_node(&env->scratch_buf_script.space, (Frames *) &blocks[i]);
        if (!copy) {
            continue;
        }
        tkbc_reset_frames_state_recursive(copy);
        copy->frames_index = 0;
        copy->is_upscaled = false;
        // Start positions are geometry of the referenced script's build;
        // registration of the enclosing block patches them from the live
        // kites, exactly like for freshly authored frames.
        copy->kite_frame_positions = (Kite_Positions){0};
        tkbc_frames_node_push_frames(&env->scratch_buf_script.space, chain, copy);
    }

    return chain;
}

/**
 * @brief Finishes a script-by-name chain like the bezier builders do: inside
 * SET(...) the chain is returned as a collection element, and at top level
 * its blocks are registered as consecutive script blocks. The parser uses
 * tkbc_script_by_name_build() directly and pushes the chain into its own
 * collector instead.
 *
 * @param env The global state of the application.
 * @param name The name of the referenced script.
 * @return The sequential chain, or NULL when env is invalid / out of memory.
 */
Frames *tkbc_script_by_name(Env *env, const char *name) {
    Frames *chain = tkbc_script_by_name_build(env, name);
    if (!chain) {
        return NULL;
    }
    if (env->frames_collect_depth > 0 || env->frames_capture_count > 0) {
        return chain;
    }
    tkbc_emit_frames_chain_as_blocks(env, chain);
    return chain;
}

static void tkbc_print_frame_element(FILE *stream, const Frame_Element *element, int depth);

static void tkbc_print_frames_node(FILE *stream, const Frames *node, int depth) {
    for (size_t i = 0; i < (size_t) depth; ++i) {
        fprintf(stream, "  ");
    }
    fprintf(stream, "%s (mode=%s):\n", node->mode == FRAMES_SEQUENTIAL ? "Frames-Chain" : "Frames",
            node->mode == FRAMES_SEQUENTIAL ? "SEQUENTIAL" : "PARALLEL");
    for (size_t i = 0; i < node->count; ++i) {
        tkbc_print_frame_element(stream, &node->elements[i], depth + 1);
    }
}

static void tkbc_print_frame_element(FILE *stream, const Frame_Element *element, int depth) {
    if (element->kind == FRAME_NODE_FRAMES) {
        tkbc_print_frames_node(stream, element->as.frames, depth);
        return;
    }
    const Frame *frame = &element->as.frame;
    for (size_t i = 0; i < (size_t) depth; ++i) {
        fprintf(stream, "  ");
    }
    fprintf(stream, "{\n");
    for (size_t i = 0; i < (size_t) depth; ++i) {
        fprintf(stream, "  ");
    }
    fprintf(stream, "Index:%zu\n", frame->index);

    for (size_t i = 0; i < (size_t) depth; ++i) {
        fprintf(stream, "  ");
    }
    if (frame->kite_id_array.count) {
        fprintf(stream, "Kite-Ids: [%zu", frame->kite_id_array.elements[0]);
        for (size_t index = 1; index < frame->kite_id_array.count; ++index) {
            fprintf(stream, ", %zu", frame->kite_id_array.elements[index]);
        }
    } else {
        fprintf(stream, "Kite-Indies: [");
    }
    fprintf(stream, "]\n");

    for (size_t i = 0; i < (size_t) depth; ++i) {
        fprintf(stream, "  ");
    }
    fprintf(stream, "Duration:%fs\n", frame->duration);
    for (size_t i = 0; i < (size_t) depth; ++i) {
        fprintf(stream, "  ");
    }
    fprintf(stream, "Finished:%s\n", frame->finished ? "TRUE" : "FALSE");
    int kind = frame->kind;
    switch (kind) {
    case ACTION_KITE_QUIT: {
        fprintf(stream, "Action-Kind: KITE_QUIT\n");
    } break;

    case ACTION_KITE_WAIT: {
        fprintf(stream, "Action-Kind: KITE_WAIT\n");
    } break;

    case ACTION_KITE_MOVE: {
        fprintf(stream, "Action-Kind: Kite_Move\n");
        Move_Action action = frame->action.as_move;
        fprintf(stream, "  Position:(%f,%f)\n", action.position.x, action.position.y);
    } break;

    case ACTION_KITE_MOVE_ADD: {
        fprintf(stream, "Action-Kind: KITE_MOVE_ADD\n");
        Move_Add_Action action = frame->action.as_move_add;
        fprintf(stream, "  Position:(%f,%f)\n", action.position.x, action.position.y);
    } break;

    case ACTION_KITE_ROTATION: {
        fprintf(stream, "Action-Kind: KITE_ROTATION\n");
        Rotation_Action action = frame->action.as_rotation;
        fprintf(stream, "  Angle:%f\n", action.angle);
    } break;

    case ACTION_KITE_ROTATION_ADD: {
        fprintf(stream, "Action-Kind: KITE_ROTATION_ADD\n");
        Rotation_Add_Action action = frame->action.as_rotation_add;
        fprintf(stream, "  Angle:%f\n", action.angle);
    } break;

    case ACTION_KITE_TIP_ROTATION: {
        fprintf(stream, "Action-Kind: KITE_TIP_ROTATION\n");
        Tip_Rotation_Action action = frame->action.as_tip_rotation;
        fprintf(stream, "  Angle:%f\n", action.angle);
        fprintf(stream, "  Tip:%s\n", action.tip == LEFT_TIP ? "LEFT_TIP" : "RIGHT_TIP");
    } break;

    case ACTION_KITE_TIP_ROTATION_ADD: {
        fprintf(stream, "Action-Kind: KITE_TIP_ROTATION_ADD\n");
        Tip_Rotation_Add_Action action = frame->action.as_tip_rotation_add;
        fprintf(stream, "  Angle:%f\n", action.angle);
        fprintf(stream, "  Tip:%s\n", action.tip == LEFT_TIP ? "LEFT_TIP" : "RIGHT_TIP");
    } break;

    default: {
        assert(0 && "UNREACHABLE tkbc_print_script");
    } break;
    }

    for (size_t i = 0; i < (size_t) depth; ++i) {
        fprintf(stream, "  ");
    }
    fprintf(stream, "}\n");
}

/**
 * @brief The function prints the given script that has to be in memory to the
 * specified output in a debug format.
 *
 * @param stream The stream where the output of the debug print will end up,
 * if NULL is provided the print will be omitted.
 * @param script The pointer to the script that should be printed.
 */
void tkbc_print_script(FILE *stream, Script *script) {
    if (!stream) {
        return;
    }

    char uuid_buf[37];
    tkbc_uuid_to_string(script->id, uuid_buf);
    fprintf(stream, "Script: %s\n", uuid_buf);
    for (size_t block = 0; block < script->count; ++block) {
        fprintf(stream, "  Block-Index: %zu%s\n", script->elements[block].frames_index,
                script->elements[block].is_upscaled ? " (upscaled)" : "");

        fprintf(stream, "    Kite-Frames:\n");
        tkbc_print_frames_node(stream, &script->elements[block], 2);

        fprintf(stream, "    Kite-Frame-Positions:\n");
        fprintf(stream, "    {\n");
        for (size_t kite_frame_poition = 0; kite_frame_poition < script->elements[block].kite_frame_positions.count;
             ++kite_frame_poition) {

            fprintf(stream, "      {\n");
            Kite_Position *kp = &script->elements[block].kite_frame_positions.elements[kite_frame_poition];
            fprintf(stream, "      Kite:%zu\n", kp->kite_id);
            fprintf(stream, "      Angle:%f\n", kp->angle);
            fprintf(stream, "      Position:(%f,%f)\n", kp->position.x, kp->position.y);
            fprintf(stream, "      }\n");
        }
        fprintf(stream, "    }\n");
    }
}


/**
 * @brief The function prints all scripts that are in memory to the specified
 * output in a  debug format.
 *
 * @param stream The stream where the output of the debug print will end up,
 * if NULL is provided the print will be omitted.
 * @param env The global state of the application.
 */
void tkbc_print_all_scripts(FILE *stream, Env *env) {
    if (!stream) {
        return;
    }
    for (size_t i = 0; i < env->scripts.count; ++i) {
        tkbc_print_script(stream, &env->scripts.elements[i]);
    }
}

/**
 * @brief The function prints all scripts that are in memory to the specified
 * output in a  debug format. In a second step the scripts are going to be
 * exported and saved in .kite file with the corresponding script name, that
 * is specified at the script declaration time or it will get a custom
 * generated name with an id, if no name was specified.
 *
 * @param stream The stream where the output of the debug print will end up,
 * if NULL is provided the print will be omitted.
 * @param env The global state of the application.
 * @param path The directory where the scripts should be exported.
 */
void tkbc_debug_print_and_export_all_scripts(FILE *stream, Env *env, const char *path) {
    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (stream) {
            tkbc_print_script(stream, &env->scripts.elements[i]);
        }
        int ret = tkbc_export_all_scripts_to_dot_kite_file_from_mem(env, path);
        assert(ret == 0 && "ERROR: Not all the scripts are correctly exported.");
        (void) ret;
    }
}
