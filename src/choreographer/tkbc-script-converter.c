#include "tkbc-script-converter.h"
#include "../../external/orbit/orbit.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include "tkbc-script-api.h"
#include "tkbc-script-handler.h"
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

/**
 * @brief The function prints the serialized form of the kite ids.
 *
 * Ids are serialized as file-local zero based indices into the global
 * distinct id list, so exported scripts stay portable even if the in memory
 * kite ids are higher than a fresh session knows (e.g. after networking or
 * previous script loads). The parser resolves them back to env kites.
 *
 * @param tspace The temporary space used for the output buffer allocations.
 * @param buffer The buffer where to print the kites.
 * @param ids The kite ids of a single frame that should be serialized.
 * @param all_ids Maps every distinct kite id of the whole script to its
 * file-local index (assigned in first appearance order).
 */
void tkbc_print_kites(Space *tspace, Content *buffer, Kite_Ids ids, Orbit_HT(Id, Id) * all_ids) {
    space_dapf(tspace, buffer, "(");
    for (size_t i = 0; i < ids.count; ++i) {
        if (i > 0) {
            space_dapf(tspace, buffer, " ");
        }
        Id *index = orbit_get(all_ids, ids.elements[i]);
        // Every id of a frame is collected before serialization, so a lookup
        // must succeed. Falling back to 0 keeps the output well formed.
        space_dapf(tspace, buffer, "%zu", index ? *index : 0);
    }
    space_dapf(tspace, buffer, ")");
}

typedef Orbit_HT(Id, Id) Export_Ids;

static inline void *alloc_space_callback(void *alloc_data, size_t size) {
    return space_malloc(alloc_data, size);
}

static void tkbc_print_kite_frame(Space *tspace, Content *buffer, const Frame *f, Export_Ids *ids);

static void tkbc_collect_export_ids(const Frames *node, Export_Ids *ids) {
    if (!node) {
        return;
    }
    for (size_t i = 0; i < node->count; ++i) {
        const Frame_Element *element = &node->elements[i];
        if (element->kind == FRAME_NODE_FRAMES) {
            tkbc_collect_export_ids(element->as.frames, ids);
            continue;
        }
        const Frame *f = &element->as.frame;
        for (size_t ki = 0; ki < f->kite_id_array.count; ++ki) {
            Id id = f->kite_id_array.elements[ki];
            if (NULL == orbit_get(ids, id)) {
                orbit_put(ids, id, ids->count);
            }
        }
    }
}

static void tkbc_print_export_element(Space *tspace, Content *out, const Frame_Element *element,
                                      void *ids);

static void tkbc_print_export_node_contents(Space *tspace, Content *out, const Frames *node, Export_Ids *ids) {
    for (size_t i = 0; i < node->count; ++i) {
        tkbc_print_export_element(tspace, out, &node->elements[i], ids);
    }
}

// Prints one element of a sequential chain: a parallel segment becomes a
// {...} group (or a bare line for a single leaf segment, which the parser
// wraps back into its own segment).
static void tkbc_print_export_segment(Space *tspace, Content *out, const Frame_Element *element,
                                      void *ids) {
    if (element->kind == FRAME_NODE_FRAMES && element->as.frames &&
        element->as.frames->mode == FRAMES_PARALLEL) {
        const Frames *segment = element->as.frames;
        if (segment->count == 1 && segment->elements[0].kind == FRAME_NODE_FRAME) {
            tkbc_print_kite_frame(tspace, out, &segment->elements[0].as.frame, ids);
            return;
        }
        space_dapf(tspace, out, "{\n");
        tkbc_print_export_node_contents(tspace, out, segment, ids);
        space_dapf(tspace, out, "}\n");
        return;
    }
    tkbc_print_export_element(tspace, out, element, ids);
}

static void tkbc_print_export_element(Space *tspace, Content *out, const Frame_Element *element,
                                      void *ids) {
    if (element->kind == FRAME_NODE_FRAME) {
        tkbc_print_kite_frame(tspace, out, &element->as.frame, ids);
        return;
    }
    const Frames *node = element->as.frames;
    if (!node) {
        return;
    }
    if (node->mode == FRAMES_SEQUENTIAL) {
        space_dapf(tspace, out, "[\n");
        for (size_t i = 0; i < node->count; ++i) {
            tkbc_print_export_segment(tspace, out, &node->elements[i], ids);
        }
        space_dapf(tspace, out, "]\n");
        return;
    }
    space_dapf(tspace, out, "{\n");
    tkbc_print_export_node_contents(tspace, out, node, ids);
    space_dapf(tspace, out, "}\n");
}

