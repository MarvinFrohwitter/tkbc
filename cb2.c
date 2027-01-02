// clang bug with size_t, variadics, optimization and compiler caching
// gcc is broken when using a format string that just includes "%s" longer ones
// are fine like "Hello %s" with NULL.
// printf("%s", NULL);

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CB_IMPLEMENTATION
#include "cb.h"
Cmd cmd = {0};

#define shift(array, size) (assert(0 < (size)), (size)--, *(array)++)
// #define CC "gcc"
#define CC "clang"
#define BUILD_PATH "build/"
#define ASSETS_PATH "assets/"
#define METAPROGRAMMING_PATH "metaprogramming/"
#define RESOURCES_PATH "resources/"
#define RAYLIB_PATH_LINUX "external/raylib-6.2_linux_amd64/"
#define RAYLIB_PATH_WINDOWS "external/raylib-6.2_win64_mingw-w64/"
#define TINYCC_PATH "external/tinycc/"
#define LIBTCC_LINUX_PATH "external/libtcc-linux/"
#define LIBTCC_WINDOWS_PATH "external/libtcc-windows/"
#define FFMPEG_PATH_LINUX "external/ffmpeg-9.0_linux_amd64/"
#define FFMPEG_PATH_WINDOWS "external/ffmpeg-9.0_win64_mingw-w64/"
#define TESTS_PATH "src/tests/"
#define SCRIPT_PATH "tkbc_scripts/"
#define CHOREOGRAPHER_PATH "src/choreographer/"
#define NETWORK_PATH "src/network/"
#define GLOBAL_PATH "src/global/"
#define MESSAGES_PATH "src/network/messages/"

bool str_compare(const char *s1, const char *s2) {
    if (!s1 || !s2) {
        return false;
    }

    return strcmp(s1, s2) == 0;
}

char *get_next_or_last(char ***array, int *size) {
    if (!size) {
        return NULL;
    }
    if (*size > 1) {
        return shift(*array, *size);
    } else {
        return **array;
    }
}

typedef struct {
    bool release;
    bool ndebug;

    bool include_raylib;
    bool tkbc_server;

    bool space_decl;
    bool space_def;
    bool space_alloc_method_virtual_alloc;
    bool space_alloc_method_mmap;
    bool space_debugger;

    bool space_memory_layout_method_dll;
    bool space_memory_layout_method_da;

    bool print_operation_and_description;
    bool short_log;
} Define_Opts;

#define define(cmd, ...) define_opt((cmd), ((Define_Opts){__VA_ARGS__}))
void define_opt(Cmd *cmd, Define_Opts opts) {

    if (opts.release) {
        CFLAGS(cmd, "-DRELEASE");
        CFLAGS(cmd, "-DNDEBUG");
    }
    if (opts.ndebug) {
        CFLAGS(cmd, "-DNDEBUG");
    }

    if (opts.include_raylib) {
        CFLAGS(cmd, "-DINCLUDE_RAYLIB");
    }
    if (opts.tkbc_server) {
        CFLAGS(cmd, "-DTKBC_SERVER");
    }
    if (opts.space_decl) {
        CFLAGS(cmd, "-DSPACEDECL=");
    }
    if (opts.space_def) {
        CFLAGS(cmd, "-DSPACEDEF=inline");
    }
    if (opts.space_debugger) {
        CFLAGS(cmd, "-DSPACE_DEBUGGER");
    }

    if (opts.space_alloc_method_virtual_alloc) {
        CFLAGS(cmd, "-DSPACE_ALLOC_METHOD=(SPACE_METHOD_MALLOC|SPACE_METHOD_"
                    "VIRTUAL_ALLOC)");
        CFLAGS(cmd, "-DSPACE_METHOD_DEFAULT=SPACE_METHOD_VIRTUAL_ALLOC");
        CFLAGS(cmd, "-DSPACE_DO_NOT_INCLUDE_WINDOWS_H_NOW");
    }

    if (opts.space_alloc_method_mmap) {
        CFLAGS(cmd, "-DSPACE_ALLOC_METHOD=(SPACE_METHOD_MALLOC|SPACE_METHOD_MMAP)");
        CFLAGS(cmd, "-DSPACE_ALLOC_METHOD_DEFAULT=SPACE_METHOD_MMAP");
    }

    if (0) {
    } else if (opts.space_memory_layout_method_dll) {
        CFLAGS(cmd, "-DSPACE_MEMORY_LAYOUT_METHOD_DEFAULT=SPACE_MEMORY_DOUBLE_LINKED_LIST");
    } else if (opts.space_memory_layout_method_da) {
        CFLAGS(cmd, "-DSPACE_MEMORY_LAYOUT_METHOD_DEFAULT=SPACE_MEMORY_DYNAMIC_ARRAY");
    }

    if (opts.print_operation_and_description) {
        CFLAGS(cmd, "-DPRINT_OPERATION_AND_DESCRIPTION");
    }
    if (opts.short_log) {
        CFLAGS(cmd, "-DSHORT_LOG");
    }
}

typedef struct {
    bool sanitize;
    bool WINDOWS;
} Cflags_Opts;

#define cflags(cmd, ...) cflags_opt(cmd, ((Cflags_Opts){__VA_ARGS__}))
void cflags_opt(Cmd *cmd, Cflags_Opts opts) {
    CFLAGS(cmd, "-fPIC", "-Wall", "-Wextra", "-std=gnu23");
    if (opts.WINDOWS) {
        CFLAGS(cmd, "-O3");
        CFLAGS(cmd, "-static");
        CFLAGS(cmd, "-mwindows");
    } else {
        CFLAGS(cmd, "-O0", "-ggdb");
    }

    if (opts.sanitize) {
        CFLAGS(cmd, "-fsanitize=address");
        CFLAGS(cmd, "-fsanitize=undefined");
        CFLAGS(cmd, "-fno-sanitize-recover=undefined");
    }
}

typedef struct {
    bool raylib;
    bool tcc;
    bool ffmpeg;
    bool LINUX;
    bool WINDOWS;
} Include_Opts;

