#ifndef TKBC_KITE_RECORDER_H_
#define TKBC_KITE_RECORDER_H_

#include "../global/tkbc-types.h"

// ===========================================================================
// ========================== Kite Recorder ==================================
// ===========================================================================
//
// Manual kite flight turned into script frames. The script timeline of any executing script
// carries three record buttons at the timeline right-hand position: start (red dot), pause/resume and stop.
// Starting a recording auto-pauses that script's execution (if it is
// playing), freezes the insertion point at the current playhead, and then
// samples the pose (center + angle) of every active kite once per tick
// (ARGET_DT) while the user flies them manually. Pausing keeps every
// tick captured so far and discards (does not record) the paused time.
// Stopping converts the ticks into KITE_MOVE / KITE_ROTATION blocks and
// splices them into the script's original blocks at the insertion point
// (splitting the block under the playhead), marks the script unsent and
// queues it for re-send, so online every client receives the updated
// script like any explicit script re-send from the script menu. An
// execution add is queued directly behind the re-send, so the server
// loads the new version as a next request and no timeline visibly
// disappears in between.
//
// Any number of scripts can be recorded into over time, but only one
// recording session runs at a time (one pair of hands flies the kites).

// Starts sampling into the target script. Only valid while no session is
// active. The script's execution is paused first (queued to the server on
// an online mirror), and the insertion point is frozen at its playhead.
void tkbc_kite_start_recording(Env *env, UUID script_id);

// Toggles pause/resume of the running session of this script. Pausing
// keeps every tick captured so far and records nothing while paused.
void tkbc_kite_toggle_recording_pause(Env *env, UUID script_id);

// Stops the session of this script and splices the captured ticks into it
// (see the module comment). A recording in which no kite ever moved is
// discarded ("Recording too short" in the session status) and leaves the
// script untouched.
void tkbc_kite_stop_recording(Env *env, UUID script_id);

// Advances the session by dt seconds of recorded time: while RECORDING,
// emits one tick per full 1/TARGET_FPS accumulated. Must be called once
// per frame (from the main loops, next to tkbc_mic_recorder_update());
// a session whose script was deleted is aborted here.
void tkbc_kite_recorder_update(Env *env);

// tkbc_kite_recorder_update with an explicit dt (used by the tests).
void tkbc_kite_recorder_update_dt(Env *env, double dt);

// Stops and releases the session buffers. Called by both application
// loops before the env is destroyed, next to tkbc_mic_recorder_shutdown().
void tkbc_kite_recorder_shutdown(Env *env);

#endif  // TKBC_KITE_RECORDER_H_
