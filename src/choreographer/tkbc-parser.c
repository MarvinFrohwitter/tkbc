#include "tkbc-parser.h"
#include "tkbc-script-api.h"
#include "tkbc-script-handler.h"
#include <stdlib.h>
#include <string.h>

#define LEXER_IMPLEMENTATION
#define EXLEX_IMPLEMENTATION
#define LEX_LOGERROR
#include "../../external/lexer/tkbc-lexer.h"

#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"

static Frames *parser_collector(Frames **stack, size_t count) {
    return count > 0 ? stack[count - 1] : NULL;
}

static void parser_deliver_collection(Env *env, Frames **stack, size_t count, Frames *node) {
    if (!env || !node) {
        return;
    }
    if (count == 0) {
        tkbc_register_frames_array(env, node);
    } else {
        tkbc_frames_node_push_frames(&env->scratch_buf_script.space, stack[count - 1], node);
    }
}

static void parser_append_frame(Env *env, Frames *collector, Frame *frame) {
    if (!frame) {
        return;
    }
    if (!collector) {
        SET(frame);
        return;
    }
    if (collector->mode == FRAMES_SEQUENTIAL) {
        Frames *segment = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_PARALLEL);
        tkbc_frames_node_push_frame(&env->scratch_buf_script.space, segment, *frame);
        tkbc_frames_node_push_frames(&env->scratch_buf_script.space, collector, segment);
        return;
    }
    tkbc_frames_node_push_frame(&env->scratch_buf_script.space, collector, *frame);
}

/**
 * @brief The function parses the script that is currently represented by the
 * filename in env->script_file_name.
 *
 * @param env The env that represents the global state of the application.
 */