#define include(cmd, ...) include_opt(cmd, ((Include_Opts){__VA_ARGS__}))
void include_opt(Cmd *cmd, Include_Opts opts) {
    INCLUDE(cmd, "-I", CHOREOGRAPHER_PATH);
    INCLUDE(cmd, "-I", "src/global/");
    INCLUDE(cmd, "-I", "src/network/");
    INCLUDE(cmd, "-I", "tkbc_scripts/");
    INCLUDE(cmd, "-I", BUILD_PATH);
    if (opts.tcc) {
        if (opts.WINDOWS) {
            INCLUDE(cmd, "-I", LIBTCC_WINDOWS_PATH);
        } else {
            INCLUDE(cmd, "-I", LIBTCC_LINUX_PATH);
        }
    }
    if (opts.raylib) {
        if (0) {
        } else if (opts.LINUX) {
            INCLUDE(cmd, "-I", RAYLIB_PATH_LINUX "include/");
        } else if (opts.WINDOWS) {
            INCLUDE(cmd, "-I", RAYLIB_PATH_WINDOWS "include/");
        } else {
            exit(EXIT_FAILURE);
        }
    }
    if (opts.ffmpeg) {
        if (0) {
        } else if (opts.LINUX) {
            INCLUDE(cmd, "-I", FFMPEG_PATH_LINUX "include/");
        } else if (opts.WINDOWS) {
            INCLUDE(cmd, "-I", FFMPEG_PATH_WINDOWS "include/");
        } else {
            exit(EXIT_FAILURE);
        }
    }
}

typedef struct {
    bool math;
    bool raylib;
    bool raylib_memory;
    bool X11;

    bool tcc;
    bool ffmpeg;

    bool LINUX;
    bool WINDOWS;

    bool network;
} Libs_Opts;

#define libs(cmd, ...) libs_opt((cmd), ((Libs_Opts){__VA_ARGS__}))
void libs_opt(Cmd *cmd, Libs_Opts opts) {
    if (opts.math) {
        LIBS(cmd, "-lm");
    }
    // Vendored static FFmpeg (see external/ffmpeg-*/README.VENDOR.md). No
    // system FFmpeg or external ffmpeg binary is needed.
    // FFmpeg is built with libopenh264 (BSD-2-Clause) for H.264 encoding;
    // OpenH264 is vendored under external/openh264/ (static on Linux, DLL on Windows).
    if (opts.ffmpeg) {
        if (0) {
        } else if (opts.LINUX) {
            LDFLAGS(cmd, "-L", FFMPEG_PATH_LINUX "lib/");
            LIBS(cmd, "-l:libavformat.a", "-l:libavcodec.a", "-l:libswscale.a", "-l:libswresample.a", "-l:libavutil.a");
            // Statically link OpenH264 (BSD-2-Clause) on Linux.
            LDFLAGS(cmd, "-L", "external/openh264/linux64/");
            LIBS(cmd, "-l:libopenh264.a");
            LIBS(cmd, "-lstdc++");
            LIBS(cmd, "-latomic");
            LIBS(cmd, "-pthread");
        } else if (opts.WINDOWS) {
            LDFLAGS(cmd, "-L", FFMPEG_PATH_WINDOWS "lib/");
            LIBS(cmd, "-l:libavformat.a", "-l:libavcodec.a", "-l:libswscale.a", "-l:libswresample.a", "-l:libavutil.a");
            // Statically link OpenH264 (BSD-2-Clause) on Windows.
            LDFLAGS(cmd, "-L", "external/openh264/win64/");
            LIBS(cmd, "-l:libopenh264.a");
            LIBS(cmd, "-lstdc++");
            LIBS(cmd, "-lwinpthread");
            LIBS(cmd, "-lbcrypt");
        } else {
            exit(EXIT_FAILURE);
        }
    }
    if (0) {
    } else if (opts.LINUX) {
        if (opts.tcc) {
            // NOTE: libtcc.a must be built for the linux target. Rebuild it
            // with `./cb libtcc linux` after changes in external/tinycc/.
            LDFLAGS(cmd, "-L", LIBTCC_LINUX_PATH);
            LIBS(cmd, "-l:libtcc.a");
        }
        if (opts.raylib) {
            LDFLAGS(cmd, "-L", RAYLIB_PATH_LINUX "lib/");
            if (opts.raylib_memory) {
                LIBS(cmd, "-l:libraylib_memory.a");
            } else {
                LIBS(cmd, "-l:libraylib.a");
            }
        }
        if (opts.X11) {
            LIBS(cmd, "-lX11");
        }
    } else if (opts.WINDOWS) {
        if (opts.tcc) {
            // NOTE: libtcc.a must be built for the windows target with
            // mingw. Rebuild it with `./cb libtcc windows` after changes
            // in external/tinycc/. A linux-built libtcc.a references
            // glibc/posix symbols and does not link into a windows binary.
            LDFLAGS(cmd, "-L", LIBTCC_WINDOWS_PATH);
            LIBS(cmd, "-l:libtcc.a");
        }
        if (opts.raylib) {
            LDFLAGS(cmd, "-L", RAYLIB_PATH_WINDOWS "lib/");
            // Linking order is important because of collisions.
            LIBS(cmd, "-l:libraylib.a");
        }
        LIBS(cmd, "-lwinmm");
        LIBS(cmd, "-lgdi32");

        if (opts.network) {
            LIBS(cmd, "-lws2_32");
        }
    } else {
        if (opts.tcc) {
            LDFLAGS(cmd, "-L", LIBTCC_LINUX_PATH);
            LIBS(cmd, "-l:libtcc.a");
        }
    }
}

void win_resource(Cmd *cmd, const char *out_path) {
    Cmd res = {0};
    cb_cmd_push(&res, "x86_64-w64-mingw32-windres");
    cb_cmd_push(&res, "-O", "coff");
    cb_cmd_push(&res, RESOURCES_PATH "tkbc.rc");
    cb_cmd_push(&res, "-o", out_path);

    if (!cb_run_sync(&res)) exit(EXIT_FAILURE);

    cb_cmd_push(cmd, out_path);
}

void files_for_test(Cmd *cmd) {
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-sound-handler.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-mic-recorder.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-kite-recorder.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-miniaudio.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-libtcc-runtime.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-script-api.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-team-figures-api.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-script-handler.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-keymaps.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-asset-handler.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-parser.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-script-converter.c");
    cb_cmd_push(cmd, NETWORK_PATH "tkbc-network-common.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-script-meta-data.c");

    cb_cmd_push(cmd, GLOBAL_PATH "tkbc-uuid.c");
}

