#include "tkbc-kite-recorder.h"

#include "../global/tkbc-utils.h"
#include "tkbc-script-handler.h"
#include "tkbc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ===========================================================================
// ========================== Kite Recorder ==================================
// ===========================================================================
//
// See tkbc-kite-recorder.h. The session samples poses directly from
// env->kite_array, so it captures manual flight (keyboard/mouse), other
// executions moving the same kites, and remote edits alike — everything
// that is visible. Ghost kites are excluded: they only mirror a remote
// client's kite, and the pose that matters is already sampled on the kite
// the remote edit came from.

// One recorded tick spans this much script time. It matches the upscale
// tick of script playback, so recorded blocks play back 1:1.
#define TKBC_KITE_REC_TICK TARGET_DT

// A pose change at or below these thresholds is not emitted: the kite
// counts as standing still for this tick.
#define TKBC_KITE_REC_EPSILON_POS 0.05f
#define TKBC_KITE_REC_EPSILON_ANGLE 0.05f

static void kite_rec_free_buffers(Kite_Rec_Session *session) {
    for (size_t i = 0; i < session->ticks_count; ++i) {
        free(session->ticks[i].samples);
    }
    free(session->ticks);
    free(session->previous);
    free(session->captured_kite_ids);
    session->ticks = NULL;
    session->ticks_count = 0;
    session->ticks_capacity = 0;
    session->previous = NULL;
    session->previous_count = 0;
    session->previous_capacity = 0;
    session->captured_kite_ids = NULL;
    session->captured_count = 0;
    session->captured_capacity = 0;
}

// Clears the session back to READY, keeping the status text for the timeline.
static void kite_rec_clear_session(Kite_Rec_Session *session) {
    kite_rec_free_buffers(session);
    session->active = false;
    session->state = KITE_REC_READY;
    session->script_id = tkbc_uuid_nil();
    session->accumulator = 0.0;
    session->recorded_seconds = 0.0;
    session->insert_block_index = 0;
    session->split_fraction = 0.0f;
    session->insert_elapsed = 0.0f;
}

static void kite_rec_set_status(Kite_Rec_Session *session, const char *status) {
    snprintf(session->status, sizeof(session->status), "%s", status ? status : "");
}

static bool kite_rec_session_is_mine(Env *env, UUID script_id) {
    return env && env->kite_recorder.active && tkbc_uuid_equals(env->kite_recorder.script_id, script_id);
}

// Finds (or appends a zeroed slot for) the last-emitted pose of one kite.
static Kite_Rec_Sample *kite_rec_previous_for(Kite_Rec_Session *session, Id kite_id, bool *created) {
    *created = false;
    for (size_t i = 0; i < session->previous_count; ++i) {
        if (session->previous[i].kite_id == kite_id) {
            return &session->previous[i];
        }
    }
    if (session->previous_count == session->previous_capacity) {
        size_t capacity = session->previous_capacity > 0 ? session->previous_capacity * 2 : 16;
        Kite_Rec_Sample *grown = realloc(session->previous, capacity * sizeof(*grown));
        if (!grown) {
            return NULL;
        }
        session->previous = grown;
        session->previous_capacity = capacity;
    }
    Kite_Rec_Sample *slot = &session->previous[session->previous_count++];
    memset(slot, 0, sizeof(*slot));
    slot->kite_id = kite_id;
    *created = true;
    return slot;
}

static void kite_rec_remember_captured(Kite_Rec_Session *session, Id kite_id) {
    for (size_t i = 0; i < session->captured_count; ++i) {
        if (session->captured_kite_ids[i] == kite_id) {
            return;
        }
    }
    if (session->captured_count == session->captured_capacity) {
        size_t capacity = session->captured_capacity > 0 ? session->captured_capacity * 2 : 16;
        Id *grown = realloc(session->captured_kite_ids, capacity * sizeof(*grown));
        if (!grown) {
            return;
        }
        session->captured_kite_ids = grown;
        session->captured_capacity = capacity;
    }
    session->captured_kite_ids[session->captured_count++] = kite_id;
}

