#include "raylib.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../../external/space/space.h"
#include "../../external/profiler/profiler.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include "tkbc-keymaps.h"
#include "tkbc-script-converter.h"
#include "tkbc-script-handler.h"
#include "tkbc.h"

#include "raymath.h"
#include "tkbc-script-api.h"
#include "tkbc-ui.h"

// ========================== Script Handler =================================

/**
 * @brief The function can be used to get a new allocated zero initialized
 * frame.
 *
 * @param space The space where the allocation should happen.
 * @return A new on the heap allocated frame region is given back.
 */
Frame *tkbc_init_frame(Space *space) {
    Frame *frame = space_malloc(space, sizeof(*frame));
    if (frame == NULL) {
        tkbc_fprintf(stderr, "ERROR", "No more memory can be allocated.\n");
        return NULL;
    }
    memset(frame, 0, sizeof(*frame));
    frame->node_kind = FRAME_NODE_FRAME;
    return frame;
}

/**
 * @brief Wraps a Frame value as a collection element.
 *
 * @param frame The leaf frame to wrap (copied by value).
 * @return The element with kind FRAME_NODE_FRAME.
 */
Frame_Element tkbc_frame_element_from_frame(Frame frame) {
    Frame_Element element = {0};
    element.kind = FRAME_NODE_FRAME;
    element.as.frame = frame;
    element.as.frame.node_kind = FRAME_NODE_FRAME;
    return element;
}

/**
 * @brief Wraps a heap Frames node as a collection element.
 *
 * @param frames The nested collection to wrap (not copied).
 * @return The element with kind FRAME_NODE_FRAMES.
 */
Frame_Element tkbc_frame_element_from_frames(Frames *frames) {
    Frame_Element element = {0};
    element.kind = FRAME_NODE_FRAMES;
    element.as.frames = frames;
    if (frames) {
        frames->node_kind = FRAME_NODE_FRAMES;
    }
    return element;
}

/**
 * @brief Allocates a zeroed heap Frames node in the given space.
 *
 * @param space The allocator that owns the node.
 * @param mode PARALLEL for a SET group, SEQUENTIAL for a bezier/team chain.
 * @return The new node, or NULL when the allocation fails.
 */
Frames *tkbc_frames_node_alloc(Space *space, Frames_Mode mode) {
    Frames *node = space_malloc(space, sizeof(*node));
    if (!node) {
        return NULL;
    }
    memset(node, 0, sizeof(*node));
    node->node_kind = FRAME_NODE_FRAMES;
    node->mode = mode;
    return node;
}

/**
 * @brief Appends a Frame leaf to a collection node.
 *
 * @param space The allocator that owns the element array growth.
 * @param node The collection receiving the leaf.
 * @param frame The leaf frame (copied by value).
 */
void tkbc_frames_node_push_frame(Space *space, Frames *node, Frame frame) {
    if (!node) {
        return;
    }
    Frame_Element element = tkbc_frame_element_from_frame(frame);
    element.index = node->count;
    element.as.frame.index = node->count;
    space_dap(space, node, element);
}

/**
 * @brief Appends a nested collection to a collection node.
 *
 * @param space The allocator that owns the element array growth.
 * @param node The collection receiving the nested collection.
 * @param child The nested collection (ownership stays with the caller arena).
 */
void tkbc_frames_node_push_frames(Space *space, Frames *node, Frames *child) {
    if (!node || !child) {
        return;
    }
    Frame_Element element = tkbc_frame_element_from_frames(child);
    element.index = node->count;
    space_dap(space, node, element);
}

/**
 * @brief Deep copies a Frames collection into a new heap node.
 *
 * @param space The allocator that owns the copy.
 * @param frames The collection to copy.
 * @return The heap copy, or NULL for a NULL input / allocation failure.
 */
Frames *tkbc_deep_copy_frames_node(Space *space, Frames *frames) {
    if (!frames) {
        return NULL;
    }
    Frames *node = tkbc_frames_node_alloc(space, frames->mode);
    if (!node) {
        return NULL;
    }
    *node = tkbc_deep_copy_frames(space, frames);
    node->node_kind = FRAME_NODE_FRAMES;
    return node;
}

/**
 * @brief Counts the Frame leaves below a collection, recursively.
 *
 * @param frames The collection to inspect.
 * @return The leaf count (0 for NULL/empty).
 */
size_t tkbc_frames_leaf_count(const Frames *frames) {
    if (!frames) {
        return 0;
    }
    size_t total = 0;
    for (size_t i = 0; i < frames->count; ++i) {
        const Frame_Element *element = &frames->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            total += tkbc_frames_leaf_count(element->as.frames);
        } else {
            total += 1;
        }
    }
    return total;
}

/**
 * @brief Checks whether a collection contains a nested collection anywhere.
 *
 * @param frames The collection to inspect.
 * @return True when any element is a nested Frames.
 */
bool tkbc_frames_contains_collection(const Frames *frames) {
    if (!frames) {
        return false;
    }
    for (size_t i = 0; i < frames->count; ++i) {
        const Frame_Element *element = &frames->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Resets playback state (durations, finished flags, node cursors) of
 * a whole collection tree so it can be replayed or scrubbed from its start.
 *
 * @param frames The collection tree to reset.
 */
void tkbc_reset_frames_state_recursive(Frames *frames) {
    if (!frames) {
        return;
    }
    frames->finished = false;
    frames->started = false;
    frames->active_child = 0;
    for (size_t i = 0; i < frames->count; ++i) {
        Frame_Element *element = &frames->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            tkbc_reset_frames_state_recursive(element->as.frames);
        } else {
            element->as.frame.duration = element->as.frame.original_duration;
            element->as.frame.finished = false;
            element->as.frame.anchored = false;
        }
    }
}

/**
 * @brief Starts capturing every registered block into a fresh collection
 * node instead of appending it to the script being built.
 *
 * Used by the bezier/team builders (and the .kite parser for EXTERN inside
 * braces): while a capture is active, tkbc_register_frames_array() appends a
 * deep copy of each block to the capture node on top of the stack.
 *
 * @param env The global state of the application.
 * @param mode PARALLEL for a SET group, SEQUENTIAL for a bezier/team chain.
 * @return The new capture node, or NULL when the stack is full.
 */
Frames *tkbc_frames_capture_begin(Env *env, Frames_Mode mode) {
    if (!env || env->frames_capture_count >= 16) {
        return NULL;
    }
    Frames *node = tkbc_frames_node_alloc(&env->scratch_buf_script.space, mode);
    env->frames_capture_stack[env->frames_capture_count++] = node;
    return node;
}

/**
 * @brief Stops the innermost capture and returns its collection node.
 *
 * @param env The global state of the application.
 * @return The captured node, or NULL when no capture was active.
 */
Frames *tkbc_frames_capture_end(Env *env) {
    if (!env || env->frames_capture_count == 0) {
        return NULL;
    }
    return env->frames_capture_stack[--env->frames_capture_count];
}

/**
 * @brief Registers every segment of a SEQUENTIAL chain as its own script
 * block, in order. This is the classic top-level bezier/team behaviour.
 *
 * @param env The global state of the application.
 * @param chain The sequential chain whose segments should be registered.
 */
void tkbc_emit_frames_chain_as_blocks(Env *env, Frames *chain) {
    if (!env || !chain) {
        return;
    }
    if (chain->mode != FRAMES_SEQUENTIAL) {
        tkbc_register_frames_array(env, chain);
        return;
    }
    for (size_t i = 0; i < chain->count; ++i) {
        Frame_Element *element = &chain->elements[i];
        if (element->kind == FRAME_NODE_FRAMES && element->as.frames) {
            tkbc_register_frames_array(env, element->as.frames);
        } else if (element->kind == FRAME_NODE_FRAME) {
            Frames *segment = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_PARALLEL);
            tkbc_frames_node_push_frame(&env->scratch_buf_script.space, segment, element->as.frame);
            tkbc_register_frames_array(env, segment);
        }
    }
}

/**
 * @brief The function can be used to get a direct view pointer to the kite in
 * the kite_array stored in the env by providing its id.
 *
 * @param env The global state of the application.
 * @param id THe id that identifies the kite.
 * @return A pointer to the requested kite or NULL if the kite doesn't exist.
 */
Kite *tkbc_get_kite_by_id(Env *env, size_t id) {
    Kite_State *state = tkbc_kite_array_find_by_id(&env->kite_array, id);
    return state ? state->kite : NULL;
}

/**
 * @brief The function can be used to get a direct view pointer to the kite
 * state in the kite_array stored in the env by providing its id.
 *
 * @param env The global state of the application.
 * @param id THe id that identifies the kite.
 * @return A pointer to the requested kite or NULL if the kite doesn't exist.
 */
Kite_State *tkbc_get_kite_state_by_id(Env *env, size_t id) {
    return tkbc_kite_array_find_by_id(&env->kite_array, id);
}

/**
 * @brief The function check for the error and crashes if the kite doesn't
 * exist it will report the error.
 *
 * @param env The global state of the application.
 * @param id THe id that identifies the kite.
 * @return A pointer to the requested kite.
 */
Kite *tkbc_get_kite_by_id_unwrap(Env *env, size_t id) {
    Kite *kite = tkbc_get_kite_by_id(env, id);
    if (!kite) {
        tkbc_fprintf(stderr, "ERROR", "The kite index array is invalid.\n");
        tkbc_fprintf(stderr, "ERROR", "The id: %zu was not found.\n", id);
    }
    assert(kite != NULL);
    return kite;
}

/**
 * @brief The function checks if a given script, represented by its id, can be
 * found in the given scripts collection.
 *
 * @param scripts The collection of scripts.
 * @param script_id The id of a script to search for.
 * @return True if the given script was found in the scripts, otherwise false.
 */
bool tkbc_scripts_contains_id(Scripts scripts, UUID script_id) {
    for (size_t i = 0; i < scripts.count; ++i) {
        if (tkbc_uuid_equals(scripts.elements[i].id, script_id)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief The function can be used to check if the given id is located in the
 * kite_ids.
 *
 * @param kite_ids The ids array that potentially contains the id.
 * @param id The id to find.
 * @return True if the id was found, otherwise false.
 */
bool tkbc_contains_id(Kite_Ids kite_ids, size_t id) {
    for (size_t i = 0; i < kite_ids.count; ++i) {
        if (kite_ids.elements[i] == id) {
            return true;
        }
    }
    return false;
}

/**
 * @brief The function searches the kite array for the first active script kite
 * and stores its kite id.
 *
 * @param env The environment that holds the kite array.
 * @param id A pointer where the kite id of the found kite gets stored.
 * @return Returns true if an active script kite was found, otherwise false.
 */
bool tkbc_find_first_active_script_kite(Env *env, Id *id) {
    for (size_t k = 0; k < env->kite_array.count; ++k) {
        if (env->kite_array.elements[k].is_active && env->kite_array.elements[k].is_script_kite) {
            *id = env->kite_array.elements[k].kite_id;
            return true;
        }
    }
    return false;
}

/**
 * @brief Counts the number of active kites in the kite states array.
 *
 * @param kite_states The kite states array.
 * @return size_t The number of active kites.
 */
size_t tkbc_get_active_kite_count(Kite_States *kite_states) {
    size_t result = 0;
    for (size_t k = 0; k < kite_states->count; ++k) {
        if (kite_states->elements[k].is_active) {
            ++result;
        }
    }
    return result;
}

/**
 * @brief The function lets the original_elements point at the elements in the script if there is not upscaling yet.
 *
 * @param script The script where the redirect should happen.
 */
void tkbc_redirect_script_elements(Script *script) {
    if (!script->original_elements || script->original_count == 0) {
        script->internal_redirect = true;
        script->original_elements = script->elements;
        script->original_count = script->count;
        script->original_capacity = script->capacity;
    }
}

/**
 * @brief The function removes the internal pointer to the elements from the original_elements.
 *
 * @param script The script where the redirect is active.
 */
void tkbc_remove_redirect_script_elements(Script *script) {
    if (script->internal_redirect) {
        script->original_elements = NULL;
        script->original_count = 0;
        script->original_capacity = 0;
        script->internal_redirect = false;
    }
}

/**
 * @brief Returns the arena that owns the currently active (possibly upscaled)
 * blocks of a script, so position rewrites stay with their blocks and can be
 * dropped together with them.
 */
static Space *tkbc_script_timeline_space(Script *script) {
    return (script->original_elements && script->original_elements != script->elements) ? &script->upscale_space
                                                                                        : &script->space;
}

/**
 * @brief The function copies every single value even the values that are just
 * represented by a pointer of the struct Frames to a new instance. Every
 * internal pointer is a new one in the created representation and points to the
 * new copied values. The result is a complete copy of the given frames. It can
 * be used to move a creation of a temporary struct of type Frames to a
 * permanently stored one.
 *
 * @param space The space where the internal allocation should happen.
 * @param frames The pointer that holds the values that should be copied.
 * @return The value ready copy of the frames.
 */
Frames tkbc_deep_copy_frames(Space *space, Frames *frames) {
    Frames new_frames = {0};
    if (frames == NULL) {
        return new_frames;
    }
    new_frames.node_kind = FRAME_NODE_FRAMES;
    new_frames.frames_index = frames->frames_index;
    new_frames.is_upscaled = frames->is_upscaled;
    new_frames.mode = frames->mode;
    new_frames.finished = frames->finished;
    new_frames.started = frames->started;
    new_frames.active_child = frames->active_child;

    if (frames->kite_frame_positions.count) {
        space_dapc(space, &new_frames.kite_frame_positions, frames->kite_frame_positions.elements,
                   frames->kite_frame_positions.count);
    }

    if (frames->elements == NULL) {
        return new_frames;
    }

    for (size_t i = 0; i < frames->count; ++i) {
        Frame_Element *element = &frames->elements[i];
        Frame_Element copy = {0};
        copy.kind = element->kind;
        copy.index = element->index;
        if (element->kind == FRAME_NODE_FRAMES) {
            copy.as.frames = tkbc_deep_copy_frames_node(space, element->as.frames);
        } else {
            copy.as.frame = tkbc_deep_copy_frame(space, &element->as.frame);
            copy.as.frame.index = element->as.frame.index;
        }
        space_dap(space, &new_frames, copy);
    }

    return new_frames;
}

/**
 * @brief Returns the NUL terminated string of the input, "" when empty.
 */
const char *tkbc_text_input_cstr(const Text_Input *input) {
    if (!input || !input->text.elements) {
        return "";
    }
    return input->text.elements;
}

/**
 * @brief Ensures the text buffer can hold needed_count chars plus NUL.
 * Grows via space_realloc when space is NULL. The owning Space
 * is passed explicitly so inputs store no allocator pointer.
 */
bool tkbc_text_input_reserve(Space *space, Text_Buffer *buffer, size_t needed_count) {
    if (!buffer) {
        return false;
    }
    size_t need = needed_count + 1;
    if (need <= buffer->capacity) {
        return true;
    }
    size_t new_cap = buffer->capacity ? buffer->capacity : 64;
    while (new_cap < need) {
        new_cap *= 2;
    }
    size_t old_cap = buffer->capacity;
    char *new_elements = NULL;
    if (space) {
        new_elements = space_realloc(space, buffer->elements, old_cap, new_cap);
    } else {
        new_elements = realloc(buffer->elements, new_cap);
    }
    if (!new_elements) {
        return false;
    }
    buffer->elements = new_elements;
    buffer->capacity = new_cap;
    if (buffer->count >= new_cap) {
        buffer->count = new_cap - 1;
    }
    buffer->elements[buffer->count] = '\0';
    return true;
}

/**
 * @brief Copies str into the input buffer, growing it as needed.
 */
void tkbc_text_input_set_text(Text_Input *input, Space *space, const char *str) {
    if (!input) return;
    if (!str) str = "";
    size_t len = strlen(str);
    if (!tkbc_text_input_reserve(space, &input->text, len)) return;
    memcpy(input->text.elements, str, len + 1);
    input->text.count = len;
    if (input->cursor_pos > len) input->cursor_pos = len;
    if (input->selection_start != SIZE_MAX && input->selection_start > len) input->selection_start = len;
}

/**
 * @brief Initializes an input with the given allocator and initial content.
 */
void tkbc_text_input_init(Text_Input *input, Space *space, const char *initial) {
    if (!input) {
        return;
    }
    input->text.elements = NULL;
    input->text.count = 0;
    input->text.capacity = 0;
    tkbc_text_input_set_text(input, space, initial);
}

/**
 * @brief The function can be used to copy a frame struct.
 *
 * @param space The space where the internal allocation should happen.
 * @param frame The frame that should be copied.
 * @return The copy of the original fames provided in the argument.
 */
Frame tkbc_deep_copy_frame(Space *space, Frame *frame) {
    Frame f = {0};
    f.node_kind = FRAME_NODE_FRAME;
    f.duration = frame->duration;
    f.original_duration = frame->original_duration;
    f.finished = frame->finished;
    f.anchored = frame->anchored;
    f.kind = frame->kind;
    f.index = frame->index;
    f.action = frame->action;
    if (frame->kite_id_array.count) {
        space_dapc(space, &f.kite_id_array, frame->kite_id_array.elements, frame->kite_id_array.count);

        // This is new since 19.11.2025 Marvin Frohwitter
        f.kite_id_array.script_id_append = frame->kite_id_array.script_id_append;
    }

    return f;
}

/**
 * @brief The function copies every single value even the values that are just
 * represented by a pointer of the struct script to a new instance. It can
 * be used to move a creation of a temporary struct of type script to a
 * permanently stored one.
 *
 * @param space The space where authored data and the name should be allocated.
 * @param upscale_space The space where an existing upscaled timeline is copied to.
 * @param script The pointer that holds the values that should be copied.
 * @return The value ready copy of the script.
 */
Script tkbc_deep_copy_script(Space *space, Space *upscale_space, Script *script) {
    Script new_script = {0};
    if (!script) {
        return new_script;
    }
    new_script.id = script->id;
    new_script.was_send = script->was_send;
    new_script.is_live = script->is_live;

    // Owned kite ids live in the script's space and must travel with it.
    if (script->owned_kite_ids.count) {
        space_dapc(space, &new_script.owned_kite_ids, script->owned_kite_ids.elements, script->owned_kite_ids.count);
    }

    // Deep copy the name buffer into the new allocation. The name is stored
    // only in name_input.text.
    const char *src_name = tkbc_script_name(script);
    size_t src_len = strlen(src_name);
    if (src_len > 0 || script->name_input.text.elements) {
        char *dst = space_malloc(space, src_len + 1);
        if (dst) {
            memcpy(dst, src_name, src_len + 1);
            new_script.name_input.text.elements = dst;
            new_script.name_input.text.count = src_len;
            new_script.name_input.text.capacity = src_len + 1;
        }
    }
    new_script.name_input.box = script->name_input.box;
    new_script.name_input.shadow_text = script->name_input.shadow_text;
    new_script.name_input.font = script->name_input.font;
    new_script.name_input.text_color = script->name_input.text_color;
    new_script.name_input.font_size = script->name_input.font_size;
    new_script.name_input.spacing = script->name_input.spacing;
    new_script.name_input.cursor_pos = script->name_input.cursor_pos;
    new_script.name_input.selection_start = script->name_input.selection_start;
    new_script.name_input.max_char = script->name_input.max_char;
    new_script.name_input.scroll_offset = script->name_input.scroll_offset;
    new_script.name_input.char_allowed = script->name_input.char_allowed;
    new_script.name_input.activate = script->name_input.activate;
    new_script.name_input.user_data = script->name_input.user_data;
    new_script.name_input.is_active = script->name_input.is_active;

    bool is_upscaled = script->original_elements && script->original_elements != script->elements;
    Space *frames_space = is_upscaled ? upscale_space : space;
    for (size_t i = 0; i < script->count; ++i) {
        Frames frames = tkbc_deep_copy_frames(frames_space, &script->elements[i]);
        space_dap(frames_space, &new_script, frames);
    }

    if (is_upscaled) {
        size_t n = script->original_count;
        Frames *new_non_upscaled = space_malloc(space, n * sizeof(*new_non_upscaled));
        if (!new_non_upscaled) {
            return (Script){0};
        }

        for (size_t i = 0; i < n; ++i) {
            new_non_upscaled[i] = tkbc_deep_copy_frames(space, &script->original_elements[i]);
        }

        new_script.original_elements = new_non_upscaled;
        new_script.original_count = n;
        new_script.original_capacity = n;
    } else if (script->original_elements && script->original_count > 0) {
        // The originals are only an alias of the authored blocks. Keep that
        // relation instead of duplicating the same frames a second time.
        new_script.original_elements = new_script.elements;
        new_script.original_count = new_script.count;
        new_script.original_capacity = new_script.capacity;
        new_script.internal_redirect = true;
    }
    return new_script;
}

/**
 * @brief The function can be used to free all the elements and related memory
 * of the given frames. It recursevly handles all the internal saved values.
 *
 * @param frames The frames the memory should be free.
 */
void tkbc_destroy_frames_internal_data(Frames *frames) {
    if (!frames) {
        return;
    }

    for (size_t i = 0; i < frames->count; ++i) {
        Frame_Element *element = &frames->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            // The nested node struct itself is owned by an arena; only its
            // internal arrays are released here.
            tkbc_destroy_frames_internal_data(element->as.frames);
            continue;
        }
        if (element->as.frame.kite_id_array.elements) {
            free(element->as.frame.kite_id_array.elements);
            element->as.frame.kite_id_array.elements = NULL;
            element->as.frame.kite_id_array.count = 0;
            element->as.frame.kite_id_array.capacity = 0;
        }
    }

    if (frames->kite_frame_positions.elements) {
        free(frames->kite_frame_positions.elements);
        frames->kite_frame_positions.elements = NULL;
        frames->kite_frame_positions.count = 0;
        frames->kite_frame_positions.capacity = 0;
    }

    if (frames->elements) {
        free(frames->elements);
        frames->elements = NULL;
        frames->capacity = 0;
    }
    frames->count = 0;
}

/**
 * @brief The function can be used to free all the related memory inside of the
 * elements given frames but not the elements and the kite_frame_positions. The
 * count is just reset in the frames and kite_frame_positions. It recursevly
 * handles all the internal saved values.
 *
 * @param frames The frames that should be reset.
 */
void tkbc_reset_frames_internal_data(Frames *frames) {
    if (!frames) {
        return;
    }

    for (size_t i = 0; i < frames->count; ++i) {
        Frame_Element *element = &frames->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            tkbc_reset_frames_internal_data(element->as.frames);
            continue;
        }
        if (element->as.frame.kite_id_array.elements) {
            element->as.frame.kite_id_array.count = 0;
            element->as.frame.kite_id_array.capacity = 0;
        }
    }

    frames->kite_frame_positions.count = 0;
    frames->count = 0;
}

/**
 * @brief Checks if the given kite has a move frame (MOVE or MOVE_ADD) in the
 * current block.
 *
 * @param env The global state of the application.
 * @param kite_id The id of the kite to check.
 * @return True if a move frame exists for this kite, otherwise false.
 */
static bool tkbc_frame_contains_kite(const Frame *frame, Id kite_id) {
    for (size_t j = 0; j < frame->kite_id_array.count; ++j) {
        if (frame->kite_id_array.elements[j] == kite_id) {
            return true;
        }
    }
    return false;
}

// Searches the currently active leaves below a node: parallel collections
// contribute every child, sequential collections only their active child.
// This is the set of leaves that run at the same time as the leaf being
// rendered, so combined MOVE+TIP detection works through nesting.
static bool tkbc_active_has_move(const Frames *node, Id kite_id) {
    if (!node) {
        return false;
    }
    if (node->mode == FRAMES_SEQUENTIAL) {
        if (node->active_child >= node->count) {
            return false;
        }
        const Frame_Element *element = &node->elements[node->active_child];
        if (element->kind == FRAME_NODE_FRAMES) {
            return tkbc_active_has_move(element->as.frames, kite_id);
        }
        const Frame *f = &element->as.frame;
        return (f->kind == ACTION_KITE_MOVE || f->kind == ACTION_KITE_MOVE_ADD) && tkbc_frame_contains_kite(f, kite_id);
    }
    for (size_t i = 0; i < node->count; ++i) {
        const Frame_Element *element = &node->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            if (tkbc_active_has_move(element->as.frames, kite_id)) {
                return true;
            }
        } else {
            const Frame *f = &element->as.frame;
            if ((f->kind == ACTION_KITE_MOVE || f->kind == ACTION_KITE_MOVE_ADD) &&
                tkbc_frame_contains_kite(f, kite_id)) {
                return true;
            }
        }
    }
    return false;
}

static Frame *tkbc_active_tip_frame(const Frames *node, Id kite_id) {
    if (!node) {
        return NULL;
    }
    if (node->mode == FRAMES_SEQUENTIAL) {
        if (node->active_child >= node->count) {
            return NULL;
        }
        Frame_Element *element = &node->elements[node->active_child];
        if (element->kind == FRAME_NODE_FRAMES) {
            return tkbc_active_tip_frame(element->as.frames, kite_id);
        }
        Frame *f = &element->as.frame;
        if ((f->kind == ACTION_KITE_TIP_ROTATION || f->kind == ACTION_KITE_TIP_ROTATION_ADD) &&
            tkbc_frame_contains_kite(f, kite_id)) {
            return f;
        }
        return NULL;
    }
    for (size_t i = 0; i < node->count; ++i) {
        Frame_Element *element = &node->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            Frame *found = tkbc_active_tip_frame(element->as.frames, kite_id);
            if (found) {
                return found;
            }
        } else {
            Frame *f = &element->as.frame;
            if ((f->kind == ACTION_KITE_TIP_ROTATION || f->kind == ACTION_KITE_TIP_ROTATION_ADD) &&
                tkbc_frame_contains_kite(f, kite_id)) {
                return f;
            }
        }
    }
    return NULL;
}

static bool tkbc_kite_has_move_in_block(Env *env, Id kite_id) {
    return tkbc_active_has_move(env->frames, kite_id);
}

/**
 * @brief Checks if the given kite has a tip rotation frame (TIP_ROTATION or
 * TIP_ROTATION_ADD) in the current block.
 *
 * @param env The global state of the application.
 * @param kite_id The id of the kite to check.
 * @return The tip rotation frame for the kite or NULL if none exists.
 */
static Frame *tkbc_kite_tip_rotation_in_block(Env *env, Id kite_id) {
    return tkbc_active_tip_frame(env->frames, kite_id);
}

/**
 * @brief Computes the destination of a MOVE_ADD action that is combined with a
 * tip rotation frame in the same block. A tip rotation moves the kite center
 * around the tip, so the move destination has to account for that center
 * displacement. This prevents the infinite loop where the move and the tip
 * rotation fight over kite->center without modifying the frame action.
 *
 * @param kite The kite that is moved.
 * @param tip_frame The tip rotation frame of the kite in the current block.
 * @param offset The original MOVE_ADD offset.
 * @return The combined destination of the move.
 */
static Vector2 tkbc_combined_move_destination(Kite *kite, Frame *tip_frame, Vector2 offset) {
    Tip_Rotation_Action *tip_action = &tip_frame->action.as_tip_rotation;

    Vector2 saved_center = kite->center;
    float saved_angle = kite->angle;

    // Provided the old position, because the kite center moves as a circle
    // around the old fixed position.
    kite->center = kite->old_center;
    kite->angle = kite->old_angle;
    tkbc_kite_update_internal(kite);

    float final_tip_angle =
        tip_frame->kind == ACTION_KITE_TIP_ROTATION_ADD ? kite->old_angle + tip_action->angle : tip_action->angle;
    tkbc_tip_rotation(kite, &kite->old_center, final_tip_angle, tip_action->tip);

    Vector2 destination = Vector2Add(kite->center, offset);

    kite->center = saved_center;
    kite->angle = saved_angle;
    tkbc_kite_update_internal(kite);

    return destination;
}

/**
 * @brief The function supports all the action kinds that are defined. It can be
 * used to calculate the given frame and its action. For kite actions the new
 * state of the kite results and the internal action values related to time and
 * intermediate positioning is saved and ready to use in a nest update call.
 *
 * @param env The global state of the application.
 * @param frame The frame the action should the handled for. It also can hold
 * intermediate values.
 * @return true if a global quit is active fired, otherwise false.
 */
