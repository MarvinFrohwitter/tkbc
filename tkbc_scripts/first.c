#include "../src/choreographer/tkbc-script-api.h"

// Some test scripts
#include "demo_angle_left_right_rotation.c"
#include "demo_rotation_checkup.c"
#include "demo_split_roll.c"
#include "demo_team_function_demonstration.c"

#include "demo_choreo.c"

// The env of type Env is passed automatically into the scope of the
// script_input it is not globally available.
skystep_script {
    kite = *env->vanilla_kite;

    // NOTE: The fact that sometimes the id is hard-coded to 0 or 1 is just
    // possible because of the internal handling knowledge in general the ki's
    // that are returned in this call should be used.
#define kite_count 2
    Kite_Ids ki = tkbc_kite_array_generate(env, kite_count);
    static_assert(kite_count >= 2, "");
    zero = ki.elements[0];
    one = ki.elements[1];

    // split_roll_demonstration(env, ki);
    choreo(env, ki);
    // rotation_checkup_call(env, ki);
    // team_function_demonstration(env, ki);
    // angle_left_right_rotation(env, ki);

    //////////////////////////////////////////////////////////////////////
    //
    // Combined KITE_MOVE_ADD and KITE_TIP_ROTATION_ADD in the same SET().
    // The combined final position is computed at block start: the tip rotation
    // center displacement is added to the move offset, and the MOVE_ADD handles
    // the full center animation while the tip rotation only affects the angle.
    //
    // script_begin("Combined tip rotation and move adding");
    // SET(

    //     KITE_MOVE_ADD(ID(zero), -kite.width, 0, rotation_duration),
    //     KITE_MOVE_ADD(ID(one), kite.width, 0, rotation_duration),

    //     KITE_TIP_ROTATION_ADD(ID(zero), 180, LEFT_TIP, rotation_duration),
    //     KITE_TIP_ROTATION_ADD(ID(one), 180, LEFT_TIP, rotation_duration)

    // );
    // script_end();
    //////////////////////////////////////////////////////////////////////
    free(ki.elements);

    ki = tkbc_kite_array_generate(env, 4);
    zero = ki.elements[0];
    one = ki.elements[1];
    Id two = ki.elements[2];
    Id three = ki.elements[3];
    script_begin("Center Burst - Meet Center");
    int bottom_padding = kite.height;
    SET(

        KITE_MOVE(ID(zero), env->window_width / 2.0 + kite.width + kite.width / 2.0,
                  env->window_height - kite.height - bottom_padding, 0),
        KITE_MOVE(ID(one), env->window_width / 2.0 + kite.width / 2.0,
                  env->window_height - kite.height - bottom_padding, 0),
        KITE_MOVE(ID(two), env->window_width / 2.0 - kite.width / 2.0,
                  env->window_height - kite.height - bottom_padding, 0),
        KITE_MOVE(ID(three), env->window_width / 2.0 - kite.width - kite.width / 2.0,
                  env->window_height - kite.height - bottom_padding, 0),

        KITE_ROTATION(ki, 0, 0)

    );
    SET(KITE_WAIT(wait_time));

    float burst_length = 2 * kite.width;
    float width_compensation = kite.width;
    SET(KITE_MOVE_ADD(ki, 0, -burst_length - burst_length / 2.0, 1));
    SET(

        KITE_ROTATION(ID(zero), -90 - 45, 0.5), KITE_ROTATION(ID(one), -45, 0.5), KITE_ROTATION(ID(two), +45, 0.5),
        KITE_ROTATION(ID(three), +90 + 45, 0.5)

    );

    SET(

        KITE_MOVE_ADD(ID(zero), burst_length, burst_length, 1),
        KITE_MOVE_ADD(ID(one), burst_length + width_compensation, -burst_length - width_compensation, 1),
        KITE_MOVE_ADD(ID(two), -burst_length - width_compensation, -burst_length - width_compensation, 1),
        KITE_MOVE_ADD(ID(three), -burst_length, burst_length, 1)

    );

    SET(

        KITE_ROTATION_ADD(ki, 180, 0)

    );

    SET(KITE_WAIT(0.5));

    SET(

        KITE_MOVE_ADD(ID(zero), -burst_length, -burst_length, 1),
        KITE_MOVE_ADD(ID(one), -burst_length - width_compensation, burst_length + width_compensation, 1),
        KITE_MOVE_ADD(ID(two), burst_length + width_compensation, burst_length + width_compensation, 1),
        KITE_MOVE_ADD(ID(three), burst_length, -burst_length, 1)

    );

    SET(

        KITE_ROTATION_ADD(ID(zero), -45 - 90, 0.5), KITE_ROTATION_ADD(ID(one), 45 + 90, 0.5),
        KITE_ROTATION_ADD(ID(two), 45, 0.5), KITE_ROTATION_ADD(ID(three), -45, 0.5)

        // KITE_TIP_ROTATION_ADD(ID(zero), -45-90, RIGHT_TIP, 1),
        // KITE_TIP_ROTATION_ADD(ID(one), 45+90, LEFT_TIP, 1),
        // KITE_TIP_ROTATION_ADD(ID(two), 45, LEFT_TIP, 1),
        // KITE_TIP_ROTATION_ADD(ID(three), -45, RIGHT_TIP, 1)

    );

    SET(

        KITE_MOVE_ADD(ki, burst_length, 0, 2)

    );

    script_end();

    script_begin("Split");

    SET(

        KITE_MOVE(ID(zero), env->window_width / 2.0, env->window_height - kite.height - bottom_padding - kite.width * 3,
                  0),
        KITE_MOVE(ID(one), env->window_width / 2.0, env->window_height - kite.height - bottom_padding - kite.width * 2,
                  0),
        KITE_MOVE(ID(two), env->window_width / 2.0, env->window_height - kite.height - bottom_padding - kite.width * 1,
                  0),
        KITE_MOVE(ID(three), env->window_width / 2.0,
                  env->window_height - kite.height - bottom_padding - kite.width * 0, 0),

        KITE_ROTATION(ki, 0, 0)

    );

    SET(KITE_WAIT(wait_time));

    SET(

        KITE_MOVE_ADD(ki, 0, -burst_length, 1)

    );

    SET(

        KITE_ROTATION_ADD(ID(zero, two), -90, 0.5), KITE_ROTATION_ADD(ID(one, three), 90, 0.5)

    );

    SET(

        KITE_MOVE_ADD(ID(zero, two), 2 * burst_length, 0, 1), KITE_MOVE_ADD(ID(one, three), -2 * burst_length, 0, 1)

    );

    script_end();

    // script_begin("Multi Set Example");

    // SET(

    //     SET(KITE_TIP_ROTATION(ki, 180, RIGHT_TIP, 2)),

    //     SET(KITE_ROTATION(ki, 90, 1), KITE_MOVE(ki, 100, 50, 3)),

    //     KITE_MOVE_ADD(ki, 10, 10, 1),

    //     KITE_WAIT(0.5)

    // );

    // SET(KITE_WAIT(1));

    // SET(

    //     KITE_MOVE(ID(zero), env->window_width / 2.0, env->window_height - kite.height - 500 - kite.width * 3, 0),
    //     KITE_MOVE(ID(one), env->window_width / 2.0, env->window_height - kite.height - 500 - kite.width * 2, 0),
    //     KITE_MOVE(ID(two), env->window_width / 2.0, env->window_height - kite.height - 500 - kite.width * 1, 0),
    //     KITE_MOVE(ID(three), env->window_width / 2.0, env->window_height - kite.height - 500 - kite.width * 0, 0),

    //     KITE_ROTATION(ki, 0, 0)

    // );

    // SET(

    //     TEAM_BOX_LEFT(ki, 300, move_duration, rotation_duration),
    //     TEAM_DIAMOND_LEFT(ki, 300, move_duration, rotation_duration)

    // );
    // script_end();

    // // Refer to the already built scripts by name and play them in parallel
    // // inside a new script. Both referenced scripts drive the same kites, so
    // // they fight over them (the later one in the SET wins per frame); use
    // // disjoint kite groups to fly several scripts together cleanly.
    // script_begin("Combined");
    // SET(script_by_name("Split"), script_by_name("My Immortal"), KITE_WAIT(1));
    // script_end();

    free(ki.elements);
}