// Brings angle near reference by whole turns, so a rotation crossing the
// 360/0 boundary keeps its direction instead of interpolating backwards.
static float kite_rec_unwrap_angle(float angle, float reference) {
    while (angle - reference > 180.0f) {
        angle -= 360.0f;
    }
    while (angle - reference < -180.0f) {
        angle += 360.0f;
    }
    return angle;
}

// Samples every currently active, record-enabled kite once and appends the
// tick. Only aspects changed beyond the epsilon since the kite's last
// emitted pose are flagged; a kite seen for the first time emits its full
// pose.
static void kite_rec_capture_tick(Env *env, float duration) {
    Kite_Rec_Session *session = &env->kite_recorder;
    Kite_Rec_Tick tick = {0};
    tick.duration = duration;

    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *state = &env->kite_array.elements[i];
        if (!state->is_active || state->is_ghost || !state->kite || !state->is_record_enabled) {
            continue;
        }
        Id kite_id = state->kite_id;
        bool created = false;
        Kite_Rec_Sample *previous = kite_rec_previous_for(session, kite_id, &created);
        if (!previous) {
            continue;
        }
        Vector2 center = state->kite->center;
        float angle = state->kite->angle;
        bool has_move = created;
        bool has_rotation = created;
        if (!created) {
            angle = kite_rec_unwrap_angle(angle, previous->angle);
            float dx = center.x - previous->center.x;
            float dy = center.y - previous->center.y;
            has_move = sqrtf(dx * dx + dy * dy) > TKBC_KITE_REC_EPSILON_POS;
            has_rotation = fabsf(angle - previous->angle) > TKBC_KITE_REC_EPSILON_ANGLE;
        }
        if (session->ticks_count == 0) {
            // First tick: always emit the absolute angle, even when it
            // never changed since the baseline, so a held angle is
            // reproduced on playback instead of the scripted splice angle.
            has_rotation = true;
        }
        if (!has_move && !has_rotation) {
            continue;
        }
        Kite_Rec_Sample *grown = realloc(tick.samples, (tick.count + 1) * sizeof(*grown));
        if (!grown) {
            continue;
        }
        tick.samples = grown;
        tick.samples[tick.count++] = (Kite_Rec_Sample){
            .kite_id = kite_id,
            .center = center,
            .angle = angle,
            .has_move = has_move,
            .has_rotation = has_rotation,
        };
        // The emitted pose becomes the new epsilon/unwrap reference.
        previous->center = center;
        previous->angle = angle;
        kite_rec_remember_captured(session, kite_id);
    }

    if (session->ticks_count == session->ticks_capacity) {
        size_t capacity = session->ticks_capacity > 0 ? session->ticks_capacity * 2 : 64;
        Kite_Rec_Tick *grown = realloc(session->ticks, capacity * sizeof(*grown));
        if (!grown) {
            free(tick.samples);
            return;
        }
        session->ticks = grown;
        session->ticks_capacity = capacity;
    }
    session->ticks[session->ticks_count++] = tick;
    session->recorded_seconds += duration;
}

// Maps a captured kite id to the id the target script itself references.
//
// On an online mirror client the visible/flyable kites of a script carry
// server (snapshot) ids, while the local copy of the script references
// this side's generated ids for the same logical kites (see
// tkbc_change_visibility_to_script_executions). Recording the snapshot id
// into the script would reference both ids for one kite: the server then
// generates a second kite that sits idle through the other one's frames,
// doubling the script's kites. The correspondence is the generation
// order: the script's owned ids and the snapshot kites of its owner are
// both in generation order, so the snapshot kite's rank among the owner's
// snapshot kites selects the owned local id. Kites the script already
// references (offline/server-local playback, free kites recorded into an
// empty script) keep their id.
static Id kite_rec_map_captured_id(Env *env, const Script *script, Id captured_id) {
    if (tkbc_contains_id(script->owned_kite_ids, captured_id)) {
        return captured_id;
    }
    Kite_State *captured = tkbc_get_kite_state_by_id(env, captured_id);
    if (!captured || !tkbc_uuid_equals(captured->owner_script_id, script->id)) {
        return captured_id;
    }
    size_t rank = 0;
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *state = &env->kite_array.elements[i];
        if (!tkbc_uuid_equals(state->owner_script_id, script->id) ||
            tkbc_contains_id(script->owned_kite_ids, state->kite_id)) {
            continue;
        }
        if (state->kite_id == captured_id) {
            return rank < script->owned_kite_ids.count ? script->owned_kite_ids.elements[rank] : captured_id;
        }
        rank += 1;
    }
    return captured_id;
}

