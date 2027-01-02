# SkyStep

### Team Kite Ballett Choreographer

_Choreography in the sky._

SkyStep is a team kite-ballet choreographer. Write figures in C or `.kite` scripts, preview them live, and fly them in sync over the network.

- The dependency is version 6.2:
- Original Raylib 6.2 Source Code: <https://github.com/raysan5/raylib/releases/tag/6.2>

# Vendored FFmpeg 9.0.2 (static, minimal feature set)

Source: <https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz>
Upstream license: LGPL version 2.1 or later (no GPL components enabled;
no libx264, no other `--enable-gpl` libraries).

FFmpeg is built with `--enable-libopenh264` (H.264 encoder) using the vendored
OpenH264 2.6.0 headers/binaries (see below). This keeps the FFmpeg build
LGPL-2.1-or-later compatible (no GPL/x264). MP4 output uses H.264 (libopenh264)
when available, with AAC audio.

Vendored build notes: `external/ffmpeg-9.0_linux_amd64/README.VENDOR.md` and
`external/ffmpeg-9.0_win64_mingw-w64/README.VENDOR.md`.

# Vendored OpenH264 2.6.0 (H.264 encoder)

Project/source: <https://github.com/cisco/openh264> (release `v2.6.0`)
License: BSD 2-Clause (see `external/openh264/LICENSE`).

Vendored OpenH264 artifacts:
- Linux x86_64: `external/openh264/linux64/libopenh264.a` (static library,
  built from OpenH264 v2.6.0 source, BSD-2-Clause) - linked statically.
- Windows x86_64: `external/openh264/win64/libopenh264.a` (static library,
  built from OpenH264 v2.6.0 source, BSD-2-Clause) - linked statically.

OpenH264 source license: BSD 2-Clause (`external/openh264/LICENSE`). See
`external/openh264/README.VENDOR.md`.

- The dependency is TCC 0.9.28rc:
- Original Tiny C Compiler Source Code: <https://github.com/TinyCC/tinycc.git>
- License LGPL-2.1
- License is located under external/tinycc/COPYING
- Source is vendored under external/tinycc/

The `libtcc` JIT compiler and its runtime `libtcc1.a` are both vendored and
linked/embedded into `tkbc`, `client` and `server`. The runtime archive is
converted into a C byte array by `metaprogramming/libtcc1_2h.c` during every
build and written to a private temporary directory on first use. No system TCC
installation is needed to drag and drop a `.c`/`.h` script.

The generated header lives in `build/skystep-libtcc1-header.h` and can be
regenerated on its own with `./cb libtcc1_string`. After rebuilding the
archives with `./cb libtcc`, the next executable build refreshes it
automatically.

### Build with cb

```Shell
cc -o cb cb2.c
./cb skystep
./cb skystep-client
./cb skystep-server
./cb skystep windows
./cb skystep-client windows
./cb skystep-server windows
./cb test

./build/skystep
./build/skystep.exe
./build/skystep-client
./build/skystep-server
./build/skystep-win64
./build/skystep-client.exe
./build/skystep-server.exe
```

### Build with make

```Shell
make
./build/skystep
```

## Networking (IPv4 and IPv6)

The server listens on both IPv4 and IPv6 by default. With no arguments it
creates one listening socket per address family, so IPv4 and IPv6 clients can
connect to the same port at the same time:

```Shell
./build/skystep-server          # all interfaces, port 8080 (IPv4 + IPv6)
./build/skystep-server 9000     # all interfaces, port 9000
```

An optional host restricts the server to one address. IPv6 literals may be
written with or without brackets:

```Shell
./build/skystep-server 127.0.0.1 9000
./build/skystep-server ::1 9000
./build/skystep-server [::1] 9000
./build/skystep-server example.org 9000
```

The client accepts IPv4 addresses, IPv6 addresses and hostnames, both on the
command line and in the connection dialog:

```Shell
./build/skystep-client ::1 9000
./build/skystep-client [::1] 9000
./build/skystep-client 192.168.0.10 9000
./build/skystep-client example.org 9000
```

## SCRIPT API in C

To use the direct C functions the file content of the example file has to be
replaced with the new created script. This file will be automatically included
in the compilation and the scope will be called to load the script.

Note: The env pointer is automatically inserted into the scope.

Step 1 Initialization