void tkbc_render_frame_with_dt(Env *env, Frame *frame, float dt) {
    Kite *kite = NULL;
    Frame *env_frame = frame;
    // Interpolation keeps using the full action time while the remaining
    // duration is counted down separately as the hard finish guard.
    const float action_duration = frame->original_duration;

    assert(ACTION_KIND_COUNT == 9 && "NOT ALL THE Action_Kinds ARE IMPLEMENTED");
    switch (frame->kind) {
    case ACTION_KITE_QUIT: {
        size_t total_leaves = env->frames ? tkbc_frames_leaf_count(env->frames) : 1;
        if (total_leaves == 1 && !env->global_quit.is_script_quit) {
            env->global_quit.script_quit_duration = frame->duration;
            env->global_quit.is_script_quit = true;
        }
        if (total_leaves > 0 && tkbc_check_finished_frames_count(env) + 1 >= total_leaves) {
            frame->finished = true;
            break;
        }
    } /* FALLTHROUGH */
    case ACTION_KITE_WAIT: {
        if (frame->duration > 0) {
            frame->duration -= dt;
        }
    } break;

    case ACTION_KITE_MOVE_ADD: {
        Move_Add_Action *action = &frame->action.as_move_add;

        for (size_t i = 0; i < env_frame->kite_id_array.count; ++i) {
            Id id = env_frame->kite_id_array.elements[i];
            kite = tkbc_get_kite_by_id(env, id);
            if (!kite) {
                continue;
            }

            Vector2 dest_position = Vector2Add(kite->old_center, action->position);
            Frame *tip_frame = tkbc_kite_tip_rotation_in_block(env, id);
            if (tip_frame) {
                dest_position = tkbc_combined_move_destination(kite, tip_frame, action->position);
            }
            Vector2 d = tkbc_script_move_with_dt(kite, dest_position, action_duration, dt);

            if (Vector2Equals(dest_position, kite->old_center)) {
                // The frame still has to wait out its duration. The countdown
                // at the end of this function finishes it.
                continue;
            }

            int res = fabsf(dest_position.x - kite->center.x) <= d.x && fabsf(dest_position.y - kite->center.y) <= d.y;

            if (res) {
                frame->finished = true;
                tkbc_script_move_with_dt(kite, dest_position, 0, dt);
            }
        }

    } break;

    case ACTION_KITE_MOVE: {
        Move_Action *action = &frame->action.as_move;

        for (size_t i = 0; i < env_frame->kite_id_array.count; ++i) {
            Id id = env_frame->kite_id_array.elements[i];
            kite = tkbc_get_kite_by_id(env, id);
            if (!kite) {
                continue;
            }

            Vector2 d = tkbc_script_move_with_dt(kite, action->position, action_duration, dt);

            if (Vector2Equals(action->position, Vector2Zero())) {
                // A move to the origin is a timed hold; the countdown at the
                // end of this function finishes it.
                continue;
            }

            int res =
                fabsf(action->position.x - kite->center.x) <= d.x && fabsf(action->position.y - kite->center.y) <= d.y;

            if (res) {
                frame->finished = true;
                tkbc_script_move_with_dt(kite, action->position, 0, dt);
            }
        }
    } break;

    case ACTION_KITE_ROTATION_ADD: {
        Rotation_Action *action = &frame->action.as_rotation_add;

        for (size_t i = 0; i < env_frame->kite_id_array.count; ++i) {
            Id id = env_frame->kite_id_array.elements[i];
            kite = tkbc_get_kite_by_id(env, id);
            if (!kite) {
                continue;
            }

            float d = tkbc_script_rotate_with_dt(kite, action->angle, action_duration, true, dt);
            if (action->angle == 0) {
                // A zero-angle rotation is a timed hold; the countdown at the
                // end of this function finishes it.
                continue;
            }

            int result = fabsf((kite->old_angle + action->angle) - kite->angle) <= d;
            if (result) {
                frame->finished = true;
                // Enable for setting the correct angle precision.
                tkbc_script_rotate_with_dt(kite, action->angle, 0, true, dt);
            }
        }
    } break;

    case ACTION_KITE_ROTATION: {
        Rotation_Action *action = &frame->action.as_rotation;

        for (size_t i = 0; i < env_frame->kite_id_array.count; ++i) {
            Id id = env_frame->kite_id_array.elements[i];
            kite = tkbc_get_kite_by_id(env, id);
            if (!kite) {
                continue;
            }

            float intermediate_angle = tkbc_check_angle_zero(kite, frame->kind, *(Action *) action, action_duration);
            float d = tkbc_script_rotate_with_dt(kite, intermediate_angle, action_duration, false, dt);

            if (action->angle == 0) {
                // A zero-angle rotation is a timed hold; the countdown at the
                // end of this function finishes it.
                continue;
            }

            // NOTE: Different from the ADDing version.
            int result = fabsf(fabsf(fmodf(action->angle, 360)) - fabsf(fmodf(kite->angle, 360))) <= d;
            if (result) {
                frame->finished = true;
                // Enable for setting the correct angle precision.
                tkbc_script_rotate_with_dt(kite, intermediate_angle, 0, false, dt);
            }
        }
    } break;

    case ACTION_KITE_TIP_ROTATION_ADD: {
        Tip_Rotation_Action *action = &frame->action.as_tip_rotation_add;

        for (size_t i = 0; i < env_frame->kite_id_array.count; ++i) {
            Id id = env_frame->kite_id_array.elements[i];
            kite = tkbc_get_kite_by_id(env, id);
            if (!kite) {
                continue;
            }

            // When combined with a move frame, use angle-only rotation so the
            // move handles the full center animation without interference.
            bool has_move = tkbc_kite_has_move_in_block(env, id);

            float d;
            if (has_move) {
                d = tkbc_script_rotate_with_dt(kite, action->angle, action_duration, true, dt);
            } else {
                d = tkbc_script_rotate_tip_with_dt(kite, action->tip, action->angle, action_duration, true, dt);
            }
            if (action->angle == 0) {
                // A zero-angle rotation is a timed hold; the countdown at the
                // end of this function finishes it.
                continue;
            }

            int result = fabsf((kite->old_angle + action->angle) - kite->angle) <= d;
            if (result) {
                frame->finished = true;
                if (has_move) {
                    tkbc_script_rotate_with_dt(kite, action->angle, 0, true, dt);
                } else {
                    tkbc_script_rotate_tip_with_dt(kite, action->tip, action->angle, 0, true, dt);
                }
            }
        }
    } break;

    case ACTION_KITE_TIP_ROTATION: {
        Tip_Rotation_Action *action = &frame->action.as_tip_rotation;

        for (size_t i = 0; i < env_frame->kite_id_array.count; ++i) {
            Id id = env_frame->kite_id_array.elements[i];
            kite = tkbc_get_kite_by_id(env, id);
            if (!kite) {
                continue;
            }

            bool has_move = tkbc_kite_has_move_in_block(env, id);
            float intermediate_angle = tkbc_check_angle_zero(kite, frame->kind, *(Action *) action, action_duration);

            float d;
            if (has_move) {
                d = tkbc_script_rotate_with_dt(kite, intermediate_angle, action_duration, false, dt);
            } else {
                d = tkbc_script_rotate_tip_with_dt(kite, action->tip, intermediate_angle, action_duration, false, dt);
            }

            if (action->angle == 0) {
                // A zero-angle rotation is a timed hold; the countdown at the
                // end of this function finishes it.
                continue;
            }

            // NOTE: Different from the ADDing version.
            int result = fabsf(fabsf(fmodf(action->angle, 360)) - fabsf(fmodf(kite->angle, 360))) <= d;
            if (result) {
                frame->finished = true;
                if (has_move) {
                    tkbc_script_rotate_with_dt(kite, intermediate_angle, 0, false, dt);
                } else {
                    tkbc_script_rotate_tip_with_dt(kite, action->tip, intermediate_angle, 0, false, dt);
                }
            }
        }
    } break;

    default: assert(0 && "UNREACHABLE tkbc_render_frame()");
    }

    // Count down every action frame exactly once per update. WAIT has its own
    // countdown and QUIT uses the global quit timer.
    if (frame->kind != ACTION_KITE_WAIT && frame->kind != ACTION_KITE_QUIT) {
        frame->duration -= dt;
    }

    if (frame->duration <= 0) {
        frame->duration = 0;
        frame->finished = true;
    }
}

static bool tkbc_element_finished(const Frame_Element *element) {
    if (!element) {
        return true;
    }
    if (element->kind == FRAME_NODE_FRAMES) {
        return !element->as.frames || element->as.frames->finished;
    }
    return element->as.frame.finished;
}

static bool tkbc_frames_all_finished(const Frames *frames) {
    if (!frames) {
        return true;
    }
    for (size_t i = 0; i < frames->count; ++i) {
        if (!tkbc_element_finished(&frames->elements[i])) {
            return false;
        }
    }
    return true;
}

static size_t tkbc_frames_finished_leaf_count(const Frames *frames) {
    if (!frames) {
        return 0;
    }
    size_t total = 0;
    for (size_t i = 0; i < frames->count; ++i) {
        const Frame_Element *element = &frames->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            total += tkbc_frames_finished_leaf_count(element->as.frames);
        } else if (element->as.frame.finished) {
            total += 1;
        }
    }
    return total;
}

// Anchors every kite of the currently active frontier to its current state
// and marks the anchored nodes started. Parallel collections anchor every
// child; a sequential collection anchors only its active child, so later
// segments anchor when they actually start.
static void tkbc_anchor_frontier(Env *env, Frames *node) {
    if (!node) {
        return;
    }
    node->started = true;
    if (node->mode == FRAMES_SEQUENTIAL) {
        if (node->active_child >= node->count) {
            return;
        }
        Frame_Element *element = &node->elements[node->active_child];
        if (element->kind == FRAME_NODE_FRAMES) {
            tkbc_anchor_frontier(env, element->as.frames);
        } else {
            element->as.frame.anchored = true;
            for (size_t j = 0; j < element->as.frame.kite_id_array.count; ++j) {
                Kite *kite = tkbc_get_kite_by_id(env, element->as.frame.kite_id_array.elements[j]);
                if (kite) {
                    kite->old_angle = kite->angle;
                    kite->old_center = kite->center;
                }
            }
        }
        return;
    }
    for (size_t i = 0; i < node->count; ++i) {
        Frame_Element *element = &node->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            tkbc_anchor_frontier(env, element->as.frames);
        } else {
            element->as.frame.anchored = true;
            for (size_t j = 0; j < element->as.frame.kite_id_array.count; ++j) {
                Kite *kite = tkbc_get_kite_by_id(env, element->as.frame.kite_id_array.elements[j]);
                if (kite) {
                    kite->old_angle = kite->angle;
                    kite->old_center = kite->center;
                }
            }
        }
    }
}

/**
 * @brief Renders one collection node with the given frame time.
 *
 * A PARALLEL node renders every child together. A SEQUENTIAL node renders
 * only its active child and advances to the next segment once that child
 * finished; the next segment starts on the following call, exactly like
 * consecutive top-level blocks. Nodes anchor their kites (old_center /
 * old_angle) when they first become active.
 *
 * @param env The global state of the application.
 * @param frames The collection node to render.
 * @param dt The frame time in seconds.
 */
void tkbc_render_frames_with_dt(Env *env, Frames *frames, float dt) {
    if (!env || !frames || frames->finished) {
        return;
    }
    if (!frames->started) {
        tkbc_anchor_frontier(env, frames);
    }

    if (frames->mode == FRAMES_SEQUENTIAL) {
        while (frames->active_child < frames->count && tkbc_element_finished(&frames->elements[frames->active_child])) {
            frames->active_child += 1;
        }
        if (frames->active_child >= frames->count) {
            frames->finished = true;
            return;
        }
        Frame_Element *element = &frames->elements[frames->active_child];
        if (element->kind == FRAME_NODE_FRAMES) {
            tkbc_render_frames_with_dt(env, element->as.frames, dt);
        } else if (!element->as.frame.finished) {
            if (!element->as.frame.anchored) {
                // This leaf became active after the node started (a later
                // sequential segment): anchor its kites at the current state.
                element->as.frame.anchored = true;
                for (size_t j = 0; j < element->as.frame.kite_id_array.count; ++j) {
                    Kite *kite = tkbc_get_kite_by_id(env, element->as.frame.kite_id_array.elements[j]);
                    if (kite) {
                        kite->old_angle = kite->angle;
                        kite->old_center = kite->center;
                    }
                }
            }
            tkbc_render_frame_with_dt(env, &element->as.frame, dt);
        }
        while (frames->active_child < frames->count && tkbc_element_finished(&frames->elements[frames->active_child])) {
            frames->active_child += 1;
        }
        frames->finished = frames->active_child >= frames->count;
        return;
    }

    for (size_t i = 0; i < frames->count; ++i) {
        Frame_Element *element = &frames->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            tkbc_render_frames_with_dt(env, element->as.frames, dt);
        } else if (!element->as.frame.finished) {
            if (!element->as.frame.anchored) {
                // This leaf became active after the node started (a later
                // sequential segment): anchor its kites at the current state.
                element->as.frame.anchored = true;
                for (size_t j = 0; j < element->as.frame.kite_id_array.count; ++j) {
                    Kite *kite = tkbc_get_kite_by_id(env, element->as.frame.kite_id_array.elements[j]);
                    if (kite) {
                        kite->old_angle = kite->angle;
                        kite->old_center = kite->center;
                    }
                }
            }
            tkbc_render_frame_with_dt(env, &element->as.frame, dt);
        }
    }
    frames->finished = tkbc_frames_all_finished(frames);
}

/**
 * @brief The function sets the kite_ids in a given script to new values
 * provided in the kite_ids array passed into the function.
 *
 * @param env The global state of the application.
 * @param script The script where the kite ids should be remapped to new values.
 * @param kite_ids The ids array that contain the new values.
 */
/**
 * @brief Rewrites kite ids inside a single frames block via the collected mapping.
 *
 * @param frames The block whose frame id arrays and stored positions get remapped.
 * @param current_kite_ids The distinct ids found in the script, in order.
 * @param kite_ids The replacement ids in the same order.
 */
void tkbc_remap_frames_kite_ids(Frames *frames, Kite_Ids current_kite_ids, Kite_Ids kite_ids) {
    assert(frames);
    assert(frames->elements || frames->count == 0);

    // The replacement ids can overlap the ids they replace (e.g. a server that
    // already owns kites generates ids 2..5 for an incoming script that used
    // 0..3). Rewriting in place while walking the mapping would cascade: 0->2
    // followed by 2->4 would also change the value just written. Snapshot every
    // id first, then write the whole array back in one pass.
    for (size_t j = 0; j < frames->count; ++j) {
        if (frames->elements[j].kind == FRAME_NODE_FRAMES) {
            tkbc_remap_frames_kite_ids(frames->elements[j].as.frames, current_kite_ids, kite_ids);
            continue;
        }
        if (frames->elements[j].as.frame.kind == ACTION_KITE_WAIT ||
            frames->elements[j].as.frame.kind == ACTION_KITE_QUIT) {
            continue;
        }
        Kite_Ids *ids = &frames->elements[j].as.frame.kite_id_array;
        assert(ids->elements || ids->count == 0);
        if (ids->count == 0) {
            continue;
        }

        Id *mapped = malloc(ids->count * sizeof(*mapped));
        assert(mapped);
        for (size_t k = 0; k < ids->count; ++k) {
            Id original = ids->elements[k];
            mapped[k] = original;
            for (size_t ci = 0; ci < current_kite_ids.count; ++ci) {
                if (current_kite_ids.elements[ci] == original) {
                    mapped[k] = kite_ids.elements[ci];
                    break;
                }
            }
        }
        memcpy(ids->elements, mapped, ids->count * sizeof(*mapped));
        free(mapped);
    }

    if (frames->kite_frame_positions.count == 0) {
        return;
    }
    Id *mapped_positions = malloc(frames->kite_frame_positions.count * sizeof(*mapped_positions));
    assert(mapped_positions);
    for (size_t j = 0; j < frames->kite_frame_positions.count; ++j) {
        Id original = frames->kite_frame_positions.elements[j].kite_id;
        mapped_positions[j] = original;
        for (size_t ci = 0; ci < current_kite_ids.count; ++ci) {
            if (current_kite_ids.elements[ci] == original) {
                mapped_positions[j] = kite_ids.elements[ci];
                break;
            }
        }
    }
    for (size_t j = 0; j < frames->kite_frame_positions.count; ++j) {
        frames->kite_frame_positions.elements[j].kite_id = mapped_positions[j];
    }
    free(mapped_positions);
}

/**
 * @brief Collects the kite ids of every frame leaf below a collection,
 * recursively, without looking at stored positions.
 *
 * @param space The allocator used to grow the id collection.
 * @param frames The collection to inspect.
 * @param current_kite_ids The collection that receives the ids.
 */
void tkbc_collect_frames_leaf_kite_ids(Space *space, const Frames *frames, Kite_Ids *current_kite_ids) {
    if (!frames) {
        return;
    }
    for (size_t j = 0; j < frames->count; ++j) {
        const Frame_Element *element = &frames->elements[j];
        if (element->kind == FRAME_NODE_FRAMES) {
            tkbc_collect_frames_leaf_kite_ids(space, element->as.frames, current_kite_ids);
            continue;
        }
        const Kite_Ids *ids = &element->as.frame.kite_id_array;
        for (size_t k = 0; k < ids->count; ++k) {
            if (!tkbc_contains_id(*current_kite_ids, ids->elements[k])) {
                space_dap(space, current_kite_ids, ids->elements[k]);
            }
        }
    }
}

/**
 * @brief Collects all unique kite ids that are used by the given script.
 *
 * @param space The allocator used to grow the id collection.
 * @param script The script that gets inspected.
 * @param current_kite_ids The collection that receives the ids.
 */
void tkbc_collect_script_kite_ids(Space *space, const Script *script, Kite_Ids *current_kite_ids) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("collect kite ids");
    if (!script) {
        tkbc_profiler_end(prof);
        return;
    }

    // Ownership is explicit: kites generated while this script was built.
    for (size_t i = 0; i < script->owned_kite_ids.count; ++i) {
        if (!tkbc_contains_id(*current_kite_ids, script->owned_kite_ids.elements[i])) {
            space_dap(space, current_kite_ids, script->owned_kite_ids.elements[i]);
        }
    }

    // Kites referenced by this script's own frame actions also belong to its
    // view. They can be reused ids from another creation path, so they are not
    // necessarily in owned_kite_ids. Frame actions (not positions) are used on
    // purpose: positions are geometry and may carry stale or foreign ids.
    for (size_t i = 0; i < script->count; ++i) {
        tkbc_collect_frames_leaf_kite_ids(space, &script->elements[i], current_kite_ids);
    }

    // Legacy scripts created without an ownership set have to fall back to the
    // position-based collection so they keep working.
    if (script->owned_kite_ids.count == 0) {
        for (size_t i = 0; i < script->count; ++i) {
            tkbc_collect_frames_kite_ids(space, &script->elements[i], current_kite_ids);
        }
    }
    tkbc_profiler_end(prof);
}

/**
 * @brief Collects all unique kite ids that are used by a single frames collection.
 *
 * @param space The allocator used to grow the id collection.
 * @param frames The frames block that gets inspected.
 * @param current_kite_ids The collection that receives the ids.
 */
void tkbc_collect_frames_kite_ids(Space *space, const Frames *frames, Kite_Ids *current_kite_ids) {
    if (!frames) {
        return;
    }
    // Stored positions first (they also cover orphan kites), then every leaf
    // below the collection recursively so nested ids are never missed.
    if (frames->kite_frame_positions.elements && frames->kite_frame_positions.count != 0) {
        for (size_t j = 0; j < frames->kite_frame_positions.count; ++j) {
            Id id = frames->kite_frame_positions.elements[j].kite_id;
            if (!tkbc_contains_id(*current_kite_ids, id)) {
                space_dap(space, current_kite_ids, id);
            }
        }
    }
    tkbc_collect_frames_leaf_kite_ids(space, frames, current_kite_ids);
}

/**
 * @brief Rewrites the kite ids in a script and its original blocks from the
 * current ids to the given replacement ids.
 *
 * @param script The script that gets remapped.
 * @param current_kite_ids The ids that currently appear in the script.
 * @param kite_ids The replacement ids in the same order as current_kite_ids.
 */
void tkbc_remap_script_kite_id_arrays_to_kite_ids(Script *script, Kite_Ids current_kite_ids, Kite_Ids kite_ids) {
    assert(script);
    assert(script->count > 0);
    assert(current_kite_ids.count == kite_ids.count);
    assert(kite_ids.count > 0);
    for (size_t i = 0; i < script->count; ++i) {
        assert(script->elements);
        tkbc_remap_frames_kite_ids(&script->elements[i], current_kite_ids, kite_ids);
    }
    for (size_t i = 0; i < script->original_count; ++i) {
        assert(script->original_elements);
        tkbc_remap_frames_kite_ids(&script->original_elements[i], current_kite_ids, kite_ids);
    }
}

/**
 * @brief The function can be used to backpatch current kite positions in
 * the given script to be used later in the redrawing and calculation of a
 * script frame after the script has executed successfully.
 *
 * @param env The global state of the application.
 * @param script The script where the patch should happen.
 * @param space The space where the allocation should happen.
 */
void tkbc_patch_script_kite_positions(Env *env, Script *script, Space *space) {
    for (size_t i = 0; i < script->count; ++i) {
        tkbc_patch_frames_kite_positions(env, &script->elements[i], space);
    }
}

/**
 * @brief Records a start position for every kite owned by the given script in
 * every block. Kites generated for a script are not necessarily referenced by
 * a frame action, but they still need a geometry entry so scrubbing, baking and
 * serialization see them. Ownership is taken from the script itself; no global
 * "unclaimed kite" heuristic is used, because that would assign a kite to
 * scripts it does not belong to.
 *
 * @param env The global state of the application, used for live kite geometry.
 * @param script The script whose blocks should get the positions.
 */
static void tkbc_ensure_script_kite_positions(Env *env, Script *script) {
    if (!env || !script || script->count == 0) {
        return;
    }

    Space temp_space = {0};
    Kite_Ids script_kite_ids = {0};
    tkbc_collect_script_kite_ids(&temp_space, script, &script_kite_ids);

    for (size_t si = 0; si < script_kite_ids.count; ++si) {
        Id id = script_kite_ids.elements[si];

        // Prefer an already stored position (e.g. transmitted orphan position)
        // over the live kite state.
        Kite_Position position = {0};
        bool found = false;
        for (size_t bi = 0; bi < script->count && !found; ++bi) {
            Frames *block = &script->elements[bi];
            for (size_t pi = 0; pi < block->kite_frame_positions.count; ++pi) {
                if (block->kite_frame_positions.elements[pi].kite_id == id) {
                    position = block->kite_frame_positions.elements[pi];
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            Kite_State *state = tkbc_get_kite_state_by_id(env, id);
            if (!state) {
                continue;
            }
            position = (Kite_Position){
                .kite_id = id,
                .position = state->kite->center,
                .angle = state->kite->angle,
            };
        }

        for (size_t bi = 0; bi < script->count; ++bi) {
            Frames *block = &script->elements[bi];
            bool contains = false;
            for (size_t pi = 0; pi < block->kite_frame_positions.count; ++pi) {
                if (block->kite_frame_positions.elements[pi].kite_id == id) {
                    contains = true;
                    break;
                }
            }
            if (!contains) {
                space_dap(tkbc_script_timeline_space(script), &block->kite_frame_positions, position);
            }
        }
    }

    space_free_space(&temp_space);
}

/**
 * @brief Collects the kites that belong to the given script but are never
 * referenced by a frame action (orphans). These kites only exist in the
 * blocks' kite_frame_positions, so they are invisible to the frame-based id
 * collection that drives script serialization and receiver kite generation.
 * Transmitting them lets every side generate and display them with the script.
 *
 * The result is deduplicated (an orphan is recorded in every block) and keeps
 * the stored start position/angle of each orphan.
 *
 * @param space The allocator used to grow the result.
 * @param script The script that gets inspected.
 * @param orphan_positions Receives one entry per orphan kite.
 */
void tkbc_collect_script_orphan_kite_positions(Space *space, const Script *script, Kite_Positions *orphan_positions) {
    if (!script || script->count == 0) {
        return;
    }

    // Prefer the original (non-upscaled) blocks: they carry the same orphan
    // positions but avoid iterating every per-tick slice of a live timeline.
    const Frames *blocks = script->original_elements ? script->original_elements : script->elements;
    size_t block_count = script->original_elements ? script->original_count : script->count;

    Space temp_space = {0};
    Kite_Ids script_kite_ids = {0};
    tkbc_collect_script_kite_ids(&temp_space, script, &script_kite_ids);

    // Every kite referenced by any frame action is a used kite.
    Kite_Ids frame_kite_ids = {0};
    for (size_t bi = 0; bi < block_count; ++bi) {
        tkbc_collect_frames_leaf_kite_ids(&temp_space, &blocks[bi], &frame_kite_ids);
    }

    // An orphan is a kite owned by this script that no frame action references.
    // Positions are only read to obtain its stored start geometry.
    for (size_t si = 0; si < script_kite_ids.count; ++si) {
        Id id = script_kite_ids.elements[si];
        if (tkbc_contains_id(frame_kite_ids, id)) {
            continue;
        }

        bool found = false;
        for (size_t bi = 0; bi < block_count && !found; ++bi) {
            const Frames *block = &blocks[bi];
            for (size_t pi = 0; pi < block->kite_frame_positions.count; ++pi) {
                if (block->kite_frame_positions.elements[pi].kite_id == id) {
                    space_dap(space, orphan_positions, block->kite_frame_positions.elements[pi]);
                    found = true;
                    break;
                }
            }
        }
        (void) found;
    }

    space_free_space(&temp_space);
}

/**
 * @brief The function can be used to backpatch current kite positions in
 * the frames array to be used later in the redrawing and calculation of a
 * script frame after the script has executed successfully.
 *
 * @param env The global state of the application.
 * @param frames The frames where the kite positions should be updated to the
 * current kite values.
 * @param space The space where the allocation should happen.
 */
static void tkbc_patch_leaf_kite_positions(Env *env, Frames *frames, const Frame *leaf, Space *space) {
    {
        if (!leaf->kite_id_array.count) {
            return;
        }

        for (size_t j = 0; j < leaf->kite_id_array.count; ++j) {
            Index kite_id = leaf->kite_id_array.elements[j];
            Kite *kite = tkbc_get_kite_by_id(env, kite_id);
            if (!kite) {
                tkbc_fprintf(stderr, "WARNING", "Skipped patching missing kite %zu.\n", kite_id);
                continue;
            }

            Kite_Position kite_position = {
                .kite_id = kite_id,
                .position = kite->center,
                .angle = kite->angle,
            };

            bool contains = false;
            for (size_t k = 0; k < frames->kite_frame_positions.count; ++k) {
                if (frames->kite_frame_positions.elements[k].kite_id == kite_id) {
                    contains = true;
                    // NOTE: Patching angle in case the kite_position was already added by
                    // just a move action, but later the corresponding angle action is
                    // handled.
                    frames->kite_frame_positions.elements[k].position = kite_position.position;
                    frames->kite_frame_positions.elements[k].angle = kite_position.angle;
                    break;
                }
            }

            if (!contains) {
                space_dap(space, &frames->kite_frame_positions, kite_position);
            }
        }
    }
}

static void tkbc_patch_frames_subtree(Env *env, Frames *frames, const Frames *node, Space *space) {
    if (!node) {
        return;
    }
    for (size_t i = 0; i < node->count; ++i) {
        const Frame_Element *element = &node->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            tkbc_patch_frames_subtree(env, frames, element->as.frames, space);
        } else {
            tkbc_patch_leaf_kite_positions(env, frames, &element->as.frame, space);
        }
    }
}

void tkbc_patch_frames_kite_positions(Env *env, Frames *frames, Space *space) {
    // Positions are only stored on the node this call was given (the script
    // block); nested collections contribute their leaves to it.
    tkbc_patch_frames_subtree(env, frames, frames, space);
}

/**
 * @brief The function can be used to get the state of the current executed
 * frame.
 *
 * @param env The global state of the application.
 * @return True if the current frame has finished its execution, otherwise
 * false.
 */
bool tkbc_check_finished_frames(Env *env) {
    if (!env || !env->frames) {
        return true;
    }
    return tkbc_frames_all_finished(env->frames);
}

/**
 * @brief The function can collect the amount of finished frames in the
 * current block frame execution.
 *
 * @param env The global state of the application.
 * @return It returns the amount of finished frames and 0 if no frames has
 * finished yet.
 */
size_t tkbc_check_finished_frames_count(Env *env) {
    if (!env || !env->frames) {
        return 0;
    }
    return tkbc_frames_finished_leaf_count(env->frames);
}

/**
 * @brief The function enables all the non script kites visibility and disables
 * the rest of them.
 *
 * @param env The global state of the application.
 */
void tkbc_change_visibility_to_non_script_kites(Env *env) {
    // Repair script ownership flags: kites referenced by any known regular
    // script must never be treated as normal client kites. A "Live Script"
    // only borrows the connection kites (it does not generate its own), so
    // they are excluded here: with no script executing they belong back to
    // the non-script (free-fly) view and stay active there.
    Space temp_space = {0};
    Kite_Ids script_kite_ids = {0};
    for (size_t si = 0; si < env->scripts.count; ++si) {
        if (tkbc_script_is_client_live_script(&env->scripts.elements[si])) {
            continue;
        }
        tkbc_collect_script_kite_ids(&temp_space, &env->scripts.elements[si], &script_kite_ids);
    }

    // Enable the normal client kites.
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *kite_state = &env->kite_array.elements[i];
        kite_state->is_kite_input_handler_active = false;
        kite_state->is_active = false;
        if (tkbc_contains_id(script_kite_ids, kite_state->kite_id)) {
            kite_state->is_script_kite = true;
            continue;
        }
        if (kite_state->kite_id >= CLIENT_BASE_ID) {
            // A connection kite: free-fly again unless a regular script
            // owns it (handled above) or its recorded owner is a regular
            // script. A Live Script owner (or a stale one) just hands the
            // kite back to its client, visible in the non-script state.
            Script *owner = tkbc_uuid_is_nil(kite_state->owner_script_id)
                                ? NULL
                                : tkbc_find_script_by_id(env, kite_state->owner_script_id);
            if (owner && !tkbc_script_is_client_live_script(owner)) {
                kite_state->is_script_kite = true;
                continue;
            }
            kite_state->is_script_kite = false;
            kite_state->owner_script_id = tkbc_uuid_nil();
            kite_state->is_active = true;
            continue;
        }
        // Snapshot-registered script kites carry server ids that no local
        // script references, so the id check above cannot catch them. Their
        // recorded owner is the only link back to their script: a non-nil
        // owner means this is a script kite, never a free-fly client kite,
        // even if its is_script_kite flag was left false by a stale snapshot
        // registration. Without this, NO SCRIPT / removing the last timeline
        // would show such kites next to the connected clients' kites.
        if (!tkbc_uuid_is_nil(kite_state->owner_script_id)) {
            kite_state->is_script_kite = true;
            continue;
        }
        if (!kite_state->is_script_kite) {
            kite_state->is_active = true;
        }
    }

    space_free_space(&temp_space);
}