static void tkbc_print_kite_frame(Space *tspace, Content *buffer, const Frame *f, Export_Ids *ids) {
    switch (f->kind) {
    case ACTION_KITE_QUIT: {
        space_dapf(tspace, buffer, "QUIT");
    } break;

    case ACTION_KITE_WAIT: {
        space_dapf(tspace, buffer, "WAIT");
    } break;

    case ACTION_KITE_MOVE: {
        Move_Action action = f->action.as_move;
        space_dapf(tspace, buffer, "MOVE ");
        tkbc_print_kites(tspace, buffer, f->kite_id_array, (void *) ids);
        space_dapf(tspace, buffer, " %G %G", action.position.x, action.position.y);

    } break;

    case ACTION_KITE_MOVE_ADD: {
        Move_Add_Action action = f->action.as_move_add;
        space_dapf(tspace, buffer, "MOVE_ADD ");
        tkbc_print_kites(tspace, buffer, f->kite_id_array, (void *) ids);
        space_dapf(tspace, buffer, " %G %G", action.position.x, action.position.y);

    } break;

    case ACTION_KITE_ROTATION: {
        Rotation_Action action = f->action.as_rotation;
        space_dapf(tspace, buffer, "ROTATION ");
        tkbc_print_kites(tspace, buffer, f->kite_id_array, (void *) ids);
        space_dapf(tspace, buffer, " %G", action.angle);

    } break;

    case ACTION_KITE_ROTATION_ADD: {
        Rotation_Add_Action action = f->action.as_rotation_add;
        space_dapf(tspace, buffer, "ROTATION_ADD ");
        tkbc_print_kites(tspace, buffer, f->kite_id_array, (void *) ids);
        space_dapf(tspace, buffer, " %G", action.angle);

    } break;

    case ACTION_KITE_TIP_ROTATION: {
        Tip_Rotation_Action action = f->action.as_tip_rotation;
        space_dapf(tspace, buffer, "TIP_ROTATION ");
        tkbc_print_kites(tspace, buffer, f->kite_id_array, (void *) ids);
        space_dapf(tspace, buffer, " %G %s", action.angle, action.tip == LEFT_TIP ? "LEFT" : "RIGHT");

    } break;

    case ACTION_KITE_TIP_ROTATION_ADD: {
        Tip_Rotation_Add_Action action = f->action.as_tip_rotation_add;
        space_dapf(tspace, buffer, "TIP_ROTATION_ADD ");
        tkbc_print_kites(tspace, buffer, f->kite_id_array, (void *) ids);
        space_dapf(tspace, buffer, " %G %s", action.angle, action.tip == LEFT_TIP ? "LEFT" : "RIGHT");

    } break;

    default: assert(0 && "UNREACHABLE tkbc_export_script_to_dot_kite_file_from_mem");
    }

    space_dapf(tspace, buffer, " %G", f->duration);
    space_dapf(tspace, buffer, "\n");
}

/**
 * @brief The function serializes the provided script in memory form to a .kite
 * file.
 *
 * @param tspace The temporary space used for the serialization allocations.
 * @param script A memory representation of a script.
 * @param filepath The file path where the script should be saved to.
 * @return 0 If the saving and serialization of the file has succeeded. 1 if
 * writing of the header failed and -1 if the writing of the main program has
 * failed.
 */