```C
// Create the maximum amount of kites that should be used in the script.
// Generated kites start hidden; they become visible when their script is
// loaded. For manually flown working kites activate them explicitly.
Kite_Ids ki = tkbc_kite_array_generate(env, 4);
Id zero = ki.elements[0];
Id one = ki.elements[1];
```

Step 2 Set up the script scope

```C
// Create the script scope.
skystep_script {
  script_begin();
    // Here goes the script.
  script_end();
}
```

Multiple script can be provided with another begin and end call.

```C
// Create more scripts.
skystep_script {
  script_begin();
    // Here goes the first script.
  script_end();

  script_begin();
    // Here goes the second script.
  script_end();
}
```

Step 3 Script calls

```C
// Some useful definitions can be:
size_t duration = 3; // In seconds.
Kite_Ids custom_ids = tkbc_indexs_append(0,1,2,3);
Kite_Ids custom_ids_range = tkbc_indexs_range(int start, int end); // The end is exclusive.
Kite kite = *env->vanilla_kite; // The default kite that is available for getting values; as an example that could be the dimensions.
int space = 100;
```

The simple versions:

COLLECTION and SET do the same thing.

```C
// The possible primitive script calls are:
COLLECTION(KITE_QUIT(duration));
SET(KITE_WAIT(duration));

SET(
    KITE_MOVE_ADD(ID(zero), kite.width + 2 * space + kite.width / 2.0,
                  -kite.width - space - space, move_duration),
);

SET(
    KITE_MOVE(ID(zero), env->window_width / 2.0 - kite.width - space,
              env->window_height - kite.height - space, 0),
);

SET(
    KITE_ROTATION_ADD(tkbc_indexs_append(0), -270, rotation_duration)
);

SET(
    KITE_ROTATION(ki, 0, 0),
);

SET(
    KITE_TIP_ROTATION_ADD(ID(zero), 315, LEFT_TIP, rotation_duration)
);

SET(
    KITE_TIP_ROTATION(ID(zero), 315, RIGHT_TIP, rotation_duration)
);
```

`SET` calls can be nested: an inner `SET` becomes a group inside the outer
block, and every group (and every leaf) runs in parallel with its siblings.
The block lasts as long as its longest element.

```C
SET(
    SET(KITE_TIP_ROTATION(ki, 180, RIGHT_TIP, 2)),
    SET(KITE_ROTATION(ki, 90, 1), KITE_MOVE(ki, 100, 50, 3)),
    KITE_MOVE_ADD(ki, 10, 10, 1),
    KITE_WAIT(0.5)
);
```

The more explicit versions that do the same thing:

```C
// The possible primitive script calls are:
tkbc_register_frames(env, tkbc_script_wait(duration));
tkbc_register_frames(env, tkbc_script_frames_quit(duration));

tkbc_register_frames(env, tkbc_frame_generate(KITE_MOVE_ADD, custom_ids,
                                              ((Move_Add_Action){
                                                  .position.x = 0,
                                                  .position.y = -300,
                                              }),
                                              duration));

tkbc_register_frames(env, tkbc_frame_generate(KITE_MOVE, ki,
                                              ((Move_Action){
                                                  .position.x = 0,
                                                  .position.y = -300,
                                              }),
                                              duration));

// NOTE: When using -0 for a direct rotation to 0 degrees anticlockwise use **explicitly** the float version.
// There the negative sign is preserved and can be used.
// It will be interpreted correctly if you use a IEEE 754 floating point number.
tkbc_register_frames(env, tkbc_frame_generate(KITE_ROTATION_ADD, ki,
                               ((Rotation_Add_Action){.angle = -0.f}), duration));

tkbc_register_frames(env, tkbc_frame_generate(KITE_ROTATION, ki,
                               ((Rotation_Action){.angle = 0}), duration));

tkbc_register_frames(env, tkbc_frame_generate(KITE_TIP_ROTATION_ADD, ki,
                                         ((Tip_Rotation_Add_Action){
                                             .angle = 90, .tip = LEFT_TIP}),
                                         duration));

tkbc_register_frames(env, tkbc_frame_generate(KITE_TIP_ROTATION, ki,
                                         ((Tip_Rotation_Action){
                                             .angle = 90, .tip = RIGHT_TIP}),
                                         duration));
```

Every primitive action an be nested to achieve not only linear time motion
control, but also parallel motions. That could me needed if a kite should move
forward and rotate at the same time.
This could look like this:

```C
// simple:
  SET(

      KITE_MOVE(ID(zero), env->window_width / 2.0 - kite.width - space,
                env->window_height - kite.height - space, 0),
      KITE_MOVE(ID(one),
                env->window_width / 2.0 + kite.width + space,
                env->window_height - kite.height - space, 0),
      KITE_ROTATION(ki, 0, 0),

      // Just for documentation
      KITE_QUIT(duration)

  );

// explicit:
  tkbc_register_frames(env,
                       tkbc_frame_generate(KITE_TIP_ROTATION_ADD, ki,
                                           ((Tip_Rotation_Add_Action){
                                               .angle = 90, .tip = LEFT_TIP}),
                                           duration),
                       tkbc_frame_generate(KITE_MOVE_ADD, ki,
                                           (CLITERAL(Move_Add_Action){
                                               .position.x = 0,
                                               .position.y = -300,
                                           }),
                                           5),
                       tkbc_script_wait(1.5),
                       tkbc_script_frames_quit(7)
                       );
```

More examples could be found in ./tkbc_scripts/.

## SCRIPT TEAM API in C

The primitive types can additionally combined with the calls to the
TEAM-FIGURES API. A team call expands into a sequential chain of blocks and
returns that chain (`Frames *`, NULL when the figure could not be built).
As a C statement the chain's segments are registered one after another inside `SET(...)` the chain becomes an element that
runs sequentially in itself but in parallel with its siblings, so several
team figures (and bezier curves) can share one `SET`. The `TEAM_*` macros
are the env-implicit spellings for use inside `SET`:

```C
SET(
    tkbc_script_team_box_left(env, ki, 300, move_duration, rotation_duration),
    tkbc_script_team_diamond_left(env, ki, 300, move_duration, rotation_duration)
);

// same thing with the macros:
SET(
    TEAM_BOX_LEFT(ki, 300, move_duration, rotation_duration),
    TEAM_DIAMOND_LEFT(ki, 300, move_duration, rotation_duration),
    KITE_WAIT(2)
);

```

In `.kite` files a team call inside braces becomes a sequential chain
inside that parallel block (see below).

Note: The env pointer is automatically inserted into the scope.

Available team calls are:

```C
Frames *tkbc_script_team_roll_split_up(Env *env, Kite_Ids kite_index_array,
                                    ODD_EVEN odd_even, float radius,
                                    size_t begin_angle, size_t end_angle,
                                    float move_duration);

Frames *tkbc_script_team_roll_split_down(Env *env, Kite_Ids kite_index_array,
                                      ODD_EVEN odd_even, float radius,
                                      size_t begin_angle, size_t end_angle,
                                      float move_duration);

Frames *tkbc_script_team_roll_up_anti_clockwise(Env *env,
                                             Kite_Ids kite_index_array,
                                             float radius, size_t begin_angle,
                                             size_t end_angle,
                                             float move_duration);
Frames *tkbc_script_team_roll_up_clockwise(Env *env, Kite_Ids kite_index_array,
                                        float radius, size_t begin_angle,
                                        size_t end_angle, float move_duration);
Frames *tkbc_script_team_roll_down_anti_clockwise(Env *env,
                                               Kite_Ids kite_index_array,
                                               float radius, size_t begin_angle,
                                               size_t end_angle,
                                               float move_duration);
Frames *tkbc_script_team_roll_down_clockwise(Env *env, Kite_Ids kite_index_array,
                                          float radius, size_t begin_angle,
                                          size_t end_angle,
                                          float move_duration);

Frames *tkbc_script_team_line(Env *env, Kite_Ids kite_index_array,
                           Vector2 position, Vector2 offset, float h_padding,
                           float move_duration);
Frames *tkbc_script_team_grid(Env *env, Kite_Ids kite_index_array,
                           Vector2 position, Vector2 offset, float v_padding,
                           float h_padding, size_t rows, size_t columns,
                           float move_duration);

Frames *tkbc_script_team_ball(Env *env, Kite_Ids kite_index_array,
                           Vector2 position, Vector2 offset, float radius,
                           float move_duration, float rotation_duration);

Frames *tkbc_script_team_mountain(Env *env, Kite_Ids kite_index_array,
                               Vector2 position, Vector2 offset,
                               float v_padding, float h_padding,
                               float move_duration, float rotation_duration);

Frames *tkbc_script_team_valley(Env *env, Kite_Ids kite_index_array,
                             Vector2 position, Vector2 offset, float v_padding,
                             float h_padding, float move_duration,
                             float rotation_duration);

Frames *tkbc_script_team_arc(Env *env, Kite_Ids kite_index_array, Vector2 position,
                          Vector2 offset, float v_padding, float h_padding,
                          float angle, float move_duration,
                          float rotation_duration);
Frames *tkbc_script_team_mouth(Env *env, Kite_Ids kite_index_array,
                            Vector2 position, Vector2 offset, float v_padding,
                            float h_padding, float angle, float move_duration,
                            float rotation_duration);

Frames *tkbc_script_team_box(Env *env, Kite_Ids kite_index_array,
                          DIRECTION direction, float angle, float box_size,
                          float move_duration, float rotation_duration);
Frames *tkbc_script_team_box_left(Env *env, Kite_Ids kite_index_array,
                               float box_size, float move_duration,
                               float rotation_duration);
Frames *tkbc_script_team_box_right(Env *env, Kite_Ids kite_index_array,
                                float box_size, float move_duration,
                                float rotation_duration);

Frames *tkbc_script_team_split_box_up(Env *env, Kite_Ids kite_index_array,
                                   ODD_EVEN odd_even, float box_size,
                                   float move_duration,
                                   float rotation_duration);

Frames *tkbc_script_team_diamond(Env *env, Kite_Ids kite_index_array,
                             DIRECTION direction, float angle, float box_size,
                             float move_duration, float rotation_duration);
Frames *tkbc_script_team_diamond_left(Env *env, Kite_Ids kite_index_array,
                                  float box_size, float move_duration,
                                  float rotation_duration);
Frames *tkbc_script_team_diamond_right(Env *env, Kite_Ids kite_index_array,
                                   float box_size, float move_duration,
                                   float rotation_duration);
```