/**
 * @brief The function enables all the kites visibility that belong to a script
 * and disables all others.
 *
 * @param env The global state of the application.
 * @param tspace A space where temporary allocations can stay.
 * @param script The script where the belonging kites should be toggled on.
 */
void tkbc_change_visibility_to_script_kites(Env *env, Space *tspace, Script *script) {

    // TODO: Find a better way to do it reliable. And faster!!!

    Kite_Ids current_kite_ids = {0};
    tkbc_collect_script_kite_ids(tspace, script, &current_kite_ids);

    //
    // Activate the kites that belong to the script.
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *kite_state = &env->kite_array.elements[i];
        kite_state->is_active = false;
        kite_state->is_kite_input_handler_active = false;

        for (size_t j = 0; j < current_kite_ids.count; ++j) {
            if (current_kite_ids.elements[j] == kite_state->kite_id) {
                kite_state->is_active = true;
                kite_state->is_script_kite = true;
                break;
            }
        }
    }
}

/**
 * @brief Recomputes kite visibility from the set of executing scripts: the
 * kites of every execution (plus the legacy loaded script when it has no
 * execution entry yet) are shown, everything else is hidden. With no
 * execution at all this falls back to the free-fly (non-script) view.
 *
 * On an online (mirror) client the visible kites carry server ids while
 * the local scripts reference this side's generated ids, so collecting the
 * visible set from the local scripts would show the hidden local
 * duplicates and hide the real snapshot kites. Mirror mode therefore only
 * hides kites whose recorded owner stopped executing and leaves the
 * snapshot-driven visibility of everything else untouched.
 *
 * Local control (is_kite_input_handler_active) is dropped for hidden kites
 * and for the kites of changed_script_id (its kites were just (re)loaded and
 * teleported), but kept for the kites of the other running executions.
 *
 * @param env The global state of the application.
 * @param tspace A space where temporary allocations can stay.
 * @param changed_script_id The script whose kites just got (re)loaded, or the
 * nil uuid when only the membership changed.
 */
void tkbc_change_visibility_to_script_executions(Env *env, Space *tspace, UUID changed_script_id) {
    if (!env) {
        return;
    }

    bool has_legacy_only = env->script_executions.count == 0 && env->script != NULL && env->script->count > 0;

    // Mirror mode (online client): the visible kites are the
    // snapshot-registered ones carrying SERVER ids, while the local scripts
    // reference this side's own generated ids. Collecting the visible set
    // from the local scripts would deactivate the remaining executions'
    // real kites and activate their hidden local duplicates instead.
    // Visibility here is snapshot-driven, so never force is_active on: only
    // hide kites whose recorded owner is not executing anymore.
    bool mirror_mode = env->script_executions.count == 0 && !tkbc_uuid_is_nil(env->server_script_id);
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (env->script_executions.elements[i].mirror_only) {
            mirror_mode = true;
            break;
        }
    }
    if (mirror_mode) {
        for (size_t i = 0; i < env->kite_array.count; ++i) {
            Kite_State *kite_state = &env->kite_array.elements[i];
            UUID owner = kite_state->owner_script_id;
            if (tkbc_uuid_is_nil(owner)) {
                continue;
            }
            if (!tkbc_script_id_is_executing(env, owner)) {
                kite_state->is_active = false;
                kite_state->is_kite_input_handler_active = false;
            }
            if (!tkbc_uuid_is_nil(changed_script_id) && tkbc_uuid_equals(owner, changed_script_id)) {
                kite_state->is_kite_input_handler_active = false;
            }
        }
        return;
    }

    if (env->script_executions.count == 0 && !has_legacy_only) {
        tkbc_change_visibility_to_non_script_kites(env);
        return;
    }

    Kite_Ids visible_kite_ids = {0};
    Kite_Ids changed_kite_ids = {0};

    for (size_t i = 0; i < env->script_executions.count; ++i) {
        Script *script = tkbc_find_script_by_id(env, env->script_executions.elements[i].script_id);
        if (script) {
            tkbc_collect_script_kite_ids(tspace, script, &visible_kite_ids);
        }
    }
    if (has_legacy_only) {
        tkbc_collect_script_kite_ids(tspace, env->script, &visible_kite_ids);
    }

    if (!tkbc_uuid_is_nil(changed_script_id)) {
        Script *changed = tkbc_find_script_by_id(env, changed_script_id);
        if (changed) {
            tkbc_collect_script_kite_ids(tspace, changed, &changed_kite_ids);
        }
    }

    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *kite_state = &env->kite_array.elements[i];
        bool visible = tkbc_contains_id(visible_kite_ids, kite_state->kite_id);
        kite_state->is_active = visible;
        if (visible) {
            kite_state->is_script_kite = true;
        } else {
            kite_state->is_kite_input_handler_active = false;
        }
        if (tkbc_contains_id(changed_kite_ids, kite_state->kite_id)) {
            kite_state->is_kite_input_handler_active = false;
        }
    }
}

/**
 * @brief Recreates kite states that a script references but that are missing
 * from the kite array.
 *
 * A reconnect reset (or the offline fallback after a failed reconnect)
 * clears the kite array while the scripts themselves are retained, so their
 * owned/action kite ids can point at kites that no longer exist. Executing
 * such a script would dereference the missing kites, so recreate them from
 * the script's stored start positions (default kite geometry otherwise).
 *
 * @param env The global state of the application.
 * @param script The script whose kites should exist in the kite array.
 */
static void tkbc_ensure_script_kites_exist(Env *env, Script *script) {
    if (!env || !script) {
        return;
    }

    Space temp_space = {0};
    Kite_Ids script_kite_ids = {0};
    tkbc_collect_script_kite_ids(&temp_space, script, &script_kite_ids);

    for (size_t i = 0; i < script_kite_ids.count; ++i) {
        Id id = script_kite_ids.elements[i];
        if (tkbc_get_kite_state_by_id(env, id)) {
            continue;
        }

        Kite_State state = tkbc_init_kite();
        state.kite_id = id;
        state.is_script_kite = true;
        state.owner_script_id = script->id;
        state.kite->body_color = tkbc_get_random_color();

        bool found = false;
        for (size_t b = 0; b < script->count && !found; ++b) {
            Frames *block = &script->elements[b];
            for (size_t p = 0; p < block->kite_frame_positions.count; ++p) {
                if (block->kite_frame_positions.elements[p].kite_id == id) {
                    tkbc_center_rotation(state.kite, &block->kite_frame_positions.elements[p].position,
                                         block->kite_frame_positions.elements[p].angle);
                    found = true;
                    break;
                }
            }
        }
        if (!found && script->original_elements) {
            for (size_t b = 0; b < script->original_count && !found; ++b) {
                Frames *block = &script->original_elements[b];
                for (size_t p = 0; p < block->kite_frame_positions.count; ++p) {
                    if (block->kite_frame_positions.elements[p].kite_id == id) {
                        tkbc_center_rotation(state.kite, &block->kite_frame_positions.elements[p].position,
                                             block->kite_frame_positions.elements[p].angle);
                        found = true;
                        break;
                    }
                }
            }
        }
        state.kite->old_center = state.kite->center;
        state.kite->old_angle = state.kite->angle;

        tkbc_fprintf(stderr, "WARNING", "Recreated missing script kite %zu.\n", id);
        tkbc_kite_array_append(&env->kite_array, state);
    }

    space_free_space(&temp_space);
}

/**
 * @brief The function sets the views of the script in the env and loads the
 * corresponding kite_frame_positions of the first frame.
 *
 * @param env The global state of the application.
 * @param script_id The id of the script that should be loaded into the
 * @param fresh Indicates if the script should be loaded with no saved positions.
 * @param upscale_if_not_already_done Indicates if the script should be upscaled if there is not already an upscaled
 * version. current execution.
 * @return True if the script could be loaded successfully, otherwise false.
 */
bool tkbc_load_script_id(Env *env, UUID script_id, bool fresh) {
    bool found = false;
    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (tkbc_uuid_equals(env->scripts.elements[i].id, script_id)) {
            env->script = &env->scripts.elements[i];
            found = true;
            break;
        }
    }

    if (!found) {
        return false;
    }

    if (env->script->count == 0) {
        env->script = NULL;
        env->frames = NULL;
        return false;
    }

    // The kite array may have been cleared (reconnect reset / offline
    // fallback) while this script was retained. Recreate its kites before
    // upscaling, patching and baking below dereference them.
    tkbc_ensure_script_kites_exist(env, env->script);

    tkbc_clear_ghost_kites(env);

    // Real originals only exist when they point at a different block array.
    // After an editor change both pointers alias the freshly authored blocks,
    // so the next execution upscales them again.
    bool needs_upscale = !env->script->original_elements || env->script->original_elements == env->script->elements;
    if (needs_upscale) {
        // Upscale long blocks into per-tick slices so the timeline can scrub
        // continuously at the animation fps, like a video. Already upscaled
        // blocks (durations <= 1/fps) are kept as-is, making this idempotent
        // for network re-receives. Upscaling reads the stored starts, so it has
        // to happen before a fresh load clears and re-anchors them.
        tkbc_upscale_script(env, &env->scratch_buf_script.space, env->script, TARGET_FPS);
    }

    if (fresh) {
        // Fresh play (offline CONFIRM or server NEXT): clear every previous
        // kite position and rebuild the timeline from the current live kites.
        // Absolute targets stay fixed while relative offsets shift with the new
        // start, exactly like a live run would. This must also run for scripts
        // that were already upscaled/baked, otherwise loading a script a second
        // time keeps the orphans and stale positions of the previous run.
        assert(env->script);
        Space *timeline_space = tkbc_script_timeline_space(env->script);
        tkbc_restore_script_frame_states(env);

        // Orphans have no frame action, so their stored position is the only
        // place their geometry lives. Snapshot it before clearing the blocks.
        Space orphan_space = {0};
        Kite_Positions orphan_positions = {0};
        tkbc_collect_script_orphan_kite_positions(&orphan_space, env->script, &orphan_positions);

        for (size_t i = 0; i < env->script->count; ++i) {
            env->script->elements[i].kite_frame_positions.count = 0;
        }
        // tkbc_patch_script_kite_positions() only re-adds kites that are part
        // of a frame action, which is why orphan kites used to survive a
        // fresh load with stale positions.
        tkbc_patch_script_kite_positions(env, env->script, timeline_space);

        // Re-record the orphans in every block so their start geometry is
        // preserved through the rebake and they stay part of this script's
        // view (and get messaged to clients).
        for (size_t oi = 0; oi < orphan_positions.count; ++oi) {
            Kite_Position kp = orphan_positions.elements[oi];
            for (size_t bi = 0; bi < env->script->count; ++bi) {
                Frames *block = &env->script->elements[bi];
                bool contains = false;
                for (size_t pi = 0; pi < block->kite_frame_positions.count; ++pi) {
                    if (block->kite_frame_positions.elements[pi].kite_id == kp.kite_id) {
                        contains = true;
                        break;
                    }
                }
                if (!contains) {
                    space_dap(timeline_space, &block->kite_frame_positions, kp);
                }
            }
        }
        // Restore positions for every owned kite (including orphans) using
        // the script's own ownership set, never a global heuristic.
        tkbc_ensure_script_kite_positions(env, env->script);
        space_free_space(&orphan_space);

        tkbc_simulate_script_and_bake_positions(env, &env->scratch_buf_script.space, env->script);
    } else if (needs_upscale) {
        // A non-fresh load keeps the stored starts; it only needs the eager
        // bake when the script was upscaled on this call.
        tkbc_simulate_script_and_bake_positions(env, &env->scratch_buf_script.space, env->script);
    }

    env->frames = &env->script->elements[0];
    tkbc_set_kite_positions_from_kite_frames_positions(env);
    env->script_finished = false;
    env->script_loading = true;

    // Show the union of all executing scripts (this script included), so
    // loading one script never hides the kites of another running one.
    tkbc_change_visibility_to_script_executions(env, &env->scratch_buf_script.space, env->script->id);
    tkbc_reset_script_scratch_creation(env);
    return true;
}

/**
 * @brief The function unloads the view of the currently executing script but
 * not from the memory.
 *
 * @param env The global state of the application.
 */
void tkbc_unload_script(Env *env) {
    env->server_script_id = tkbc_uuid_nil();
    env->server_script_frames_count = 0;
    env->server_script_frames_index = 0;
    env->server_script_elapsed = 0.0f;
    env->server_script_duration = 0.0f;
    env->server_script_times_valid = false;
    env->script_finished = true;
    env->frames = NULL;
    env->script = NULL;
}

// ===========================================================================
// ========================== SCRIPT EXECUTIONS ==============================
// ===========================================================================
//
// Several scripts execute at the same time. env->script_executions is the
// execution list: authoritative on the server and in offline mode, a mirror
// of the server list on an online client. The legacy single-script views
// (env->script/env->frames/env->script_finished and the server_script_*
// mirror fields) always reflect the focused execution, so the existing
// single-script helpers keep working: they are applied to one execution at
// a time and their results are captured back into that execution's entry.

/**
 * @brief Finds the execution entry of a script.
 *
 * @param env The global state of the application.
 * @param script_id The script to look up.
 * @return The entry, or NULL when the script is not executing.
 */
Script_Execution *tkbc_find_script_execution(Env *env, UUID script_id) {
    if (!env || tkbc_uuid_is_nil(script_id)) {
        return NULL;
    }
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (tkbc_uuid_equals(env->script_executions.elements[i].script_id, script_id)) {
            return &env->script_executions.elements[i];
        }
    }
    return NULL;
}

/**
 * @brief Returns the focused execution the legacy views mirror.
 *
 * @param env The global state of the application.
 * @return The focused entry, or NULL when nothing is executing.
 */
Script_Execution *tkbc_focused_script_execution(Env *env) {
    if (!env || env->focused_execution >= env->script_executions.count) {
        return NULL;
    }
    return &env->script_executions.elements[env->focused_execution];
}

/**
 * @brief Checks whether a script is in the execution list or is the legacy
 * loaded/server script (paths that load a script directly without an entry).
 *
 * @param env The global state of the application.
 * @param script_id The script to look up.
 * @return True when the script counts as executing.
 */
bool tkbc_script_id_is_executing(Env *env, UUID script_id) {
    if (!env || tkbc_uuid_is_nil(script_id)) {
        return false;
    }
    if (tkbc_find_script_execution(env, script_id)) {
        return true;
    }
    if (env->script && tkbc_uuid_equals(env->script->id, script_id)) {
        return true;
    }
    return tkbc_uuid_equals(env->server_script_id, script_id);
}

/**
 * @brief Checks whether any script execution view is active at all.
 *
 * @param env The global state of the application.
 * @return True when at least one execution (or legacy loaded script) exists.
 */
bool tkbc_has_active_script_execution(Env *env) {
    if (!env) {
        return false;
    }
    return env->script_executions.count > 0 || env->script != NULL || !tkbc_uuid_is_nil(env->server_script_id);
}

/**
 * @brief Checks whether any execution is currently playing (not paused).
 *
 * @param env The global state of the application.
 * @return True when at least one execution wants to advance.
 */
bool tkbc_any_script_execution_playing(Env *env) {
    if (!env) {
        return false;
    }
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (!env->script_executions.elements[i].finished) {
            return true;
        }
    }
    if (env->script_executions.count == 0 && env->script && env->frames) {
        return !env->script_finished;
    }
    return false;
}

/**
 * @brief Checks whether kite input must currently stay disabled because a
 * script is playing. A playing script owns its kites' motion, so while this
 * is true no kite input handler may be enabled by anyone, including a
 * "Live Script"'s direct control; the per-tick snapshot/meta activation must
 * not toggle it back on. This only gates the handlers; how a kite is flown
 * is unchanged, and the script transport itself (play/pause/scrub keys and
 * buttons) stays usable. Timeline hover/scrubbing alone does not inhibit.
 *
 * @param env The global state of the application.
 * @return True while any execution is playing.
 */
bool tkbc_timeline_input_inhibited(Env *env) {
    return tkbc_any_script_execution_playing(env);
}

/**
 * @brief Checks whether a timeline UI element is currently being interacted
 * with (a script bar is being scrubbed, or a music bar/volume slider is
 * being dragged). While this is true, no input-handler switching may happen:
 * the flag is frozen exactly as it is, whatever the underlying play state.
 * Switching (disable on execution, re-enable on stop) happens only outside
 * of timeline interactions, driven by the play state alone.
 *
 * @param env The global state of the application.
 * @return True while any timeline interaction is in progress.
 */
bool tkbc_timeline_interaction_active(Env *env) {
    if (!env) {
        return false;
    }
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (env->script_executions.elements[i].bar_interaction) {
            return true;
        }
    }
    for (size_t i = 0; i < env->music_tracks.count; ++i) {
        if (env->music_tracks.elements[i].bar_interaction || env->music_tracks.elements[i].volume_interaction) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Synchronizes the belonging "Live Script" kite's input handler with
 * the playback inhibition, edge-based so the flag never toggles constantly:
 * when playback starts the handler's current state is captured and the flag
 * is cleared (and stays cleared while playing); when playback stops the
 * captured state is restored exactly once (active if it was active before
 * play, staying disabled if it was disabled before play). While a timeline
 * UI element is being interacted with (e.g. scrubbing) the flag is frozen
 * as-is: no switching happens during the interaction, pending switching is
 * applied on the first frame after it ends.
 * Call once per frame before kite input is processed.
 *
 * @param env The global state of the application.
 * @param own_kite_id The connection kite id of this client (unused when
 *                    has_own_kite_id is false, e.g. the standalone app whose
 *                    Live Script kites all belong to the local user).
 * @param has_own_kite_id True on a client with a connection kite id.
 * @return True while kite input must not run this frame (playing, or a
 *         timeline interaction in progress whose mouse must not fly kites).
 */
bool tkbc_sync_timeline_input_handlers(Env *env, size_t own_kite_id, bool has_own_kite_id) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("sync timeline input");
    if (!env) {
        tkbc_profiler_end(prof);
        return false;
    }
    if (tkbc_timeline_interaction_active(env)) {
        // Freeze the flag during timeline interaction; the edge state is
        // kept so the play/stop switching applies right after it ends.
        tkbc_profiler_end(prof);
        return true;
    }
    bool inhibited = tkbc_timeline_input_inhibited(env);
    if (inhibited) {
        if (!env->timeline_input_was_inhibited) {
            // Playback just started: capture the pre-play state (a handler
            // already enabled by creation/first mirror stays desired even
            // though playback already cleared the flag).
            bool was_active = env->timeline_input_was_active;
            for (size_t i = 0; i < env->kite_array.count; ++i) {
                Kite_State *state = &env->kite_array.elements[i];
                if (state->is_kite_input_handler_active && tkbc_is_client_live_script_kite(env, state) &&
                    (!has_own_kite_id || tkbc_client_live_kite_belongs_to_client(env, state, own_kite_id))) {
                    was_active = true;
                }
            }
            env->timeline_input_was_active = was_active;
        }
        for (size_t i = 0; i < env->kite_array.count; ++i) {
            Kite_State *state = &env->kite_array.elements[i];
            if (tkbc_is_client_live_script_kite(env, state) &&
                (!has_own_kite_id || tkbc_client_live_kite_belongs_to_client(env, state, own_kite_id))) {
                state->is_kite_input_handler_active = false;
            }
        }
    } else if (env->timeline_input_was_inhibited && env->timeline_input_was_active) {
        if (has_own_kite_id) {
            for (size_t i = 0; i < env->script_executions.count; ++i) {
                tkbc_activate_client_live_script_kite(env, env->script_executions.elements[i].script_id, own_kite_id);
            }
            tkbc_activate_client_live_script_kite(env, env->server_script_id, own_kite_id);
        } else {
            for (size_t i = 0; i < env->kite_array.count; ++i) {
                Kite_State *state = &env->kite_array.elements[i];
                if (tkbc_is_client_live_script_kite(env, state) && !tkbc_uuid_is_nil(state->owner_script_id) &&
                    tkbc_script_id_is_executing(env, state->owner_script_id)) {
                    state->is_kite_input_handler_active = true;
                }
            }
        }
    } else if (env->timeline_input_was_inhibited) {
        // Playback stopped and the handler was disabled before play: it
        // stays disabled (undo any activation from this frame's snapshots).
        for (size_t i = 0; i < env->kite_array.count; ++i) {
            Kite_State *state = &env->kite_array.elements[i];
            if (tkbc_is_client_live_script_kite(env, state) &&
                (!has_own_kite_id || tkbc_client_live_kite_belongs_to_client(env, state, own_kite_id))) {
                state->is_kite_input_handler_active = false;
            }
        }
    }
    env->timeline_input_was_inhibited = inhibited;
    tkbc_profiler_end(prof);
    return inhibited;
}

/**
 * @brief Finds the first known script that owns/references a kite.
 *
 * @param env The global state of the application.
 * @param kite_id The kite to attribute.
 * @return The owning script id, or the nil uuid when no script contains it.
 */
UUID tkbc_find_script_owner_for_kite(Env *env, size_t kite_id) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("find script owner");
    if (!env) {
        tkbc_profiler_end(prof);
        return tkbc_uuid_nil();
    }
    // Fast path: the owned kite ids are the authoritative ownership set
    // and are recorded by every creation path (API generation, network
    // receive, live script creation). Scanning them needs no allocation
    // and no traversal of the script's frames. This lookup runs per kite
    // per frame from the timeline input sync, so the full collection
    // below must not be the common case.
    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (tkbc_contains_id(env->scripts.elements[i].owned_kite_ids, kite_id)) {
            UUID owner = env->scripts.elements[i].id;
            tkbc_profiler_end(prof);
            return owner;
        }
    }
    // Legacy fallback for scripts built without an owned set (e.g. by
    // hand in tests): collect every referenced kite id from their frames.
    Space temp_space = {0};
    Kite_Ids kite_ids = {0};
    UUID owner = tkbc_uuid_nil();
    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (env->scripts.elements[i].owned_kite_ids.count > 0) {
            continue;
        }
        kite_ids.count = 0;
        tkbc_collect_script_kite_ids(&temp_space, &env->scripts.elements[i], &kite_ids);
        if (tkbc_contains_id(kite_ids, kite_id)) {
            owner = env->scripts.elements[i].id;
            break;
        }
    }
    space_free_space(&temp_space);
    tkbc_profiler_end(prof);
    return owner;
}

/**
 * @brief Captures the legacy views (env->script/env->frames/script_finished/
 * global_quit and the server_script_* mirror) into the execution entries
 * they currently show. Creates an entry for a directly loaded script that
 * has none yet, unless its id is nil (test-built scripts).
 *
 * @param env The global state of the application.
 */
void tkbc_capture_legacy_view_to_execution(Env *env) {
    if (!env) {
        return;
    }

    if (env->script && !tkbc_uuid_is_nil(env->script->id)) {
        Script_Execution *execution = tkbc_find_script_execution(env, env->script->id);
        if (!execution) {
            // A script loaded directly (live-editor restore, reloads after
            // array moves) still gets its timeline entry here.
            Script_Execution created = {0};
            created.script_id = env->script->id;
            created.frames_count = env->script->count;
            tkbc_dap(&env->script_executions, created);
            execution = &env->script_executions.elements[env->script_executions.count - 1];
            if (env->script_executions.count == 1) {
                env->focused_execution = 0;
            }
        }
        if (execution && !execution->mirror_only) {
            if (env->frames) {
                execution->frames_index = env->frames->frames_index;
            }
            execution->finished = env->script_finished;
            execution->frames_count = env->script->count;
            execution->quit_active = env->global_quit.is_script_quit;
            execution->quit_duration = env->global_quit.script_quit_duration;
        }
    }

    if (!tkbc_uuid_is_nil(env->server_script_id)) {
        Script_Execution *execution = tkbc_find_script_execution(env, env->server_script_id);
        if (execution) {
            execution->frames_count = env->server_script_frames_count;
            execution->frames_index = env->server_script_frames_index;
            execution->elapsed = env->server_script_elapsed;
            execution->duration = env->server_script_duration;
            execution->times_valid = env->server_script_times_valid;
            if (execution->mirror_only) {
                execution->finished = env->script_finished;
            }
        }
    }
}

/**
 * @brief Applies the focused execution to the legacy views: locally executed
 * scripts go to env->script/env->frames, server-mirrored ones to the
 * server_script_* fields. With no focused execution the legacy views are
 * unloaded.
 *
 * @param env The global state of the application.
 */
void tkbc_sync_legacy_view_to_focused_execution(Env *env) {
    if (!env) {
        return;
    }

    Script_Execution *execution = tkbc_focused_script_execution(env);
    if (!execution) {
        tkbc_unload_script(env);
        return;
    }

    if (execution->mirror_only) {
        env->script = NULL;
        env->frames = NULL;
        env->server_script_id = execution->script_id;
        env->server_script_frames_count = execution->frames_count;
        env->server_script_frames_index = execution->frames_index;
        env->server_script_elapsed = execution->elapsed;
        env->server_script_duration = execution->duration;
        env->server_script_times_valid = execution->times_valid;
        env->script_finished = execution->finished;
        return;
    }

    Script *script = tkbc_find_script_by_id(env, execution->script_id);
    if (!script || script->count == 0) {
        tkbc_unload_script(env);
        return;
    }
    size_t index = execution->frames_index;
    if (index >= script->count) {
        index = script->count - 1;
    }
    env->script = script;
    env->frames = &script->elements[index];
    env->script_finished = execution->finished;
    env->global_quit.is_script_quit = execution->quit_active;
    env->global_quit.script_quit_duration = execution->quit_duration;
    execution->frames_count = script->count;
}

/**
 * @brief Makes an execution the focused one, capturing the outgoing legacy
 * view first.
 *
 * @param env The global state of the application.
 * @param script_id The script to focus.
 */
void tkbc_focus_script_execution(Env *env, UUID script_id) {
    if (!env) {
        return;
    }
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (tkbc_uuid_equals(env->script_executions.elements[i].script_id, script_id)) {
            if (env->focused_execution != i) {
                tkbc_capture_legacy_view_to_execution(env);
                env->focused_execution = i;
                tkbc_sync_legacy_view_to_focused_execution(env);
            }
            return;
        }
    }
}

/**
 * @brief Adds a script to the execution list (or restarts it when it is
 * already executing) and loads it on this side with the given freshness.
 * The new/restarted execution becomes focused; the other executions keep
 * running untouched. Must only be used where this side executes (server,
 * offline); online clients mirror entries from SCRIPT_META_DATA instead.
 *
 * @param env The global state of the application.
 * @param script_id The script to execute.
 * @param fresh Passed to tkbc_load_script_id().
 * @return True when the script is executing afterwards.
 */
bool tkbc_add_script_execution(Env *env, UUID script_id, bool fresh) {
    if (!env || tkbc_uuid_is_nil(script_id)) {
        return false;
    }
    if (!tkbc_find_script_by_id(env, script_id)) {
        return false;
    }

    // Save the outgoing focused execution before the load overwrites the
    // legacy views.
    tkbc_capture_legacy_view_to_execution(env);

    Script_Execution *execution = tkbc_find_script_execution(env, script_id);
    bool created = false;
    if (!execution) {
        Script_Execution entry = {0};
        entry.script_id = script_id;
        entry.finished = true;
        tkbc_dap(&env->script_executions, entry);
        created = true;
        execution = &env->script_executions.elements[env->script_executions.count - 1];
    }

    if (!tkbc_load_script_id(env, script_id, fresh)) {
        if (created) {
            // Drop the placeholder again and restore the previous view.
            for (size_t i = 0; i < env->script_executions.count; ++i) {
                if (tkbc_uuid_equals(env->script_executions.elements[i].script_id, script_id)) {
                    if (i + 1 < env->script_executions.count) {
                        memmove(&env->script_executions.elements[i], &env->script_executions.elements[i + 1],
                                sizeof(*env->script_executions.elements) * (env->script_executions.count - i - 1));
                    }
                    env->script_executions.count -= 1;
                    break;
                }
            }
            if (env->focused_execution >= env->script_executions.count && env->script_executions.count > 0) {
                env->focused_execution = env->script_executions.count - 1;
            }
            tkbc_sync_legacy_view_to_focused_execution(env);
        }
        return false;
    }

    execution = tkbc_find_script_execution(env, script_id);
    if (!execution) {
        return false;
    }
    execution->mirror_only = false;
    execution->finished = false;
    execution->frames_index = 0;
    execution->frames_count = env->script ? env->script->count : 0;
    execution->times_valid = false;
    execution->elapsed = 0.0f;
    execution->duration = 0.0f;
    execution->quit_active = false;
    execution->quit_duration = 0.0;
    execution->pending_toggle = false;
    execution->bar_interaction = false;
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (tkbc_uuid_equals(env->script_executions.elements[i].script_id, script_id)) {
            env->focused_execution = i;
            break;
        }
    }
    return true;
}