int tkbc_export_script_to_dot_kite_file_from_mem(Space *tspace, Script *script, const char *filepath) {
    int ok = 0;
    Export_Ids ids = {
        .init_size = 16,
        .allocator.alloc = alloc_space_callback,
        .allocator.free = NULL,
        .allocator.alloc_data = tspace,
    };
    Content out = {0};

    tkbc_redirect_script_elements(script);

    // Download writes the original non-upscaled script: the live timeline
    // may hold hundreds of per-tick slices, but the file keeps the authored
    // blocks they were baked from.

    // Collect all distinct kite ids first so every frame can be serialized
    // as file-local indices into this list.
    for (size_t frames = 0; frames < script->original_count; ++frames) {
        tkbc_collect_export_ids(&script->original_elements[frames], &ids);
    }

    space_dapf(tspace, &out, "BEGIN\n");
    for (size_t frames = 0; frames < script->original_count; ++frames) {
        Frames *block = &script->original_elements[frames];

        if (block->mode == FRAMES_SEQUENTIAL) {
            space_dapf(tspace, &out, "[\n");
            for (size_t i = 0; i < block->count; ++i) {
                tkbc_print_export_segment(tspace, &out, &block->elements[i], &ids);
            }
            space_dapf(tspace, &out, "]\n");
            continue;
        }

        if (block->count > 1) {
            space_dapf(tspace, &out, "{\n");
        }

        tkbc_print_export_node_contents(tspace, &out, block, &ids);

        if (block->count > 1) {
            space_dapf(tspace, &out, "}\n");
        }
    }
    space_dapf(tspace, &out, "END\n");

    char buf[32];
    snprintf(buf, sizeof(buf), "KITES %zu\n", ids.count);
    int err = tkbc_write_file(filepath, buf, strlen(buf));
    if (err) {
        check_return(-err);
    }
    err = tkbc_append_file(filepath, out.elements, out.count);
    check_return(err);

check:

    tkbc_remove_redirect_script_elements(script);
    return ok;
}

/**
 * @brief The function serializes all the scripts from memory to a .kite file
 * with the corresponding script name, that is specified at the script
 * declaration time or it will get a custom generated name with an id, if no
 * name was specified.
 *
 * @param env The global state of the application.
 * @param path The path where the scripts should be exported to.
 * @return 0 If the saving and serialization of all the files has succeeded. 1
 * if the header of the first failing script could not be written, and -1 if
 * the main program of the first failing script could not be written.
 * The first initial KITES count in the script is considered to be the header.
 */
int tkbc_export_all_scripts_to_dot_kite_file_from_mem(Env *env, const char *path) {
    tkbc_make_dir_recursive_if_not_existis(path);

    int err = 0;
    for (size_t i = 0; i < env->scripts.count; ++i) {
        assert(tkbc_script_name(&env->scripts.elements[i])[0] != '\0');
        space_reset_tspace();
        const char *buf = space_tprintf("%s%s.kite", path, tkbc_script_name(&env->scripts.elements[i]));
        err = tkbc_export_script_to_dot_kite_file_from_mem(space_get_tspace(), &env->scripts.elements[i], buf);

        if (err) {
            break;
        }
    }
    space_reset_tspace();

    return err;
}

/* ------------------------------------------------------------------------- */
/* .c export: the same in-memory tree as the .kite export above, written    */
/* with the script C API (skystep_script { ... SET(KITE_*) ... }) instead   */
/* of the .kite syntax. A parallel node becomes a SET(...) collection, a    */
/* sequential node a SEQUENCE(...) chain of SET statements (flattened like  */
/* the team/bezier builders flatten theirs), and a top level sequential     */
/* block a run of consecutive SET statements. Leaf values are printed in    */
/* the same %G form the .kite export uses.                                  */
/* ------------------------------------------------------------------------- */

static void tkbc_print_c_indent(Space *tspace, Content *buffer, int depth) {
    for (int i = 0; i < depth; ++i) {
        space_dapf(tspace, buffer, "    ");
    }
}

static void tkbc_print_c_float(Space *tspace, Content *buffer, float value) {
    if (isnan(value)) {
        // %G would print the bare identifiers inf/nan, which are not valid
        // C literals; INFINITY/NAN from math.h are.
        space_dapf(tspace, buffer, "NAN");
    } else if (isinf(value)) {
        space_dapf(tspace, buffer, value < 0 ? "-INFINITY" : "INFINITY");
    } else {
        space_dapf(tspace, buffer, "%G", value);
    }
}

/**
 * @brief Prints a script name as an escaped C string literal body (without
 * the surrounding quotes), so names containing quotes, backslashes or
 * control characters stay a single script_begin("...") argument. UTF-8
 * bytes pass through unchanged.
 */
static void tkbc_print_c_escaped_name(Space *tspace, Content *buffer, const char *name) {
    for (const unsigned char *p = (const unsigned char *) name; *p != '\0'; ++p) {
        switch (*p) {
        case '"': space_dapf(tspace, buffer, "\\\""); break;
        case '\\': space_dapf(tspace, buffer, "\\\\"); break;
        case '\n': space_dapf(tspace, buffer, "\\n"); break;
        case '\r': space_dapf(tspace, buffer, "\\r"); break;
        case '\t': space_dapf(tspace, buffer, "\\t"); break;
        default:
            if (*p < 0x20 || *p == 0x7f) {
                space_dapf(tspace, buffer, "\\%03o", *p);
            } else {
                space_dapf(tspace, buffer, "%c", *p);
            }
            break;
        }
    }
}