---

## SCRIPT BEZIER API in C

The kites can be moved along an approximated quadratic or cubic bezier curve
while rotating at the same time. A bezier curve is not a primitive the frame
system can execute directly, so it is expanded into a chain of `KITE_MOVE` (or
`KITE_MOVE_ADD`) frames, one per straight segment, each paired with a
`KITE_ROTATION_ADD` in the same block. The segments form a sequential chain:
at top level the chain is registered as consecutive blocks, while inside a
`SET` the whole chain runs in parallel with its siblings, so several bezier
curves can share one `SET` (see the nesting example above).

The env pointer is automatically inserted into the scope.

```C
Frames *tkbc_kite_bezier_quadratic(Env *env, Kite_Ids kite_index_array,
                                Vector2 p1, Vector2 p2, Vector2 p3,
                                float move_duration, float angle,
                                float rotation_duration);

Frames *tkbc_kite_bezier_cubic(Env *env, Kite_Ids kite_index_array,
                            Vector2 p1, Vector2 p2, Vector2 p3, Vector2 p4,
                            float move_duration, float angle,
                            float rotation_duration);

// The additive variants use the current position of every kite as the implicit
// start point, so the given points are relative to it.
Frames *tkbc_kite_bezier_quadratic_add(Env *env, Kite_Ids kite_index_array,
                                    Vector2 p2, Vector2 p3,
                                    float move_duration, float angle,
                                    float rotation_duration);

Frames *tkbc_kite_bezier_cubic_add(Env *env, Kite_Ids kite_index_array,
                                Vector2 p2, Vector2 p3, Vector2 p4,
                                float move_duration, float angle,
                                float rotation_duration);
```

For the absolute variants the curve runs from p1 to p3 (quadratic, with p2 as
control point) or from p1 to p4 (cubic, with p2 and p3 as control points). The
additive variants move every kite from its current position to the relative end
point p3 (quadratic) or p4 (cubic), so the formation is preserved.

The movement along the curve takes move_duration and the rotation of angle
degrees takes rotation_duration, both split evenly across the generated
segments, so both run at the same time.

The simple versions:

```C
KITE_SET_BEZIER_QUADRATIC(ID(zero), (Vector2){0, 0}, (Vector2){50, 100},
                          (Vector2){100, 0}, move_duration, 90,
                          rotation_duration);

KITE_SET_BEZIER_CUBIC(ID(zero), (Vector2){0, 0}, (Vector2){0, 100},
                      (Vector2){100, 100}, (Vector2){100, 0}, move_duration,
                      -45, rotation_duration);

KITE_SET_BEZIER_QUADRATIC_ADD(ID(zero), (Vector2){50, 100}, (Vector2){100, 0},
                              move_duration, 90, rotation_duration);

KITE_SET_BEZIER_CUBIC_ADD(ID(zero), (Vector2){0, 100}, (Vector2){100, 100},
                          (Vector2){100, 0}, move_duration, -45,
                          rotation_duration);
```

---

## SCRIPT API in .kite files

The .kite files can be loaded dynamic at runtime via drag and drop.

Step 1 Initialization

Create the maximum amount of kites that should be used in the script.

```Scala
KITES 4
```

Step 2

Set up the enclosing script tags BEGIN and END.

```Scala
BEGIN
END
```

Optionally after the BEGIN tag a name for the script can be specified.

```Scala
BEGIN "EXAMPLE-NAME"
END
```

Step 3

For definition of the kite ids that should be effected by the primitive call
they can be specified in parentheses, or if every generated kite is effected
the keyword KITES can be used. The order of the arguments separated by a space
is the same as in the C calls.

Provide the primitive script calls, those contain:

```Scala
WAIT 2
QUIT 100
// action|>ids|>x|>y|>duration
MOVE_ADD KITES 0 -300 5
// action|>ids|>x|>y|>duration
MOVE (0 1 2 3) 0 -300 5

// action|>ids|>angle|>duration
ROTATION KITES 180 2
// action|>ids|>angle|>duration
ROTATION_ADD KITES 180 2

// action|>ids|>angle|>TIP|>duration
TIP_ROTATION KITES 180 LEFT 2
// action|>ids|>angle|>TIP|>duration
TIP_ROTATION_ADD KITES 180 RIGHT 2
```

Bezier curves move the given kites along an approximated quadratic or cubic
curve while rotating them at the same time. The curve is expanded into a
sequential chain of segment blocks. At top level the segments become
consecutive blocks; inside braces the chain runs sequentially within the
parallel block, so a curve can be combined with other actions that run at
the same time.

```Scala
// action|>ids|>p1.x|>p1.y|>p2.x|>p2.y|>p3.x|>p3.y|>move_duration|>angle|>rotation_duration
BEZIERCURVE_QUADRATIC KITES 0 0 50 100 100 0 1 90 2
// action|>ids|>p1.x|>p1.y|>p2.x|>p2.y|>p3.x|>p3.y|>p4.x|>p4.y|>move_duration|>angle|>rotation_duration
BEZIERCURVE_CUBIC KITES 0 0 0 100 100 100 100 0 1 -45 1

// The additive variants use the current position of every kite as the implicit
// start point, so the given points are relative to it.
// action|>ids|>p2.x|>p2.y|>p3.x|>p3.y|>move_duration|>angle|>rotation_duration
BEZIERCURVE_QUADRATIC_ADD KITES 50 100 100 0 1 90 2
// action|>ids|>p2.x|>p2.y|>p3.x|>p3.y|>p4.x|>p4.y|>move_duration|>angle|>rotation_duration
BEZIERCURVE_CUBIC_ADD KITES 0 100 100 100 100 0 1 -45 1
```

For parallel visualization use braces to make the block that should be executed together.

```Scala
ROTATION KITES 180 2
{
    ROTATION_ADD KITES 180 2
    WAIT 2
    QUIT 100
}
```

Braces can be nested to group parallel actions arbitrarily deep. Square
brackets group actions sequentially (each entry becomes the next segment),
which is also how an exported bezier/team chain inside a block is written:

```Scala
{
    {
        MOVE (0) 100 0 1
    }
    [
        MOVE_ADD (0) 10 0 0.5
        {
            MOVE_ADD (0) 10 0 0.5
            MOVE_ADD (0) 0 10 0.5
        }
    ]
    WAIT 2
}
```

Example:

```Scala
KITES 4

BEGIN
WAIT 0.000000
MOVE_ADD (0 1 2 3) 0.000000 -300.000000 5.000000
{
    MOVE (0) 718.799988 540.000000 2.000000
    MOVE (1) 879.599976 540.000000 2.000000
    MOVE (2) 1040.400024 540.000000 2.000000
    MOVE (3) 1201.199951 540.000000 2.000000
}
WAIT 1.000000
ROTATION (0 1 2 3) -90.000000 1.000000
WAIT 1.000000
ROTATION (0 1 2 3) -0.000000 2.000000
WAIT 3.000000
{
    MOVE_ADD (0 1 2 3) 0.000000 -300.000000 9.000000
    WAIT 1.500000
    QUIT 7.000000
}
WAIT 0.500000
WAIT 0.000000
END
```