/**
 * @brief Removes one script from the execution list. The legacy views are
 * re-synced to the remaining focused execution (or unloaded when none
 * remains) and kite visibility is recomputed from the remaining executions.
 * Ghosts of the removed script's kites are cleared.
 *
 * @param env The global state of the application.
 * @param script_id The script to stop executing.
 * @return True when an entry was removed (or a legacy-only loaded script
 * with that id was unloaded), otherwise false.
 */
bool tkbc_remove_script_execution(Env *env, UUID script_id) {
    if (!env || tkbc_uuid_is_nil(script_id)) {
        return false;
    }

    // The removed script's kites lose their ghosts together with their view.
    Space temp_space = {0};
    Kite_Ids removed_kite_ids = {0};
    Script *removed_script = tkbc_find_script_by_id(env, script_id);
    if (removed_script) {
        tkbc_collect_script_kite_ids(&temp_space, removed_script, &removed_kite_ids);
    }
    // Snapshot-registered kites carry server-side ids that the local script
    // (with this side's generated ids) does not reference; their recorded
    // owner is the only link back to the removed script.
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Id kite_id = env->kite_array.elements[i].kite_id;
        if (tkbc_uuid_equals(env->kite_array.elements[i].owner_script_id, script_id) &&
            !tkbc_contains_id(removed_kite_ids, kite_id)) {
            space_dap(&temp_space, &removed_kite_ids, kite_id);
        }
    }

    bool removed = false;
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (!tkbc_uuid_equals(env->script_executions.elements[i].script_id, script_id)) {
            continue;
        }
        if (i + 1 < env->script_executions.count) {
            memmove(&env->script_executions.elements[i], &env->script_executions.elements[i + 1],
                    sizeof(*env->script_executions.elements) * (env->script_executions.count - i - 1));
        }
        env->script_executions.count -= 1;
        if (env->focused_execution > i) {
            env->focused_execution -= 1;
        } else if (env->focused_execution == i && env->focused_execution >= env->script_executions.count &&
                   env->script_executions.count > 0) {
            env->focused_execution = env->script_executions.count - 1;
        }
        removed = true;
        break;
    }

    if (!removed) {
        // Legacy-only loaded/mirrored script without an entry.
        bool legacy_loaded = (env->script && tkbc_uuid_equals(env->script->id, script_id)) ||
                             tkbc_uuid_equals(env->server_script_id, script_id);
        if (!legacy_loaded) {
            // The entry is already gone (e.g. the originating client removed
            // it on the timeline X click) but tick snapshots generated
            // before the server processed the removal may still be in
            // flight and have revived this script's kites. Hide them again
            // from the remaining execution set and drop their ghosts.
            if (removed_script || removed_kite_ids.count > 0) {
                tkbc_change_visibility_to_script_executions(env, &temp_space, tkbc_uuid_nil());
                for (size_t i = 0; i < removed_kite_ids.count; ++i) {
                    tkbc_clear_ghost_kites_for_target(env, removed_kite_ids.elements[i]);
                }
            }
            space_free_space(&temp_space);
            return false;
        }
        tkbc_unload_script(env);
        tkbc_clear_ghost_kites(env);
        tkbc_change_visibility_to_non_script_kites(env);
        space_free_space(&temp_space);
        return true;
    }

    tkbc_sync_legacy_view_to_focused_execution(env);
    tkbc_change_visibility_to_script_executions(env, &temp_space, tkbc_uuid_nil());
    for (size_t i = 0; i < removed_kite_ids.count; ++i) {
        tkbc_clear_ghost_kites_for_target(env, removed_kite_ids.elements[i]);
    }
    space_free_space(&temp_space);
    return true;
}

/**
 * @brief Removes every execution and unloads the legacy views, restoring
 * the free-fly (non-script) visibility.
 *
 * @param env The global state of the application.
 */
void tkbc_clear_script_executions(Env *env) {
    if (!env) {
        return;
    }
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        env->script_executions.elements[i].bar_interaction = false;
    }
    env->script_executions.count = 0;
    env->focused_execution = 0;
    tkbc_unload_script(env);
    tkbc_change_visibility_to_non_script_kites(env);
}

/**
 * @brief Toggles play/pause of one execution.
 *
 * @param env The global state of the application.
 * @param script_id The script to toggle.
 * @return True when the execution exists.
 */
bool tkbc_toggle_script_execution_by_id(Env *env, UUID script_id) {
    Script_Execution *execution = tkbc_find_script_execution(env, script_id);
    if (!execution) {
        return false;
    }
    execution->finished = !execution->finished;
    if (tkbc_focused_script_execution(env) == execution) {
        env->script_finished = execution->finished;
    }
    return true;
}

/**
 * @brief Pauses every execution when at least one is playing, otherwise
 * starts every execution. This is the set-all semantics of the combined
 * transport button and of the script toggle key.
 *
 * @param env The global state of the application.
 */
void tkbc_toggle_all_script_executions(Env *env) {
    if (!env) {
        return;
    }
    if (env->script_executions.count == 0) {
        tkbc_toggle_script_execution(env);
        return;
    }
    bool any_playing = false;
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (!env->script_executions.elements[i].finished) {
            any_playing = true;
            break;
        }
    }
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        env->script_executions.elements[i].finished = any_playing;
    }
    Script_Execution *focused = tkbc_focused_script_execution(env);
    if (focused) {
        env->script_finished = focused->finished;
    }
}

/**
 * @brief Advances one execution by a single frame step by applying it to
 * the legacy views, running the classic update and capturing the result.
 *
 * @param env The global state of the application.
 * @param execution The execution to advance.
 * @return True when its timeline index or finished flag changed.
 */
bool tkbc_tick_script_execution(Env *env, Script_Execution *execution) {
    if (!env || !execution || execution->mirror_only || execution->finished) {
        return false;
    }
    Script *script = tkbc_find_script_by_id(env, execution->script_id);
    if (!script || script->count == 0) {
        return false;
    }

    size_t previous_index = execution->frames_index;
    bool previous_finished = execution->finished;

    size_t index = execution->frames_index;
    if (index >= script->count) {
        index = script->count - 1;
    }
    env->script = script;
    env->frames = &script->elements[index];
    env->script_finished = false;
    env->global_quit.is_script_quit = execution->quit_active;
    env->global_quit.script_quit_duration = execution->quit_duration;

    tkbc_script_update_frames(env);

    if (env->frames) {
        execution->frames_index = env->frames->frames_index;
    }
    execution->finished = env->script_finished;
    execution->frames_count = script->count;
    execution->quit_active = env->global_quit.is_script_quit;
    execution->quit_duration = env->global_quit.script_quit_duration;
    return execution->frames_index != previous_index || execution->finished != previous_finished;
}

/**
 * @brief Advances every playing execution by one frame step. Without any
 * execution entry it falls back to the legacy single loaded script.
 *
 * @param env The global state of the application.
 */
void tkbc_update_all_script_executions(Env *env) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("script tick");
    if (!env) {
        tkbc_profiler_end(prof);
        return;
    }
    if (env->script_executions.count == 0) {
        if (env->script && env->frames && !env->script_finished) {
            tkbc_script_update_frames(env);
        }
        tkbc_profiler_end(prof);
        return;
    }
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        tkbc_tick_script_execution(env, &env->script_executions.elements[i]);
    }
    tkbc_sync_legacy_view_to_focused_execution(env);
    tkbc_profiler_end(prof);
}

static bool tkbc_uuids_queue_contains(const UUIDs *queue, UUID script_id) {
    if (!queue) {
        return false;
    }
    for (size_t i = 0; i < queue->count; ++i) {
        if (tkbc_uuid_equals(queue->elements[i], script_id)) {
            return true;
        }
    }
    return false;
}

static void tkbc_uuids_queue_remove(UUIDs *queue, UUID script_id) {
    if (!queue) {
        return;
    }
    for (size_t i = 0; i < queue->count; ++i) {
        if (tkbc_uuid_equals(queue->elements[i], script_id)) {
            if (i + 1 < queue->count) {
                memmove(&queue->elements[i], &queue->elements[i + 1],
                        sizeof(*queue->elements) * (queue->count - i - 1));
            }
            queue->count -= 1;
            return;
        }
    }
}

/**
 * @brief Queues adding a script execution for the server. A queued removal
 * of the same script is cancelled out.
 *
 * @param env The global state of the application.
 * @param script_id The script to add.
 */
void tkbc_queue_script_execution_add(Env *env, UUID script_id) {
    if (!env || tkbc_uuid_is_nil(script_id) || env->pending_script_execution_clear) {
        return;
    }
    tkbc_uuids_queue_remove(&env->pending_script_execution_removes, script_id);
    if (!tkbc_uuids_queue_contains(&env->pending_script_execution_adds, script_id)) {
        tkbc_dap(&env->pending_script_execution_adds, script_id);
    }
    env->new_script_selected = true;
}

/**
 * @brief Queues removing a script execution from the server. A queued
 * addition of the same script is cancelled out.
 *
 * @param env The global state of the application.
 * @param script_id The script to remove.
 */
void tkbc_queue_script_execution_remove(Env *env, UUID script_id) {
    if (!env || tkbc_uuid_is_nil(script_id) || env->pending_script_execution_clear) {
        return;
    }
    tkbc_uuids_queue_remove(&env->pending_script_execution_adds, script_id);
    if (!tkbc_uuids_queue_contains(&env->pending_script_execution_removes, script_id)) {
        tkbc_dap(&env->pending_script_execution_removes, script_id);
    }
    env->new_script_selected = true;
}

/**
 * @brief Queues removing every execution on the server, replacing any
 * queued additions/removals.
 *
 * @param env The global state of the application.
 */
void tkbc_queue_script_execution_clear(Env *env) {
    if (!env) {
        return;
    }
    env->pending_script_execution_adds.count = 0;
    env->pending_script_execution_removes.count = 0;
    env->pending_script_execution_clear = true;
    env->new_script_selected = true;
}

/**
 * @brief Drops every queued execution change (offline mode and after the
 * client drained the queues into MESSAGE_SCRIPT_NEXT frames).
 *
 * @param env The global state of the application.
 */
void tkbc_clear_pending_script_executions(Env *env) {
    if (!env) {
        return;
    }
    env->pending_script_execution_adds.count = 0;
    env->pending_script_execution_removes.count = 0;
    env->pending_script_execution_clear = false;
    env->new_script_selected = false;
}

/**
 * @brief The function removes the script from the known scripts of the array.
 * It does not handle the actual memory deallocation, because is is stored in a
 * space allocator any way.
 *
 * @param env The global state of the application.
 * @param script_id The id of the script that should be unloaded.
 * @return 0 if the unloading was successful, otherwise 1 if the script could not be found or -1 if the currently loaded
 * script was deleted in the middle of unloading the given one.
 *
 * Unloading the currently running script also clears its ghost kites, so a
 * following deselection cannot push an update for a kite that is no longer
 * part of the active view.
 */
int tkbc_unload_script_from_memory(Env *env, UUID script_id) {
    Index loaded_frames_index = 0;
    UUID loaded_script_id = tkbc_uuid_nil();
    bool is_frames = false;
    bool is_script = false;
    int ok = 1;

    if (env->frames) {
        is_frames = true;
        loaded_frames_index = env->frames->frames_index;
    }

    if (env->script) {
        is_script = true;
        loaded_script_id = env->script->id;
    }

    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (tkbc_uuid_equals(script_id, env->scripts.elements[i].id)) {
            if (env->script && tkbc_uuid_equals(script_id, env->script->id)) {
                tkbc_clear_ghost_kites(env);
            }
            // Deleting an executing script also stops its execution. The
            // other executions keep running: removing the entry re-syncs the
            // legacy views to the remaining focused execution and recomputes
            // visibility from the remaining set.
            if (tkbc_find_script_execution(env, script_id)) {
                tkbc_remove_script_execution(env, script_id);
            } else if (env->script && tkbc_uuid_equals(script_id, env->script->id)) {
                tkbc_unload_script(env);
                tkbc_change_visibility_to_script_executions(env, &env->scratch_buf_script.space, tkbc_uuid_nil());
            }
            {  // Remove kites owned by this script that are not referenced by any other script.
                Kite_Ids current_kite_ids = {0};
                tkbc_collect_script_kite_ids(&env->scripts.elements[i].space, &env->scripts.elements[i],
                                             &current_kite_ids);

                Space other_temp_space = {0};
                Kite_Ids other_script_kite_ids = {0};
                for (size_t j = 0; j < env->scripts.count; ++j) {
                    if (j == i) continue;
                    tkbc_collect_script_kite_ids(&other_temp_space, &env->scripts.elements[j], &other_script_kite_ids);
                }

                for (size_t k = 0; k < current_kite_ids.count; ++k) {
                    Id id = current_kite_ids.elements[k];
                    // Client kites can be referenced by a script but are never
                    // owned by it and must survive script deletion.
                    if (id >= CLIENT_BASE_ID) {
                        continue;
                    }
                    if (!tkbc_contains_id(other_script_kite_ids, id)) {
                        tkbc_remove_unordered_kite_from_list(&env->kite_array, id);
                    }
                }
                space_free_space(&other_temp_space);
            }

            space_free_space(&env->scripts.elements[i].space);
            space_free_space(&env->scripts.elements[i].upscale_space);
            if (i + 1 < env->scripts.count) {
                memmove(&env->scripts.elements[i], &env->scripts.elements[i + 1],
                        sizeof(*env->scripts.elements) * (env->scripts.count - i - 1));
            }

            env->scripts.count -= 1;
            ok = 0;
            break;
        }
    }

    if (is_script) {
        if (!tkbc_load_script_id(env, loaded_script_id, false)) {
            ok = -1;
        }
    }

    if (is_frames && ok != -1) {
        // The env->script pointer is now valid again, so we can use it.
        for (size_t i = 0; i < env->script->count; ++i) {
            if (env->script->elements[i].frames_index == loaded_frames_index) {
                env->frames = &env->script->elements[i];
                break;
            }
        }
        if (env->frames) {
            Script_Execution *execution = tkbc_find_script_execution(env, env->script->id);
            if (execution && !execution->mirror_only) {
                execution->frames_index = env->frames->frames_index;
            }
        }
    }

    if (tkbc_uuid_equals(env->server_script_id, script_id)) {
        env->server_script_id = tkbc_uuid_nil();
        env->server_script_frames_count = 0;
        env->server_script_frames_index = 0;
        env->server_script_elapsed = 0.0f;
        env->server_script_duration = 0.0f;
        env->server_script_times_valid = false;
    }

    return ok;
}

/**
 * @brief Deletes one script the way the script menu does.
 *
 * The script is unloaded from local memory in both modes (offline this also
 * clears the loaded view and restores free-fly visibility) and its id is
 * queued in pending_script_deletes, which the client drains into a
 * MESSAGE_SCRIPT_DELETE for the server; offline nobody drains it and the
 * queue is simply dropped, leaving the local deletion. Deleting an
 * executing script also stops just that execution (the others keep
 * running) and sets new_script_selected. Callers that delete several
 * scripts in a row re-apply their accumulated running flag after the loop,
 * because this function reports only the script it was given.
 *
 * @param env The global state of the application.
 * @param script_id The script to delete.
 * @return True when the deletion was queued, otherwise false for a nil id.
 */
bool tkbc_delete_script(Env *env, UUID script_id) {
    if (!env || tkbc_uuid_is_nil(script_id)) {
        return false;
    }

    bool deleted_running_script = tkbc_script_id_is_executing(env, script_id);
    env->new_script_selected = deleted_running_script;

    tkbc_unload_script_from_memory(env, script_id);
    // Queue the deletion so the client informs the server about it via
    // MESSAGE_SCRIPT_DELETE. The server then deletes the script as well and
    // broadcasts the same message to all other clients.
    tkbc_dap(&env->pending_script_deletes, script_id);
    return true;
}

/**
 * @brief The function can be used to export all scripts to disk that are tagged selected.
 * Every selected script is written in the one format picked in the script
 * menu's download popup, so a multi download always ends up in a single
 * file type.
 *
 * @param env The global state of the application.
 * @param format The format every selected script should be exported in.
 */
void tkbc_download_all_selected_scripts(Env *env, Script_Download_Format format) {
    for (size_t i = 0; i < env->scripts.count; ++i) {
        Script *script = &env->scripts.elements[i];
        if (!script->selected) continue;

        const char *filepath;
        int err;
        if (format == SCRIPT_DOWNLOAD_DOT_C) {
            filepath = space_tprintf("%s%s.c", env->tkbc_dir, tkbc_script_name(script));
            err = tkbc_export_script_to_dot_c_file_from_mem(space_get_tspace(), script, filepath);
        } else {
            filepath = space_tprintf("%s%s.kite", env->tkbc_dir, tkbc_script_name(script));
            err = tkbc_export_script_to_dot_kite_file_from_mem(space_get_tspace(), script, filepath);
        }
        if (err) {
            tkbc_fprintf(stderr, "WARNING", "Failed to download all selected scripts!");
        }
    }
    space_reset_tspace();
}

/**
 * @brief Calculates the size that the given frames currently take.
 *
 * @param frame The frame where you want to get the complete size for.
 * @return The resulting size in bytes that is necessary to allocate the
 * complete thing.
 */
size_t tkbc_calculate_frame_byte_size(Frame frame) {
    size_t result = 0;
    result += sizeof(frame);

    result += frame.kite_id_array.count * sizeof(*frame.kite_id_array.elements);

    return result;
}

/**
 * @brief Calculates the size that the given frames currently take.
 *
 * @param frames The frames where you want to get the complete size for.
 * @return The resulting size in bytes that is necessary to allocate the
 * complete thing.
 */
size_t tkbc_calculate_frames_byte_size(Frames frames) {
    size_t result = 0;
    result += sizeof(frames);

    for (size_t i = 0; i < frames.count; ++i) {
        if (frames.elements[i].kind == FRAME_NODE_FRAMES) {
            result += tkbc_calculate_frames_byte_size(*frames.elements[i].as.frames);
        } else {
            result += tkbc_calculate_frame_byte_size(frames.elements[i].as.frame);
        }
    }

    result += frames.kite_frame_positions.count * sizeof(*frames.kite_frame_positions.elements);

    return result;
}

/**
 * @brief Calculates the size that the given script currently take.
 *
 * @param script The script where the resulting size has to be calculated.
 * @return The resulting size in bytes that is necessary to allocate the
 * complete thing.
 */
size_t tkbc_calculate_script_byte_size(Script script) {

    size_t result = 0;
    result += sizeof(script);
    const char *script_name = tkbc_script_name(&script);
    if (script_name[0] != '\0') {
        result += strlen(script_name) + 1;
    }

    for (size_t i = 0; i < script.count; ++i) {
        Frames frames = script.elements[i];
        result += tkbc_calculate_frames_byte_size(frames);
    }

    return result;
}

/**
 * @brief Returns the longest original duration of all frames in the block.
 *
 * The upscaling uses the original durations so
 * that a replay or a second upscale pass sees the same timing. QUIT frames
 * are excluded: a QUIT in a multi-frame block finishes alongside the other
 * frames without gating block time, and a lone QUIT drives the global quit
 * timer instead of block timing, so its duration must never size the block.
 *
 * @param frames The block to inspect.
 * @return The maximum original_duration over non-QUIT frames.
 */
float tkbc_original_duration_across_frames_collection(const Frames *frames) {
    float result = 0;
    if (!frames) {
        return 0;
    }
    for (size_t i = 0; i < frames->count; ++i) {
        const Frame_Element *element = &frames->elements[i];
        float child_duration = 0;
        if (element->kind == FRAME_NODE_FRAMES) {
            child_duration = tkbc_original_duration_across_frames_collection(element->as.frames);
        } else {
            if (element->as.frame.kind == ACTION_KITE_QUIT) {
                continue;
            }
            child_duration = element->as.frame.original_duration;
        }
        if (frames->mode == FRAMES_SEQUENTIAL) {
            result += child_duration;
        } else {
            result = fmaxf(result, child_duration);
        }
    }
    return result;
}

// Safety cap for upscaling one block: so many steps are ~166s at 60fps and
// still scrub smoothly, while a pathological WAIT cannot OOM the script.
#define TKBC_UPSCALE_MAX_STEPS_PER_BLOCK 10000

/**
 * @brief Returns how many timeline steps a duration needs at the given fps.
 *
 * @param duration The duration in seconds.
 * @param fps The frames per second, e.g. TARGET_FPS.
 * @return At least 1. ceil(duration * fps) otherwise.
 */
size_t tkbc_upscale_step_count(float duration, float fps) {
    if (duration <= 0 || fps <= 0) {
        return 1;
    }
    // 1e-6f accounts for floating point problems like 1*60=60.0000009
    size_t n = ceilf(duration * fps - 1e-6f);
    if (n < 1) {
        n = 1;
    }
    return n;
}

/**
 * @brief Computes the script time at one block of the stored timeline.
 *
 * A block runs its frames in parallel, so it takes as long as its longest
 * frame (see tkbc_original_duration_across_frames_collection) and the script
 * time is the sum of the block durations in front of it. The unmodified
 * original durations are used because frame->duration counts down during
 * playback. Works for authored blocks and for the per-tick slices of an
 * upscaled timeline alike, as long as frames_index addresses the blocks as
 * they are stored in script->elements. An index at or past the last block
 * reports the total duration as elapsed.
 *
 * @param script The script whose stored blocks are summed. May be NULL.
 * @param frames_index The block whose start time is requested.
 * @param elapsed Receives the seconds before frames_index. May be NULL.
 * @param duration Receives the total script seconds. May be NULL.
 */
/**
 * @brief Drops the cached timeline prefix sums so the next timeline query
 * rebuilds them from the script's current blocks.
 *
 * Called whenever a script's blocks are replaced in place (same Script
 * object, new block array), where the elements/count key alone could
 * alias a previous array after arena reuse.
 *
 * @param script The script whose timeline cache is invalidated.
 */
static void tkbc_script_invalidate_timeline_cache(Script *script) {
    if (!script) {
        return;
    }
    script->timeline_prefix = NULL;
    script->timeline_prefix_elements = NULL;
    script->timeline_prefix_count = 0;
}

void tkbc_script_timeline_times(const Script *script, size_t frames_index, float *elapsed, float *duration) {
    Tkbc_Prof_Token prof = tkbc_profiler_begin("timeline times");
    float before = 0.0f;
    float total = 0.0f;

    if (script && script->count > 0) {
        // The UI (and the server meta broadcast) ask for the elapsed/total
        // times every frame; re-summing every block and leaf those times
        // is O(script size) per query. Prefix sums over the blocks are
        // built once and reused until the block array is replaced.
        Script *mutable_script = (Script *) script;
        if (mutable_script->timeline_prefix == NULL ||
            mutable_script->timeline_prefix_elements != script->elements ||
            mutable_script->timeline_prefix_count != script->count) {
            float *prefix = (float *) space_calloc(&mutable_script->space, script->count + 1, sizeof(float));
            float running = 0.0f;
            for (size_t i = 0; i < script->count; ++i) {
                prefix[i] = running;
                running += tkbc_original_duration_across_frames_collection(&script->elements[i]);
            }
            prefix[script->count] = running;
            mutable_script->timeline_prefix = prefix;
            mutable_script->timeline_prefix_elements = script->elements;
            mutable_script->timeline_prefix_count = script->count;
        }
        total = mutable_script->timeline_prefix[script->count];
        before = frames_index >= script->count ? total : mutable_script->timeline_prefix[frames_index];
    }

    if (elapsed) {
        *elapsed = before;
    }
    if (duration) {
        *duration = total;
    }
    tkbc_profiler_end(prof);
}

/**
 * @brief Computes the script time at one index of the upscaled timeline.
 *
 * A client that does not execute the server script itself only holds the
 * authored (non-upscaled) blocks, while the server index counts the per-tick
 * slices created by tkbc_upscale_script. This reproduces that expansion block
 * by block: every authored block contributes its longest frame duration,
 * spread evenly over its slices. Slices before frames_index are counted as
 * elapsed; an index at or past the reproduced slice count reports the total
 * duration as elapsed.
 *
 * The outputs are always filled (best effort) for a non-empty script. False
 * is returned when script is NULL, fps is not positive, the script has no
 * blocks, or the reproduced slice count does not match frames_count (when
 * non-zero) - e.g. the local copy does not describe the timeline the server
 * index refers to.
 *
 * @param script The script holding the authored blocks (or their originals).
 * @param frames_index The upscaled slice whose start time is requested.
 * @param frames_count The total upscaled slice count, 0 to skip the check.
 * @param fps The fps the server upscaled with, usually TARGET_FPS.
 * @param elapsed Receives the seconds before frames_index. May be NULL.
 * @param duration Receives the total authored script seconds. May be NULL.
 * @return True when the reproduced slice count matches frames_count.
 */
bool tkbc_script_upscaled_timeline_times(const Script *script, size_t frames_index, size_t frames_count, float fps,
                                         float *elapsed, float *duration) {
    float before = 0.0f;
    float total = 0.0f;
    bool found = false;

    if (!script || fps <= 0.0f) {
        if (elapsed) *elapsed = 0.0f;
        if (duration) *duration = 0.0f;
        return false;
    }

    // The authored blocks are the upscale source either way, exactly like in
    // tkbc_upscale_script.
    const Frames *source = script->original_elements ? script->original_elements : script->elements;
    size_t source_count = script->original_elements ? script->original_count : script->count;
    if (!source || source_count == 0) {
        if (elapsed) *elapsed = 0.0f;
        if (duration) *duration = 0.0f;
        return false;
    }

    size_t upscaled_index = 0;
    for (size_t b = 0; b < source_count; ++b) {
        float block_duration = tkbc_original_duration_across_frames_collection(&source[b]);
        size_t steps = tkbc_upscale_step_count(block_duration, fps);
        if (steps > TKBC_UPSCALE_MAX_STEPS_PER_BLOCK) {
            steps = TKBC_UPSCALE_MAX_STEPS_PER_BLOCK;
        }

        if (!found && frames_index < upscaled_index + steps) {
            before = total + (float) (frames_index - upscaled_index) * (block_duration / (float) steps);
            found = true;
        }

        total += block_duration;
        upscaled_index += steps;
    }

    if (!found) {
        before = total;
    }

    if (elapsed) {
        *elapsed = before;
    }
    if (duration) {
        *duration = total;
    }

    return frames_count == 0 || upscaled_index == frames_count;
}

bool tkbc_script_insertion_at_index(Env *env, UUID script_id, size_t upscaled_index, float fps, Script_Insertion *out) {
    if (!env || !out || fps <= 0.0f) {
        return false;
    }
    Script *script = tkbc_find_script_by_id(env, script_id);
    if (!script) {
        return false;
    }
    const Frames *source = script->original_elements ? script->original_elements : script->elements;
    size_t source_count = script->original_elements ? script->original_count : script->count;
    *out = (Script_Insertion){0};
    if (!source || source_count == 0) {
        return true;
    }

    size_t steps_before = 0;
    float time_before = 0.0f;
    for (size_t b = 0; b < source_count; ++b) {
        float block_duration = tkbc_original_duration_across_frames_collection(&source[b]);
        size_t steps = tkbc_upscale_step_count(block_duration, fps);
        if (upscaled_index < steps_before + steps) {
            float slice = steps > 0 ? block_duration / (float) steps : 0.0f;
            float inside = (float) (upscaled_index - steps_before) * slice;
            out->block_index = b;
            out->fraction = block_duration > 0.0f ? tkbc_clamp(inside / block_duration, 0.0f, 1.0f) : 0.0f;
            out->elapsed = time_before + inside;
            return true;
        }
        steps_before += steps;
        time_before += block_duration;
    }

    // Past the last slice: append after the final block.
    out->block_index = source_count;
    out->elapsed = time_before;
    return true;
}

// Scales the authored duration of every leaf in the tree by f (parallel and
// sequential children alike, so every relative end scales with its block).
static void splice_scale_durations(Frames *node, float factor) {
    if (!node) {
        return;
    }
    for (size_t i = 0; i < node->count; ++i) {
        Frame_Element *element = &node->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            splice_scale_durations(element->as.frames, factor);
        } else {
            element->as.frame.original_duration *= factor;
        }
    }
}

// The upscaled slice index at which the given script time starts.
static size_t splice_index_at_time(const Frames *source, size_t source_count, float fps, float target_time) {
    size_t steps_before = 0;
    float time_before = 0.0f;
    for (size_t b = 0; b < source_count; ++b) {
        float block_duration = tkbc_original_duration_across_frames_collection(&source[b]);
        size_t steps = tkbc_upscale_step_count(block_duration, fps);
        if (target_time < time_before + block_duration) {
            float slice = steps > 0 ? block_duration / (float) steps : 0.0f;
            size_t inside = slice > 0.0f ? (size_t) ((target_time - time_before) / slice) : 0;
            return steps_before + (inside < steps ? inside : steps - 1);
        }
        steps_before += steps;
        time_before += block_duration;
    }
    return steps_before > 0 ? steps_before - 1 : 0;
}