/**
 * @brief Prints the kite ids argument of a C leaf call: ki when the frame
 * targets every generated kite, otherwise ID(...) over the same
 * file-local indices the .kite export collects.
 */
static void tkbc_print_c_kites(Space *tspace, Content *buffer, Kite_Ids ids, Export_Ids *all_ids, size_t total) {
    if (total > 0 && ids.count == total) {
        space_dapf(tspace, buffer, "ki");
        return;
    }
    space_dapf(tspace, buffer, "ID(");
    for (size_t i = 0; i < ids.count; ++i) {
        if (i > 0) {
            space_dapf(tspace, buffer, ", ");
        }
        Id *index = orbit_get(all_ids, ids.elements[i]);
        space_dapf(tspace, buffer, "%zu", index ? *index : 0);
    }
    space_dapf(tspace, buffer, ")");
}

static void tkbc_print_c_leaf(Space *tspace, Content *buffer, const Frame *f, Export_Ids *ids, size_t total) {
    switch (f->kind) {
    case ACTION_KITE_QUIT: {
        space_dapf(tspace, buffer, "KITE_QUIT(");
        tkbc_print_c_float(tspace, buffer, f->duration);
        space_dapf(tspace, buffer, ")");
    } break;

    case ACTION_KITE_WAIT: {
        space_dapf(tspace, buffer, "KITE_WAIT(");
        tkbc_print_c_float(tspace, buffer, f->duration);
        space_dapf(tspace, buffer, ")");
    } break;

    case ACTION_KITE_MOVE: {
        space_dapf(tspace, buffer, "KITE_MOVE(");
        tkbc_print_c_kites(tspace, buffer, f->kite_id_array, ids, total);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->action.as_move.position.x);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->action.as_move.position.y);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->duration);
        space_dapf(tspace, buffer, ")");
    } break;

    case ACTION_KITE_MOVE_ADD: {
        space_dapf(tspace, buffer, "KITE_MOVE_ADD(");
        tkbc_print_c_kites(tspace, buffer, f->kite_id_array, ids, total);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->action.as_move_add.position.x);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->action.as_move_add.position.y);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->duration);
        space_dapf(tspace, buffer, ")");
    } break;

    case ACTION_KITE_ROTATION: {
        space_dapf(tspace, buffer, "KITE_ROTATION(");
        tkbc_print_c_kites(tspace, buffer, f->kite_id_array, ids, total);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->action.as_rotation.angle);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->duration);
        space_dapf(tspace, buffer, ")");
    } break;

    case ACTION_KITE_ROTATION_ADD: {
        space_dapf(tspace, buffer, "KITE_ROTATION_ADD(");
        tkbc_print_c_kites(tspace, buffer, f->kite_id_array, ids, total);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->action.as_rotation_add.angle);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->duration);
        space_dapf(tspace, buffer, ")");
    } break;

    case ACTION_KITE_TIP_ROTATION: {
        space_dapf(tspace, buffer, "KITE_TIP_ROTATION(");
        tkbc_print_c_kites(tspace, buffer, f->kite_id_array, ids, total);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->action.as_tip_rotation.angle);
        space_dapf(tspace, buffer, f->action.as_tip_rotation.tip == LEFT_TIP ? ", LEFT_TIP, " : ", RIGHT_TIP, ");
        tkbc_print_c_float(tspace, buffer, f->duration);
        space_dapf(tspace, buffer, ")");
    } break;

    case ACTION_KITE_TIP_ROTATION_ADD: {
        space_dapf(tspace, buffer, "KITE_TIP_ROTATION_ADD(");
        tkbc_print_c_kites(tspace, buffer, f->kite_id_array, ids, total);
        space_dapf(tspace, buffer, ", ");
        tkbc_print_c_float(tspace, buffer, f->action.as_tip_rotation_add.angle);
        space_dapf(tspace, buffer, f->action.as_tip_rotation_add.tip == LEFT_TIP ? ", LEFT_TIP, " : ", RIGHT_TIP, ");
        tkbc_print_c_float(tspace, buffer, f->duration);
        space_dapf(tspace, buffer, ")");
    } break;

    default: assert(0 && "UNREACHABLE tkbc_export_script_to_dot_c_file_from_mem");
    }
}