void tkbc_script_parser(Env *env) {
    Content tmp_buffer = {0};
    Content script_file_content = {0};
    long err = tkbc_read_entire_file(env->script_file_name, &script_file_content);
    if (err == -1) {
        // This is needed because reading can allocate some of the memory of the
        // content and then fail.
        free(script_file_content.elements);
        return;
    }
    Lexer *l = lexer_new(env->script_file_name, script_file_content.elements, script_file_content.count, 0);

    bool _script_begin = false;
    Frames *brace_stack[16] = {0};
    size_t brace_count = 0;
    Kite_Ids destination_kis = {0};
    Kite_Ids ki = {0};
    Kite_Id_Remap remap = {0};
    Frame *frame = NULL;

    for (Token t = lexer_next(l); t.kind != EOF_TOKEN; t = lexer_next(l)) {
        switch (t.kind) {
        case PREPROCESSING:
        case COMMENT: break;
        case IDENTIFIER: {
            if (strncmp("EXTERN", t.content, t.size) == 0) {
                bool ok = true;
                t = lexer_next(l);
                if (t.kind != IDENTIFIER) {
                    break;
                }

                char *function_name = strdup(lexer_token_to_cstr(l, &t));
                assert(function_name != NULL);
                if (!tkbc_parse_kis_after_generation(env, l, &destination_kis, &ki, &remap)) {
                    check_return(false);
                }
                if (parser_collector(brace_stack, brace_count)) {
                    Frames *chain = tkbc_frames_capture_begin(env, FRAMES_SEQUENTIAL);
                    bool team_ok = tkbc_parse_team_figures(env, destination_kis, l, function_name, &tmp_buffer);
                    Frames *captured = tkbc_frames_capture_end(env);
                    if (!team_ok) {
                        check_return(false);
                    }
                    if (captured) {
                        tkbc_frames_node_push_frames(&env->scratch_buf_script.space,
                                                     parser_collector(brace_stack, brace_count), captured);
                    }
                    (void) chain;
                } else if (!tkbc_parse_team_figures(env, destination_kis, l, function_name, &tmp_buffer)) {
                    check_return(false);
                }

            check:
                free(function_name);
                function_name = NULL;
                if (!ok) {
                    goto err;
                }
                break;
            } else if (strncmp("BEGIN", t.content, t.size) == 0) {
                _script_begin = true;

                // This allows for an optional script name.
                // Also it assumes that if there is anything provided other than a string literal that is not a correct
                // identifier for the next call it fails when trying to parse the next call. This way no semicolons or
                // other termination character is needed.
                if (0 > tkbc_strip_string_litteral(l, &tmp_buffer)) {
                    goto err;
                }

                if (tmp_buffer.count) {
                    const char *name = tmp_buffer.elements;
                    script_begin(name);
                } else {
                    // char *base_name = tkbc_get_basename(env->script_file_name);
                    // tkbc_set_script_name(&env->scratch_buf_script, base_name);
                    script_begin();
                }

                break;
            } else if (strncmp("END", t.content, t.size) == 0) {
                while (brace_count > 0) {
                    Frames *node = brace_stack[--brace_count];
                    parser_deliver_collection(env, brace_stack, brace_count, node);
                }
                tkbc__script_end(env);
                _script_begin = false;
                break;
            } else if (strncmp("KITES", t.content, t.size) == 0) {
                if (ki.count > 0) {
                    break;
                }

                t = lexer_next(l);
                if (t.kind == NUMBER) {
                    size_t kite_number = strtoul(lexer_token_to_cstr(l, &t), NULL, 10);
                    size_t prev_count = env->kite_array.count;
                    // Every script gets its own kites. Reusing the first n kites
                    // of the environment made independently loaded scripts share
                    // ids, so an orphan of one script showed up in another one.
                    Kite_Ids generated_ki = tkbc_kite_array_generate(env, kite_number);
                    ki.count = 0;
                    space_tdapc(&ki, generated_ki.elements, generated_ki.count);
                    free(generated_ki.elements);

                    // Generated kites stay hidden until the script is loaded;
                    // just tag them as script kites.
                    for (size_t i = prev_count; i < env->kite_array.count; ++i) {
                        env->kite_array.elements[i].is_script_kite = true;
                    }
                }
                break;
            } else if (strncmp("MOVE", t.content, t.size) == 0) {
                if (!tkbc_parse_move(env, l, ACTION_KITE_MOVE, &destination_kis, &ki, &remap,
                                     parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("MOVE_ADD", t.content, t.size) == 0) {
                if (!tkbc_parse_move(env, l, ACTION_KITE_MOVE_ADD, &destination_kis, &ki, &remap,
                                     parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("ROTATION", t.content, t.size) == 0) {
                if (!tkbc_parse_rotation(env, l, ACTION_KITE_ROTATION, &destination_kis, &ki, &remap,
                                         parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("ROTATION_ADD", t.content, t.size) == 0) {
                if (!tkbc_parse_rotation(env, l, ACTION_KITE_ROTATION_ADD, &destination_kis, &ki, &remap,
                                         parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("TIP_ROTATION", t.content, t.size) == 0) {
                if (!tkbc_parse_tip_rotation(env, l, ACTION_KITE_TIP_ROTATION, &destination_kis, &ki, &remap,
                                             parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("TIP_ROTATION_ADD", t.content, t.size) == 0) {
                if (!tkbc_parse_tip_rotation(env, l, ACTION_KITE_TIP_ROTATION_ADD, &destination_kis, &ki, &remap,
                                             parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("BEZIERCURVE_QUADRATIC", t.content, t.size) == 0) {
                if (!tkbc_parse_bezier_curve(env, l, false, false, &destination_kis, &ki, &remap,
                                             parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("BEZIERCURVE_CUBIC", t.content, t.size) == 0) {
                if (!tkbc_parse_bezier_curve(env, l, true, false, &destination_kis, &ki, &remap,
                                             parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("BEZIERCURVE_QUADRATIC_ADD", t.content, t.size) == 0) {
                if (!tkbc_parse_bezier_curve(env, l, false, true, &destination_kis, &ki, &remap,
                                             parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("BEZIERCURVE_CUBIC_ADD", t.content, t.size) == 0) {
                if (!tkbc_parse_bezier_curve(env, l, true, true, &destination_kis, &ki, &remap,
                                             parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("SCRIPT_BY_NAME", t.content, t.size) == 0) {
                if (!tkbc_parse_script_by_name(env, l, parser_collector(brace_stack, brace_count), &tmp_buffer)) {
                    goto err;
                }
                break;
            } else if (strncmp("WAIT", t.content, t.size) == 0) {
                t = lexer_next(l);
                if (t.kind != NUMBER) {
                    goto err;
                }
                float duration = atof(lexer_token_to_cstr(l, &t));

                frame = KITE_WAIT(duration);
                parser_append_frame(env, parser_collector(brace_stack, brace_count), frame);
                break;
            } else if (strncmp("QUIT", t.content, t.size) == 0) {
                t = lexer_next(l);
                if (t.kind != NUMBER) {
                    goto err;
                }
                float duration = atof(lexer_token_to_cstr(l, &t));
                frame = KITE_QUIT(duration);
                parser_append_frame(env, parser_collector(brace_stack, brace_count), frame);
                break;
            }

            goto err;
        } break;

        case PUNCT_LBRACE: {
            if (brace_count >= 16) {
                goto err;
            }
            brace_stack[brace_count++] = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_PARALLEL);
        } break;

        case PUNCT_LBRACKET: {
            if (brace_count >= 16) {
                goto err;
            }
            brace_stack[brace_count++] = tkbc_frames_node_alloc(&env->scratch_buf_script.space, FRAMES_SEQUENTIAL);
        } break;

        case PUNCT_RBRACE: {
            if (brace_count == 0 || parser_collector(brace_stack, brace_count)->mode != FRAMES_PARALLEL) {
                goto err;
            }
            Frames *node = brace_stack[--brace_count];
            parser_deliver_collection(env, brace_stack, brace_count, node);
        } break;

        case PUNCT_RBRACKET: {
            if (brace_count == 0 || parser_collector(brace_stack, brace_count)->mode != FRAMES_SEQUENTIAL) {
                goto err;
            }
            Frames *node = brace_stack[--brace_count];
            parser_deliver_collection(env, brace_stack, brace_count, node);
        } break;

        err:
        case ERROR:
        case INVALID:
        default:
            tkbc_fprintf(stderr, "ERROR", "%s:%llu:%llu: invalid token: %s\n", l->file_name, l->line_count,
                         l->column_count, lexer_token_to_cstr(l, &t));
        }
    }

    while (brace_count > 0) {
        Frames *node = brace_stack[--brace_count];
        parser_deliver_collection(env, brace_stack, brace_count, node);
    }

    if (_script_begin) {
        tkbc_fprintf(stderr, "ERROR", "Script END is not defined.");
        tkbc__script_end(env);
    }

    lexer_del(l);
    space_reset_tspace();
}

/**
 * @brief The function can be used to check if every element in the given
 * kite indies is part of the current registered kites.
 *
 * @param env The global state of the application.
 * @param kis The kite indies that should be check against the existing kites.
 * @return True if the given kite indies are valid, otherwise false.
 */
bool tkbc_parsed_kis_is_in_env(Env *env, Index index) {
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        if (env->kite_array.elements[i].kite_id == index) {
            return true;
        }
    }
    return false;
}

/**
 * @brief The function parses the kite ids and unions them with the given
 * orig_kis that are then placed into dest_kis.
 *
 * File-local ids are resolved to the kites of the current environment so
 * that scripts stay loadable even if their ids are higher than (or otherwise
 * different from) the currently known kite ids:
 * 1. ids smaller than the script kite count are treated as an index into
 *    the script kite list (the documented `KITES n` + `(0 ... n-1)` form),
 * 2. ids of existing client kites are used as is,
 * 3. all other ids get a freshly generated kite that is remembered in the
 *    remap for the whole script, so the same file id always maps to the
 *    same kite instead of failing the parse. Existing script kites are never
 *    reused, so scripts cannot accidentally share an orphan kite.
 *
 * @param env The global state of the application.
 * @param lexer The data to parse should be located in her.
 * @param dest_kis The out parameter contains the union of the parsed and
 * already existing kis.
 * @param orig_kis The already generated and existing kis of the script. It
 * is extended when fallback kites have to be generated.
 * @param remap Script-wide file id to env id mapping for ids that need a
 * fallback kite.
 * @return True if the merging has worked, false if there are no kites
 * generated yet but the KITES keyword is used or if an parser error
 * occurred.
 */
bool tkbc_parse_kis_after_generation(Env *env, Lexer *lexer, Kite_Ids *dest_kis, Kite_Ids *orig_kis,
                                     Kite_Id_Remap *remap) {

    dest_kis->count = 0;
    Token t = lexer_next(lexer);
    if (strncmp("KITES", t.content, t.size) == 0) {
        if (orig_kis->count == 0) {
            return false;
        }
        space_tdapc(dest_kis, orig_kis->elements, orig_kis->count);

    } else if (t.kind == PUNCT_LPAREN) {
        t = lexer_next(lexer);
        while (t.kind == NUMBER) {
            long number = strtol(lexer_token_to_cstr(lexer, &t), NULL, 10);
            if (number < 0) {
                tkbc_fprintf(stderr, NULL, "%s:%llu:%llu: the given kites in the listing are invalid\n",
                             lexer->file_name, lexer->line_count, lexer->column_count);
                return false;
            }
            size_t file_id = (size_t) number;
            Id env_id;
            // File-local ids first address this script's own kites. Only real
            // client kites may be referenced by their absolute id; reusing an
            // arbitrary existing script kite would make two scripts share (and
            // activate and delete) the same kite.
            if (file_id < orig_kis->count) {
                env_id = orig_kis->elements[file_id];
            } else if (file_id >= CLIENT_BASE_ID && tkbc_parsed_kis_is_in_env(env, file_id)) {
                env_id = file_id;
            } else {
                bool mapped = false;
                for (size_t i = 0; i < remap->file_ids.count; ++i) {
                    if (remap->file_ids.elements[i] == file_id) {
                        env_id = remap->env_ids.elements[i];
                        mapped = true;
                        break;
                    }
                }
                if (!mapped) {
                    Kite_Ids generated = tkbc_kite_array_generate(env, 1);
                    if (generated.count == 0) {
                        return false;
                    }
                    env_id = generated.elements[0];
                    free(generated.elements);
                    space_tdap(&remap->file_ids, file_id);
                    space_tdap(&remap->env_ids, env_id);
                    space_tdap(orig_kis, env_id);
                }
            }
            space_tdap(dest_kis, env_id);
            t = lexer_next(lexer);
        }

        if (t.kind != PUNCT_RPAREN) {
            return false;
        }

    } else {
        return false;
    }

    return true;
}

/**
 * @brief The function parses a possible move action out of the current
 * lexer content.
 *
 * @param env The global state of the application.
 * @param lexer The data to parse should be located in her.
 * @param kind The kind specifies if the adding or non adding version is
 * expected.
 * @param destination_kis The output accumulated kite ids.
 * @param ki The already generated kite ids to compare to the possible new
 * parsed kite ids.
 * @param brace Represents if the parsing has happened inside a frame block.
 * These for these blocks the frame has to be generated for parallel
 * visualisation.
 * @param tmp_buffer A scratch buffer for number sign constructing after
 * parsing.
 * @return True if the parsing and frame construction has worked, otherwise
 * false.
 */
bool tkbc_parse_move(Env *env, Lexer *lexer, Action_Kind kind, Kite_Ids *destination_kis, Kite_Ids *ki,
                     Kite_Id_Remap *remap, Frames *collector, Content *tmp_buffer) {
    float x, y, duration;
    Frame *frame = NULL;

    if (!tkbc_parse_kis_after_generation(env, lexer, destination_kis, ki, remap)) {
        return false;
    }

    if (!tkbc_parse_float(&x, lexer, tmp_buffer)) {
        return false;
    }
    if (!tkbc_parse_float(&y, lexer, tmp_buffer)) {
        return false;
    }
    if (!tkbc_parse_float(&duration, lexer, tmp_buffer)) {
        return false;
    }

    if (kind == ACTION_KITE_MOVE_ADD) {
        frame = KITE_MOVE_ADD(*destination_kis, x, y, duration);
        parser_append_frame(env, collector, frame);
    } else if (kind == ACTION_KITE_MOVE) {
        frame = KITE_MOVE(*destination_kis, x, y, duration);
        parser_append_frame(env, collector, frame);
    }
    return true;
}

/**
 * @brief The function parses a possible rotation action out of the current
 * lexer content.
 *
 * @param env The global state of the application.
 * @param lexer The data to parse should be located in her.
 * @param kind The kind specifies if the adding or non adding version is
 * expected.
 * @param destination_kis The output accumulated kite ids.
 * @param ki The already generated kite ids to compare to the possible new
 * parsed kite ids.
 * @param brace Represents if the parsing has happened inside a frame block.
 * These for these blocks the frame has to be generated for parallel
 * visualisation.
 * @param tmp_buffer A scratch buffer for number sign constructing after
 * parsing.
 * @return True if the parsing and frame construction has worked, otherwise
 * false.
 */
bool tkbc_parse_rotation(Env *env, Lexer *lexer, Action_Kind kind, Kite_Ids *destination_kis, Kite_Ids *ki,
                         Kite_Id_Remap *remap, Frames *collector, Content *tmp_buffer) {
    float angle, duration;
    Frame *frame = NULL;

    if (!tkbc_parse_kis_after_generation(env, lexer, destination_kis, ki, remap)) {
        return false;
    }

    if (!tkbc_parse_float(&angle, lexer, tmp_buffer)) {
        return false;
    }
    if (!tkbc_parse_float(&duration, lexer, tmp_buffer)) {
        return false;
    }

    if (kind == ACTION_KITE_ROTATION_ADD) {
        frame = KITE_ROTATION_ADD(*destination_kis, angle, duration);
        parser_append_frame(env, collector, frame);
    } else if (kind == ACTION_KITE_ROTATION) {
        frame = KITE_ROTATION(*destination_kis, angle, duration);
        parser_append_frame(env, collector, frame);
    }

    return true;
}

/**
 * @brief The function parses a possible tip rotation action out of the
 * current lexer content.
 *
 * @param env The global state of the application.
 * @param lexer The
 * @param kind The kind specifies if the adding or non adding version is
 * expected.
 * @param frames The out parameter is filled with the generated frame if the
 * parsing succeeds.
 * @param destination_kis The output accumulated kite ids.
 * @param ki The already generated kite ids to compare to the possible new
 * parsed kite ids.
 * @param brace Represents if the parsing has happened inside a frame block.
 * These for these blocks the frame has to be generated for parallel
 * visualisation.
 * @param tmp_buffer A scratch buffer for number sign constructing after
 * parsing.
 * @return True if the parsing and frame construction has worked, otherwise
 * false.
 */
bool tkbc_parse_tip_rotation(Env *env, Lexer *lexer, Action_Kind kind, Kite_Ids *destination_kis, Kite_Ids *ki,
                             Kite_Id_Remap *remap, Frames *collector, Content *tmp_buffer) {
    TIP tip;
    float angle, duration;
    Frame *frame = NULL;

    if (!tkbc_parse_kis_after_generation(env, lexer, destination_kis, ki, remap)) {
        return false;
    }

    if (!tkbc_parse_float(&angle, lexer, tmp_buffer)) {
        return false;
    }

    Token t = lexer_next(lexer);
    if (strncmp("RIGHT", t.content, t.size) == 0) {
        tip = RIGHT_TIP;
    } else if (strncmp("LEFT", t.content, t.size) == 0) {
        tip = LEFT_TIP;
    } else {
        return false;
    }

    if (!tkbc_parse_float(&duration, lexer, tmp_buffer)) {
        return false;
    }

    if (kind == ACTION_KITE_TIP_ROTATION_ADD) {
        frame = KITE_TIP_ROTATION_ADD(*destination_kis, angle, tip, duration);
        parser_append_frame(env, collector, frame);
    } else if (kind == ACTION_KITE_TIP_ROTATION) {
        frame = KITE_TIP_ROTATION(*destination_kis, angle, tip, duration);
        parser_append_frame(env, collector, frame);
    }

    return true;
}

/**
 * @brief The function parses a bezier curve out of the current lexer content and
 * expands it into the frame blocks that move the kites along the curve.
 *
 * A bezier curve is represented by a sequence of frame blocks, one per straight
 * segment of the approximation, so it can not be part of a parallel frame block
 * and is rejected when it was parsed inside a brace. The point arguments follow
 * the C api: the non additive variants expect the absolute start, control and
 * end points, while the additive variants use the current kite position as an
 * implicit start point and only read the points that are relative to it.
 *
 * @param env The global state of the application.
 * @param lexer The data to parse should be located in her.
 * @param cubic True for a cubic curve with two control points, false for a
 * quadratic curve with one control point.
 * @param add True for the additive variant that uses the current kite position
 * as an implicit start point.
 * @param destination_kis The output accumulated kite ids.
 * @param ki The already generated kite ids to compare to the possible new
 * parsed kite ids.
 * @param remap Script-wide file id to env id mapping for ids that need a
 * fallback kite.
 * @param brace Represents if the parsing has happened inside a frame block.
 * These for these blocks the frame has to be generated for parallel
 * visualisation.
 * @param tmp_buffer A scratch buffer for number sign constructing after
 * parsing.
 * @return True if the parsing and frame construction has worked, otherwise
 * false.
 */
bool tkbc_parse_bezier_curve(Env *env, Lexer *lexer, bool cubic, bool add, Kite_Ids *destination_kis, Kite_Ids *ki,
                             Kite_Id_Remap *remap, Frames *collector, Content *tmp_buffer) {
    Vector2 p1, p2, p3, p4;
    float move_duration, angle, rotation_duration;

    if (!tkbc_parse_kis_after_generation(env, lexer, destination_kis, ki, remap)) {
        return false;
    }

    if (!add) {
        if (!tkbc_parse_float(&p1.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&p1.y, lexer, tmp_buffer)) {
            return false;
        }
    }
    if (!tkbc_parse_float(&p2.x, lexer, tmp_buffer)) {
        return false;
    }
    if (!tkbc_parse_float(&p2.y, lexer, tmp_buffer)) {
        return false;
    }
    if (!tkbc_parse_float(&p3.x, lexer, tmp_buffer)) {
        return false;
    }
    if (!tkbc_parse_float(&p3.y, lexer, tmp_buffer)) {
        return false;
    }
    if (cubic) {
        if (!tkbc_parse_float(&p4.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&p4.y, lexer, tmp_buffer)) {
            return false;
        }
    }
    if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
        return false;
    }
    if (!tkbc_parse_float(&angle, lexer, tmp_buffer)) {
        return false;
    }
    if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
        return false;
    }

    if (collector) {
        Frames *chain = NULL;
        if (cubic) {
            chain = add ? tkbc_kite_bezier_cubic_add_build(env, *destination_kis, p2, p3, p4, move_duration, angle,
                                                           rotation_duration)
                        : tkbc_kite_bezier_cubic_build(env, *destination_kis, p1, p2, p3, p4, move_duration, angle,
                                                       rotation_duration);
        } else {
            chain = add ? tkbc_kite_bezier_quadratic_add_build(env, *destination_kis, p2, p3, move_duration, angle,
                                                               rotation_duration)
                        : tkbc_kite_bezier_quadratic_build(env, *destination_kis, p1, p2, p3, move_duration, angle,
                                                           rotation_duration);
        }
        if (chain) {
            tkbc_frames_node_push_frames(&env->scratch_buf_script.space, collector, chain);
        }
    } else if (cubic) {
        if (add) {
            tkbc_kite_bezier_cubic_add(env, *destination_kis, p2, p3, p4, move_duration, angle, rotation_duration);
        } else {
            tkbc_kite_bezier_cubic(env, *destination_kis, p1, p2, p3, p4, move_duration, angle, rotation_duration);
        }
    } else {
        if (add) {
            tkbc_kite_bezier_quadratic_add(env, *destination_kis, p2, p3, move_duration, angle, rotation_duration);
        } else {
            tkbc_kite_bezier_quadratic(env, *destination_kis, p1, p2, p3, move_duration, angle, rotation_duration);
        }
    }

    return true;
}

/**
 * @brief The function parses a SCRIPT_BY_NAME reference out of the current
 * lexer content and expands the named script into the script currently
 * being parsed, like the C api: SCRIPT_BY_NAME "name" (quoted, also for
 * names with spaces or a .kite file name) or SCRIPT_BY_NAME name (bare
 * identifier). The referenced script must already be loaded (its name is
 * the script_begin(...) name, for .kite scripts the file name). Its blocks
 * become a sequential chain that runs in parallel with its siblings inside
 * braces, in place inside brackets, or as consecutive blocks at top level.
 * Unlike the file-local ids of this file, the copied frames keep the kite
 * ids of the referenced script, so that script's own kites fly. An unknown
 * name warns and expands to an empty chain.
 *
 * @param env The global state of the application.
 * @param lexer The parsing state of the .kite script.
 * @param collector The brace/bracket collector to append the chain to, NULL
 *                  at top level.
 * @param tmp_buffer A scratch buffer for constructing the script name after
 *                   parsing.
 * @return True if the name was parsed and expanded, otherwise false.
 */
bool tkbc_parse_script_by_name(Env *env, Lexer *lexer, Frames *collector, Content *tmp_buffer) {
    int stripped = tkbc_strip_string_litteral(lexer, tmp_buffer);
    if (stripped < 0) {
        return false;
    }
    if (stripped != 0) {
        // Not a quoted string literal: accept a bare identifier name.
        Token t = lexer_next(lexer);
        if (t.kind != IDENTIFIER) {
            return false;
        }
        tmp_buffer->count = 0;
        space_tdapc(tmp_buffer, t.content, t.size);
        space_tdap(tmp_buffer, 0);
    }

    if (!tmp_buffer->elements) {
        return false;
    }

    if (collector) {
        Frames *chain = tkbc_script_by_name_build(env, tmp_buffer->elements);
        if (chain) {
            tkbc_frames_node_push_frames(&env->scratch_buf_script.space, collector, chain);
        }
    } else {
        tkbc_script_by_name(env, tmp_buffer->elements);
    }
    return true;
}

/**
 * @brief This function moves the string literal to an identifier style name.
 *
 * @param lexer The data to parse should be located in her.
 * @param tmp_buffer A scratch buffer for constructing the script name after
 *                   parsing.
 * @return 0 if stripping the literal succeeded, otherwise 1 if the token was
 * not a STRINGLITERAL (the lexer is rewound so the token can be parsed by the
 * caller), -1 if unbalanced quotes, -2 if allocation failed.
 */
int tkbc_strip_string_litteral(Lexer *lexer, Content *tmp_buffer) {
    tmp_buffer->count = 0;
    Lexer saved_lexer = *lexer;
    Token t = lexer_next(lexer);
    const char *start = t.content;
    size_t length = t.size;
    if (t.kind != STRINGLITERAL) {
        *lexer = saved_lexer;
        return 1;
    }

    if (length < 2) {
        return -1;
    }

    start += 1;  // Strip the surrounding quotes of the string literal.
    length -= 2;

    for (size_t i = 0; i < length; ++i) {
        char c = start[i];
        if (c == '\\' && i + 1 < length && (start[i + 1] == '"' || start[i + 1] == '\\')) {
            c = start[++i];
        }
        space_tdap(tmp_buffer, c);
    }
    space_tdap(tmp_buffer, 0);
    if (!tmp_buffer->elements) {
        return -2;
    }

    return 0;
}

/**
 * @brief The function parses the possible additional plus and minus sign in
 * front of a number that is returned by the lexer.
 *
 * @param lexer The parsing state of the .kite script.
 * @param tmp_buffer The dynamic array buffer where the parsed tokens should be
 * appended to.
 */
bool tkbc_parse_number_prolog(Lexer *lexer, Content *tmp_buffer) {
    // TODO: Make this maybe part of the lexer.
    Token token = lexer_next(lexer);
    char sign;
    bool issign = false;

    if (strncmp("-", token.content, token.size) == 0 || strncmp("+", token.content, token.size) == 0) {
        issign = true;
        sign = *(char *) token.content;
    }

    if (token.kind != NUMBER && !issign) {
        return false;
    }
    if (issign) {
        token = lexer_next(lexer);
    }
    if (token.kind != NUMBER) {
        return false;
    }

    tmp_buffer->count = 0;
    if (issign) {
        space_tdap(tmp_buffer, sign);
    }
    space_tdapc(tmp_buffer, token.content, token.size);
    space_tdap(tmp_buffer, 0);
    return true;
}

/**
 * @brief The function tries to parse a floating point number out of the current
 * lexer state and assign it to the number parameter.
 *
 * @param number A pointer to the variable that should hold the parsed value
 * after the function has succeeded.
 * @param lexer The parsing state of the .kite script.
 * @param tmp_buffer The dynamic array buffer where the parsed tokens should
 * temporarily be appended to.
 * @return True if the parsing of a floating point number has succeeded,
 * otherwise a parsing error has occurred and false is returned and the number
 * value stays untouched.
 */
bool tkbc_parse_float(float *number, Lexer *lexer, Content *tmp_buffer) {
    if (!tkbc_parse_number_prolog(lexer, tmp_buffer)) {
        return false;
    }
    *number = strtof(tmp_buffer->elements, NULL);
    return true;
}

/**
 * @brief The function tries to parse a number that can be represented by the
 * size_t type out of the current lexer state and assign it to the number
 * parameter.
 *
 * @param number A pointer to the variable that should hold the parsed value
 * after the function has succeeded.
 * @param lexer The parsing state of the .kite script.
 * @param tmp_buffer The dynamic array buffer where the parsed tokens should
 * temporarily be appended to.
 * @return True if the parsing of a size_t number has succeeded,
 * otherwise a parsing error has occurred and false is returned and the number
 * value stays untouched.
 */
bool tkbc_parse_size_t(size_t *number, Lexer *lexer, Content *tmp_buffer) {
    if (!tkbc_parse_number_prolog(lexer, tmp_buffer)) {
        return false;
    }
    *number = (size_t) strtoull(tmp_buffer->elements, NULL, 10);
    return true;
}

/**
 * @brief The function parses the expected function, provided by the
 * function_name, out of the lexer state and if the parsing was a success the
 * function is also called and sets up the corresponding team figure in the
 * current env script buffer.
 *
 * @param env The global state of the application.
 * @param kis The kite indies that are part of the expected team figure.
 * @param lexer The parsing state of the .kite script.
 * @param function_name The name of the possible team function.
 * @param tmp_buffer The dynamic array buffer where the parsed tokens should
 * temporarily be appended to.
 * @return True if the parsing of the function that corresponds to the given
 * function_name has been parsed out with no errors, false if a parsing error
 * has occurred.
 */
bool tkbc_parse_team_figures(Env *env, Kite_Ids kis, Lexer *lexer, const char *function_name, Content *tmp_buffer) {

    if (strcmp("TEAM_LINE", function_name) == 0) {
        Vector2 position, offset;
        float h_padding, move_duration;

        if (!tkbc_parse_float(&position.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&position.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&h_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_line(env, kis, position, offset, h_padding, move_duration);
    } else if (strcmp("TEAM_GRID", function_name) == 0) {
        Vector2 position, offset;
        float v_padding, h_padding;
        size_t rows, columns;
        float move_duration;

        if (!tkbc_parse_float(&position.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&position.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&v_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&h_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&rows, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&columns, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_grid(env, kis, position, offset, v_padding, h_padding, rows, columns, move_duration);
    } else if (strcmp("TEAM_MOUNTAIN", function_name) == 0) {
        Vector2 position, offset;
        float v_padding, h_padding;
        float move_duration, rotation_duration;

        if (!tkbc_parse_float(&position.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&position.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&v_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&h_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_mountain(env, kis, position, offset, v_padding, h_padding, move_duration, rotation_duration);
    } else if (strcmp("TEAM_VALLEY", function_name) == 0) {
        Vector2 position, offset;
        float v_padding, h_padding;
        float move_duration, rotation_duration;

        if (!tkbc_parse_float(&position.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&position.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&v_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&h_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_valley(env, kis, position, offset, v_padding, h_padding, move_duration, rotation_duration);
    } else if (strcmp("TEAM_ARC", function_name) == 0) {
        Vector2 position, offset;
        float v_padding, h_padding;
        float angle;
        float move_duration, rotation_duration;

        if (!tkbc_parse_float(&position.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&position.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&v_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&h_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_arc(env, kis, position, offset, v_padding, h_padding, angle, move_duration, rotation_duration);
    } else if (strcmp("TEAM_MOUTH", function_name) == 0) {
        Vector2 position, offset;
        float v_padding, h_padding;
        float angle;
        float move_duration, rotation_duration;

        if (!tkbc_parse_float(&position.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&position.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.x, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&offset.y, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&v_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&h_padding, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_mouth(env, kis, position, offset, v_padding, h_padding, angle, move_duration,
                               rotation_duration);
    } else if (strcmp("TEAM_BOX", function_name) == 0) {
        DIRECTION direction;
        float angle, box_size;
        float move_duration, rotation_duration;

        {
            Token token = lexer_next(lexer);
            if (token.kind != IDENTIFIER) {
                return false;
            }
            if (strcmp("LEFT", lexer_token_to_cstr(lexer, &token)) == 0) {
                direction = LEFT;
            } else if (strcmp("RIGHT", lexer_token_to_cstr(lexer, &token)) == 0) {
                direction = RIGHT;
            } else {
                return false;
            }
        }

        if (!tkbc_parse_float(&angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&box_size, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_box(env, kis, direction, angle, box_size, move_duration, rotation_duration);
    } else if (strcmp("TEAM_BOX_LEFT", function_name) == 0) {
        float box_size;
        float move_duration, rotation_duration;

        if (!tkbc_parse_float(&box_size, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_box_left(env, kis, box_size, move_duration, rotation_duration);
    } else if (strcmp("TEAM_BOX_RIGHT", function_name) == 0) {
        float box_size;
        float move_duration, rotation_duration;

        if (!tkbc_parse_float(&box_size, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_box_right(env, kis, box_size, move_duration, rotation_duration);
    } else if (strcmp("TEAM_SPLIT_BOX_UP", function_name) == 0) {
        ODD_EVEN odd_even;
        float box_size;
        float move_duration, rotation_duration;

        {
            Token token = lexer_next(lexer);
            if (token.kind != IDENTIFIER) {
                return false;
            }
            if (strcmp("ODD", lexer_token_to_cstr(lexer, &token)) == 0) {
                odd_even = ODD;
            } else if (strcmp("EVEN", lexer_token_to_cstr(lexer, &token)) == 0) {
                odd_even = EVEN;
            } else {
                return false;
            }
        }

        if (!tkbc_parse_float(&box_size, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_split_box_up(env, kis, odd_even, box_size, move_duration, rotation_duration);

    } else if (strcmp("TEAM_DIAMOND", function_name) == 0) {
        DIRECTION direction;
        float angle, box_size;
        float move_duration, rotation_duration;

        {
            Token token = lexer_next(lexer);
            if (token.kind != IDENTIFIER) {
                return false;
            }
            if (strcmp("LEFT", lexer_token_to_cstr(lexer, &token)) == 0) {
                direction = LEFT;
            } else if (strcmp("RIGHT", lexer_token_to_cstr(lexer, &token)) == 0) {
                direction = RIGHT;
            } else {
                return false;
            }
        }

        if (!tkbc_parse_float(&angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&box_size, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_diamond(env, kis, direction, angle, box_size, move_duration, rotation_duration);
    } else if (strcmp("TEAM_DIAMOND_LEFT", function_name) == 0) {
        float box_size;
        float move_duration, rotation_duration;

        if (!tkbc_parse_float(&box_size, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_diamond_left(env, kis, box_size, move_duration, rotation_duration);
    } else if (strcmp("TEAM_DIAMOND_RIGHT", function_name) == 0) {
        float box_size;
        float move_duration, rotation_duration;

        if (!tkbc_parse_float(&box_size, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&rotation_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_diamond_right(env, kis, box_size, move_duration, rotation_duration);
    } else if (strcmp("TEAM_ROLL_SPLIT_UP", function_name) == 0) {
        ODD_EVEN odd_even;
        float radius;
        size_t begin_angle;
        size_t end_angle;
        float move_duration;

        {
            Token token = lexer_next(lexer);
            if (token.kind != IDENTIFIER) {
                return false;
            }
            if (strcmp("ODD", lexer_token_to_cstr(lexer, &token)) == 0) {
                odd_even = ODD;
            } else if (strcmp("EVEN", lexer_token_to_cstr(lexer, &token)) == 0) {
                odd_even = EVEN;
            } else {
                return false;
            }
        }

        if (!tkbc_parse_float(&radius, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&begin_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&end_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_roll_split_up(env, kis, odd_even, radius, begin_angle, end_angle, move_duration);
    } else if (strcmp("TEAM_ROLL_SPLIT_DOWN", function_name) == 0) {
        ODD_EVEN odd_even;
        float radius;
        size_t begin_angle;
        size_t end_angle;
        float move_duration;

        {
            Token token = lexer_next(lexer);
            if (token.kind != IDENTIFIER) {
                return false;
            }
            if (strcmp("ODD", lexer_token_to_cstr(lexer, &token)) == 0) {
                odd_even = ODD;
            } else if (strcmp("EVEN", lexer_token_to_cstr(lexer, &token)) == 0) {
                odd_even = EVEN;
            } else {
                return false;
            }
        }

        if (!tkbc_parse_float(&radius, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&begin_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&end_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_roll_split_down(env, kis, odd_even, radius, begin_angle, end_angle, move_duration);
    } else if (strcmp("TEAM_ROLL_UP_ANTI_CLOCKWISE", function_name) == 0) {
        float radius;
        size_t begin_angle;
        size_t end_angle;
        float move_duration;

        if (!tkbc_parse_float(&radius, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&begin_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&end_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_roll_up_anti_clockwise(env, kis, radius, begin_angle, end_angle, move_duration);
    } else if (strcmp("TEAM_ROLL_UP_CLOCKWISE", function_name) == 0) {
        float radius;
        size_t begin_angle;
        size_t end_angle;
        float move_duration;

        if (!tkbc_parse_float(&radius, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&begin_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&end_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_roll_up_clockwise(env, kis, radius, begin_angle, end_angle, move_duration);
    } else if (strcmp("TEAM_ROLL_DOWN_ANTI_CLOCKWISE", function_name) == 0) {
        float radius;
        size_t begin_angle;
        size_t end_angle;
        float move_duration;

        if (!tkbc_parse_float(&radius, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&begin_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&end_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_roll_down_anti_clockwise(env, kis, radius, begin_angle, end_angle, move_duration);
    } else if (strcmp("TEAM_ROLL_DOWN_CLOCKWISE", function_name) == 0) {
        float radius;
        size_t begin_angle;
        size_t end_angle;
        float move_duration;

        if (!tkbc_parse_float(&radius, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&begin_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_size_t(&end_angle, lexer, tmp_buffer)) {
            return false;
        }
        if (!tkbc_parse_float(&move_duration, lexer, tmp_buffer)) {
            return false;
        }

        tkbc_script_team_roll_down_clockwise(env, kis, radius, begin_angle, end_angle, move_duration);
    }

    return true;
}