bool tkbc_script_splice_frames(Env *env, UUID script_id, const Script_Insertion *insertion, Frames *recorded,
                               size_t recorded_count, const Id *captured_ids, size_t captured_count,
                               float recorded_duration) {
    if (!env || !insertion || (recorded_count > 0 && !recorded)) {
        return false;
    }
    Script *script = tkbc_find_script_by_id(env, script_id);
    if (!script) {
        return false;
    }
    const Frames *source = script->original_elements ? script->original_elements : script->elements;
    size_t source_count = script->original_elements ? script->original_count : script->count;
    size_t at = insertion->block_index <= source_count ? insertion->block_index : source_count;
    float fraction = tkbc_clamp(insertion->fraction, 0.0f, 1.0f);

    // Split the block at the insertion point into its elapsed head and its
    // remaining tail. A zero-duration block (the empty script's WAIT) or a
    // fraction at either end drops the corresponding half.
    bool has_head = false;
    bool has_tail = false;
    Frames head = {0};
    Frames tail = {0};
    if (at < source_count) {
        float block_duration = tkbc_original_duration_across_frames_collection(&source[at]);
        if (block_duration > 0.0f && fraction > 0.0f) {
            head = tkbc_deep_copy_frames(&script->space, (Frames *) &source[at]);
            splice_scale_durations(&head, fraction);
            tkbc_reset_frames_state_recursive(&head);
            has_head = true;
        }
        if (block_duration > 0.0f && fraction < 1.0f) {
            tail = tkbc_deep_copy_frames(&script->space, (Frames *) &source[at]);
            splice_scale_durations(&tail, 1.0f - fraction);
            tkbc_reset_frames_state_recursive(&tail);
            has_tail = true;
        }
    }

    size_t new_count =
        source_count - (at < source_count ? 1 : 0) + (has_head ? 1 : 0) + recorded_count + (has_tail ? 1 : 0);
    Frames *blocks = new_count > 0 ? space_malloc(&script->space, sizeof(*blocks) * new_count) : NULL;
    if (new_count > 0 && !blocks) {
        return false;
    }
    size_t w = 0;
    for (size_t i = 0; i < at && i < source_count; ++i) {
        blocks[w++] = tkbc_deep_copy_frames(&script->space, (Frames *) &source[i]);
    }
    if (has_head) {
        blocks[w++] = head;
    }
    for (size_t i = 0; i < recorded_count; ++i) {
        blocks[w++] = tkbc_deep_copy_frames(&script->space, &recorded[i]);
    }
    if (has_tail) {
        blocks[w++] = tail;
    }
    for (size_t i = at + 1; i < source_count; ++i) {
        blocks[w++] = tkbc_deep_copy_frames(&script->space, (Frames *) &source[i]);
    }
    for (size_t i = 0; i < w; ++i) {
        blocks[i].frames_index = i;
    }

    bool mirror_only = false;
    bool was_loaded = env->script == script;
    bool was_finished = env->script_finished;
    Script_Execution *execution = tkbc_find_script_execution(env, script_id);
    if (execution) {
        mirror_only = execution->mirror_only;
        was_finished = execution->finished;
    }

    // A mirror keeps its stale upscaled view untouched: the server replaces
    // this script wholesale (delete + new) once the update is sent, and its
    // blocks memory must stay valid for the legacy frames view until then.
    if (!mirror_only) {
        space_reset_space(&script->upscale_space);
    }
    script->elements = blocks;
    script->count = w;
    script->capacity = w;
    tkbc_script_invalidate_timeline_cache(script);
    script->original_elements = blocks;
    script->original_count = w;
    script->original_capacity = w;
    script->internal_redirect = true;

    for (size_t i = 0; i < captured_count; ++i) {
        if (!tkbc_contains_id(script->owned_kite_ids, captured_ids[i])) {
            space_dap(&script->space, &script->owned_kite_ids, captured_ids[i]);
        }
    }
    // Recorded kites need a start position in every block (like the live
    // editor rebuild): positions are re-derived by patch + bake on load.
    for (size_t bi = 0; bi < w; ++bi) {
        Frames *block = &blocks[bi];
        for (size_t ki = 0; ki < script->owned_kite_ids.count; ++ki) {
            Id kite_id = script->owned_kite_ids.elements[ki];
            bool contains = false;
            for (size_t pi = 0; pi < block->kite_frame_positions.count; ++pi) {
                if (block->kite_frame_positions.elements[pi].kite_id == kite_id) {
                    contains = true;
                    break;
                }
            }
            if (contains) {
                continue;
            }
            Kite_State *state = tkbc_get_kite_state_by_id(env, kite_id);
            if (!state) {
                continue;
            }
            Kite_Position position = {
                .kite_id = kite_id,
                .position = state->kite->center,
                .angle = state->kite->angle,
            };
            space_dap(&script->space, &block->kite_frame_positions, position);
        }
    }

    if (!mirror_only && (execution || was_loaded)) {
        float target_time = insertion->elapsed + (has_tail ? recorded_duration : 0.0f);
        size_t target_index = splice_index_at_time(blocks, w, TARGET_FPS, target_time);
        if (tkbc_load_script_id(env, script_id, false)) {
            tkbc_scrub_to_index(env, target_index);
            env->script_finished = was_finished;
            Script_Execution *restored = tkbc_find_script_execution(env, script_id);
            if (restored) {
                restored->finished = was_finished;
                restored->frames_count = env->script ? env->script->count : restored->frames_count;
            }
        }
    }
    return true;
}

/**
 * @brief Finds an upscale kite by its id.
 *
 * @param upscale_kites The upscale kite collection to search.
 * @param id The id of the kite to find.
 * @return A pointer to the upscale kite, or NULL if it was not found.
 */
static Upscale_Kite *upscale_find_kite(const Upscale_Kites *upscale_kites, Id id) {
    for (size_t i = 0; i < upscale_kites->count; ++i) {
        if (upscale_kites->elements[i].id == id) {
            return &upscale_kites->elements[i];
        }
    }
    return NULL;
}

typedef struct {
    const Frame *frame;
    float start;
} Upscale_Leaf;

typedef struct {
    Upscale_Leaf *elements;
    size_t count;
    size_t capacity;
} Upscale_Leaves;

typedef struct {
    size_t leaf;
    Id id;
    Vector2 position;
    float angle;
} Upscale_Leaf_Snapshot;

typedef struct {
    Upscale_Leaf_Snapshot *elements;
    size_t count;
    size_t capacity;
} Upscale_Leaf_Snapshots;

static float upscale_leaf_duration(const Upscale_Leaf *leaf) {
    return leaf->frame ? leaf->frame->original_duration : 0.0f;
}

// Flattens a (possibly nested) block into its frame leaves with the time
// window each leaf runs in. Parallel children share their start offset,
// sequential children accumulate behind each other.
static void upscale_collect_leaves(Space *space, const Frames *node, float offset, Upscale_Leaves *leaves) {
    if (!node) {
        return;
    }
    if (node->mode == FRAMES_SEQUENTIAL) {
        float cursor = offset;
        for (size_t i = 0; i < node->count; ++i) {
            const Frame_Element *element = &node->elements[i];
            float child_duration = 0.0f;
            if (element->kind == FRAME_NODE_FRAMES) {
                child_duration = tkbc_original_duration_across_frames_collection(element->as.frames);
                upscale_collect_leaves(space, element->as.frames, cursor, leaves);
            } else {
                child_duration =
                    element->as.frame.kind == ACTION_KITE_QUIT ? 0.0f : element->as.frame.original_duration;
                Upscale_Leaf leaf = {.frame = &element->as.frame, .start = cursor};
                space_dap(space, leaves, leaf);
            }
            cursor += child_duration;
        }
        return;
    }
    for (size_t i = 0; i < node->count; ++i) {
        const Frame_Element *element = &node->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            upscale_collect_leaves(space, element->as.frames, offset, leaves);
        } else {
            Upscale_Leaf leaf = {.frame = &element->as.frame, .start = offset};
            space_dap(space, leaves, leaf);
        }
    }
}

static bool upscale_leaves_overlap(const Upscale_Leaf *a, const Upscale_Leaf *b) {
    float a_start = a->start;
    float a_end = a_start + upscale_leaf_duration(a);
    float b_start = b->start;
    float b_end = b_start + upscale_leaf_duration(b);
    if (upscale_leaf_duration(a) <= 0.0f && upscale_leaf_duration(b) <= 0.0f) {
        return fabsf(a_start - b_start) <= 1e-6f;
    }
    if (upscale_leaf_duration(a) <= 0.0f) {
        return a_start >= b_start - 1e-6f && a_start <= b_end + 1e-6f;
    }
    if (upscale_leaf_duration(b) <= 0.0f) {
        return b_start >= a_start - 1e-6f && b_start <= a_end + 1e-6f;
    }
    float overlap = fminf(a_end, b_end) - fmaxf(a_start, b_start);
    return overlap > 1e-6f;
}

static ssize_t upscale_find_tip_leaf(const Upscale_Leaves *leaves, size_t self, Id id) {
    const Upscale_Leaf *self_leaf = &leaves->elements[self];
    for (size_t i = 0; i < leaves->count; ++i) {
        if (i == self) {
            continue;
        }
        const Frame *frame = leaves->elements[i].frame;
        if (frame->kind != ACTION_KITE_TIP_ROTATION && frame->kind != ACTION_KITE_TIP_ROTATION_ADD) {
            continue;
        }
        if (!tkbc_frame_contains_kite(frame, id)) {
            continue;
        }
        if (upscale_leaves_overlap(self_leaf, &leaves->elements[i])) {
            return (ssize_t) i;
        }
    }
    return -1;
}

static ssize_t upscale_find_last_move_add_leaf(const Upscale_Leaves *leaves, size_t self, Id id) {
    const Upscale_Leaf *self_leaf = &leaves->elements[self];
    ssize_t found = -1;
    for (size_t i = 0; i < leaves->count; ++i) {
        const Frame *frame = leaves->elements[i].frame;
        if (frame->kind != ACTION_KITE_MOVE_ADD || !tkbc_frame_contains_kite(frame, id)) {
            continue;
        }
        if (upscale_leaves_overlap(self_leaf, &leaves->elements[i])) {
            found = (ssize_t) i;
        }
    }
    return found;
}

static bool upscale_has_overlapping_move(const Upscale_Leaves *leaves, size_t self, Id id, bool absolute_only) {
    const Upscale_Leaf *self_leaf = &leaves->elements[self];
    for (size_t i = 0; i < leaves->count; ++i) {
        if (i == self) {
            continue;
        }
        const Frame *frame = leaves->elements[i].frame;
        bool is_move = frame->kind == ACTION_KITE_MOVE || frame->kind == ACTION_KITE_MOVE_ADD;
        if (absolute_only) {
            is_move = frame->kind == ACTION_KITE_MOVE;
        }
        if (!is_move || !tkbc_frame_contains_kite(frame, id)) {
            continue;
        }
        if (upscale_leaves_overlap(self_leaf, &leaves->elements[i])) {
            return true;
        }
    }
    return false;
}

// Stable insertion sort of leaf indices by window start.
static size_t *upscale_leaf_order(Space *space, const Upscale_Leaves *leaves) {
    if (leaves->count == 0) {
        return NULL;
    }
    size_t *order = space_malloc(space, leaves->count * sizeof(*order));
    if (!order) {
        abort();
    }
    for (size_t i = 0; i < leaves->count; ++i) {
        order[i] = i;
    }
    for (size_t i = 1; i < leaves->count; ++i) {
        size_t key = order[i];
        float key_start = leaves->elements[key].start;
        size_t j = i;
        while (j > 0 && leaves->elements[order[j - 1]].start > key_start) {
            order[j] = order[j - 1];
            j -= 1;
        }
        order[j] = key;
    }
    return order;
}

static void upscale_apply_leaf_instant(Upscale_Kites *map, const Frame *frame) {
    if (!frame || frame->kind == ACTION_KITE_WAIT || frame->kind == ACTION_KITE_QUIT) {
        return;
    }
    for (size_t j = 0; j < frame->kite_id_array.count; ++j) {
        Upscale_Kite *uk = upscale_find_kite(map, frame->kite_id_array.elements[j]);
        if (!uk) {
            continue;
        }
        switch (frame->kind) {
        case ACTION_KITE_MOVE: {
            Vector2 target = frame->action.as_move.position;
            tkbc_center_rotation(&uk->kite, &target, uk->kite.angle);
        } break;
        case ACTION_KITE_MOVE_ADD: {
            Vector2 np = Vector2Add(uk->kite.center, frame->action.as_move_add.position);
            tkbc_kite_update_position(&uk->kite, &np);
        } break;
        case ACTION_KITE_ROTATION: tkbc_kite_update_angle(&uk->kite, frame->action.as_rotation.angle); break;
        case ACTION_KITE_ROTATION_ADD:
            tkbc_kite_update_angle(&uk->kite, uk->kite.angle + frame->action.as_rotation_add.angle);
            break;
        case ACTION_KITE_TIP_ROTATION:
            tkbc_tip_rotation(&uk->kite, NULL, frame->action.as_tip_rotation.angle, frame->action.as_tip_rotation.tip);
            break;
        case ACTION_KITE_TIP_ROTATION_ADD:
            tkbc_tip_rotation(&uk->kite, NULL, uk->kite.angle + frame->action.as_tip_rotation_add.angle,
                              frame->action.as_tip_rotation_add.tip);
            break;
        default: break;
        }
    }
}

// Applies leaves group by group (same window start), rotations/tips before
// moves inside a group, on a kite map. Advances the chain to the block end.
static void upscale_apply_leaves_instant(Upscale_Kites *map, const Upscale_Leaves *leaves, const size_t *order) {
    size_t gi = 0;
    while (gi < leaves->count) {
        size_t gj = gi + 1;
        while (gj < leaves->count &&
               fabsf(leaves->elements[order[gj]].start - leaves->elements[order[gi]].start) <= 1e-6f) {
            gj += 1;
        }
        for (size_t pass = 0; pass < 2; ++pass) {
            for (size_t k = gi; k < gj; ++k) {
                const Frame *frame = leaves->elements[order[k]].frame;
                bool is_move = frame->kind == ACTION_KITE_MOVE || frame->kind == ACTION_KITE_MOVE_ADD;
                if (pass == 0 && is_move) continue;
                if (pass == 1 && !is_move) continue;
                upscale_apply_leaf_instant(map, frame);
            }
        }
        gi = gj;
    }
    for (size_t i = 0; i < map->count; ++i) {
        map->elements[i].kite.old_center = map->elements[i].kite.center;
        map->elements[i].kite.old_angle = map->elements[i].kite.angle;
    }
}

static bool upscale_find_snapshot(const Upscale_Leaf_Snapshots *snapshots, size_t leaf, Id id, Vector2 *position,
                                  float *angle) {
    for (size_t i = 0; i < snapshots->count; ++i) {
        if (snapshots->elements[i].leaf == leaf && snapshots->elements[i].id == id) {
            *position = snapshots->elements[i].position;
            *angle = snapshots->elements[i].angle;
            return true;
        }
    }
    return false;
}

/**
 * @brief Computes the absolute tip angle a tip rotation frame animates to.
 *
 * The ADDing variant starts at the angle the block starts with, the absolute
 * variant is the target angle on its own. This is the same resolution the
 * playback uses in tkbc_combined_move_destination().
 *
 * @param tip_frame The tip rotation frame of the kite in the block.
 * @param start_angle The block start angle of the kite.
 * @return The tip angle the frame ends at.
 */
static float upscale_tip_final_angle(const Frame *tip_frame, float start_angle) {
    float angle = tip_frame->action.as_tip_rotation.angle;
    if (tip_frame->kind == ACTION_KITE_TIP_ROTATION_ADD) {
        return start_angle + angle;
    }
    return angle;
}

/**
 * @brief Computes the center a kite has after a tip rotation of
 * final_tip_angle.
 *
 * The rotation is not applied around the current center, it is applied around
 * the (fixed) center the block starts with, exactly like the playback does it
 * in tkbc_combined_move_destination() and
 * tkbc_script_rotate_tip_with_dt(), which always pass kite->old_center as the
 * pivot.
 *
 * @param kite The kite geometry to use as template.
 * @param start_pos The fixed center the rotation pivots around.
 * @param start_angle The angle the kite geometry has at that center.
 * @param final_tip_angle The absolute angle the tip rotation ends at.
 * @param tip The tip the kite rotates around.
 * @return The center after the tip rotation finished.
 */
static Vector2 upscale_tip_center_at_angle(const Kite *kite, Vector2 start_pos, float start_angle,
                                           float final_tip_angle, TIP tip) {

    Kite tmp = *kite;  // This is needed to get the width and inner_spacing and so on from the current kite. If it was
                       // modified in size it would not create the correct position.
    tmp.center = start_pos;
    tmp.angle = start_angle;
    tkbc_kite_update_internal(&tmp);
    tkbc_tip_rotation(&tmp, &start_pos, final_tip_angle, tip);
    return tmp.center;
}

/**
 * @brief Finds the signed travel in direction of the target for absolute rotations.
 *
 * Absolute rotations move in direction sign(target) until the wrapped angle
 * matches. The search samples the same fabs(fmod()) comparison the playback
 * uses, so the baked travel matches what the live execution would do.
 */
static float upscale_absolute_travel(float start_angle, float target_angle) {
    float dir = signbit(target_angle) ? -1.0f : 1.0f;
    float target_mod = fabsf(fmodf(target_angle, 360.0f));
    for (float d = 0; d <= 360.0f; d += 0.05f) {
        float y = start_angle + dir * d;
        float m = fabsf(fmodf(y, 360.0f));
        if (fabsf(m - target_mod) <= 0.06f) {
            return dir * d;
        }
    }
    return dir * 360.0f;
}

/**
 * @brief Adds a kite to the upscale list using its current or stored block
 * start position.
 *
 * @param env The global state of the application.
 * @param space The allocator used to grow the upscale kite collection.
 * @param upscale_kites The upscale kite collection that receives the kite.
 * @param id The id of the kite to add.
 * @param frames The frames block whose stored start position is used when
 * available.
 */
static void add_upscale_kite_with_current_frame_position(Env *env, Space *space, Upscale_Kites *upscale_kites, Id id,
                                                         const Frames *frames) {
    if (upscale_find_kite(upscale_kites, id)) {
        return;
    }
    // A kite referenced only by stored positions may not have a live state
    // (e.g. after a reconnect reset cleared the kite array). Fall back to
    // the default kite geometry instead of dereferencing NULL; the stored
    // block start below overrides the position either way.
    Kite *live_kite = tkbc_get_kite_by_id(env, id);
    Upscale_Kite slot = {0};
    slot.id = id;
    if (live_kite) {
        slot.kite = *live_kite;
    } else if (env->vanilla_kite) {
        slot.kite = *env->vanilla_kite;
    }
    slot.kite.old_center = slot.kite.center;
    slot.kite.old_angle = slot.kite.angle;

    // Start from the stored block start when available, otherwise keep the
    // current (cloned) position.
    for (size_t i = 0; i < frames->kite_frame_positions.count; ++i) {
        if (frames->kite_frame_positions.elements[i].kite_id == id) {
            Vector2 position = frames->kite_frame_positions.elements[i].position;
            float angle = frames->kite_frame_positions.elements[i].angle;
            tkbc_center_rotation(&slot.kite, &position, angle);

            slot.kite.old_center = slot.kite.center;
            slot.kite.old_angle = slot.kite.angle;
            break;
        }
    }

    space_dap(space, upscale_kites, slot);
}

/**
 * @brief Appends a frame for a single kite to a frames block.
 *
 * @param space The allocator used to grow the frames block.
 * @param frames The target frames block.
 * @param kind The kind of the action.
 * @param action The action data of the frame.
 * @param duration The duration of the frame in seconds.
 * @param kite_id The id of the kite affected by the frame.
 */
static void tkbc_push_one_id_frame(Space *space, Frames *frames, Action_Kind kind, Action action, float duration,
                                   Id kite_id) {
    Frame f = {0};
    f.kind = kind;
    f.action = action;
    f.duration = duration;
    f.original_duration = duration;
    f.finished = false;
    f.index = frames->count;

    if (kind != ACTION_KITE_QUIT && kind != ACTION_KITE_WAIT) {
        space_dap(space, &f.kite_id_array, kite_id);
    }

    f.node_kind = FRAME_NODE_FRAME;
    space_dap(space, frames, tkbc_frame_element_from_frame(f));
}

/**
 * @brief Appends a frame for multiple kites to a frames block.
 *
 * @param space The allocator used to grow the frames block.
 * @param frames The target frames block.
 * @param kind The kind of the action.
 * @param action The action data of the frame.
 * @param duration The duration of the frame in seconds.
 * @param kite_ids The ids of the kites affected by the frame.
 */
static void tkbc_push_frame(Space *space, Frames *frames, Action_Kind kind, Action action, float duration,
                            Kite_Ids kite_ids) {
    Frame f = {0};
    f.kind = kind;
    f.action = action;
    f.duration = duration;
    f.original_duration = duration;
    f.finished = false;
    f.index = frames->count;

    if (kind != ACTION_KITE_QUIT && kind != ACTION_KITE_WAIT) {
        space_dapc(space, &f.kite_id_array, kite_ids.elements, kite_ids.count);
    }

    f.node_kind = FRAME_NODE_FRAME;
    space_dap(space, frames, tkbc_frame_element_from_frame(f));
}

/**
 * @brief Expands every long block into per-tick slices at the given fps.
 *
 * Each block with duration D becomes N = ceil(D * fps) slices of duration
 * D / N (~1/fps). Relative actions (ADD) are split proportionally so they
 * stay start-independent, absolute MOVE targets are linearly interpolated,
 * and absolute rotations are split into ADD deltas plus a final absolute
 * snap. Blocks with N <= 1 are kept as-is (idempotent second pass).
 * QUIT frames are never split: a lone QUIT drives the global quit timer and
 * is kept as-is, and a QUIT next to other frames is timing-irrelevant (it
 * finishes alongside them), so it is dropped from the slices. Splitting it
 * would create single-QUIT slices sharing the global countdown and kill the
 * script early.
 *
 * Nested collections are flattened into frame leaves with time windows:
 * parallel leaves share a window start, sequential leaves accumulate. Every
 * leaf then contributes the intersection of its window with each slice,
 * using the kite state at its window start (recorded by a pre-simulation)
 * as the interpolation origin, exactly like the flat block start did.
 *
 * The script is rebuilt in its dedicated upscale_space. Resetting that space
 * drops the whole upscaled timeline in one step and reuses its memory. The
 * authored blocks stay in script->space and are always used as the source, so
 * upscaling is repeatable after an editor change.
 *
 * @param env The global state, used for kite geometry templates.
 * @param tspace A space where temporary allocations can stay.
 * @param script The script to upscale in place.
 * @param fps The timeline resolution, usually TARGET_FPS.
 */