void files_for_choreographer(Cmd *cmd) {
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-libtcc-runtime.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-script-api.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-team-figures-api.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-asset-handler.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-keymaps.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-script-handler.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-parser.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-script-converter.c");

    cb_cmd_push(cmd, GLOBAL_PATH "tkbc-uuid.c");
}

void files_for_tkbc(Cmd *cmd) {
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "main.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-ui.c");

    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-sound-handler.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-mic-recorder.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-kite-recorder.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-miniaudio.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-ffmpeg.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-input-handler.c");

    files_for_choreographer(cmd);
}

void files_for_client(Cmd *cmd) {
    cb_cmd_push(cmd, NETWORK_PATH "tkbc-client.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-ui.c");

    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-sound-handler.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-mic-recorder.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-kite-recorder.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-miniaudio.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-ffmpeg.c");
    cb_cmd_push(cmd, CHOREOGRAPHER_PATH "tkbc-input-handler.c");

    files_for_choreographer(cmd);

    cb_cmd_push(cmd, GLOBAL_PATH "tkbc-popup.c");
    cb_cmd_push(cmd, NETWORK_PATH "tkbc-network-common.c");

    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-hello-verification.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-send-texture.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-get-texture.c");

    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-send-texture-id.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-script-meta-data.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-single-kite-add.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-script-amount.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-script-delete.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-script.c");
}

void files_for_server(Cmd *cmd) {
    cb_cmd_push(cmd, NETWORK_PATH "poll-server.c");

    files_for_choreographer(cmd);

    cb_cmd_push(cmd, NETWORK_PATH "tkbc-network-common.c");

    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-hello-verification.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-send-texture.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-get-texture.c");

    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-get-texture-id.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-script-scrub.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-script-next.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-script-amount.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-script-delete.c");
    cb_cmd_push(cmd, MESSAGES_PATH "tkbc-messages-script.c");
}

//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////

void clean(Cmd *cmd) {
    cb_cmd_push(cmd, "rm", "-rf", "build");
    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

void win_icon(Cmd *cmd) {
    cb_cmd_push(cmd, "magick");
    cb_cmd_push(cmd, ASSETS_PATH "Logos/16x16_Logo.png");
    cb_cmd_push(cmd, ASSETS_PATH "Logos/24x24_Logo.png");
    cb_cmd_push(cmd, ASSETS_PATH "Logos/32x32_Logo.png");
    cb_cmd_push(cmd, ASSETS_PATH "Logos/48x48_Logo.png");
    cb_cmd_push(cmd, ASSETS_PATH "Logos/64x64_Logo.png");
    cb_cmd_push(cmd, ASSETS_PATH "Logos/96x96_Logo.png");
    cb_cmd_push(cmd, ASSETS_PATH "Logos/128x128_Logo.png");
    cb_cmd_push(cmd, ASSETS_PATH "Logos/256x256_Logo.png");
    cb_cmd_push(cmd, ASSETS_PATH "Logos/logo.ico");

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

void libtcc_export(Cmd *cmd, const char *dest_path, bool with_win32) {
    char dest_include[512] = {0};
    snprintf(dest_include, sizeof(dest_include), "%sinclude", dest_path);

    cb_cmd_push(cmd, "mkdir", "-p", dest_path, dest_include);
    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);

    cb_cmd_push(cmd, "cp", TINYCC_PATH "libtcc.a", TINYCC_PATH "libtcc.h", TINYCC_PATH "tcclib.h", dest_path);
    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);

    // libtcc1.a is the runtime that tcc links into JIT compiled code, so it
    // is exported as well when it was built.
    {
        Cmd probe = {0};
        cb_cmd_push(&probe, "test", "-f", TINYCC_PATH "libtcc1.a");
        if (cb_run_sync(&probe)) {
            cb_cmd_push(cmd, "cp", TINYCC_PATH "libtcc1.a", dest_path);
            if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
        } else {
            fprintf(stderr, "[WARN] " TINYCC_PATH "libtcc1.a not found, skipping it.\n");
        }
    }

    cb_cmd_push(cmd, "cp", "-r", TINYCC_PATH "include/.", dest_include);
    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);

    if (with_win32) {
        char dest_win32_include[512] = {0};
        char dest_win32_lib[512] = {0};
        snprintf(dest_win32_include, sizeof(dest_win32_include), "%swin32/include", dest_path);
        snprintf(dest_win32_lib, sizeof(dest_win32_lib), "%swin32/lib", dest_path);
        cb_cmd_push(cmd, "mkdir", "-p", dest_win32_include, dest_win32_lib);
        if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
        cb_cmd_push(cmd, "cp", "-r", TINYCC_PATH "win32/include/.", dest_win32_include);
        if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
        cb_cmd_push(cmd, "cp", "-r", TINYCC_PATH "win32/lib/.", dest_win32_lib);
        if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
    }
}

void libtcc_linux(Cmd *cmd) {
    cb_cmd_push(cmd, "sh", "-c", "cd " TINYCC_PATH " && ./configure && make clean && make libtcc.a libtcc1.a");
    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
    libtcc_export(cmd, LIBTCC_LINUX_PATH, false);
}

void libtcc_windows(Cmd *cmd) {
    cb_cmd_push(cmd, "sh", "-c",
                "cd " TINYCC_PATH " && ./configure --cpu=x86_64 --targetos=WIN32 "
                "--cross-prefix=x86_64-w64-mingw32- && make clean && make libtcc.a");
    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
    {
        Cmd runtime = {0};
        cb_cmd_push(&runtime, "sh", "-c", "cd " TINYCC_PATH " && make libtcc1.a");
        if (!cb_run_sync(&runtime)) {
            fprintf(stderr, "[WARN] The windows libtcc1.a could not be built"
                            " (wine is needed to run the windows tcc.exe).\n");
        }
    }
    libtcc_export(cmd, LIBTCC_WINDOWS_PATH, true);
    // Leave the vendored tree configured for the native linux build again.
    cb_cmd_push(cmd, "sh", "-c", "cd " TINYCC_PATH " && ./configure >/dev/null && make clean");
    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

void assets(Cmd *cmd) {
    cb_cmd_push(cmd, CC);
    cflags(cmd, .sanitize = true);

    cb_cmd_push(cmd, "-o", BUILD_PATH "assets2h");
    cb_cmd_push(cmd, METAPROGRAMMING_PATH "assets2h.c");
    libs(cmd, .math = true);

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);

    cb_cmd_push(cmd, "./" BUILD_PATH "assets2h", ASSETS_PATH);

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);

    win_icon(cmd);
}