void tkbc_kite_start_recording(Env *env, UUID script_id) {
    if (!env || tkbc_uuid_is_nil(script_id)) {
        return;
    }
    Kite_Rec_Session *session = &env->kite_recorder;
    if (session->active) {
        return;
    }
    Script *script = tkbc_find_script_by_id(env, script_id);
    if (!script) {
        return;
    }
    Script_Execution *execution = tkbc_find_script_execution(env, script_id);
    size_t upscaled_index = 0;
    if (execution) {
        upscaled_index = execution->frames_index;
    } else if (env->script && tkbc_uuid_equals(env->script->id, script_id) && env->frames) {
        upscaled_index = env->frames->frames_index;
    }

    Script_Insertion insertion = {0};
    if (!tkbc_script_insertion_at_index(env, script_id, upscaled_index, TARGET_FPS, &insertion)) {
        return;
    }

    // Freeze the insertion point, then pause the script (if playing) so
    // the manual flight is not overwritten by the next script tick. On an
    // online mirror the pause is queued for the server, which owns the
    // execution; mirrors never tick locally, so nothing advances here.
    kite_rec_clear_session(session);
    session->active = true;
    session->script_id = script_id;
    session->state = KITE_REC_RECORDING;
    session->insert_block_index = insertion.block_index;
    session->split_fraction = insertion.fraction;
    session->insert_elapsed = insertion.elapsed;
    kite_rec_set_status(session, "");

    if (execution && !execution->finished) {
        if (execution->mirror_only) {
            execution->pending_toggle = true;
        } else {
            tkbc_toggle_script_execution_by_id(env, script_id);
        }
    } else if (!execution && env->script && tkbc_uuid_equals(env->script->id, script_id)) {
        env->script_finished = true;
    }

    // No ghost duplicates of this script's kites while recording: the
    // controlled kite itself is recorded, mirrored edits of its kites are
    // applied to it directly from now on (see the recorder guard in
    // tkbc_assign_values_to_kitestate_from_source).
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *state = &env->kite_array.elements[i];
        if (tkbc_uuid_equals(state->owner_script_id, script_id) || tkbc_contains_id(script->owned_kite_ids, state->kite_id)) {
            tkbc_clear_ghost_kites_for_target(env, state->kite_id);
        }
    }

    // Baseline: kites already active at record start count as standing
    // still until they actually move (no spurious first-tick jump).
    for (size_t i = 0; i < env->kite_array.count; ++i) {
        Kite_State *state = &env->kite_array.elements[i];
        if (!state->is_active || state->is_ghost || !state->kite) {
            continue;
        }
        bool created = false;
        Kite_Rec_Sample *previous = kite_rec_previous_for(session, state->kite_id, &created);
        if (previous && created) {
            previous->center = state->kite->center;
            previous->angle = state->kite->angle;
        }
    }
}

void tkbc_kite_toggle_recording_pause(Env *env, UUID script_id) {
    if (!env || !kite_rec_session_is_mine(env, script_id)) {
        return;
    }
    Kite_Rec_Session *session = &env->kite_recorder;
    if (session->state == KITE_REC_RECORDING) {
        session->state = KITE_REC_PAUSED;
        session->accumulator = 0.0;  // the partial tick is discarded, like mic pause
    } else if (session->state == KITE_REC_PAUSED) {
        session->state = KITE_REC_RECORDING;
    }
}