void tkbc_upscale_script(Env *env, Space *tspace, Script *script, float fps) {
    if (!env || !script || fps <= 0) {
        return;
    }

    Frames *source = script->original_elements ? script->original_elements : script->elements;
    size_t source_count = script->original_elements ? script->original_count : script->count;
    size_t source_capacity = script->original_elements ? script->original_capacity : script->capacity;
    if (source_count == 0) {
        return;
    }

    Space *uspace = &script->upscale_space;
    space_reset_space(uspace);

    Script upscaled = {0};
    Upscale_Kites upscale_kites = {0};

    for (size_t b = 0; b < source_count; ++b) {
        Frames *base_frames = &source[b];

        float D = tkbc_original_duration_across_frames_collection(base_frames);
        size_t N = tkbc_upscale_step_count(D, fps);
        if (N > TKBC_UPSCALE_MAX_STEPS_PER_BLOCK) N = TKBC_UPSCALE_MAX_STEPS_PER_BLOCK;

        Kite_Ids involved_kids = {0};
        tkbc_collect_frames_kite_ids(tspace, base_frames, &involved_kids);
        for (size_t k = 0; k < involved_kids.count; ++k) {
            Id id = involved_kids.elements[k];
            add_upscale_kite_with_current_frame_position(env, tspace, &upscale_kites, id, base_frames);
        }
        for (size_t k = 0; k < involved_kids.count; ++k) {
            Id id = involved_kids.elements[k];
            Upscale_Kite *uk = upscale_find_kite(&upscale_kites, id);
            if (uk) {
                uk->kite.old_center = uk->kite.center;
                uk->kite.old_angle = uk->kite.angle;
            }
        }

        Upscale_Leaves leaves = {0};
        upscale_collect_leaves(tspace, base_frames, 0.0f, &leaves);
        size_t *order = upscale_leaf_order(tspace, &leaves);

        if (N <= 1 || D <= 0) {
            upscale_apply_leaves_instant(&upscale_kites, &leaves, order);

            Frames kept = tkbc_deep_copy_frames(uspace, base_frames);
            kept.frames_index = upscaled.count;
            space_dap(uspace, &upscaled, kept);
            continue;
        }

        float step = D / (float) N;

        typedef struct {
            Id id;
            Vector2 start_pos;
            float start_angle;
            Vector2 current_position;
            float current_angle;
            Kite kite;
            Vector2 slice_start_pos;
            float slice_start_angle;
            Vector2 slice_emitted_offset;
            ssize_t last_move_leaf;
        } Cursor;

        Cursor *cursors = space_malloc(tspace, involved_kids.count * sizeof(*cursors));
        if (involved_kids.count && !cursors) {
            abort();
        }
        for (size_t k = 0; k < involved_kids.count; ++k) {
            Upscale_Kite *uk = upscale_find_kite(&upscale_kites, involved_kids.elements[k]);
            cursors[k].id = involved_kids.elements[k];
            cursors[k].start_pos = uk->kite.center;
            cursors[k].start_angle = uk->kite.angle;
            cursors[k].current_position = uk->kite.center;
            cursors[k].current_angle = uk->kite.angle;
            cursors[k].kite = uk->kite;
            cursors[k].slice_start_pos = uk->kite.center;
            cursors[k].slice_start_angle = uk->kite.angle;
            cursors[k].slice_emitted_offset = Vector2Zero();
            cursors[k].last_move_leaf = -1;
        }

        // Pre-simulate the block group by group to record the kite state at
        // every leaf's window start.
        Upscale_Leaf_Snapshots snapshots = {0};
        {
            Upscale_Kites sim = {0};
            for (size_t k = 0; k < involved_kids.count; ++k) {
                Upscale_Kite *uk = upscale_find_kite(&upscale_kites, involved_kids.elements[k]);
                if (uk) {
                    space_dap(tspace, &sim, *uk);
                }
            }
            size_t gi = 0;
            while (gi < leaves.count) {
                size_t gj = gi + 1;
                while (gj < leaves.count &&
                       fabsf(leaves.elements[order[gj]].start - leaves.elements[order[gi]].start) <= 1e-6f) {
                    gj += 1;
                }
                for (size_t k = gi; k < gj; ++k) {
                    size_t leaf_index = order[k];
                    const Frame *frame = leaves.elements[leaf_index].frame;
                    for (size_t j = 0; j < frame->kite_id_array.count; ++j) {
                        Upscale_Kite *uk = upscale_find_kite(&sim, frame->kite_id_array.elements[j]);
                        if (!uk) {
                            continue;
                        }
                        Upscale_Leaf_Snapshot snap = {
                            .leaf = leaf_index,
                            .id = frame->kite_id_array.elements[j],
                            .position = uk->kite.center,
                            .angle = uk->kite.angle,
                        };
                        space_dap(tspace, &snapshots, snap);
                    }
                }
                for (size_t pass = 0; pass < 2; ++pass) {
                    for (size_t k = gi; k < gj; ++k) {
                        const Frame *frame = leaves.elements[order[k]].frame;
                        bool is_move = frame->kind == ACTION_KITE_MOVE || frame->kind == ACTION_KITE_MOVE_ADD;
                        if (pass == 0 && is_move) continue;
                        if (pass == 1 && !is_move) continue;
                        upscale_apply_leaf_instant(&sim, frame);
                    }
                }
                gi = gj;
            }
        }

        for (size_t s = 0; s < N; ++s) {
            Frames new_frames = {0};
            new_frames.node_kind = FRAME_NODE_FRAMES;
            new_frames.is_upscaled = true;
            for (size_t k = 0; k < involved_kids.count; ++k) {
                Kite_Position kp = {
                    .kite_id = cursors[k].id,
                    .position = cursors[k].current_position,
                    .angle = cursors[k].current_angle,
                };
                space_dap(uspace, &new_frames.kite_frame_positions, kp);
                cursors[k].slice_start_pos = cursors[k].current_position;
                cursors[k].slice_start_angle = cursors[k].current_angle;
                cursors[k].slice_emitted_offset = Vector2Zero();
                cursors[k].last_move_leaf = -1;
            }

            float slice_lo = (float) s * step;
            float slice_hi = fminf(slice_lo + step, D);

            for (size_t li = 0; li < leaves.count; ++li) {
                const Frame *f = leaves.elements[li].frame;
                float frame_duration = f->original_duration;
                float window_start = leaves.elements[li].start;

                if (f->kind == ACTION_KITE_QUIT) {
                    continue;
                }

                if (frame_duration <= 0) {
                    size_t apply_slice = 0;
                    if (step > 0.0f) {
                        apply_slice = (size_t) floorf(window_start / step);
                        if (apply_slice >= N) {
                            apply_slice = N - 1;
                        }
                    }
                    if (s != apply_slice) {
                        continue;
                    }
                    tkbc_push_frame(uspace, &new_frames, f->kind, f->action, 0, f->kite_id_array);
                    for (size_t j = 0; j < f->kite_id_array.count; ++j) {
                        Cursor *cu = NULL;
                        Id kid = f->kite_id_array.elements[j];
                        for (size_t k = 0; k < involved_kids.count; ++k) {
                            if (cursors[k].id == kid) {
                                cu = &cursors[k];
                                break;
                            }
                        }
                        if (!cu) continue;
                        Vector2 snap_pos = cu->start_pos;
                        float snap_angle = cu->start_angle;
                        upscale_find_snapshot(&snapshots, li, kid, &snap_pos, &snap_angle);
                        switch (f->kind) {
                        case ACTION_KITE_MOVE: cu->current_position = f->action.as_move.position; break;
                        case ACTION_KITE_MOVE_ADD:
                            cu->current_position = Vector2Add(cu->current_position, f->action.as_move_add.position);
                            cu->slice_emitted_offset =
                                Vector2Add(cu->slice_emitted_offset, f->action.as_move_add.position);
                            break;
                        case ACTION_KITE_ROTATION: cu->current_angle = f->action.as_rotation.angle; break;
                        case ACTION_KITE_ROTATION_ADD: cu->current_angle += f->action.as_rotation_add.angle; break;
                        case ACTION_KITE_TIP_ROTATION: {
                            float orig_angle = f->action.as_tip_rotation.angle;
                            TIP tip = f->action.as_tip_rotation.tip;
                            if (upscale_has_overlapping_move(&leaves, li, kid, false)) {
                                cu->current_angle = orig_angle;
                            } else {
                                cu->current_position =
                                    upscale_tip_center_at_angle(&cu->kite, snap_pos, snap_angle, orig_angle, tip);
                                cu->current_angle = orig_angle;
                            }
                        } break;
                        case ACTION_KITE_TIP_ROTATION_ADD: {
                            float angle = f->action.as_tip_rotation_add.angle;
                            TIP tip = f->action.as_tip_rotation_add.tip;
                            if (upscale_has_overlapping_move(&leaves, li, kid, false)) {
                                cu->current_angle += angle;
                            } else {
                                float tip_angle = cu->current_angle + angle;
                                cu->current_position =
                                    upscale_tip_center_at_angle(&cu->kite, snap_pos, snap_angle, tip_angle, tip);
                                cu->current_angle = tip_angle;
                            }
                        } break;
                        default: break;
                        }
                    }
                    continue;
                }

                float window_lo = window_start;
                float window_hi = window_start + frame_duration;
                float inter_lo = fmaxf(slice_lo, window_lo);
                float inter_hi = fminf(slice_hi, window_hi);
                if (inter_hi <= inter_lo + 1e-9f) {
                    continue;
                }
                float new_duration = inter_hi - inter_lo;
                float elapsed_prev = inter_lo - window_lo;
                float elapsed_next = inter_hi - window_lo;
                bool is_first = elapsed_prev <= 1e-6f;
                bool is_last = elapsed_next >= frame_duration - 1e-6f;
                bool single = is_first && is_last;

                if (f->kind == ACTION_KITE_WAIT) {
                    tkbc_push_frame(uspace, &new_frames, f->kind, (Action){}, new_duration, (Kite_Ids){0});
                    continue;
                }

                for (size_t j = 0; j < f->kite_id_array.count; ++j) {
                    Cursor *cu = NULL;
                    Id kid = f->kite_id_array.elements[j];
                    for (size_t k = 0; k < involved_kids.count; ++k) {
                        if (cursors[k].id == kid) {
                            cu = &cursors[k];
                            break;
                        }
                    }
                    if (!cu) {
                        continue;
                    }

                    Vector2 start_pos = cu->start_pos;
                    float start_angle = cu->start_angle;
                    upscale_find_snapshot(&snapshots, li, kid, &start_pos, &start_angle);

                    switch (f->kind) {
                    case ACTION_KITE_MOVE: {
                        float t = elapsed_next / frame_duration;
                        if (t > 1) {
                            t = 1;
                        }
                        Vector2 target = Vector2Lerp(start_pos, f->action.as_move.position, t);
                        Action action = {.as_move.position = target};
                        tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_MOVE, action, new_duration, kid);
                        cu->current_position = target;
                    } break;
                    case ACTION_KITE_MOVE_ADD: {
                        Vector2 offset;
                        if (upscale_has_overlapping_move(&leaves, li, kid, true)) {
                            offset = Vector2Scale(f->action.as_move_add.position, new_duration / frame_duration);
                            cu->current_position = Vector2Add(cu->current_position, offset);
                        } else {
                            Vector2 end_center = start_pos;
                            ssize_t tip_index = upscale_find_tip_leaf(&leaves, li, kid);
                            if (tip_index >= 0) {
                                const Frame *tip_frame = leaves.elements[tip_index].frame;
                                end_center = upscale_tip_center_at_angle(
                                    &cu->kite, start_pos, start_angle, upscale_tip_final_angle(tip_frame, start_angle),
                                    tip_frame->action.as_tip_rotation.tip);
                            }
                            ssize_t move_add_index = upscale_find_last_move_add_leaf(&leaves, li, kid);
                            if (move_add_index >= 0) {
                                end_center = Vector2Add(
                                    end_center, leaves.elements[move_add_index].frame->action.as_move_add.position);
                            }
                            float t_prev = tkbc_clamp(elapsed_prev / frame_duration, 0, 1);
                            float t_next = tkbc_clamp(elapsed_next / frame_duration, 0, 1);
                            Vector2 slice_end = Vector2Lerp(start_pos, end_center, t_next);
                            offset = Vector2Subtract(slice_end, Vector2Lerp(start_pos, end_center, t_prev));
                            if (cu->last_move_leaf != (ssize_t) li) {
                                bool share = false;
                                if (cu->last_move_leaf >= 0 &&
                                    upscale_leaves_overlap(&leaves.elements[cu->last_move_leaf],
                                                           &leaves.elements[li])) {
                                    share = true;
                                }
                                if (!share) {
                                    cu->slice_emitted_offset = Vector2Zero();
                                }
                            }
                            offset = Vector2Subtract(offset, cu->slice_emitted_offset);
                            cu->slice_emitted_offset = Vector2Add(cu->slice_emitted_offset, offset);
                            cu->last_move_leaf = (ssize_t) li;
                            cu->current_position = slice_end;
                        }
                        Action action = {.as_move_add.position = offset};
                        tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_MOVE_ADD, action, new_duration, kid);
                    } break;
                    case ACTION_KITE_ROTATION_ADD: {
                        float angle = f->action.as_rotation_add.angle * (new_duration / frame_duration);
                        Action action = {.as_rotation_add.angle = angle};
                        tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_ROTATION_ADD, action, new_duration,
                                               kid);
                        cu->current_angle += angle;
                    } break;
                    case ACTION_KITE_ROTATION: {
                        float orig_angle = f->action.as_rotation.angle;
                        if (single) {
                            Action action = {.as_rotation.angle = orig_angle};
                            tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_ROTATION, action, new_duration,
                                                   kid);
                            cu->current_angle = orig_angle;
                        } else if (!is_last) {
                            float delta;
                            if (orig_angle == 0) {
                                Kite tmp = cu->kite;
                                tmp.old_angle = start_angle;
                                Action tmp_action = {.as_rotation.angle = orig_angle};
                                delta = tkbc_check_angle_zero(&tmp, ACTION_KITE_ROTATION, tmp_action, frame_duration);
                            } else {
                                delta = upscale_absolute_travel(start_angle, orig_angle);
                            }
                            float angle = delta * (new_duration / frame_duration);
                            Action a = {.as_rotation_add.angle = angle};
                            tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_ROTATION_ADD, a, new_duration, kid);
                            cu->current_angle += angle;
                        } else {
                            Action action = {.as_rotation.angle = orig_angle};
                            tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_ROTATION, action, new_duration,
                                                   kid);
                            cu->current_angle = orig_angle;
                        }
                    } break;
                    case ACTION_KITE_TIP_ROTATION_ADD: {
                        float angle = f->action.as_tip_rotation_add.angle * (new_duration / frame_duration);
                        TIP tip = f->action.as_tip_rotation_add.tip;
                        if (upscale_has_overlapping_move(&leaves, li, kid, false)) {
                            Action action = {.as_rotation_add.angle = angle};
                            tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_ROTATION_ADD, action, new_duration,
                                                   kid);
                            cu->current_angle += angle;
                        } else {
                            Action action = {
                                .as_tip_rotation_add.angle = angle,
                                .as_tip_rotation_add.tip = tip,
                            };
                            tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_TIP_ROTATION_ADD, action,
                                                   new_duration, kid);
                            float tip_angle = cu->current_angle + angle;
                            cu->current_position = upscale_tip_center_at_angle(&cu->kite, cu->slice_start_pos,
                                                                               cu->slice_start_angle, tip_angle, tip);
                            cu->current_angle = tip_angle;
                        }
                    } break;
                    case ACTION_KITE_TIP_ROTATION: {
                        float orig_angle = f->action.as_tip_rotation.angle;
                        TIP tip = f->action.as_tip_rotation.tip;
                        bool angle_only = upscale_has_overlapping_move(&leaves, li, kid, false);
                        if (single) {
                            if (angle_only) {
                                Action a = {.as_rotation.angle = orig_angle};
                                tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_ROTATION, a, new_duration, kid);
                                cu->current_angle = orig_angle;
                            } else {
                                Action a = {
                                    .as_tip_rotation.angle = orig_angle,
                                    .as_tip_rotation.tip = tip,
                                };
                                tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_TIP_ROTATION, a, new_duration,
                                                       kid);
                                cu->current_position = upscale_tip_center_at_angle(
                                    &cu->kite, cu->slice_start_pos, cu->slice_start_angle, orig_angle, tip);
                                cu->current_angle = orig_angle;
                            }
                        } else if (!is_last) {
                            float delta;
                            if (orig_angle == 0) {
                                Kite tmp = cu->kite;
                                tmp.old_angle = start_angle;
                                Action t_action = {
                                    .as_tip_rotation.angle = orig_angle,
                                    .as_tip_rotation.tip = tip,
                                };
                                delta = tkbc_check_angle_zero(&tmp, ACTION_KITE_TIP_ROTATION, t_action, frame_duration);
                            } else {
                                delta = upscale_absolute_travel(start_angle, orig_angle);
                            }
                            float angle = delta * (new_duration / frame_duration);
                            if (angle_only) {
                                Action a = {.as_rotation_add.angle = angle};
                                tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_ROTATION_ADD, a, new_duration,
                                                       kid);
                                cu->current_angle += angle;
                            } else {
                                Action action = {
                                    .as_tip_rotation_add.angle = angle,
                                    .as_tip_rotation_add.tip = tip,
                                };
                                tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_TIP_ROTATION_ADD, action,
                                                       new_duration, kid);
                                float tip_angle = cu->current_angle + angle;
                                cu->current_position = upscale_tip_center_at_angle(
                                    &cu->kite, cu->slice_start_pos, cu->slice_start_angle, tip_angle, tip);
                                cu->current_angle = tip_angle;
                            }
                        } else {
                            if (angle_only) {
                                Action action = {.as_rotation.angle = orig_angle};
                                tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_ROTATION, action, new_duration,
                                                       kid);
                                cu->current_angle = orig_angle;
                            } else {
                                Action action = {
                                    .as_tip_rotation.angle = orig_angle,
                                    .as_tip_rotation.tip = tip,
                                };
                                tkbc_push_one_id_frame(uspace, &new_frames, ACTION_KITE_TIP_ROTATION, action,
                                                       new_duration, kid);
                                cu->current_position = upscale_tip_center_at_angle(
                                    &cu->kite, cu->slice_start_pos, cu->slice_start_angle, orig_angle, tip);
                                cu->current_angle = orig_angle;
                            }
                        }
                    } break;
                    default: assert(false && "UNREACHABLE: tkbc_upscale_script");
                    }
                }
            }

            new_frames.frames_index = upscaled.count;
            space_dap(uspace, &upscaled, new_frames);
        }

        for (size_t k = 0; k < involved_kids.count; ++k) {
            Upscale_Kite *uk = upscale_find_kite(&upscale_kites, involved_kids.elements[k]);
            if (uk) {
                Vector2 position = cursors[k].current_position;
                float angle = cursors[k].current_angle;
                tkbc_center_rotation(&uk->kite, &position, angle);
            }
        }
    }

    script->original_elements = source;
    script->original_count = source_count;
    script->original_capacity = source_capacity;
    script->internal_redirect = false;

    script->elements = upscaled.elements;
    script->count = upscaled.count;
    script->capacity = upscaled.capacity;
    tkbc_script_invalidate_timeline_cache(script);
    for (size_t i = 0; i < script->count; ++i) {
        script->elements[i].frames_index = i;
    }
}

/**
 * @brief Eagerly computes the true per-block start positions of a script.
 *
 * This is exactly the calculation that otherwise only happens implicitly
 * during the first full play (when each finished block overwrites the next
 * block's stored positions with the live kite state). Running it eagerly
 * means smooth scrubbing works immediately, with zero plays beforehand:
 * every block's kite_frame_positions becomes the deterministically simulated
 * end state of its predecessor, stepped with a fixed dt of TARGET_DT.
 *
 * Only stored positions are rewritten; actions, durations and the block
 * structure are untouched. Missing entries for involved kites are appended
 * (mirroring the patch helpers). Blocks that cannot involve kites
 * (WAIT/QUIT-only) keep their stored data as-is.
 *
 * @param env The global state, used for kite geometry templates.
 * @param tspace A space where temporary allocations can stay.
 * @param script The script whose timeline gets baked in place.
 */
void tkbc_simulate_script_and_bake_positions(Env *env, Space *tspace, Script *script) {

    if (!env || !script || script->count == 0) {
        return;
    }

    const float dt = (float) TARGET_DT;
    Upscale_Kites upscale_kites = {0};

    for (size_t b = 0; b < script->count; ++b) {
        Frames *frames = &script->elements[b];
        if (frames->count == 0) {
            continue;
        }

        Kite_Ids involved_kids = {0};
        tkbc_collect_frames_kite_ids(tspace, frames, &involved_kids);

        for (size_t k = 0; k < involved_kids.count; ++k) {
            Id id = involved_kids.elements[k];
            add_upscale_kite_with_current_frame_position(env, tspace, &upscale_kites, id, frames);
        }

        // Rewrite the stored starts from the simulated chain state, appending
        // entries for involved kites that have none yet.
        for (size_t i = 0; i < frames->kite_frame_positions.count; ++i) {
            Kite_Position *kp = &frames->kite_frame_positions.elements[i];
            Upscale_Kite *uk = upscale_find_kite(&upscale_kites, kp->kite_id);
            if (uk) {
                kp->position = uk->kite.center;
                kp->angle = uk->kite.angle;
            }
        }

        // Old state equals the block start, like a live block entry.
        for (size_t k = 0; k < involved_kids.count; ++k) {
            Upscale_Kite *uk = upscale_find_kite(&upscale_kites, involved_kids.elements[k]);
            if (uk) {
                uk->kite.old_center = uk->kite.center;
                uk->kite.old_angle = uk->kite.angle;
            }
        }

        Kite_States states = {0};
        for (size_t k = 0; k < involved_kids.count; ++k) {
            Upscale_Kite *uk = upscale_find_kite(&upscale_kites, involved_kids.elements[k]);
            space_dap(tspace, &states,
                      ((Kite_State){
                          .kite_id = involved_kids.elements[k],
                          .kite = uk ? &uk->kite : NULL,
                      }));
        }

        Frames *tmp_frames = tkbc_deep_copy_frames_node(tspace, frames);
        if (!tmp_frames) {
            continue;
        }
        tkbc_reset_frames_state_recursive(tmp_frames);

        Env tmp_env = {
            .kite_array = states,
            .frames = tmp_frames,
        };

        size_t guard = 0;
        for (;;) {
            tkbc_render_frames_with_dt(&tmp_env, tmp_frames, dt);
            if (tkbc_frames_all_finished(tmp_frames)) {
                break;
            }

            // TODO: Remove it that is just if the tkbc_render_frame_with_dt() has a floating point problem.
            // It is just a safety mechanism and has not triggered once yet.
            if (++guard > 1000000) {
                tkbc_fprintf(stderr, "WARNING", "Timeline bake: block %zu did not converge.\n", b);
                break;
            }
        }
    }
}

/**
 * @brief Resets the scratch buffers used during script creation.
 *
 * Zeroes scratch_buf_frames and the scratch_buf_script struct while preserving
 * the scratch_buf_script.space allocator for reuse. Called after a script was
 * added to env->scripts and when adding is skipped because the script id is
 * already known, so the next script build starts clean.
 *
 * @param env The global state of the application.
 */
void tkbc_reset_script_scratch_creation(Env *env) {
    // Rest the scratch buffers they get invalidated by resetting the space.
    memset(&env->scratch_buf_frames, 0, sizeof(env->scratch_buf_frames));
    {
        space_reset_space(&env->scratch_buf_script.space);
        space_reset_space(&env->scratch_buf_script.upscale_space);
        // Rest only the rest of the fields and not the spaces inside of the
        // scratch_buf_script script to preserve memory for reuse.
        Space saved_space = env->scratch_buf_script.space;
        Space saved_upscale_space = env->scratch_buf_script.upscale_space;
        memset(&env->scratch_buf_script, 0, sizeof(env->scratch_buf_script));
        env->scratch_buf_script.space = saved_space;
        env->scratch_buf_script.upscale_space = saved_upscale_space;
    }
}

/**
 * @brief Finds a registered script by its UUID.
 *
 * @param env The global state of the application.
 * @param script_id The UUID to look for.
 * @return The script or NULL if it is not registered. The pointer is invalidated
 * by every operation that adds or removes a script.
 */
Script *tkbc_find_script_by_id(Env *env, UUID script_id) {
    if (!env) {
        return NULL;
    }
    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (tkbc_uuid_equals(env->scripts.elements[i].id, script_id)) {
            return &env->scripts.elements[i];
        }
    }
    return NULL;
}

/**
 * @brief Finds a registered script by its name (the first match wins).
 *
 * @param env The global state of the application.
 * @param name The name to look for.
 * @return The script or NULL if no registered script carries that name. The
 * pointer is invalidated by every operation that adds or removes a script.
 */
Script *tkbc_find_script_by_name(Env *env, const char *name) {
    if (!env || !name) {
        return NULL;
    }
    for (size_t i = 0; i < env->scripts.count; ++i) {
        if (strcmp(tkbc_script_name(&env->scripts.elements[i]), name) == 0) {
            return &env->scripts.elements[i];
        }
    }
    return NULL;
}

/**
 * @brief Creates a new script that is filled with actions in the live editor.
 *
 * The script starts with the same zero length WAIT frame every compiled in
 * script starts with. That makes it a valid (but not yet executed) script, so it
 * can already be sent to a server and updated later by the explicit send button.
 *
 * @param env The global state of the application.
 * @return The UUID of the new script, or the nil UUID on failure.
 */
UUID tkbc_create_live_script(Env *env) {
    if (!env) {
        return tkbc_uuid_nil();
    }
    tkbc_reset_script_scratch_creation(env);
    char *name = tkbc_generate_name_with_time_stamp("Live Script: ", NULL);
    tkbc__script_begin(env);
    tkbc_set_script_name(&env->scratch_buf_script, name);
    free(name);
    tkbc__script_end(env);

    if (env->scripts.count == 0) {
        return tkbc_uuid_nil();
    }
    Script *created = &env->scripts.elements[env->scripts.count - 1];
    created->is_live = true;
    created->was_send = false;
    return created->id;
}

/**
 * @brief Checks whether a script is a client "Live Script" by its exact name.
 * The name travels with the script (menu, download, network), so every side
 * recognizes it without a protocol change.
 *
 * @param script The script to check.
 * @return True for a script named exactly "Live Script".
 */
bool tkbc_script_is_client_live_script(const Script *script) {
    return script && strcmp(tkbc_script_name(script), "Live Script") == 0;
}

// Rank of a connection kite id among all connection kites (ids >=
// CLIENT_BASE_ID) in kite_array order, or -1 when there is no such kite.
// Every side keeps the connection kites in the same relative order (the
// server's order, broadcast to all clients), and a Live Script's kites were
// created in exactly that order, so the rank is the link between a client
// and "its" kite of a Live Script on every side (the same generation-order
// correspondence the kite recorder uses for mirror snapshot ids).
static ssize_t tkbc_client_kite_rank(Env *env, size_t own_kite_id) {
    ssize_t rank = 0;
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        if (env->kite_array.elements[i].kite_id < CLIENT_BASE_ID) {
            continue;
        }
        if (env->kite_array.elements[i].kite_id == own_kite_id) {
            return rank;
        }
        rank += 1;
    }
    return -1;
}

// Rank of a kite inside its Live Script: the index in the script's owned ids
// for a locally generated kite, or the rank among the owner's snapshot kites
// (owner set, id not owned locally) on a mirror client. -1 when the kite is
// not part of the script.
static ssize_t tkbc_live_script_kite_rank(Env *env, const Script *script, Id kite_id) {
    for (size_t i = 0; i < script->owned_kite_ids.count; ++i) {
        if (script->owned_kite_ids.elements[i] == kite_id) {
            return (ssize_t) i;
        }
    }
    ssize_t rank = 0;
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *state = &env->kite_array.elements[i];
        if (!tkbc_uuid_equals(state->owner_script_id, script->id) ||
            tkbc_contains_id(script->owned_kite_ids, state->kite_id)) {
            continue;
        }
        if (state->kite_id == kite_id) {
            return rank;
        }
        rank += 1;
    }
    return -1;
}

static Script *tkbc_live_script_for_kite(Env *env, const Kite_State *state) {
    if (!env || !state) {
        return NULL;
    }
    if (!tkbc_uuid_is_nil(state->owner_script_id)) {
        Script *owner = tkbc_find_script_by_id(env, state->owner_script_id);
        if (owner) {
            return owner;
        }
    }
    UUID owner_id = tkbc_find_script_owner_for_kite(env, state->kite_id);
    return tkbc_uuid_is_nil(owner_id) ? NULL : tkbc_find_script_by_id(env, owner_id);
}

/**
 * @brief Checks whether a kite belongs to a client "Live Script".
 *
 * @param env The global state of the application.
 * @param state The kite state to check.
 * @return True when the kite's owner script is named "Live Script".
 */
bool tkbc_is_client_live_script_kite(Env *env, const Kite_State *state) {
    return tkbc_script_is_client_live_script(tkbc_live_script_for_kite(env, state));
}

/**
 * @brief Checks whether a Live Script kite is the one belonging to the given
 * client's connection kite (same rank in the script as the connection kite
 * has among all connection kites). Only that client may control the kite.
 *
 * @param env The global state of the application.
 * @param state The (Live Script) kite state to check.
 * @param own_kite_id The connection kite id of the controlling client.
 * @return True when the kite belongs to that client.
 */
bool tkbc_client_live_kite_belongs_to_client(Env *env, const Kite_State *state, size_t own_kite_id) {
    Script *script = tkbc_live_script_for_kite(env, state);
    if (!tkbc_script_is_client_live_script(script)) {
        return false;
    }
    // A literal connection kite moved into the script belongs to exactly
    // the client whose connection kite id it carries.
    if (state->kite_id >= CLIENT_BASE_ID) {
        return state->kite_id == own_kite_id;
    }
    ssize_t own_rank = tkbc_client_kite_rank(env, own_kite_id);
    if (own_rank < 0) {
        return false;
    }
    ssize_t rank = tkbc_live_script_kite_rank(env, script, state->kite_id);
    return rank >= 0 && rank == own_rank;
}

/**
 * @brief Activates the input handler of the Live Script kite belonging to
 * the given client, so it can be flown directly while the script executes.
 *
 * @param env The global state of the application.
 * @param script_id The executing Live Script.
 * @param own_kite_id The connection kite id of the client.
 * @return True when the belonging kite was found and activated/kept active.
 */
bool tkbc_activate_client_live_script_kite(Env *env, UUID script_id, size_t own_kite_id) {
    Script *script = tkbc_find_script_by_id(env, script_id);
    if (!tkbc_script_is_client_live_script(script) || !tkbc_script_id_is_executing(env, script_id)) {
        return false;
    }
    // Never (re-)enable while a script plays or a timeline is interacted
    // with: the snapshot/meta callers run every tick and would otherwise
    // toggle the handler on again each frame during playback (and scrubbing
    // broadcasts its meta/snapshot repeatedly, too). Also honor the state
    // captured before play: a handler disabled before play stays disabled
    // instead of being re-enabled by the next snapshot.
    // Re-activation happens once, on the playback falling edge outside of
    // timeline interactions, in tkbc_sync_timeline_input_handlers().
    if (tkbc_timeline_input_inhibited(env) || tkbc_timeline_interaction_active(env) ||
        !env->timeline_input_was_active) {
        return false;
    }
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *state = &env->kite_array.elements[i];
        if (tkbc_client_live_kite_belongs_to_client(env, state, own_kite_id)) {
            state->is_kite_input_handler_active = true;
            return true;
        }
    }
    return false;
}

/**
 * @brief Creates a new empty script named "Live Script" owning every kite
 * that belongs to a client connection (ids >= CLIENT_BASE_ID: on a client
 * the own and every remote client's kite, offline the single default kite).
 * When no connection kite exists (standalone choreographer) one default
 * kite from the vanilla defaults is generated for the script instead. The
 * kites keep their current position/angle as start positions, so the empty
 * script (one zero-length WAIT block, like every live script) shows them
 * unchanged and they can be flown and recorded on its timeline right away.
 *
 * It is a normal script afterwards (not a live-editor draft): executable in
 * parallel with other scripts, downloadable and sendable like any other.
 * With execute_locally the execution starts here and every included kite
 * gets its input handler activated; otherwise (online client) the script
 * update and the execution add are queued for the server, which executes it
 * and mirrors the timeline to every client (each client activates its own
 * kite's input handler from tkbc_activate_client_live_script_kite()).
 *
 * @param env The global state of the application.
 * @param execute_locally True where this side executes (offline/standalone).
 * @return The new script's id, or the nil UUID on failure.
 */
UUID tkbc_create_client_live_script(Env *env, bool execute_locally) {
    if (!env) {
        return tkbc_uuid_nil();
    }

    Space ids_space = {0};
    Kite_Ids kite_ids = {0};
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *state = &env->kite_array.elements[i];
        if (state->kite && !state->is_ghost && state->kite_id >= CLIENT_BASE_ID &&
            !tkbc_contains_id(kite_ids, state->kite_id)) {
            space_dap(&ids_space, &kite_ids, state->kite_id);
        }
    }

    UUID script_id = tkbc_create_live_script(env);
    if (tkbc_uuid_is_nil(script_id)) {
        space_free_space(&ids_space);
        return script_id;
    }
    Script *script = tkbc_find_script_by_id(env, script_id);
    tkbc_set_script_name(script, (char *) "Live Script");
    script->is_live = false;
    script->was_send = false;

    if (kite_ids.count == 0) {
        // No connection kite (standalone choreographer): generate one kite
        // from the vanilla defaults for the new script, like the live
        // editor's add-kite does.
        UUID saved_scratch_id = env->scratch_buf_script.id;
        env->scratch_buf_script.id = script_id;
        Kite_Ids generated = tkbc_kite_array_generate(env, 1);
        env->scratch_buf_script.id = saved_scratch_id;
        for (size_t i = 0; i < generated.count; ++i) {
            if (!tkbc_contains_id(kite_ids, generated.elements[i])) {
                space_dap(&ids_space, &kite_ids, generated.elements[i]);
            }
        }
        free(generated.elements);
        tkbc_reset_script_scratch_creation(env);
        script = tkbc_find_script_by_id(env, script_id);
    }

    for (size_t i = 0; i < kite_ids.count; ++i) {
        Id kite_id = kite_ids.elements[i];
        if (!tkbc_contains_id(script->owned_kite_ids, kite_id)) {
            space_dap(&script->space, &script->owned_kite_ids, kite_id);
        }
        Kite_State *state = tkbc_get_kite_state_by_id(env, kite_id);
        if (state) {
            state->is_script_kite = true;
            state->owner_script_id = script_id;
        }
    }

    // Start positions in every block (the empty script has one), so loading
    // the script keeps the kites where they are and serialization transmits
    // them as orphans with their start geometry.
    for (size_t bi = 0; bi < script->count; ++bi) {
        Frames *block = &script->elements[bi];
        for (size_t ki = 0; ki < kite_ids.count; ++ki) {
            Id kite_id = kite_ids.elements[ki];
            bool contains = false;
            for (size_t pi = 0; pi < block->kite_frame_positions.count; ++pi) {
                if (block->kite_frame_positions.elements[pi].kite_id == kite_id) {
                    contains = true;
                    break;
                }
            }
            if (contains) {
                continue;
            }
            Kite_State *state = tkbc_get_kite_state_by_id(env, kite_id);
            if (!state || !state->kite) {
                continue;
            }
            Kite_Position position = {
                .kite_id = kite_id,
                .position = state->kite->center,
                .angle = state->kite->angle,
            };
            space_dap(&script->space, &block->kite_frame_positions, position);
        }
    }

    if (execute_locally) {
        // Starts the timeline locally (in parallel with any other
        // executions); the load clears the included kites' input handlers,
        // so activate them afterwards: every included kite is this user's.
        if (tkbc_add_script_execution(env, script_id, false)) {
            // The new execution starts playing, which inhibits kite input;
            // record the desired state so the timeline sync activates the
            // handlers once playback stops.
            env->timeline_input_was_active = true;
            bool activate = !tkbc_timeline_input_inhibited(env);
            for (size_t i = 0; i < kite_ids.count; ++i) {
                Kite_State *state = tkbc_get_kite_state_by_id(env, kite_ids.elements[i]);
                if (state) {
                    state->is_active = true;
                    state->is_kite_input_handler_active = activate;
                }
            }
        }
    } else {
        // The server registers, executes and broadcasts the script; every
        // client mirrors its timeline and activates its own kite there.
        tkbc_dap(&env->pending_script_updates, script_id);
        tkbc_queue_script_execution_add(env, script_id);
    }

    space_free_space(&ids_space);
    return script_id;
}