void script_api_string(Cmd *cmd) {
    cb_cmd_push(cmd, CC);
    cflags(cmd);

    cb_cmd_push(cmd, "-o", BUILD_PATH "create_file_string_from_file");
    cb_cmd_push(cmd, METAPROGRAMMING_PATH "create_file_string_from_file.c");
    libs(cmd, .math = true);

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);

    // The compiler has to be explicitly gcc because it doesn't give the
    //
    // typedef _Complex float __cfloat128 __attribute__ ((__mode__ (__TC__)));
    //
    // and this line is not compilable with tcc.
    // you can't use tcc to create this file because it removes the needed macros.
    //
    // Marvin Frohwitter 20.11.2026
    //
    cb_cmd_push(cmd, "./" BUILD_PATH "create_file_string_from_file", "-cc", "gcc");
    // The generated header is compiled by the client via libtcc, so it has to
    // use the same layout-affecting defines as the client build. Otherwise the
    // Space/Env layout in dropped scripts differs from the host layout.
    define(cmd, .include_raylib = true, .space_decl = true, .space_def = true, .space_memory_layout_method_da = true);
    define(cmd, .space_debugger = true);
    cb_cmd_push(cmd, "-o", CHOREOGRAPHER_PATH "tkbc-script-api-header-string.h",
                CHOREOGRAPHER_PATH "tkbc-script-api.h");

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

void libtcc1_string(Cmd *cmd) {
    cb_cmd_push(cmd, CC);
    cflags(cmd);

    cb_cmd_push(cmd, "-o", BUILD_PATH "libtcc1_2h");
    cb_cmd_push(cmd, METAPROGRAMMING_PATH "libtcc1_2h.c");

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);

    // The runtime archives are embedded so a system tcc installation is not
    // needed when a C script is dragged onto the client/tkbc.
    cb_cmd_push(cmd, "./" BUILD_PATH "libtcc1_2h");
    cb_cmd_push(cmd, "-o", BUILD_PATH "skystep-libtcc1-header.h");
    cb_cmd_push(cmd, "--linux", LIBTCC_LINUX_PATH "libtcc1.a");
    cb_cmd_push(cmd, "--windows", LIBTCC_WINDOWS_PATH "libtcc1.a");

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

typedef struct {
    bool LINUX;
    bool WINDOWS;
} OS_Opts;