static void tkbc_print_c_element_expr(Space *tspace, Content *out, const Frame_Element *element, Export_Ids *ids,
                                      size_t total, int depth);
static void tkbc_print_c_segment(Space *tspace, Content *out, const Frame_Element *element, Export_Ids *ids,
                                 size_t total, int depth, bool *first);

// Prints one segment of a sequential chain (indented at depth, comma
// separated from its siblings): a leaf becomes SET(leaf), a parallel node
// its SET(...) collection, and a sequential node is spliced in flattened
// (a SEQUENCE captured inside another SEQUENCE would lose its segments,
// sequence composition is associative).
static void tkbc_print_c_segment(Space *tspace, Content *out, const Frame_Element *element, Export_Ids *ids,
                                 size_t total, int depth, bool *first) {
    if (element->kind == FRAME_NODE_FRAMES && element->as.frames && element->as.frames->mode == FRAMES_SEQUENTIAL) {
        const Frames *chain = element->as.frames;
        for (size_t i = 0; i < chain->count; ++i) {
            tkbc_print_c_segment(tspace, out, &chain->elements[i], ids, total, depth, first);
        }
        return;
    }
    if (!*first) {
        space_dapf(tspace, out, ",\n");
    }
    *first = false;
    tkbc_print_c_indent(tspace, out, depth);
    if (element->kind == FRAME_NODE_FRAME) {
        space_dapf(tspace, out, "SET(");
        tkbc_print_c_leaf(tspace, out, &element->as.frame, ids, total);
        space_dapf(tspace, out, ")");
        return;
    }
    tkbc_print_c_element_expr(tspace, out, element, ids, total, depth);
}

// Prints one tree element as a C expression: a leaf KITE_* call, a
// parallel node as SET(...) and a sequential node as SEQUENCE(...) of its
// segment SET statements.
static void tkbc_print_c_element_expr(Space *tspace, Content *out, const Frame_Element *element, Export_Ids *ids,
                                      size_t total, int depth) {
    if (element->kind == FRAME_NODE_FRAME) {
        tkbc_print_c_leaf(tspace, out, &element->as.frame, ids, total);
        return;
    }
    const Frames *node = element->as.frames;
    if (!node || node->count == 0) {
        // SET() with no arguments is not valid C; a zero wait is a no-cost
        // stand-in for an empty collection.
        space_dapf(tspace, out, "SET(KITE_WAIT(0))");
        return;
    }
    if (node->mode == FRAMES_SEQUENTIAL) {
        space_dapf(tspace, out, "SEQUENCE(\n");
        bool first = true;
        for (size_t i = 0; i < node->count; ++i) {
            tkbc_print_c_segment(tspace, out, &node->elements[i], ids, total, depth + 1, &first);
        }
        if (first) {
            tkbc_print_c_indent(tspace, out, depth + 1);
            space_dapf(tspace, out, "SET(KITE_WAIT(0))");
        }
        space_dapf(tspace, out, "\n");
        tkbc_print_c_indent(tspace, out, depth);
        space_dapf(tspace, out, ")");
        return;
    }
    space_dapf(tspace, out, "SET(\n");
    for (size_t i = 0; i < node->count; ++i) {
        tkbc_print_c_indent(tspace, out, depth + 1);
        tkbc_print_c_element_expr(tspace, out, &node->elements[i], ids, total, depth + 1);
        if (i + 1 < node->count) {
            space_dapf(tspace, out, ",");
        }
        space_dapf(tspace, out, "\n");
    }
    tkbc_print_c_indent(tspace, out, depth);
    space_dapf(tspace, out, ")");
}

// Prints one segment of a top level sequential block as its own SET
// statement; sequential segments are spliced in flattened, exactly like
// the segments of a SEQUENCE.
static void tkbc_print_c_top_segment(Space *tspace, Content *out, const Frame_Element *element, Export_Ids *ids,
                                     size_t total) {
    if (element->kind == FRAME_NODE_FRAMES && element->as.frames && element->as.frames->mode == FRAMES_SEQUENTIAL) {
        const Frames *chain = element->as.frames;
        for (size_t i = 0; i < chain->count; ++i) {
            tkbc_print_c_top_segment(tspace, out, &chain->elements[i], ids, total);
        }
        return;
    }
    tkbc_print_c_indent(tspace, out, 1);
    if (element->kind == FRAME_NODE_FRAME) {
        space_dapf(tspace, out, "SET(");
        tkbc_print_c_leaf(tspace, out, &element->as.frame, ids, total);
        space_dapf(tspace, out, ")");
    } else {
        tkbc_print_c_element_expr(tspace, out, element, ids, total, 1);
    }
    space_dapf(tspace, out, ";\n");
}