static void live_clear_kite_ids(Kite_Ids *ids) {
    ids->elements = NULL;
    ids->count = 0;
    ids->capacity = 0;
}

static void live_copy_kite_ids(Space *space, const Kite_Ids *source, Kite_Ids *target) {
    live_clear_kite_ids(target);
    if (!source || !source->count || !source->elements) {
        return;
    }
    target->elements = space_malloc(space, source->count * sizeof(*target->elements));
    if (!target->elements) {
        return;
    }
    memcpy(target->elements, source->elements, source->count * sizeof(*target->elements));
    target->count = source->count;
    target->capacity = source->count;
}

void tkbc_live_editor_copy_kite_ids(Space *space, const Kite_Ids *source, Kite_Ids *target) {
    live_copy_kite_ids(space, source, target);
}

static void live_append_id(Space *space, Kite_Ids *ids, Id kite_id) {
    for (size_t i = 0; i < ids->count; ++i) {
        if (ids->elements[i] == kite_id) {
            return;
        }
    }
    space_dap(space, ids, kite_id);
}

static void live_append_target(Space *space, Live_Action *action, Id kite_id) {
    if (action->kind == ACTION_KITE_WAIT || action->kind == ACTION_KITE_QUIT) {
        return;
    }
    live_append_id(space, &action->kite_ids, kite_id);
}

static void live_remove_id(Kite_Ids *ids, Id kite_id) {
    // Remove every occurrence. Loaded scripts can contain duplicate ids, and
    // leaving one behind would rebuild frames that reference a deleted kite.
    size_t write = 0;
    for (size_t read = 0; read < ids->count; ++read) {
        if (ids->elements[read] == kite_id) {
            continue;
        }
        if (write != read) {
            ids->elements[write] = ids->elements[read];
        }
        ++write;
    }
    ids->count = write;
}

static void live_remove_target(Live_Action *action, Id kite_id) {
    live_remove_id(&action->kite_ids, kite_id);
}

/**
 * @brief Drops ids that no longer have a kite and any duplicates. Editor state
 * can be loaded from older scripts, and the frame builder asserts that every
 * referenced id resolves to a live kite.
 */
static void live_prune_kite_ids(Env *env, Kite_Ids *ids) {
    size_t write = 0;
    for (size_t read = 0; read < ids->count; ++read) {
        Id kite_id = ids->elements[read];
        if (!tkbc_get_kite_state_by_id(env, kite_id)) {
            continue;
        }
        bool duplicate = false;
        for (size_t i = 0; i < write; ++i) {
            if (ids->elements[i] == kite_id) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        ids->elements[write++] = kite_id;
    }
    ids->count = write;
}

/**
 * @brief Writes one checkbox change into every marked action and the active
 * row, then rebuilds the script once for the whole change. Kites are added or
 * removed per action so targets the multi selection does not share survive.
 *
 * @param env The global state of the application.
 * @param kite_ids The kites whose checkbox state changed.
 * @param enable True when the kites were checked, false when they were unchecked.
 */
static void live_sync_kite_selection(Env *env, const Kite_Ids *kite_ids, bool enable) {
    if (!env || !kite_ids) {
        return;
    }
    Live_Editor *editor = &env->live_editor;
    bool changed = false;
    for (size_t i = 0; i < editor->actions.count; ++i) {
        Live_Action *action = &editor->actions.elements[i];
        bool active = editor->selected_action >= 0 && (size_t) editor->selected_action == i;
        if (!action->selected && !active) {
            continue;
        }
        for (size_t k = 0; k < kite_ids->count; ++k) {
            Id kite_id = kite_ids->elements[k];
            bool has_kite = tkbc_contains_id(action->kite_ids, kite_id);
            if (enable && !has_kite) {
                live_append_id(&editor->actions_space, &action->kite_ids, kite_id);
                changed = true;
            } else if (!enable && has_kite) {
                live_remove_id(&action->kite_ids, kite_id);
                changed = true;
            }
        }
    }
    if (changed) {
        editor->actions_changed = true;
        tkbc_live_editor_apply_actions(env);
    }
}

/**
 * @brief Enables or disables one kite for the action currently being edited.
 * The same change is applied to every marked action of the action list.
 */
void tkbc_live_editor_toggle_kite_selection(Env *env, Id kite_id) {
    if (!env) {
        return;
    }
    Live_Editor *editor = &env->live_editor;
    bool enable = false;
    if (tkbc_contains_id(editor->kite_selection, kite_id)) {
        live_remove_id(&editor->kite_selection, kite_id);
    } else {
        live_append_id(&editor->actions_space, &editor->kite_selection, kite_id);
        enable = true;
    }
    Kite_Ids changed = {
        .elements = &kite_id,
        .count = 1,
        .capacity = 1,
        .script_id_append = false,
    };
    live_sync_kite_selection(env, &changed, enable);
}

/**
 * @brief Drops the kite list multi selection and its shift range anchor.
 */
void tkbc_live_editor_clear_kite_marks(Env *env) {
    if (!env) {
        return;
    }
    Live_Editor *editor = &env->live_editor;
    live_clear_kite_ids(&editor->marked_kites);
    editor->kite_mark_anchor = -1;
    editor->kite_list_focused = false;
}

/**
 * @brief Adds or removes one kite from the kite list multi selection. The
 * marked kites are kept separate from the checkbox state so checking a box
 * never changes which rows are marked.
 */
void tkbc_live_editor_set_kite_mark(Env *env, Id kite_id, bool marked) {
    if (!env) {
        return;
    }
    Kite_Ids *marks = &env->live_editor.marked_kites;
    if (marked) {
        live_append_id(&env->live_editor.actions_space, marks, kite_id);
    } else {
        live_remove_id(marks, kite_id);
    }
}

/**
 * @brief Toggles the checkboxes of all marked kites at once. The clicked box
 * decides the new state: checking it checks the whole selection, unchecking it
 * unchecks the whole selection. The marked kites are added to or removed from
 * every marked action as well. A click on an unmarked row still toggles only
 * that one kite.
 */
void tkbc_live_editor_toggle_marked_kite_selection(Env *env, Id kite_id) {
    if (!env) {
        return;
    }
    Live_Editor *editor = &env->live_editor;
    bool batch = editor->marked_kites.count > 1 && tkbc_contains_id(editor->marked_kites, kite_id);
    if (!batch) {
        tkbc_live_editor_toggle_kite_selection(env, kite_id);
        return;
    }

    bool enable = !tkbc_contains_id(editor->kite_selection, kite_id);
    for (size_t i = 0; i < editor->marked_kites.count; ++i) {
        Id marked_id = editor->marked_kites.elements[i];
        if (enable) {
            live_append_id(&editor->actions_space, &editor->kite_selection, marked_id);
        } else {
            live_remove_id(&editor->kite_selection, marked_id);
        }
    }
    live_sync_kite_selection(env, &editor->marked_kites, enable);
}

/**
 * @brief Frees every editable action and the current kite selection.
 */
void tkbc_live_editor_clear_actions(Env *env) {
    if (!env) {
        return;
    }
    Live_Editor *editor = &env->live_editor;
    space_reset_space(&editor->actions_space);
    editor->actions.elements = NULL;
    editor->actions.count = 0;
    editor->actions.capacity = 0;
    live_clear_kite_ids(&editor->kite_selection);
    tkbc_live_editor_clear_kite_marks(env);
    editor->selection_anchor = -1;
    editor->actions_loaded = false;
    editor->actions_changed = false;
}

static void live_load_collection(Env *env, Live_Editor *editor, const Frames *node, int depth, int sequence_group,
                                 int seq_depth, bool first_same_set, int *next_sequence_group) {
    if (!node) {
        return;
    }
    if (node->mode == FRAMES_SEQUENTIAL) {
        int group_id = (*next_sequence_group)++;
        for (size_t i = 0; i < node->count; ++i) {
            const Frame_Element *element = &node->elements[i];
            if (element->kind == FRAME_NODE_FRAMES) {
                const Frames *child = element->as.frames;
                if (child && child->mode == FRAMES_SEQUENTIAL) {
                    live_load_collection(env, editor, child, seq_depth, 0, seq_depth, i > 0, next_sequence_group);
                } else {
                    live_load_collection(env, editor, child, seq_depth, group_id, seq_depth,
                                         i == 0 ? first_same_set : false, next_sequence_group);
                }
                continue;
            }
            const Frame *frame = &element->as.frame;
            if (!tkbc_is_valid_action_kind(frame->kind)) {
                continue;
            }
            Live_Action action = {0};
            action.kind = frame->kind;
            action.same_set_as_previous = i == 0 ? first_same_set : false;
            action.nesting_depth = seq_depth;
            action.sequence_group = group_id;
            action.sequence_depth = seq_depth;
            live_copy_kite_ids(&editor->actions_space, &frame->kite_id_array, &action.kite_ids);
            action.duration = frame->original_duration > 0.0f ? frame->original_duration : frame->duration;
            switch (frame->kind) {
            case ACTION_KITE_MOVE:
            case ACTION_KITE_MOVE_ADD:
                action.x = frame->action.as_move.position.x;
                action.y = frame->action.as_move.position.y;
                break;
            case ACTION_KITE_ROTATION:
            case ACTION_KITE_ROTATION_ADD: action.angle = frame->action.as_rotation.angle; break;
            case ACTION_KITE_TIP_ROTATION:
            case ACTION_KITE_TIP_ROTATION_ADD:
                action.angle = frame->action.as_tip_rotation.angle;
                action.tip =
                    tkbc_is_valid_tip(frame->action.as_tip_rotation.tip) ? frame->action.as_tip_rotation.tip : LEFT_TIP;
                break;
            case ACTION_KITE_QUIT:
            case ACTION_KITE_WAIT:
            case ACTION_KIND_NULL:
            case ACTION_KIND_COUNT: break;
            }
            space_dap(&editor->actions_space, &editor->actions, action);
        }
        return;
    }

    for (size_t i = 0; i < node->count; ++i) {
        const Frame_Element *element = &node->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            const Frames *child = element->as.frames;
            int child_depth = depth + 1;
            if (child && child->mode == FRAMES_SEQUENTIAL) {
                // A chain is an element of this group, so it is inserted at
                // this group's depth, not one level deeper.
                live_load_collection(env, editor, child, depth, 0, depth, i > 0, next_sequence_group);
            } else {
                live_load_collection(env, editor, child, child_depth, sequence_group, seq_depth, i > 0,
                                     next_sequence_group);
            }
            continue;
        }
        const Frame *frame = &element->as.frame;
        // An invalid kind cannot be represented in the editor or regenerated
        // safely, so drop it instead of letting it survive a later rebuild.
        if (!tkbc_is_valid_action_kind(frame->kind)) {
            continue;
        }
        Live_Action action = {0};
        action.kind = frame->kind;
        action.same_set_as_previous = i == 0 ? first_same_set : true;
        action.nesting_depth = depth;
        action.sequence_group = sequence_group;
        action.sequence_depth = sequence_group != 0 ? seq_depth : 0;
        live_copy_kite_ids(&editor->actions_space, &frame->kite_id_array, &action.kite_ids);
        action.duration = frame->original_duration > 0.0f ? frame->original_duration : frame->duration;
        switch (frame->kind) {
        case ACTION_KITE_MOVE:
        case ACTION_KITE_MOVE_ADD:
            action.x = frame->action.as_move.position.x;
            action.y = frame->action.as_move.position.y;
            break;
        case ACTION_KITE_ROTATION:
        case ACTION_KITE_ROTATION_ADD: action.angle = frame->action.as_rotation.angle; break;
        case ACTION_KITE_TIP_ROTATION:
        case ACTION_KITE_TIP_ROTATION_ADD:
            action.angle = frame->action.as_tip_rotation.angle;
            action.tip =
                tkbc_is_valid_tip(frame->action.as_tip_rotation.tip) ? frame->action.as_tip_rotation.tip : LEFT_TIP;
            break;
        case ACTION_KITE_QUIT:
        case ACTION_KITE_WAIT:
        case ACTION_KIND_NULL:
        case ACTION_KIND_COUNT: break;
        }
        space_dap(&editor->actions_space, &editor->actions, action);
    }
}

/**
 * @brief Restores the editable representation of a live script from the frames
 * that are currently stored in it. This is what makes edits survive closing and
 * reopening the live editor.
 *
 * Nested collections become rows with a nesting depth; the segments of a
 * sequential (bezier/team) chain inside a group share a sequence group so the
 * rebuild recreates the chain instead of flattening it.
 *
 * @param env The global state of the application.
 */
void tkbc_live_editor_load_actions(Env *env) {
    if (!env) {
        return;
    }
    Live_Editor *editor = &env->live_editor;
    tkbc_live_editor_clear_actions(env);

    Script *script = tkbc_find_script_by_id(env, editor->script_id);
    if (!script) {
        return;
    }
    const Frames *blocks = script->original_elements ? script->original_elements : script->elements;
    size_t block_count = script->original_elements ? script->original_count : script->count;
    int next_sequence_group = 1;
    for (size_t bi = 0; bi < block_count; ++bi) {
        bool single_leaf =
            blocks[bi].count == 1 && blocks[bi].elements && blocks[bi].elements[0].kind == FRAME_NODE_FRAME;
        live_load_collection(env, editor, &blocks[bi], single_leaf ? 0 : 1, 0, 0, false, &next_sequence_group);
    }
    // No row is active right after loading, so the first action supplies the
    // current kite selection (and with it the checked boxes in the kite list).
    if (editor->actions.count) {
        live_copy_kite_ids(&editor->actions_space, &editor->actions.elements[0].kite_ids, &editor->kite_selection);
    }
    editor->join_set = false;
    editor->bezier_kind = LIVE_BEZIER_NONE;
    editor->actions_loaded = true;
}

static Frame *live_create_frame(Env *env, const Live_Action *source) {
    Action action = {0};
    switch (source->kind) {
    case ACTION_KITE_MOVE:
    case ACTION_KITE_MOVE_ADD: action.as_move.position = (Vector2){source->x, source->y}; break;
    case ACTION_KITE_ROTATION:
    case ACTION_KITE_ROTATION_ADD: action.as_rotation.angle = source->angle; break;
    case ACTION_KITE_TIP_ROTATION:
    case ACTION_KITE_TIP_ROTATION_ADD:
        action.as_tip_rotation.angle = source->angle;
        action.as_tip_rotation.tip = source->tip;
        break;
    case ACTION_KITE_QUIT:
    case ACTION_KITE_WAIT:
    case ACTION_KIND_NULL:
    case ACTION_KIND_COUNT: break;
    }
    return tkbc__frame_generate(env, source->kind, source->kite_ids, action, source->duration);
}

static void live_close_stack_to(Env *env, Frames **stack, size_t *sp, size_t target) {
    while (*sp > target) {
        Frames *done = stack[--(*sp)];
        if (*sp > 0) {
            tkbc_frames_node_push_frames(&env->scratch_buf_script.space, stack[*sp - 1], done);
        } else {
            tkbc_register_frames_array(env, done);
        }
    }
}

static void live_ensure_stack_height(Env *env, Frames **stack, size_t *sp, size_t height) {
    while (*sp < height) {
        stack[*sp] = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_PARALLEL);
        *sp += 1;
    }
}

static Frames *live_bezier_build(Env *env, const Live_Action *source) {
    Kite_Ids ids = {0};
    live_copy_kite_ids(&env->scratch_buf_script.space, &source->kite_ids, &ids);
    switch (source->bezier_kind) {
    case LIVE_BEZIER_QUADRATIC:
        return tkbc_kite_bezier_quadratic_build(env, ids, source->p1, source->p2, source->p3, source->duration,
                                                source->angle, source->rotation_duration);
    case LIVE_BEZIER_CUBIC:
        return tkbc_kite_bezier_cubic_build(env, ids, source->p1, source->p2, source->p3, source->p4, source->duration,
                                            source->angle, source->rotation_duration);
    case LIVE_BEZIER_QUADRATIC_ADD:
        return tkbc_kite_bezier_quadratic_add_build(env, ids, source->p2, source->p3, source->duration, source->angle,
                                                    source->rotation_duration);
    case LIVE_BEZIER_CUBIC_ADD:
        return tkbc_kite_bezier_cubic_add_build(env, ids, source->p2, source->p3, source->p4, source->duration,
                                                source->angle, source->rotation_duration);
    case LIVE_BEZIER_NONE: break;
    }
    return NULL;
}

// Depth at which a (non-loaded) row is inserted: its loaded nesting depth
// wins, then an explicit SET join, then being the first row of a SET group
// whose following row joins it.
static int live_item_effective_depth(const Live_Action *row, const Live_Action *next) {
    if (row->nesting_depth > 0) {
        return row->nesting_depth;
    }
    if (row->same_set_as_previous) {
        return 1;
    }
    if (next && next->same_set_as_previous && next->nesting_depth == 0 && next->sequence_group == 0) {
        return 1;
    }
    return 0;
}

/**
 * @brief Keeps SET flags consistent with the current action order. The first
 * action can never join a previous one. Bezier rows may join a SET like any
 * other row: their curve chain then runs inside that group.
 */
void tkbc_live_editor_normalize_set_flags(Live_Editor *editor) {
    if (!editor || editor->actions.count == 0) {
        return;
    }
    editor->actions.elements[0].same_set_as_previous = false;
}

/**
 * @brief Reloads a script that was executing before a live-editor rebuild and
 * restores the coarse playback state. The rebuild replaces every Frames block,
 * so keeping the old env->script/env->frames views would leave dangling
 * pointers and make the app report that no script is executing.
 */
static void live_restore_executing_script(Env *env, UUID script_id, bool had_frames, Index frames_index,
                                          bool script_finished, bool script_loading, UUID server_script_id,
                                          size_t server_frames_count, size_t server_frames_index,
                                          float server_script_elapsed, float server_script_duration,
                                          bool server_script_times_valid) {
    if (tkbc_load_script_id(env, script_id, false)) {
        if (had_frames) {
            // A scrub restores the frame durations and the kite geometry for
            // the block that was active before the rebuild. The index is
            // clamped by the helper if the edit made the script shorter.
            tkbc_scrub_to_index(env, frames_index);
        }
        env->script_finished = script_finished;
        env->script_loading = script_loading;
    }

    // tkbc_unload_script() also clears the server view. The server is still on
    // the old script until the user explicitly re-sends this edit, so restore
    // the values it reported instead of falling back to "no script".
    env->server_script_id = server_script_id;
    env->server_script_frames_count = server_frames_count;
    env->server_script_frames_index = server_frames_index;
    env->server_script_elapsed = server_script_elapsed;
    env->server_script_duration = server_script_duration;
    env->server_script_times_valid = server_script_times_valid;

    // Fold the restored views back into the execution entry (creating it
    // when the script was loaded without one), so its timeline shows the
    // restored position/state like the legacy views do.
    tkbc_capture_legacy_view_to_execution(env);
    if (!tkbc_uuid_is_nil(script_id)) {
        tkbc_focus_script_execution(env, script_id);
    }
}

/**
 * @brief Rebuilds the frames of the edited live script from the actions in the
 * editor. Consecutive actions marked as a SET are registered as one parallel
 * frame block. Every change marks the script as unsent so the explicit send
 * button can announce it as a new version.
 *
 * @param env The global state of the application.
 */
void tkbc_live_editor_apply_actions(Env *env) {
    if (!env) {
        return;
    }
    Live_Editor *editor = &env->live_editor;
    // Clean up ids left behind by deleted kites or loaded from older scripts
    // before they reach the frame builder's "every id must exist" assertion.
    live_prune_kite_ids(env, &editor->kite_selection);
    for (size_t a = 0; a < editor->actions.count; ++a) {
        live_prune_kite_ids(env, &editor->actions.elements[a].kite_ids);
    }
    tkbc_live_editor_normalize_set_flags(editor);
    Script *script = tkbc_find_script_by_id(env, editor->script_id);
    if (!script) {
        return;
    }

    // A rebuilt script has different Frames pointers. Never leave env->frames
    // pointing into the old blocks. Remember the execution state so the script
    // can be loaded again after the new blocks are committed.
    bool was_executing_edited_script = false;
    bool had_frames = false;
    Index frames_index = 0;
    bool script_finished = false;
    bool script_loading = false;
    UUID loaded_script_id = tkbc_uuid_nil();
    UUID server_script_id = env->server_script_id;
    size_t server_frames_count = env->server_script_frames_count;
    size_t server_frames_index = env->server_script_frames_index;
    float server_script_elapsed = env->server_script_elapsed;
    float server_script_duration = env->server_script_duration;
    bool server_script_times_valid = env->server_script_times_valid;

    if (env->script && tkbc_uuid_equals(env->script->id, editor->script_id)) {
        was_executing_edited_script = true;
        loaded_script_id = env->script->id;
        had_frames = env->frames != NULL;
        if (env->frames) {
            frames_index = env->frames->frames_index;
        }
        script_finished = env->script_finished;
        script_loading = env->script_loading;
        tkbc_unload_script(env);
    }

    // A real edit invalidates the upscaled timeline. Resetting its own arena
    // frees the potentially huge per-tick blocks while keeping the arena memory
    // for the next upscale at execution time.
    if (editor->actions_changed) {
        if (script->original_elements && script->original_elements != script->elements) {
            script->elements = script->original_elements;
            script->count = script->original_count;
            script->capacity = script->original_capacity;
            script->internal_redirect = true;
        }
        tkbc_script_invalidate_timeline_cache(script);
        space_reset_space(&script->upscale_space);
        editor->actions_changed = false;
    }

    tkbc_reset_script_scratch_creation(env);
    env->script_setup = true;
    env->script_interrupt = true;

    Frames *stack[16] = {0};
    size_t sp = 0;

    size_t i = 0;
    while (i < editor->actions.count) {
        const Live_Action *source = &editor->actions.elements[i];
        const Live_Action *next = i + 1 < editor->actions.count ? &editor->actions.elements[i + 1] : NULL;

        Frames *chain = NULL;
        Frame *leaf = NULL;
        int eff = 0;
        bool first_same_set = true;

        if (source->sequence_group != 0) {
            int group_id = source->sequence_group;
            eff = source->sequence_depth;
            chain = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_SEQUENTIAL);
            Frames *segment = NULL;
            bool first = true;
            while (i < editor->actions.count && editor->actions.elements[i].sequence_group == group_id) {
                const Live_Action *row = &editor->actions.elements[i];
                if (first || !row->same_set_as_previous) {
                    segment = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_PARALLEL);
                    tkbc_frames_node_push_frames(&env->scratch_buf_script.space, chain, segment);
                }
                if (first) {
                    first_same_set = row->same_set_as_previous;
                }
                Frame *frame = live_create_frame(env, row);
                if (frame && segment) {
                    tkbc_frames_node_push_frame(&env->scratch_buf_script.space, segment, *frame);
                }
                first = false;
                i += 1;
            }
        } else if (source->bezier_kind != LIVE_BEZIER_NONE) {
            chain = live_bezier_build(env, source);
            eff = live_item_effective_depth(source, next);
            first_same_set = source->same_set_as_previous;
            i += 1;
        } else {
            leaf = live_create_frame(env, source);
            eff = live_item_effective_depth(source, next);
            first_same_set = source->same_set_as_previous;
            i += 1;
        }

        if (eff <= 0) {
            live_close_stack_to(env, stack, &sp, 0);
            if (chain) {
                tkbc_emit_frames_chain_as_blocks(env, chain);
            } else if (leaf) {
                Frames *wrap = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_PARALLEL);
                tkbc_frames_node_push_frame(&env->scratch_buf_script.space, wrap, *leaf);
                tkbc_register_frames_array(env, wrap);
            }
        } else {
            if (eff == 1 && !first_same_set && sp > 0 && (stack[0]->count > 0 || sp > 1)) {
                live_close_stack_to(env, stack, &sp, 0);
            }
            if (eff > 16) {
                eff = 16;
            }
            live_close_stack_to(env, stack, &sp, (size_t) eff);
            live_ensure_stack_height(env, stack, &sp, (size_t) eff);
            if (chain) {
                tkbc_frames_node_push_frames(&env->scratch_buf_script.space, stack[eff - 1], chain);
            } else if (leaf) {
                tkbc_frames_node_push_frame(&env->scratch_buf_script.space, stack[eff - 1], *leaf);
            }
        }
    }
    live_close_stack_to(env, stack, &sp, 0);

    // Keep every live script a valid script, even with no authored actions.
    if (env->scratch_buf_script.count == 0) {
        Frame *frame = tkbc__frame_generate(env, ACTION_KITE_WAIT, (Kite_Ids){0}, (Action){0}, 0);
        if (frame) {
            SET(frame);
        }
    }

    env->script_setup = false;
    env->script_interrupt = false;

    size_t new_count = env->scratch_buf_script.count;
    if (new_count == 0) {
        tkbc_reset_script_scratch_creation(env);
        if (was_executing_edited_script) {
            live_restore_executing_script(env, loaded_script_id, had_frames, frames_index, script_finished,
                                          script_loading, server_script_id, server_frames_count, server_frames_index,
                                          server_script_elapsed, server_script_duration, server_script_times_valid);
        }
        return;
    }

    Frames *blocks = space_malloc(&script->space, sizeof(*blocks) * new_count);
    if (!blocks) {
        tkbc_reset_script_scratch_creation(env);
        if (was_executing_edited_script) {
            live_restore_executing_script(env, loaded_script_id, had_frames, frames_index, script_finished,
                                          script_loading, server_script_id, server_frames_count, server_frames_index,
                                          server_script_elapsed, server_script_duration, server_script_times_valid);
        }
        return;
    }
    for (size_t i = 0; i < new_count; ++i) {
        blocks[i] = tkbc_deep_copy_frames(&script->space, &env->scratch_buf_script.elements[i]);
        blocks[i].frames_index = i;
    }

    script->elements = blocks;
    script->count = new_count;
    script->capacity = new_count;
    tkbc_script_invalidate_timeline_cache(script);
    script->original_elements = blocks;
    script->original_count = new_count;
    script->original_capacity = new_count;
    script->internal_redirect = true;

    // Owned kites that are not referenced by an action still need a start
    // position in every block so serialization and deletion can find them.
    for (size_t bi = 0; bi < new_count; ++bi) {
        Frames *block = &blocks[bi];
        for (size_t ki = 0; ki < script->owned_kite_ids.count; ++ki) {
            Id kite_id = script->owned_kite_ids.elements[ki];
            bool contains = false;
            for (size_t pi = 0; pi < block->kite_frame_positions.count; ++pi) {
                if (block->kite_frame_positions.elements[pi].kite_id == kite_id) {
                    contains = true;
                    break;
                }
            }
            if (contains) {
                continue;
            }
            Kite_State *state = tkbc_get_kite_state_by_id(env, kite_id);
            if (!state) {
                continue;
            }
            Kite_Position position = {
                .kite_id = kite_id,
                .position = state->kite->center,
                .angle = state->kite->angle,
            };
            space_dap(&script->space, &block->kite_frame_positions, position);
        }
    }

    // The server may already know this id. An explicit send has to delete that
    // old version first and register this one as a new script.
    script->was_send = false;
    tkbc_reset_script_scratch_creation(env);

    if (was_executing_edited_script) {
        live_restore_executing_script(env, loaded_script_id, had_frames, frames_index, script_finished, script_loading,
                                      server_script_id, server_frames_count, server_frames_index, server_script_elapsed,
                                      server_script_duration, server_script_times_valid);
    }
}

/**
 * @brief Adds one new kite to the edited live script and rebuilds its frames so
 * the new kite is used by all kite actions. Its checkbox starts unchecked, so
 * it is not automatically part of the checkbox selection being edited.
 *
 * @param env The global state of the application.
 */