#define first_o(cmd, ...) first_o_opt(cmd, ((OS_Opts){__VA_ARGS__}))
void first_o_opt(Cmd *cmd, OS_Opts os) {
    if (0) {
    } else if (os.LINUX) {
        cb_cmd_push(cmd, CC);
        include(cmd, .tcc = true, .raylib = true, .LINUX = true);
        define(cmd, .space_decl = true, .space_def = true, .space_alloc_method_mmap = true,
               .space_memory_layout_method_da = true, .space_debugger = true);
        cflags(cmd);
    } else if (os.WINDOWS) {
        cb_cmd_push(cmd, "x86_64-w64-mingw32-gcc");
        include(cmd, .tcc = true, .raylib = true, .WINDOWS = true);
        define(cmd, .space_decl = true, .space_def = true, .space_alloc_method_virtual_alloc = true,
               .space_memory_layout_method_da = true);
        cflags(cmd, .WINDOWS = true);
    } else {
        exit(EXIT_FAILURE);
    }

    cb_cmd_push(cmd, "-c");
    cb_cmd_push(cmd, "-o", BUILD_PATH "first.o");
    cb_cmd_push(cmd, SCRIPT_PATH "first.c");

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

typedef struct {
    char **elements;
    size_t count;
    size_t capacity;
} Ma_Ident_List;

static bool ma_ident_char(char c) {
    return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

static void ma_ident_push(Ma_Ident_List *list, const char *start, size_t len) {
    if (len <= 3 || strncmp(start, "ma_", 3) != 0) return;
    if (list->count == list->capacity) {
        size_t capacity = list->capacity != 0 ? list->capacity * 2 : 4096;
        list->elements = realloc(list->elements, capacity * sizeof(*list->elements));
        if (list->elements == NULL) {
            fprintf(stderr, "[ERROR] Out of memory while generating the miniaudio prefix header.\n");
            exit(EXIT_FAILURE);
        }
        list->capacity = capacity;
    }
    char *ident = malloc(len + 1);
    if (ident == NULL) {
        fprintf(stderr, "[ERROR] Out of memory while generating the miniaudio prefix header.\n");
        exit(EXIT_FAILURE);
    }
    memcpy(ident, start, len);
    ident[len] = '\0';
    list->elements[list->count++] = ident;
}

static int ma_ident_cmp(const void *a, const void *b) {
    return strcmp(*(char *const *) a, *(char *const *) b);
}

static void ma_ident_sort_unique(Ma_Ident_List *list) {
    if (list->count == 0) return;
    qsort(list->elements, list->count, sizeof(*list->elements), ma_ident_cmp);
    size_t kept = 1;
    for (size_t i = 1; i < list->count; ++i) {
        if (strcmp(list->elements[i], list->elements[kept - 1]) != 0) {
            list->elements[kept++] = list->elements[i];
        } else {
            free(list->elements[i]);
        }
    }
    list->count = kept;
}

static void ma_ident_free(Ma_Ident_List *list) {
    for (size_t i = 0; i < list->count; ++i) free(list->elements[i]);
    free(list->elements);
    list->elements = NULL;
    list->count = 0;
    list->capacity = 0;
}

// Generates build/tkbc-miniaudio-prefix.h from external/miniaudio/miniaudio.h:
// one `#define <id> tkbc_<id>` per ma_* identifier in the header, except the
// identifiers miniaudio itself defines as macros (ma_min, the atomic
// aliases, ma_va_copy, ...), which expand in terms of other identifiers and
// must keep their names. Including the prefix before miniaudio.h renames the
// vendored implementation (tkbc-miniaudio.c) and its only consumer
// (tkbc-mic-recorder.c) into the tkbc_ma_* namespace, so the vendored
// miniaudio in external/miniaudio/ can be updated independently of the
// miniaudio copy embedded in raylib — both then coexist in the binary.
void miniaudio_prefix(Cmd *cmd) {
    cb_cmd_push(cmd, "mkdir", "-p", "build");
    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);

    FILE *input = fopen("external/miniaudio/miniaudio.h", "rb");
    if (input == NULL) {
        fprintf(stderr, "[ERROR] Could not open external/miniaudio/miniaudio.h to generate the prefix header.\n");
        exit(EXIT_FAILURE);
    }
    if (fseek(input, 0, SEEK_END) != 0) exit(EXIT_FAILURE);
    long size_long = ftell(input);
    if (size_long < 0 || fseek(input, 0, SEEK_SET) != 0) exit(EXIT_FAILURE);
    size_t size = (size_t) size_long;
    char *buffer = malloc(size + 1);
    if (buffer == NULL) exit(EXIT_FAILURE);
    if (fread(buffer, 1, size, input) != size) exit(EXIT_FAILURE);
    fclose(input);
    buffer[size] = '\0';

    // Identifiers defined as macros by miniaudio itself (indented defines
    // included, e.g. the atomic aliases and ma_va_copy).
    Ma_Ident_List excluded = {0};
    for (size_t i = 0; i < size;) {
        size_t j = i;
        while (j < size && (buffer[j] == ' ' || buffer[j] == '\t' || buffer[j] == '\r')) ++j;
        if (j < size && buffer[j] == '#') {
            size_t k = j + 1;
            while (k < size && (buffer[k] == ' ' || buffer[k] == '\t')) ++k;
            if (k + 6 <= size && memcmp(buffer + k, "define", 6) == 0 &&
                (k + 6 >= size || !ma_ident_char(buffer[k + 6]))) {
                k += 6;
                while (k < size && (buffer[k] == ' ' || buffer[k] == '\t')) ++k;
                size_t start = k;
                while (k < size && ma_ident_char(buffer[k])) ++k;
                if (k > start) ma_ident_push(&excluded, buffer + start, k - start);
            }
        }
        while (i < size && buffer[i] != '\n') ++i;
        if (i < size) ++i;
    }

    // Every ma_* identifier occurring in the header.
    Ma_Ident_List all = {0};
    for (size_t i = 0; i < size;) {
        char c = buffer[i];
        if (c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
            size_t start = i;
            while (i < size && ma_ident_char(buffer[i])) ++i;
            ma_ident_push(&all, buffer + start, i - start);
        } else {
            ++i;
        }
    }
    free(buffer);

    ma_ident_sort_unique(&all);
    ma_ident_sort_unique(&excluded);

    FILE *out = fopen("build/tkbc-miniaudio-prefix.h", "w");
    if (out == NULL) {
        fprintf(stderr, "[ERROR] Could not write build/tkbc-miniaudio-prefix.h.\n");
        exit(EXIT_FAILURE);
    }
    fprintf(out,
            "/* Generated by cb (miniaudio_prefix) from external/miniaudio/miniaudio.h.\n"
            "   Do not edit: regenerated on every build so the vendored miniaudio can be\n"
            "   updated independently of raylib. Renames every ma_* identifier (except\n"
            "   ones miniaudio itself defines as macros) to tkbc_ma_* so the vendored\n"
            "   implementation can coexist with the copy embedded in raylib. */\n");
    fprintf(out, "#ifndef TKBC_MINIAUDIO_PREFIX_H_\n#define TKBC_MINIAUDIO_PREFIX_H_\n\n");
    size_t written = 0;
    size_t e = 0;
    for (size_t i = 0; i < all.count; ++i) {
        while (e < excluded.count && strcmp(excluded.elements[e], all.elements[i]) < 0) ++e;
        if (e < excluded.count && strcmp(excluded.elements[e], all.elements[i]) == 0) continue;
        fprintf(out, "#define %s tkbc_%s\n", all.elements[i], all.elements[i]);
        ++written;
    }
    fprintf(out, "\n#endif  // TKBC_MINIAUDIO_PREFIX_H_\n");
    fclose(out);

    fprintf(stderr, "[INFO] Generated build/tkbc-miniaudio-prefix.h (%zu renames)\n", written);
    ma_ident_free(&all);
    ma_ident_free(&excluded);
}

#define tkbc(cmd, ...) tkbc_opt(cmd, ((OS_Opts){__VA_ARGS__}))
void tkbc_opt(Cmd *cmd, OS_Opts os) {
    miniaudio_prefix(cmd);

    if (0) {
    } else if (os.LINUX) {
        first_o(cmd, .LINUX = true);
        cb_cmd_push(cmd, CC);
        include(cmd, .tcc = true, .raylib = true, .ffmpeg = true, .LINUX = true);
        cflags(cmd);
        define(cmd, .include_raylib = true);
        define(cmd, .space_decl = true, .space_def = true, .space_alloc_method_mmap = true,
               .space_memory_layout_method_da = true, .space_debugger = true);
        cb_cmd_push(cmd, "-o", BUILD_PATH "skystep");
    } else if (os.WINDOWS) {
        first_o(cmd, .WINDOWS = true);
        cb_cmd_push(cmd, "x86_64-w64-mingw32-gcc");
        include(cmd, .tcc = true, .raylib = true, .ffmpeg = true, .WINDOWS = true);
        define(cmd, .include_raylib = true, .release = true, .ndebug = true);
        define(cmd, .space_decl = true, .space_def = true, .space_alloc_method_virtual_alloc = true,
               .space_memory_layout_method_da = true);
        cflags(cmd, .WINDOWS = true);
        cb_cmd_push(cmd, "-o", BUILD_PATH "skystep");
    } else {
        exit(EXIT_FAILURE);
    }

    files_for_tkbc(cmd);

    if (0) {
    } else if (os.LINUX) {
        libs(cmd, .tcc = true, .raylib = true, .ffmpeg = true, .X11 = true, .math = true, .LINUX = true);
    } else if (os.WINDOWS) {
        win_resource(cmd, BUILD_PATH "tkbc-res.o");
        libs(cmd, .tcc = true, .raylib = true, .ffmpeg = true, .math = true, .WINDOWS = true);
    } else {
        exit(EXIT_FAILURE);
    }

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

#define client(cmd, ...) client_opt(cmd, ((OS_Opts){__VA_ARGS__}))
void client_opt(Cmd *cmd, OS_Opts os) {
    miniaudio_prefix(cmd);
    if (0) {
    } else if (os.LINUX) {
        first_o(cmd, .LINUX = true);
        cb_cmd_push(cmd, CC);
        include(cmd, .tcc = true, .raylib = true, .ffmpeg = true, .LINUX = true);
        cflags(cmd);
        define(cmd, .include_raylib = true);
        define(cmd, .space_decl = true, .space_def = true, .space_alloc_method_mmap = true,
               .space_memory_layout_method_da = true, .space_debugger = true);
        cb_cmd_push(cmd, "-o", BUILD_PATH "skystep-client");
    } else if (os.WINDOWS) {
        first_o(cmd, .WINDOWS = true);
        cb_cmd_push(cmd, "x86_64-w64-mingw32-gcc");
        include(cmd, .tcc = true, .raylib = true, .ffmpeg = true, .WINDOWS = true);
        cflags(cmd, .WINDOWS = true);
        define(cmd, .include_raylib = true, .release = true, .ndebug = true);
        define(cmd, .space_decl = true, .space_def = true, .space_alloc_method_virtual_alloc = true,
               .space_memory_layout_method_da = true);
        cb_cmd_push(cmd, "-o", BUILD_PATH "skystep-client");
    } else {
        exit(EXIT_FAILURE);
    }

    files_for_client(cmd);

    if (0) {
    } else if (os.LINUX) {
        libs(cmd, .tcc = true, .raylib = true, .X11 = true, .ffmpeg = true, .math = true, .LINUX = true);
    } else if (os.WINDOWS) {
        win_resource(cmd, BUILD_PATH "tkbc-res.o");
        libs(cmd, .tcc = true, .raylib = true, .WINDOWS = true, .ffmpeg = true, .network = true);
    } else {
        exit(EXIT_FAILURE);
    }

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

#define server(cmd, ...) server_opt(cmd, ((OS_Opts){__VA_ARGS__}))
void server_opt(Cmd *cmd, OS_Opts os) {
    if (0) {
    } else if (os.LINUX) {
        cb_cmd_push(cmd, CC);
        include(cmd, .tcc = true, .raylib = true, .LINUX = true);
        cflags(cmd);
        define(cmd, .include_raylib = true, .tkbc_server = true);
        define(cmd, .space_decl = true, .space_def = true, .space_alloc_method_mmap = true,
               .space_memory_layout_method_da = true, .space_debugger = true);
        cb_cmd_push(cmd, "-o", BUILD_PATH "skystep-server");
    } else if (os.WINDOWS) {
        cb_cmd_push(cmd, "x86_64-w64-mingw32-gcc");
        include(cmd, .tcc = true, .raylib = true, .WINDOWS = true);
        cflags(cmd, .WINDOWS = true);
        define(cmd, .include_raylib = true, .tkbc_server = true, .release = true, .ndebug = true);
        define(cmd, .space_decl = true, .space_def = true, .space_alloc_method_virtual_alloc = true,
               .space_memory_layout_method_da = true);
        cb_cmd_push(cmd, "-o", BUILD_PATH "skystep-server");
    } else {
        exit(EXIT_FAILURE);
    }

    files_for_server(cmd);

    if (0) {
    } else if (os.LINUX) {
        // TODO: Strip raylib dependency for the server completely.
        libs(cmd, .tcc = true, .raylib = true, .raylib_memory = true, .math = true, .LINUX = true);
    } else if (os.WINDOWS) {
        libs(cmd, .tcc = true, .raylib = true, .WINDOWS = true, .network = true);
    } else {
        exit(EXIT_FAILURE);
    }

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

typedef struct {
    bool normal;
    bool verbose;
    bool short_log;
} Tests_Opts;

#define tests(cmd, ...) tests_opt((cmd), ((Tests_Opts){__VA_ARGS__}))
void tests_opt(Cmd *cmd, Tests_Opts opts) {
    miniaudio_prefix(cmd);
    cb_cmd_push(cmd, CC);
    include(cmd, .tcc = true, .raylib = true, .LINUX = true);
    cflags(cmd, .sanitize = true);
    define(cmd, .space_decl = true, .space_def = true, .space_alloc_method_mmap = true,
           .space_memory_layout_method_da = true, .space_debugger = true);
    if (0) {
    } else if (opts.normal) {
        define(cmd, .include_raylib = true, .tkbc_server = true);
    } else if (opts.verbose) {
        define(cmd, .include_raylib = true, .tkbc_server = true, .print_operation_and_description = true);
    } else if (opts.short_log) {
        define(cmd, .include_raylib = true, .tkbc_server = true, .short_log = true);
    } else {
        exit(EXIT_FAILURE);
    }
    cb_cmd_push(cmd, "-o", BUILD_PATH "tests");
    cb_cmd_push(cmd, TESTS_PATH "tkbc_tests.c");
    files_for_test(cmd);
    libs(cmd, .tcc = true, .raylib = true, .raylib_memory = true, .math = true, .LINUX = true);

    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);

    cb_cmd_push(cmd, "./" BUILD_PATH "tests");
    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

void make_build_dir(Cmd *cmd) {
    cb_cmd_push(cmd, "mkdir", "-p", "build");
    if (!cb_run_sync(cmd)) exit(EXIT_FAILURE);
}

typedef struct {
    const char *prog_name;

    bool all;
    bool build_dir;
    bool clean;
    bool first_o;
    bool test;
    bool assets;
    bool script_api_string;
    bool libtcc1_string;

    bool tkbc;
    bool client;
    bool server;
    bool libtcc;
} Usage_Opts;

#define FLAG_HELP "help"
#define FLAG_BUILD_DIR "build-dir"
#define FLAG_CLEAN "clean"
#define FLAG_FIRST_O "first.o"
#define FLAG_TEST "test"
#define FLAG_ASSETS "assets"
#define FLAG_SCRIPT_API_STRING "script_api_string"
#define FLAG_LIBTCC1_STRING "libtcc1_string"
#define FLAG_TEST_VERBOSE "verbose"
#define FLAG_TEST_SHORT "short"
#define FLAG_TKBC "skystep"
#define FLAG_CLIENT "skystep-client"
#define FLAG_SERVER "skystep-server"
#define FLAG_LIBTCC "libtcc"
#define FLAG_LINUX "linux"
#define FLAG_WINDOWS "windows"

#define usage(...) usage_opt(((Usage_Opts){__VA_ARGS__}))
void usage_opt(Usage_Opts opts) {
    fprintf(stderr, "Usage:\n");
    if (opts.all) {
        fprintf(stderr, "       <%s> <%s>\n", opts.prog_name, FLAG_HELP);
    }
    if (opts.build_dir || opts.all) {
        fprintf(stderr, "       <%s> <%s>\n", opts.prog_name, FLAG_BUILD_DIR);
    }
    if (opts.clean || opts.all) {
        fprintf(stderr, "       <%s> <%s>\n", opts.prog_name, FLAG_CLEAN);
    }
    if (opts.first_o || opts.all) {
        fprintf(stderr, "       <%s> <%s>\n", opts.prog_name, FLAG_FIRST_O);
    }
    if (opts.test || opts.all) {
        fprintf(stderr, "       <%s> <%s> [%s|%s]\n", opts.prog_name, FLAG_TEST, FLAG_TEST_VERBOSE, FLAG_TEST_SHORT);
    }
    if (opts.assets || opts.all) {
        fprintf(stderr, "       <%s> <%s>\n", opts.prog_name, FLAG_ASSETS);
    }
    if (opts.script_api_string || opts.all) {
        fprintf(stderr, "       <%s> <%s>\n", opts.prog_name, FLAG_SCRIPT_API_STRING);
    }
    if (opts.libtcc1_string || opts.all) {
        fprintf(stderr, "       <%s> <%s>\n", opts.prog_name, FLAG_LIBTCC1_STRING);
    }
    if (opts.tkbc || opts.all) {
        fprintf(stderr, "       <%s> <%s> [%s|%s]\n", opts.prog_name, FLAG_TKBC, FLAG_LINUX, FLAG_WINDOWS);
    }
    if (opts.client || opts.all) {
        fprintf(stderr, "       <%s> <%s> [%s|%s]\n", opts.prog_name, FLAG_CLIENT, FLAG_LINUX, FLAG_WINDOWS);
    }
    if (opts.server || opts.all) {
        fprintf(stderr, "       <%s> <%s>\n", opts.prog_name, FLAG_SERVER);
    }
    if (opts.libtcc || opts.all) {
        fprintf(stderr, "       <%s> <%s> [%s|%s]\n", opts.prog_name, FLAG_LIBTCC, FLAG_LINUX, FLAG_WINDOWS);
    }
    exit(EXIT_FAILURE);
}

static char *prog_name = NULL;
int main(int argc, char *argv[]) {
    prog_name = get_next_or_last(&argv, &argc);
    if (!prog_name) {
        usage(.prog_name = prog_name, .all = true);
    }
    char *flag = get_next_or_last(&argv, &argc);
    if (0) {
    } else if (str_compare(FLAG_HELP, flag)) {
        usage(.prog_name = prog_name, .all = true);
    } else if (str_compare(FLAG_BUILD_DIR, flag)) {
        void flag_build(char *flag, char ***argv, int *argc);
        flag_build(flag, &argv, &argc);
    } else if (str_compare(FLAG_CLEAN, flag)) {
        void flag_clean(char *flag, char ***argv, int *argc);
        flag_clean(flag, &argv, &argc);
    } else if (str_compare(FLAG_FIRST_O, flag)) {
        make_build_dir(&cmd);
        void flag_first_o(char *flag, char ***argv, int *argc);
        flag_first_o(flag, &argv, &argc);
    } else if (str_compare(FLAG_TEST, flag)) {
        make_build_dir(&cmd);
        script_api_string(&cmd);
        libtcc1_string(&cmd);
        void flag_test(char *flag, char ***argv, int *argc);
        flag_test(flag, &argv, &argc);
    } else if (str_compare(FLAG_ASSETS, flag)) {
        make_build_dir(&cmd);
        void flag_assets(char *flag, char ***argv, int *argc);
        flag_assets(flag, &argv, &argc);
    } else if (str_compare(FLAG_SCRIPT_API_STRING, flag)) {
        make_build_dir(&cmd);
        void flag_script_api_string(char *flag, char ***argv, int *argc);
        flag_script_api_string(flag, &argv, &argc);
    } else if (str_compare(FLAG_TKBC, flag)) {
        make_build_dir(&cmd);
        script_api_string(&cmd);
        libtcc1_string(&cmd);
        void flag_tkbc(char *flag, char ***argv, int *argc);
        flag_tkbc(flag, &argv, &argc);
    } else if (str_compare(FLAG_CLIENT, flag)) {
        make_build_dir(&cmd);
        script_api_string(&cmd);
        libtcc1_string(&cmd);
        void flag_client(char *flag, char ***argv, int *argc);
        flag_client(flag, &argv, &argc);
    } else if (str_compare(FLAG_SERVER, flag)) {
        make_build_dir(&cmd);
        libtcc1_string(&cmd);
        void flag_server(char *flag, char ***argv, int *argc);
        flag_server(flag, &argv, &argc);
    } else if (str_compare(FLAG_LIBTCC, flag)) {
        void flag_libtcc(char *flag, char ***argv, int *argc);
        flag_libtcc(flag, &argv, &argc);
    } else if (str_compare(FLAG_LIBTCC1_STRING, flag)) {
        void flag_libtcc1_string(char *flag, char ***argv, int *argc);
        flag_libtcc1_string(flag, &argv, &argc);
    } else {
        usage(.prog_name = prog_name, .all = true);
    }

    return 0;
}

//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////////////

void flag_build(char *flag, char ***argv, int *argc) {
    make_build_dir(&cmd);
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (prev_flag != flag) {
        usage(.prog_name = prog_name, .build_dir = true);
    }
}

void flag_clean(char *flag, char ***argv, int *argc) {
    clean(&cmd);
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (prev_flag != flag) {
        usage(.prog_name = prog_name, .clean = true);
    }
}

void flag_first_o(char *flag, char ***argv, int *argc) {
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (str_compare(flag, prev_flag)) {
        // defaults to linux when no other argument is specified.
        first_o(&cmd, .LINUX = true);
    } else {
        char ***saved_argv = argv;
        int saved_argc = *argc;
        bool first = true;
    second:
        for (;;) {
            prev_flag = flag;
            if (0) {
            } else if (str_compare(FLAG_LINUX, flag)) {
                if (!first) {
                    first_o(&cmd, .LINUX = true);
                }
            } else if (str_compare(FLAG_WINDOWS, flag)) {
                if (!first) {
                    first_o(&cmd, .WINDOWS = true);
                }
            } else {
                usage(.prog_name = prog_name, .first_o = true);
            }

            flag = get_next_or_last(argv, argc);
            if (prev_flag == flag) {
                if (first) {
                    first = false;
                    argv = saved_argv;
                    *argc = saved_argc;
                    goto second;
                }
                break;
            }
        }
    }
}

void flag_test(char *flag, char ***argv, int *argc) {
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (str_compare(flag, prev_flag)) {
        tests(&cmd, .normal = true);
    } else {
        char ***saved_argv = argv;
        int saved_argc = *argc;
        bool first = true;
    second:
        for (;;) {
            prev_flag = flag;
            if (0) {
            } else if (str_compare(FLAG_TEST_VERBOSE, flag)) {
                if (!first) {
                    tests(&cmd, .verbose = true);
                }
            } else if (str_compare(FLAG_TEST_SHORT, flag)) {
                if (!first) {
                    tests_opt((&cmd), ((Tests_Opts){.short_log = 1}));
                }
            } else {
                usage(.prog_name = prog_name, .test = true);
            }

            flag = get_next_or_last(argv, argc);
            if (prev_flag == flag) {
                if (first) {
                    first = false;
                    argv = saved_argv;
                    *argc = saved_argc;
                    goto second;
                }
                break;
            }
        }
    }
}

void flag_script_api_string(char *flag, char ***argv, int *argc) {
    script_api_string(&cmd);
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (prev_flag != flag) {
        usage(.prog_name = prog_name, .script_api_string = true);
    }
}

void flag_libtcc1_string(char *flag, char ***argv, int *argc) {
    libtcc1_string(&cmd);
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (prev_flag != flag) {
        usage(.prog_name = prog_name, .libtcc1_string = true);
    }
}

void flag_assets(char *flag, char ***argv, int *argc) {
    assets(&cmd);
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (prev_flag != flag) {
        usage(.prog_name = prog_name, .assets = true);
    }
}

void flag_tkbc(char *flag, char ***argv, int *argc) {
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (str_compare(flag, prev_flag)) {
        // defaults to linux when no other argument is specified.
        tkbc(&cmd, .LINUX = true);
        return;
    }
    bool is_linux = false, is_windows = false;
    for (;;) {
        prev_flag = flag;
        if (0) {
        } else if (str_compare(FLAG_LINUX, flag)) {
            is_linux = true;
        } else if (str_compare(FLAG_WINDOWS, flag)) {
            is_windows = true;
        } else {
            usage(.prog_name = prog_name, .tkbc = true);
        }

        flag = get_next_or_last(argv, argc);
        if (prev_flag == flag) {
            break;
        }
    }
    if (!is_linux && !is_windows) {
        // defaults to linux when no OS argument is specified.
        is_linux = true;
    }
    if (is_linux) {
        tkbc(&cmd, .LINUX = true);
    }
    if (is_windows) {
        tkbc(&cmd, .WINDOWS = true);
    }
}

void flag_client(char *flag, char ***argv, int *argc) {
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (str_compare(flag, prev_flag)) {
        // defaults to linux when no other argument is specified.
        client(&cmd, .LINUX = true);
        return;
    }
    bool is_linux = false, is_windows = false;
    for (;;) {
        prev_flag = flag;
        if (0) {
        } else if (str_compare(FLAG_LINUX, flag)) {
            is_linux = true;
        } else if (str_compare(FLAG_WINDOWS, flag)) {
            is_windows = true;
        } else {
            usage(.prog_name = prog_name, .client = true);
        }

        flag = get_next_or_last(argv, argc);
        if (prev_flag == flag) {
            break;
        }
    }
    if (!is_linux && !is_windows) {
        // defaults to linux when no OS argument is specified.
        is_linux = true;
    }
    if (is_linux) {
        client(&cmd, .LINUX = true);
    }
    if (is_windows) {
        client(&cmd, .WINDOWS = true);
    }
}

void flag_server(char *flag, char ***argv, int *argc) {
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (str_compare(flag, prev_flag)) {
        // defaults to linux when no other argument is specified.
        server(&cmd, .LINUX = true);
    } else {
        char ***saved_argv = argv;
        int saved_argc = *argc;
        bool first = true;
    second:
        for (;;) {
            prev_flag = flag;
            if (0) {
            } else if (str_compare(FLAG_LINUX, flag)) {
                if (!first) {
                    server(&cmd, .LINUX = true);
                }
            } else if (str_compare(FLAG_WINDOWS, flag)) {
                if (!first) {
                    server(&cmd, .WINDOWS = true);
                }
            } else {
                usage(.prog_name = prog_name, .server = true);
            }

            flag = get_next_or_last(argv, argc);
            if (prev_flag == flag) {
                if (first) {
                    first = false;
                    argv = saved_argv;
                    *argc = saved_argc;
                    goto second;
                }
                break;
            }
        }
    }
}

void flag_libtcc(char *flag, char ***argv, int *argc) {
    char *prev_flag = flag;
    flag = get_next_or_last(argv, argc);
    if (str_compare(flag, prev_flag)) {
        // defaults to both targets when no other argument is specified.
        libtcc_linux(&cmd);
        libtcc_windows(&cmd);
    } else {
        char ***saved_argv = argv;
        int saved_argc = *argc;
        bool first = true;
    second:
        for (;;) {
            prev_flag = flag;
            if (0) {
            } else if (str_compare(FLAG_LINUX, flag)) {
                if (!first) {
                    libtcc_linux(&cmd);
                }
            } else if (str_compare(FLAG_WINDOWS, flag)) {
                if (!first) {
                    libtcc_windows(&cmd);
                }
            } else {
                usage(.prog_name = prog_name, .libtcc = true);
            }

            flag = get_next_or_last(argv, argc);
            if (prev_flag == flag) {
                if (first) {
                    first = false;
                    argv = saved_argv;
                    *argc = saved_argc;
                    goto second;
                }
                break;
            }
        }
    }
    // Keep the embedded runtime in sync with the freshly exported archives.
    make_build_dir(&cmd);
    libtcc1_string(&cmd);
}