A full example is provided in ./tkbc_scripts/first.kite.

The Team calls can be used in the '.kite' files in the following way.
The exact types of the variables can be assumed as in the C declarations above.
They are mostly float except rows and cols, but the types could maybe change so
the C declarations are up to date.

```Scala
EXTERN TEAM_ROLL_SPLIT_UP KITES odd_even radius begin_angle end_angle move_duration
EXTERN TEAM_ROLL_SPLIT_DOWN KITES odd_even radius begin_angle end_angle move_duration
EXTERN TEAM_ROLL_UP_ANTI_CLOCKWISE KITES radius begin_angle end_angle move_duration
EXTERN TEAM_ROLL_UP_CLOCKWISE KITES radius begin_angle end_angle move_duration
EXTERN TEAM_ROLL_DOWN_ANTI_CLOCKWISE KITES radius begin_angle end_angle move_duration
EXTERN TEAM_ROLL_DOWN_CLOCKWISE KITES radius begin_angle end_angle move_duration
EXTERN TEAM_LINE KITES position.x position.y offset.x offset.y h_padding move_duration
EXTERN TEAM_GRID KITES position.x position.y offset.x offset.y v_padding h_padding rows columns move_duration
EXTERN TEAM_BALL KITES position.x position.y offset.x offset.y radius move_duration rotation_duration
EXTERN TEAM_MOUNTAIN KITES position.x position.y offset.x offset.y v_padding h_padding move_duration rotation_duration
EXTERN TEAM_VALLEY KITES position.x position.y offset.x offset.y v_padding h_padding move_duration rotation_duration
EXTERN TEAM_ARC KITES position.x position.y offset.x offset.y v_padding h_padding angle move_duration rotation_duration
EXTERN TEAM_MOUTH KITES position.x position.y offset.x offset.y v_padding h_padding angle move_duration rotation_duration
EXTERN TEAM_BOX KITES DIRECTION direction angle box_size move_duration rotation_duration
EXTERN TEAM_BOX_LEFT KITES box_size move_duration rotation_duration
EXTERN TEAM_BOX_RIGHT KITES box_size move_duration rotation_duration
EXTERN TEAM_SPLIT_BOX_UP KITES odd_even box_size move_duration rotation_duration
EXTERN TEAM_DIAMOND KITES direction angle box_size move_duration rotation_duration
EXTERN TEAM_DIAMOND_LEFT KITES box_size move_duration rotation_duration
EXTERN TEAM_DIAMOND_RIGHT KITES box_size move_duration rotation_duration
```

A more specific example would be the following.

```Scala
KITES 4
BEGIN
ROTATION (0 1 2 3) -90.000000 1.000000
EXTERN TEAM_BOX KITES LEFT -90 100 5.1 3.4
EXTERN TEAM_BOX (0 1 2 3) RIGHT -90 100 5.1 3.4
{
    MOVE_ADD (0 1 2 3) 0.000000 -300.000000 9.000000
    WAIT 1.500000
    QUIT 7.000000
}
EXTERN TEAM_SPLIT_BOX_UP KITES ODD 100 5 3
EXTERN TEAM_SPLIT_BOX_UP KITES EVEN 100 5 3
END
```

---

## Executing several scripts at the same time

Scripts that drive the same kite at the same time fight over it (the later
execution in the list wins each frame); executing scripts normally own
disjoint kite groups.

---

## Mappings