void tkbc_live_editor_add_kite(Env *env) {
    if (!env) {
        return;
    }
    Live_Editor *editor = &env->live_editor;
    Script *script = tkbc_find_script_by_id(env, editor->script_id);
    if (!script) {
        return;
    }

    // tkbc_kite_array_generate() records ownership on the scratch script, so
    // point it at the edited script while the kite is generated.
    UUID saved_scratch_id = env->scratch_buf_script.id;
    env->scratch_buf_script.id = script->id;
    Kite_Ids generated = tkbc_kite_array_generate(env, 1);
    env->scratch_buf_script.id = saved_scratch_id;

    for (size_t i = 0; i < generated.count; ++i) {
        Id kite_id = generated.elements[i];
        space_dap(&script->space, &script->owned_kite_ids, kite_id);
        for (size_t a = 0; a < editor->actions.count; ++a) {
            live_append_target(&editor->actions_space, &editor->actions.elements[a], kite_id);
        }
        // The new kite is only added to the script and its actions. Its checkbox
        // stays off until the user explicitly enables it for an action.
    }
    free(generated.elements);
    tkbc_reset_script_scratch_creation(env);
    editor->actions_changed = true;
    tkbc_live_editor_apply_actions(env);
}

/**
 * @brief Removes one kite from the script state without rebuilding the script.
 * Callers deleting several kites apply the result once afterwards.
 *
 * @return True when the kite was owned by the script and got removed.
 */
static bool live_remove_kite_from_script(Env *env, Script *script, Id kite_id) {
    Live_Editor *editor = &env->live_editor;

    ssize_t found = -1;
    for (size_t i = 0; i < script->owned_kite_ids.count; ++i) {
        if (script->owned_kite_ids.elements[i] == kite_id) {
            found = (ssize_t) i;
            break;
        }
    }
    if (found == -1) {
        return false;
    }
    // A kite that another script still owns must stay in the kite array.
    for (size_t i = 0; i < env->scripts.count; ++i) {
        Script *other = &env->scripts.elements[i];
        if (other == script) {
            continue;
        }
        if (tkbc_contains_id(other->owned_kite_ids, kite_id)) {
            return false;
        }
    }

    if ((size_t) found + 1 < script->owned_kite_ids.count) {
        memmove(&script->owned_kite_ids.elements[found], &script->owned_kite_ids.elements[found + 1],
                sizeof(*script->owned_kite_ids.elements) * (script->owned_kite_ids.count - (size_t) found - 1));
    }
    script->owned_kite_ids.count -= 1;
    for (size_t a = 0; a < editor->actions.count; ++a) {
        live_remove_target(&editor->actions.elements[a], kite_id);
    }
    live_remove_id(&editor->kite_selection, kite_id);
    // Kite rows are ordered by id, so removing one invalidates every row index.
    editor->kite_mark_anchor = -1;
    tkbc_remove_unordered_kite_from_list(&env->kite_array, kite_id);
    return true;
}

/**
 * @brief Removes a kite from the edited live script.
 *
 * @param env The global state of the application.
 * @param kite_id The id of the kite to remove.
 */
void tkbc_live_editor_remove_kite(Env *env, Id kite_id) {
    if (!env) {
        return;
    }
    Live_Editor *editor = &env->live_editor;
    Script *script = tkbc_find_script_by_id(env, editor->script_id);
    if (!script || !live_remove_kite_from_script(env, script, kite_id)) {
        return;
    }
    live_remove_id(&editor->marked_kites, kite_id);
    editor->actions_changed = true;
    tkbc_live_editor_apply_actions(env);
}

/**
 * @brief Removes every marked kite of the kite list at once. The script is
 * rebuilt only once for the whole batch instead of once per removed kite.
 *
 * @param env The global state of the application.
 * @return The number of kites that got deleted.
 */
size_t tkbc_live_editor_delete_marked_kites(Env *env) {
    if (!env) {
        return 0;
    }
    Live_Editor *editor = &env->live_editor;
    Script *script = tkbc_find_script_by_id(env, editor->script_id);
    if (!script || editor->marked_kites.count == 0) {
        return 0;
    }

    size_t deleted = 0;
    for (size_t i = 0; i < editor->marked_kites.count; ++i) {
        if (live_remove_kite_from_script(env, script, editor->marked_kites.elements[i])) {
            deleted += 1;
        }
    }
    tkbc_live_editor_clear_kite_marks(env);
    if (deleted > 0) {
        editor->actions_changed = true;
        tkbc_live_editor_apply_actions(env);
    }
    return deleted;
}

/**
 * @brief Turns the edited live script into a normal script that can be executed
 * from the script menu, and returns to that menu.
 *
 * @param env The global state of the application.
 */
void tkbc_live_editor_finalize(Env *env) {
    if (!env) {
        return;
    }
    // Capture was_send before the apply: rebuilding the actions resets it
    // to false, and a script the server already knows (sent mid-edit by
    // the periodic auto-send, or by the handshake overwrite send) must be
    // deleted there first, or the server skips the updated version —
    // including kites no action references — as already known.
    Script *before = tkbc_find_script_by_id(env, env->live_editor.script_id);
    bool was_send = before && before->was_send;
    tkbc_live_editor_apply_actions(env);
    Script *script = tkbc_find_script_by_id(env, env->live_editor.script_id);
    if (script) {
        script->is_live = false;
        // Queue for sending so connected clients/server receive the created script.
        // If it was sent before, delete the old copy remotely before re-sending.
        if (was_send) {
            tkbc_dap(&env->pending_script_deletes, script->id);
        }
        tkbc_dap(&env->pending_script_updates, script->id);
        script->was_send = false;
    }
    env->live_editor.active = false;
    env->live_editor.drag_action_index = -1;
    env->live_editor.action_drag_active = false;
    env->live_editor.drag_target_index = -1;
    env->live_editor.selection_anchor = -1;
    tkbc_live_editor_clear_kite_marks(env);
    env->live_editor.kite_scrollbar.interaction = false;
    env->live_editor.middle_scrollbar.interaction = false;
    env->live_editor.scrollbar.interaction = false;
    // Directly set the shared flag: tkbc_ui_open_menus() lives in tkbc-ui.c,
    // which the server binary does not link.
    env->menus_interaction = true;
}

/**
 * @brief This function adds a script to the global array located in the env.
 * It is needed to achieve stability for the raw frames and script pointers in
 * the env, they can be invalidated when the scripts array reallocates.
 *
 * A script whose id is already known is ignored instead of added again.
 *
 * @param env The global state of the application.
 * @param script The script to add.
 * @param evict_when_full When the scripts array reached the memory threshold
 * and this flag is true, the oldest script is evicted to keep the known scripts
 * bounded. Receiving scripts from the network have to pass false here, because
 * evicting them would make the client/server forget a script that it already
 * knows and the next time the script arrives it would be registered as new and
 * send/broadcast again.
 */
void tkbc_add_script(Env *env, Script script, bool evict_when_full) {
    // A script that is already known must not be added a second time.
    // Drop the scratch copy (reset like below) so the next build starts clean.
    if (tkbc_scripts_contains_id(env->scripts, script.id)) {
        tkbc_reset_script_scratch_creation(env);
        return;
    }

    UUID script_id = tkbc_uuid_nil();
    Index frames_index = 0;
    bool is_frames = false;
    bool is_script = false;

    if (env->frames) {
        is_frames = true;
        frames_index = env->frames->frames_index;
    }

    if (env->script) {
        is_script = true;
        script_id = env->script->id;
    }

    // This has to be twice as big as the default script amount to be able to remove the evict_when_full guard.
#define threshold_max_scripts_in_memory SIZE_MAX
    if (evict_when_full && env->scripts.count >= threshold_max_scripts_in_memory) {
        Script *first_script = &env->scripts.elements[0];
        // NOTE: this is actually slow because every other script just be moved
        // over in the array.
        tkbc_unload_script_from_memory(env, first_script->id);
    }

    {
        // NOTE: s_copy.space and s_copy.upscale_space must survive the deep
        // copy. tkbc_deep_copy_script allocates into the passed Spaces but
        // returns a Script with zeroed space fields, so track allocations in
        // separate Spaces and move them into the copy afterwards.
        Space s_space = {0};
        Space u_space = {0};
        Space_Report report = {0};
        if (space_report_allocations(&env->scratch_buf_script.space, &report)) {
            space_init_capacity(&s_space, report.allocated_count);
        }
        report = (Space_Report){0};
        if (space_report_allocations(&env->scratch_buf_script.upscale_space, &report)) {
            space_init_capacity(&u_space, report.allocated_count);
        }
        Script s_copy = tkbc_deep_copy_script(&s_space, &u_space, &script);
        s_copy.space = s_space;
        s_copy.upscale_space = u_space;

        {
            s_copy.name_input.shadow_text = "";
            s_copy.name_input.char_allowed = NULL;
            s_copy.name_input.max_char = 255;
            s_copy.name_input.selection_start = SIZE_MAX;
            s_copy.name_input.activate = tkbc_activate_script_text_input;
            s_copy.name_input.user_data = env;
            s_copy.name_input.is_active = false;
            s_copy.name_input.spacing = 2;
            s_copy.name_input.font = env->font;
            s_copy.name_input.text_color = TKBC_UI_BLACK;
            // The name buffer is already deep copied above into s_copy.space.
            if (!s_copy.name_input.text.elements) {
                tkbc_text_input_init(&s_copy.name_input, &s_copy.space, "");
            }
        }

        // Give every kite owned by this script a start position, including
        // generated kites that are never used in a frame action. Ownership is
        // recorded while the script is built; no other script's kites are
        // touched here.
        tkbc_ensure_script_kite_positions(env, &s_copy);

        // Eagerly bake the true timeline positions right away (this also runs
        // on the server for freshly received scripts): smooth scrubbing works
        // immediately without playing the script one time first.
        //
        // This is technically not needed any more because when the script is first called it is baked after upscaling
        // anyway. When positions should be required before upscaling in the future enable it back.
        // This could be the case when we, for what ever reason, want to save the positions to disk.
        //
        // tkbc_simulate_script_and_bake_positions(env, &env->scratch_buf_script.space, &s_copy);
        //
        // 03.10.2026 Marvin Frohwitter

        space_dap(&env->_scripts_space, &env->scripts, s_copy);
        tkbc_reset_script_scratch_creation(env);
    }

    if (is_script) {
        if (!tkbc_load_script_id(env, script_id, false)) {
            return;
        }
    }

    if (is_frames) {
        // The env->script pointer is now valid again, so we can use it.
        for (size_t i = 0; i < env->script->count; ++i) {
            if (env->script->elements[i].frames_index == frames_index) {
                env->frames = &env->script->elements[i];
                break;
            }
        }
        if (env->frames) {
            Script_Execution *execution = tkbc_find_script_execution(env, env->script->id);
            if (execution && !execution->mirror_only) {
                execution->frames_index = env->frames->frames_index;
            }
        }
    }
}

/**
 * @brief Handles the start-position reset key (default KEY_ENTER): sets every
 * respected kite back to its start position at angle 0.
 *
 * This is deliberately separate from tkbc_input_handler_script() so the main
 * loops can call it outside the menu/popup/text-input interaction gate. The
 * reset therefore works at any time, including when no script is loaded.
 *
 * @param env The global state of the application.
 */
void tkbc_input_handler_start_position(Env *env) {
    // Hard reset to startposition angel 0
    // KEY_ENTER
    if (tkbc_check_keymaps_full(env->keymaps, KMH_SET_KITES_TO_START_POSITION, KEY_MAP_CHECK_KEY_PRESSED)) {
        tkbc_kite_array_start_position(env, &env->kite_array, env->window_width, env->window_height, true);
    }
}

/**
 * @brief The function checks for the user input that is related to a script
 * execution. It can control the timeline and stop and start the execution.
 *
 * @param env The global state of the application.
 */
void tkbc_input_handler_script(Env *env) {
    // Offline (or standalone) mode: there is no server to inform about
    // script deletions or explicit re-sends, so drop both queues. The local
    // deletion already happened in the script menu.
    env->pending_script_deletes.count = 0;
    env->pending_script_updates.count = 0;
    tkbc_clear_pending_script_executions(env);
    // Start-position reset (default KEY_ENTER) works at any time: handle
    // it before the interaction gate below, even with no script loaded
    // or a menu, popup or text input open.
    tkbc_input_handler_start_position(env);

    // Combined transport button (offline/standalone): toggles every
    // executing script together (pauses all when any plays, else plays all).
    if (env->script_toggle_pending) {
        tkbc_toggle_all_script_executions(env);
        env->script_toggle_pending = false;
    }

    // Per-timeline transport buttons (offline/standalone).
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (env->script_executions.elements[i].pending_toggle) {
            env->script_executions.elements[i].pending_toggle = false;
            tkbc_toggle_script_execution_by_id(env, env->script_executions.elements[i].script_id);
        }
    }

    // KEY_SPACE: toggles every executing script together.
    if (tkbc_check_keymaps_full(env->keymaps, KMH_TOGGLE_SCRIPT_EXECUTION, KEY_MAP_CHECK_KEY_PRESSED)) {
        tkbc_toggle_all_script_executions(env);
    }

    // This guard just prevent it for one frame.
    // But it can't be blocked for longer because the user may actually want to
    // scrub that fast.
    // This is a bit of a bad design for trackpads but there
    // is no way around that.
    if (!env->script_loading) {
        // The step keys scrub the focused execution: make sure the legacy
        // views show it before stepping.
        if (env->script_executions.count > 0) {
            tkbc_sync_legacy_view_to_focused_execution(env);
        }
        // KEY_COMMA / KEY_PERIOD: step exactly one frame collection backwards
        // or forwards, independent of the timeline mouse scrubbing. Holding
        // either key keeps stepping via the key-repeat events.
        if (tkbc_check_keymaps_full(env->keymaps, KMH_SCRUB_FRAME_BACKWARD, KEY_MAP_CHECK_KEY_PRESSED_REPEAT)) {
            tkbc_execute_scrub_slide(env, true);
        }
        if (tkbc_check_keymaps_full(env->keymaps, KMH_SCRUB_FRAME_FORWARD, KEY_MAP_CHECK_KEY_PRESSED_REPEAT)) {
            tkbc_execute_scrub_slide(env, false);
        }
        tkbc_scrub_frames(env);
    }

    // TODO: Change condition to something like UI interaction.
    if (!env->keymaps_interaction && !env->menus_interaction && !env->colorizer && !env->colorizer_111) {
        env->script_loading = false;
    }
}

/**
 * @brief The function can be used to update all the kites positions and angle
 * that are registered in the currently loaded frame of the script before.
 *
 * @param env The global state of the application.
 */
void tkbc_set_kite_positions_from_kite_frames_positions(Env *env) {
    // TODO: Think about kites that are move in the previous frame but not in
    // the current one. The kites can end up in wired locations, because the
    // state is not exactly as if the script has executed from the beginning.
    if (!env->frames) {
        return;
    }
    for (size_t i = 0; i < env->frames->kite_frame_positions.count; ++i) {
        Id id = env->frames->kite_frame_positions.elements[i].kite_id;
        Kite *kite = tkbc_get_kite_by_id(env, id);
        if (!kite) {
            tkbc_fprintf(stderr, "WARNING", "Skipped restoring missing kite %zu.\n", id);
            continue;
        }

        Vector2 position = env->frames->kite_frame_positions.elements[i].position;
        float angle = env->frames->kite_frame_positions.elements[i].angle;

        tkbc_center_rotation(kite, &position, angle);

        // For the correct recomputation of the action where the slider is set to.
        kite->old_angle = kite->angle;
        kite->old_center = kite->center;
    }
}

/**
 * @brief This function moves to the prev/next frame of a script and
 * recalculates the script_frames_positions
 *
 * @param env The global state of the application.
 * @param drag_left True, if the script should be moved back, otherwise
 * false.
 */
void tkbc_execute_scrub_slide(Env *env, bool drag_left) {
    if (!env->script || !env->frames) {
        return;
    }
    size_t current = env->frames->frames_index;
    // The indexes are assumed in order and at the corresponding index.
    // This is needed to avoid a down cast of size_t to long or int that can
    // hold ever value of size_t.
    if (drag_left) {
        if (current > 0) {
            current -= 1;
        }
    } else {
        if (current + 1 < env->script->count) {
            current += 1;
        }
    }

    tkbc_scrub_to_index(env, current);
}

/**
 * @brief Jumps the timeline to an absolute block index (video-like scrub).
 *
 * Every scrub position is a slice start with correct remaining durations, so
 * resuming playback continues smoothly from there.
 *
 * @param env The global state of the application.
 * @param target_index The frames_index to jump to, clamped into range.
 */
void tkbc_scrub_to_index(Env *env, size_t target_index) {
    if (!env->script || !env->frames) {
        return;
    }
    if (env->script->count == 0) {
        return;
    }
    if (target_index >= env->script->count) {
        target_index = env->script->count - 1;
    }
    env->script_finished = true;
    env->frames = &env->script->elements[target_index];

    tkbc_restore_script_frame_states(env);
    tkbc_set_kite_positions_from_kite_frames_positions(env);

    // The scrubbed position (and the pause it implies) belongs to this
    // script's execution entry when it has one.
    tkbc_capture_legacy_view_to_execution(env);
}

/**
 * @brief Toggles script playback between paused and playing.
 *
 * The toggle is clamped to the loaded script: resuming at the final slice
 * just plays out that slice and pauses again at the end, resuming at the
 * first slice just plays forward. It never wraps around and never leaves
 * script mode; only an explicit NO SCRIPT terminates execution.
 *
 * @param env The global state of the application.
 */
void tkbc_toggle_script_execution(Env *env) {
    // Allow toggle even when frames pointer isn't set locally (network UI state),
    // but ignore when there is no script context at all.
    if (!env->frames && !env->script && tkbc_uuid_is_nil(env->server_script_id) && env->script_executions.count == 0) {
        return;
    }
    env->script_finished = !env->script_finished;

    // Keep the matching execution entry in sync with the legacy flip.
    UUID script_id = env->script ? env->script->id : env->server_script_id;
    Script_Execution *execution = tkbc_find_script_execution(env, script_id);
    if (execution) {
        execution->finished = env->script_finished;
    } else if (env->script_executions.count > 0) {
        Script_Execution *focused = tkbc_focused_script_execution(env);
        if (focused) {
            focused->finished = env->script_finished;
        }
    }
}

/**
 * @brief Restores all frame durations and finished flags across the entire
 * script so that a replay from the beginning uses the original timing.
 *
 * @param env The global state of the application.
 */
void tkbc_restore_script_frame_states(Env *env) {
    if (!env->script) {
        return;
    }

    for (size_t i = 0; i < env->script->count; ++i) {
        tkbc_reset_frames_state_recursive(&env->script->elements[i]);
    }

    env->global_quit.is_script_quit = false;
    env->global_quit.script_quit_duration = 0;
}

/**
 * @brief The function computes the frame state of the timeline and syncs up
 * the currently loaded frame. It computes mouse control of the timeline.
 *
 * @param env The global state of the application.
 */
void tkbc_scrub_frames(Env *env) {
    // A timeline drag belongs to exactly one execution: focus it (which
    // captures the previous execution and applies this one's legacy views)
    // and scrub it through its own bar rectangle.
    UUID active_script_id = tkbc_uuid_nil();
    for (size_t i = 0; i < env->script_executions.count; ++i) {
        if (env->script_executions.elements[i].bar_interaction) {
            active_script_id = env->script_executions.elements[i].script_id;
            break;
        }
    }
    if (!tkbc_uuid_is_nil(active_script_id)) {
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            return;
        }
        tkbc_focus_script_execution(env, active_script_id);
        Script_Execution *active = tkbc_find_script_execution(env, active_script_id);
        if (!active || !env->script || !env->frames) {
            return;
        }
        int mouse_x = GetMouseX();
        // Map over the seekable part of the bar only (bar minus the
        // recording-controls area on the right), so the teal indicator
        // sits exactly at the mouse position / vertical scrub line.
        Rectangle seek_bar = active->bar_seek.width > 0 ? active->bar_seek : active->bar_base;
        if (env->script->count > 0 && seek_bar.width > 0) {
            float t = ((float) mouse_x - seek_bar.x) / seek_bar.width;
            t = tkbc_clamp(t, 0, 1);
            size_t target = (size_t) (t * (float) env->script->count);
            if (target >= env->script->count) {
                target = env->script->count - 1;
            }
            if (target != env->frames->frames_index) {
                tkbc_scrub_to_index(env, target);
            }
        } else {
            float slider = active->bar_front.x + active->bar_front.width;
            float c = mouse_x - slider;
            tkbc_execute_scrub_slide(env, c <= 0);
        }
        return;
    }

    if (env->script == NULL) {
        return;
    }

    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && env->timeline_interaction) {
        int mouse_x = GetMouseX();
        // Video-like absolute scrub: map the mouse X onto the upscaled
        // per-tick timeline instead of stepping a single block per event.
        // With hundreds of slices the old stepwise slide would take seconds
        // to traverse the script.
        if (env->script->count > 0 && env->timeline_base.width > 0) {
            float t = ((float) mouse_x - env->timeline_base.x) / env->timeline_base.width;
            t = tkbc_clamp(t, 0, 1);
            size_t target = (size_t) (t * (float) env->script->count);
            if (target >= env->script->count) {
                target = env->script->count - 1;
            }
            if (target != env->frames->frames_index) {
                tkbc_scrub_to_index(env, target);
            }
        } else {
            float slider = env->timeline_front.x + env->timeline_front.width;
            float c = mouse_x - slider;
            bool drag_left = c <= 0;

            tkbc_execute_scrub_slide(env, drag_left);
        }
    }
}

// ========================== SCRIPT HANDLER INTERNAL ========================

/**
 * @brief The function handles the computation of the new position of the kite
 * corresponding to the called move action.
 *
 * @param kite The kite where the new position is calculated for.
 * @param position The new position of the kite.
 * @param duration The time it should take to interpolate the kite to the new
 * position.
 * @return The amount that the center position has moved to the final
 * position.
 */
Vector2 tkbc_script_move_with_dt(Kite *kite, Vector2 position, float duration, float dt) {
    if (duration <= 0) {
        Vector2 result = Vector2Subtract(position, kite->center);
        tkbc_kite_update_position(kite, &position);
        return result;
    }

    if (Vector2Equals(kite->center, position)) {
        // NOTE:This might be just (0,0), because the  precision is not needed?
        Vector2 result = Vector2Subtract(position, kite->center);
        tkbc_kite_update_position(kite, &position);
        return result;
    }

    Vector2 d = Vector2Subtract(position, kite->old_center);
    Vector2 dnorm = Vector2Normalize(d);
    Vector2 dnormscale = Vector2Scale(dnorm, (Vector2Length(d) / duration * dt));

    if (Vector2Length(dnormscale) >= Vector2Length(Vector2Subtract(position, kite->center))) {
        tkbc_kite_update_position(kite, &position);
        return Vector2Subtract(position, kite->center);
    } else {
        Vector2 it = Vector2Add(kite->center, dnormscale);
        tkbc_kite_update_position(kite, &it);
        return dnormscale;
    }
}

/**
 * @brief The function handles the computation of the new rotation of the kite
 * corresponding to the called rotation action.
 *
 * @param env The global state of the application.
 * @param kite The kite that should be handled.
 * @param angle The new angle the kite should be rotated to or by depended on
 * the adding parameter.
 * @param duration The time it should take to interpolate the kite to the new
 * angle.
 * @param adding The parameter changes if the angle value is going to be added
 * to the kite or if the kite angle should change to the given angle.
 * @return The delta amount the kite angle changes.
 */
float tkbc_script_rotate_with_dt(Kite *kite, float angle, float duration, bool adding, float dt) {

    // NOTE: For the instant rotation the computation can be simpler by just
    // calling the direction angles, but for future line wrap calculation the
    // actual rotation direction is called instead.
    if (duration <= 0) {
        if (adding) {
            tkbc_kite_update_angle(kite, kite->old_angle + angle);
        } else {
            tkbc_kite_update_angle(kite, angle);
        }
        return fabsf(angle);
    }

    // The non-adding version must travel from the old angle to the target
    // in the target's sign direction (the same travel the upscale bake
    // computes): stepping by |target| only works when the old angle is
    // ~0 and spins wildly for large absolute targets (e.g. recorded
    // angles of hundreds of degrees). Adding rotations travel by their
    // delta unchanged.
    float travel = adding ? angle : upscale_absolute_travel(kite->old_angle, angle);
    float d = fabsf(travel);
    float ds = d / duration * dt;

    if (ds >= fabsf(kite->old_angle) + d) {
        if (adding) {
            tkbc_kite_update_angle(kite, kite->old_angle + angle);
        } else {
            tkbc_kite_update_angle(kite, angle);
        }
        return fabsf(ds);
    }
    // NOTE: For the non adding version the finish detection will stop the
    // calculation at the correct point so the angle computation is not needed
    // her.
    if (signbit(travel) != 0) {
        tkbc_kite_update_angle(kite, kite->angle - ds);
    } else {
        tkbc_kite_update_angle(kite, kite->angle + ds);
    }
    return fabsf(ds);
}

/**
 * @brief The function handles the computation of the new tip rotation of the
 * kite corresponding to the called tip rotation action.
 *
 * @param env The global state of the application.
 * @param kite The kite that should be handled.
 * @param tip The tip of the leading kites edge.
 * @param angle The new angle the kite should be rotated to or by depended on
 * the adding parameter.
 * @param duration The time it should take to interpolate the kite to the new
 * angle.
 * @param adding The parameter changes if the angle value is going to be added
 * to the kite or if the kite angle should change to the given angle.
 * @return The delta amount the kite angle changes.
 */
float tkbc_script_rotate_tip_with_dt(Kite *kite, TIP tip, float angle, float duration, bool adding, float dt) {

    // NOTE: For the instant rotation the computation can be simpler by just
    // calling the direction angles, but for future line wrap calculation the
    // actual rotation direction is called instead.
    if (duration <= 0) {
        if (adding) {
            tkbc_tip_rotation(kite, NULL, kite->old_angle + angle, tip);
        } else {
            tkbc_tip_rotation(kite, NULL, angle, tip);
        }
        return fabsf(angle);
    }

    float d = fabsf(angle);
    float ds = d / duration * dt;

    if (ds >= fabsf(kite->old_angle) + d) {
        // Provided the old position, because the kite center moves as a circle
        // around the old fixed position.
        if (adding) {
            tkbc_tip_rotation(kite, &kite->old_center, kite->old_angle + angle, tip);
        } else {
            tkbc_tip_rotation(kite, &kite->old_center, angle, tip);
        }
        return fabsf(ds);
    }
    // NOTE: For the non adding version the finish detection will stop the
    // calculation at the correct point so the angle computation is not needed
    // her.
    if (signbit(angle) != 0) {
        tkbc_tip_rotation(kite, NULL, kite->angle - ds, tip);
    } else {
        tkbc_tip_rotation(kite, NULL, kite->angle + ds, tip);
    }
    return fabsf(ds);
}

/**
 * @brief The function resolves a zero angle to a concrete rotation value. This
 * is needed to determine the actual rotation direction when a frame with a
 * duration and an angle of zero is used for a kite rotation.
 *
 * @param kite The kite that is going to be rotated.
 * @param kind The kind of the rotation action.
 * @param action The action that contains the rotation to resolve.
 * @param duration The duration of the rotation frame.
 * @return The resolved rotation angle that should be used for the kite.
 */
float tkbc_check_angle_zero(Kite *kite, Action_Kind kind, Action action, float duration) {
    switch (kind) {
    case ACTION_KITE_ROTATION:
    case ACTION_KITE_ROTATION_ADD:
        if (action.as_rotation.angle != 0 || duration <= 0) {
            return action.as_rotation.angle;
        }

        if (signbit(action.as_rotation.angle) == 0) {
            /* Positive 0 */
            if (kite->old_angle < 0) {
                /* Negative angle 0 = -90 +90 */
                return fabsf(fmodf(kite->old_angle, 360));
            } else {
                /* Positive angle 0 = 90 +270 ->  270 = + 360 - (90) */
                /* The case where the old angle is already 0 is handled by the outer
                 * mod. */
                return fmodf(360 - fmodf(kite->old_angle, 360), 360);
            }
        } else {
            /* Negative 0 */
            if (kite->old_angle < 0) {
                /* Negative angle 0 = -90 -270 -> -270 = -360 + 90 = -(360 - (90))
                 */
                /* The case where the old angle is already 0 is handled by the outer
                 * mod. */
                return -fmodf(360 - fmodf(kite->old_angle, 360), 360);

            } else {
                /* Positive angle 0 = 90 -90 */
                return -fabsf(fmodf(kite->old_angle, 360));
            }
        }

    case ACTION_KITE_TIP_ROTATION:
    case ACTION_KITE_TIP_ROTATION_ADD:
        if (action.as_tip_rotation.angle != 0 || duration <= 0) {
            return action.as_tip_rotation.angle;
        }

        if (signbit(action.as_tip_rotation.angle) == 0) {
            if (kite->old_angle < 0) {
                return fabsf(fmodf(kite->old_angle, 360));
            } else {
                return fmodf(360 - fmodf(kite->old_angle, 360), 360);
            }
        } else {
            if (kite->old_angle < 0) {
                return -fmodf(360 - fmodf(kite->old_angle, 360), 360);
            } else {
                return -fabsf(fmodf(kite->old_angle, 360));
            }
        }
    default: assert(0 && "UNREACHABLE tkbc_check_angle_zero()");
    }

    return 0;
}