void tkbc_kite_stop_recording(Env *env, UUID script_id) {
    if (!env || !kite_rec_session_is_mine(env, script_id)) {
        return;
    }
    Kite_Rec_Session *session = &env->kite_recorder;

    // Flush a partial final tick with its real remaining duration.
    if (session->accumulator > 0.0001) {
        kite_rec_capture_tick(env, (float) session->accumulator);
        session->accumulator = 0.0;
    }

    // The forced first-tick rotation alone does not count as movement:
    // a recording in which nothing ever changed is still too short.
    bool any_moved = false;
    for (size_t i = 0; i < session->ticks_count && !any_moved; ++i) {
        for (size_t s = 0; s < session->ticks[i].count && !any_moved; ++s) {
            Kite_Rec_Sample *sample = &session->ticks[i].samples[s];
            any_moved = sample->has_move || (i > 0 && sample->has_rotation);
        }
    }
    if (!any_moved) {
        kite_rec_clear_session(session);
        kite_rec_set_status(session, "Recording too short");
        return;
    }

    Script *script = tkbc_find_script_by_id(env, script_id);
    if (!script) {
        kite_rec_clear_session(session);
        return;
    }
    bool was_send = script->was_send;

    // Build one parallel block per tick in a scratch arena; the splice
    // deep-copies them into the script's own arena.
    Space temp_space = {0};
    Frames *blocks = malloc(session->ticks_count * sizeof(*blocks));
    if (!blocks) {
        kite_rec_clear_session(session);
        kite_rec_set_status(session, "Recording could not be saved");
        return;
    }
    size_t blocks_count = 0;
    for (size_t t = 0; t < session->ticks_count; ++t) {
        Kite_Rec_Tick *tick = &session->ticks[t];
        Frames *node = tkbc_frames_node_alloc(&temp_space, FRAMES_PARALLEL);
        if (!node) {
            continue;
        }
        if (tick->count == 0) {
            Frame wait = {0};
            wait.node_kind = FRAME_NODE_FRAME;
            wait.kind = ACTION_KITE_WAIT;
            wait.duration = tick->duration;
            wait.original_duration = tick->duration;
            tkbc_frames_node_push_frame(&temp_space, node, wait);
        } else {
            for (size_t s = 0; s < tick->count; ++s) {
                Kite_Rec_Sample *sample = &tick->samples[s];
                Id kite_id = kite_rec_map_captured_id(env, script, sample->kite_id);
                if (sample->has_move) {
                    Frame frame = {0};
                    frame.node_kind = FRAME_NODE_FRAME;
                    frame.kind = ACTION_KITE_MOVE;
                    frame.duration = tick->duration;
                    frame.original_duration = tick->duration;
                    frame.action.as_move.position = sample->center;
                    frame.kite_id_array.elements = space_malloc(&temp_space, sizeof(Id));
                    if (frame.kite_id_array.elements) {
                        frame.kite_id_array.elements[0] = kite_id;
                        frame.kite_id_array.count = 1;
                        frame.kite_id_array.capacity = 1;
                    }
                    tkbc_frames_node_push_frame(&temp_space, node, frame);
                }
                if (sample->has_rotation) {
                    // Absolute ROTATION with the unwrapped recorded angle.
                    // Playback interpolates it with the same travel the
                    // upscale bake computes (sign(target) direction to the
                    // wrapped target), so the flown angle is reproduced
                    // exactly regardless of the angle playback starts the
                    // segment at.
                    Frame frame = {0};
                    frame.node_kind = FRAME_NODE_FRAME;
                    frame.kind = ACTION_KITE_ROTATION;
                    frame.duration = tick->duration;
                    frame.original_duration = tick->duration;
                    frame.action.as_rotation.angle = sample->angle;
                    frame.kite_id_array.elements = space_malloc(&temp_space, sizeof(Id));
                    if (frame.kite_id_array.elements) {
                        frame.kite_id_array.elements[0] = kite_id;
                        frame.kite_id_array.count = 1;
                        frame.kite_id_array.capacity = 1;
                    }
                    tkbc_frames_node_push_frame(&temp_space, node, frame);
                }
            }
        }
        blocks[blocks_count++] = *node;
    }

    Script_Insertion insertion = {
        .block_index = session->insert_block_index,
        .fraction = session->split_fraction,
        .elapsed = session->insert_elapsed,
    };
    // The splice must own the ids the recorded frames actually reference
    // (after the mirror snapshot->local mapping), not the raw captured ids.
    Id *mapped_captured = NULL;
    size_t mapped_count = 0;
    if (session->captured_count > 0) {
        mapped_captured = malloc(session->captured_count * sizeof(*mapped_captured));
        if (mapped_captured) {
            for (size_t i = 0; i < session->captured_count; ++i) {
                Id mapped = kite_rec_map_captured_id(env, script, session->captured_kite_ids[i]);
                bool duplicate = false;
                for (size_t j = 0; j < mapped_count; ++j) {
                    duplicate = duplicate || mapped_captured[j] == mapped;
                }
                if (!duplicate) {
                    mapped_captured[mapped_count++] = mapped;
                }
            }
        }
    }
    bool spliced = tkbc_script_splice_frames(env, script_id, &insertion, blocks, blocks_count, mapped_captured,
                                             mapped_count, (float) session->recorded_seconds);
    free(mapped_captured);
    free(blocks);
    space_free_space(&temp_space);
    if (!spliced) {
        kite_rec_clear_session(session);
        kite_rec_set_status(session, "Recording could not be saved");
        return;
    }

    // The script changed: mark it unsent and queue it for re-send exactly
    // like the script menu's explicit send. A script the server already
    // knows is deleted there first, so every client replaces its copy with
    // this one. Offline the queues are simply drained unsent.
    script = tkbc_find_script_by_id(env, script_id);
    if (script) {
        script->is_live = false;
        script->was_send = false;
        if (was_send) {
            bool queued = false;
            for (size_t i = 0; i < env->pending_script_deletes.count; ++i) {
                queued = queued || tkbc_uuid_equals(env->pending_script_deletes.elements[i], script_id);
            }
            if (!queued) {
                tkbc_dap(&env->pending_script_deletes, script_id);
            }
        }
        bool queued = false;
        for (size_t i = 0; i < env->pending_script_updates.count; ++i) {
            queued = queued || tkbc_uuid_equals(env->pending_script_updates.elements[i], script_id);
        }
        if (!queued) {
            tkbc_dap(&env->pending_script_updates, script_id);
        }
        // The delete + new-script resend stops this script's execution on
        // the server, which removes its timeline on every client. Queue
        // the execution add right behind the resend (the client drains
        // deletes, updates, then execution changes in one batch, in that
        // order), so the server loads the new version straight away and
        // every client gets its timeline back in the same breath instead
        // of the script seeming to disappear after the recording. Offline
        // the splice already restored the local execution and the queued
        // add is dropped with the other pending execution changes.
        tkbc_queue_script_execution_add(env, script_id);
    }

    tkbc_fprintf(stderr, "INFO", "Kite recording spliced into script (%zu ticks, %.2fs).\n", session->ticks_count,
                 session->recorded_seconds);
    kite_rec_clear_session(session);
}

void tkbc_kite_recorder_update_dt(Env *env, double dt) {
    if (!env || !env->kite_recorder.active) {
        return;
    }
    Kite_Rec_Session *session = &env->kite_recorder;
    if (!tkbc_find_script_by_id(env, session->script_id)) {
        tkbc_fprintf(stderr, "WARNING", "Recording script was deleted, aborting the recording.\n");
        kite_rec_clear_session(session);
        return;
    }
    if (session->state != KITE_REC_RECORDING) {
        return;
    }
    if (dt < 0.0) {
        dt = 0.0;
    }
    if (dt > 0.25) {
        dt = 0.25;  // a stalled frame must not fast-forward the recording
    }
    session->accumulator += dt;
    while (session->accumulator >= TKBC_KITE_REC_TICK) {
        kite_rec_capture_tick(env, (float) TKBC_KITE_REC_TICK);
        session->accumulator -= TKBC_KITE_REC_TICK;
    }
}

void tkbc_kite_recorder_update(Env *env) {
    tkbc_kite_recorder_update_dt(env, GetFrameTime());
}

void tkbc_kite_recorder_shutdown(Env *env) {
    if (!env) {
        return;
    }
    kite_rec_clear_session(&env->kite_recorder);
}