/**
 * @brief The function serializes the provided script in memory form to a
 * .c file in the skystep_script format of the script C API (see
 * tkbc_scripts/example_script.c), using exactly the original blocks the
 * .kite export writes.
 *
 * @param tspace The temporary space used for the serialization allocations.
 * @param script A memory representation of a script.
 * @param filepath The file path where the script should be saved to.
 * @return 0 If the saving and serialization of the file has succeeded and
 * -1 if writing the file has failed.
 */
int tkbc_export_script_to_dot_c_file_from_mem(Space *tspace, Script *script, const char *filepath) {
    int ok = 0;
    Export_Ids ids = {
        .init_size = 16,
        .allocator.alloc = alloc_space_callback,
        .allocator.free = NULL,
        .allocator.alloc_data = tspace,
    };
    Content out = {0};

    tkbc_redirect_script_elements(script);

    // Same original blocks and file-local kite indices as the .kite
    // export: download writes the authored blocks, not the per-tick
    // slices of the live timeline.
    for (size_t frames = 0; frames < script->original_count; ++frames) {
        tkbc_collect_export_ids(&script->original_elements[frames], &ids);
    }

    space_dapf(tspace, &out, "skystep_script {\n");
    space_dapf(tspace, &out, "    Kite kite = *env->vanilla_kite;\n");
    space_dapf(tspace, &out, "    (void) kite;\n");
    space_dapf(tspace, &out, "\n");
    space_dapf(tspace, &out, "#define kite_count %zu\n", ids.count);
    space_dapf(tspace, &out, "    Kite_Ids ki = tkbc_kite_array_generate(env, kite_count);\n");
    space_dapf(tspace, &out, "    script_begin(\"");
    tkbc_print_c_escaped_name(tspace, &out, tkbc_script_name(script));
    space_dapf(tspace, &out, "\");\n");

    for (size_t frames = 0; frames < script->original_count; ++frames) {
        Frames *block = &script->original_elements[frames];

        if (block->mode == FRAMES_SEQUENTIAL) {
            // Each segment becomes its own SET statement; consecutive
            // statements already run sequentially.
            for (size_t i = 0; i < block->count; ++i) {
                tkbc_print_c_top_segment(tspace, &out, &block->elements[i], &ids, ids.count);
            }
            continue;
        }

        if (block->count == 0) {
            continue;
        }
        Frame_Element element = {.kind = FRAME_NODE_FRAMES, .as.frames = block};
        tkbc_print_c_indent(tspace, &out, 1);
        tkbc_print_c_element_expr(tspace, &out, &element, &ids, ids.count, 1);
        space_dapf(tspace, &out, ";\n");
    }

    space_dapf(tspace, &out, "    script_end();\n");
    space_dapf(tspace, &out, "    free(ki.elements);\n");
    space_dapf(tspace, &out, "}\n");

    int err = tkbc_write_file(filepath, out.elements, out.count);
    check_return(err);

check:

    tkbc_remove_redirect_script_elements(script);
    return ok;
}

/**
 * @brief The function serializes all the scripts from memory to a .c file
 * with the corresponding script name, that is specified at the script
 * declaration time or it will get a custom generated name with an id, if no
 * name was specified.
 *
 * @param env The global state of the application.
 * @param path The path where the scripts should be exported to.
 * @return 0 If the saving and serialization of all the files has succeeded
 * and -1 if the first failing script could not be written.
 */
int tkbc_export_all_scripts_to_dot_c_file_from_mem(Env *env, const char *path) {
    tkbc_make_dir_recursive_if_not_existis(path);

    int err = 0;
    for (size_t i = 0; i < env->scripts.count; ++i) {
        assert(tkbc_script_name(&env->scripts.elements[i])[0] != '\0');
        space_reset_tspace();
        const char *buf = space_tprintf("%s%s.c", path, tkbc_script_name(&env->scripts.elements[i]));
        err = tkbc_export_script_to_dot_c_file_from_mem(space_get_tspace(), &env->scripts.elements[i], buf);

        if (err) {
            break;
        }
    }
    space_reset_tspace();

    return err;
}