| **`Key`**               | **`Function Description`**                                              |
| ----------------------- | ----------------------------------------------------------------------- |
| `KEY_1 KEY_9`           | Toggles the selection of a kite.                                        |
| `KEY_ESCAPE`            | Change key mappings.                                                    |
| `KEY_F1`                | Displays kite information (kite speed).                                 |
| `KEY_F2`                | Displays a grid in the background.                                      |
| `KEY_F3`                | Resets the camera zoom and position to the original view.               |
| `KEY_F4`                | Displays a rectangle marking the area visible in the original view.   |
| `KEY_B`                 | Take a Screenshot.                                                      |
| `KEY_V`                 | Begin recording the screen.                                             |
| `SHIFT + KEY_V`         | End recording the screen.                                               |
| `KEY_ENTER`             | Set all kites in start position angle 0.                                |
| `KEY_H + KEY_T`         | Rotate all selected kites at the left tip clockwise.                    |
| `KEY_L + KEY_T`         | Rotate all selected kites at the right tip clockwise.                   |
| `SHIFT + KEY_H + KEY_T` | Rotate all selected kites at the left tip anticlockwise.                |
| `SHIFT + KEY_L + KEY_T` | Rotate all selected kites at the right tip anticlockwise.               |
| `KEY_F`                 | Switches between a fixed and a smooth rotation (toggle).                |
| `KEY_A`                 | Moves the selected kites by the set speed to the left.                  |
| `KEY_S`                 | Moves the selected kites by the set speed to the down.                  |
| `KEY_W`                 | Moves the selected kites by the set speed to the up.                    |
| `KEY_D`                 | Moves the selected kites by the set speed to the right.                 |
| `KEY_P`                 | Increase the fly speed.                                                 |
| `SHIFT + KEY_P`         | Reduce the fly speed.                                                   |
| `KEY_O`                 | Increase the turn speed.                                                |
| `SHIFT + KEY_O`         | Reduce the turn speed.                                                  |
| `KEY_SPACE`             | Pauses/starts all executing scripts together.                           |
| `KEY_TAB`               | Switches to the next loaded script (menu).                              |
| `KEY_COMMA`             | Steps one frame collection back in the loaded script (hold repeats).    |
| `KEY_PERIOD`            | Steps one frame collection forward in the loaded script (hold repeats). |
| `KEY_N`                 | Plays the currently loaded sound.                                       |
| `SHIFT + KEY_N`         | Stops the current sound track.                                          |
| `KEY_M`                 | Play/pauses all visible sound tracks.                                   |
| `SHIFT + KEY_M`         | Restarts all visible sound tracks from the beginning.                   |
| `KEY_ZERO`              | Switch to mouse control movement.                                       |
| `SHIFT`                 | Lock the angle of the kite.                                             |
| `CONTROL`               | Lock the angle for tip turn.                                            |
| `KEY_R`                 | Snaps the angle of the kite.                                            |
| `KEY_E`                 | Rotate all selected kites at the center clockwise.                      |
| `KEY_Q`                 | Rotate all selected kites at the center anticlockwise.                  |
| `KEY_W`                 | Moves the selected kites by the set speed towards the mouse.            |
| `KEY_D`                 | Moves the selected kites by the set speed left to the mouse.            |
| `KEY_S`                 | Moves the selected kites by the set speed away from the mouse.          |
| `KEY_A`                 | Moves the selected kites by the set speed right to the mouse.           |
| `KEY_KP_8`              | Set kite to angle top in precision mode                                 |
| `KEY_KP_9`              | Set kite to angle top right in precision mode                           |
| `KEY_KP_6`              | Set kite to angle right in precision mode                               |
| `KEY_KP_3`              | Set kite to angle bottom right in precision mode                        |
| `KEY_KP_2`              | Set kite to angle bottom in precision mode                              |
| `KEY_KP_7`              | Set kite to angle bottom left in precision mode                         |
| `KEY_KP_4`              | Set kite to angle left in precision mode                                |
| `KEY_KP_1`              | Set kite to angle top left in precision mode                            |
| `KEY_KP_5`              | EASTER EGG!                                                             |
| `KEY_LESS_THAN`         | Toggle reverse mouse follow                                             |
| `ALT + MOUSE_WHEEL`     | Zoom the kite scene in/out, centered on the mouse cursor.               |
| `ALT + W/A/S/D`         | Move the view up/left/down/right (the scene moves oppositely).          |
| `ALT + ARROW_KEYS`      | Move the view up/left/down/right (the scene moves oppositely).          |

The camera controls only transform the kite scene and its grid; the UI stays in
place. With the grid enabled (`KEY_F2`), the grid is laid out from the original
scene center, which is marked by a red horizontal and a green vertical middle
line. `KEY_F4` additionally toggles an orange rectangle around the area that
was visible in the original view (the view `KEY_F3` returns to), so it can be
located after zooming out and panning around. While ALT is held, kite movement
keys and mouse wheel speed changes are ignored so panning and zooming do not
move the kites.

---
