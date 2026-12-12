#include "tkbc-keymaps.h"
#include "../../external/lexer/tkbc-lexer.h"
#include "../global/tkbc-types.h"
#include "../global/tkbc-utils.h"
#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../config.h"

/**
 * @brief The function parses the given file and inserts the parsed content into
 * the given keymaps. It can be used to load saved keymaps into the current
 * memory state.
 *
 * @param keymaps The keymaps that should be updates according to the file
 * content.
 * @param filename The file that should be parsed.
 * @return 0 if the file parsing has succeeded and the keympas has be updated,
 * -1 if the file reading has failed, 1 if the file content parsing has failed.
 */
int tkbc_load_keymaps_from_file(Key_Maps *keymaps, const char *filename) {
    Content content = {0};
    long ok = tkbc_read_entire_file(filename, &content);
    if (ok == -1) {
        // This is needed because reading can allocate some of the memory of the
        // content and then fail.
        free(content.elements);
        return ok;
    }
    ok = 0;
    Lexer *lexer = lexer_new(filename, content.elements, content.count, 0);
    Token t = lexer_next(lexer);
    while (t.kind != EOF_TOKEN && t.kind != INVALID) {
        if (t.kind != NUMBER) {
            check_return(1);
        }
        int hash = atol(lexer_token_to_cstr(lexer, &t));
        t = lexer_next(lexer);
        if (t.kind != NUMBER) {
            check_return(1);
        }
        int mod_key = atol(lexer_token_to_cstr(lexer, &t));
        t = lexer_next(lexer);
        if (t.kind != NUMBER) {
            check_return(1);
        }
        int selection_key = atol(lexer_token_to_cstr(lexer, &t));
        t = lexer_next(lexer);
        if (t.kind != NUMBER) {
            check_return(1);
        }
        int key = atol(lexer_token_to_cstr(lexer, &t));
        t = lexer_next(lexer);

        for (size_t i = 0; i < keymaps->count; ++i) {
            if (hash == keymaps->elements[i].hash) {
                keymaps->elements[i].mod_key = mod_key;
                keymaps->elements[i].selection_key = selection_key;
                keymaps->elements[i].key = key;
                break;
            }
        }
    }
    tkbc_setup_keymaps_strs(keymaps);

check:
    lexer_del(lexer);
    return ok;
}

/**
 * @brief The function serializes the given keymaps into the given filename.
 *
 * @param keymaps The keymaps that should be saved to file.
 * @param filename The file where the keymaps should be serializes to.
 * @return True if the saving has succeeded, false if the file opening has
 * failed.
 */
bool tkbc_save_keymaps_to_file(Key_Maps keymaps, const char *filename) {
    FILE *file = fopen(filename, "wb");
    if (file == NULL) {
        tkbc_fprintf(stderr, "ERROR", "%s:%d:%s\n", __FILE__, __LINE__, strerror(errno));
        return false;
    }
    for (size_t i = 0; i < keymaps.count; ++i) {
        fprintf(file, "%d %d %d %d\n", keymaps.elements[i].hash, keymaps.elements[i].mod_key,
                keymaps.elements[i].selection_key, keymaps.elements[i].key);
    }

    fclose(file);
    return true;
}

/**
 * @brief The function can be used to set the initial default keymaps.
 *
 * @param keymaps The keymaps where the internal default storage should be
 * assigned to.
 */
void tkbc_init_keymaps_defaults(Key_Maps *keymaps) {
    for (size_t i = 0; i < ARRAY_LENGTH(default_keymaps); ++i) {
        tkbc_dap(keymaps, default_keymaps[i]);
    }
    tkbc_setup_keymaps_strs(keymaps);
}

/**
 * @brief The function that can be used to set or reset the given keymaps to the
 * default values.
 *
 * @param keymaps The keymaps pointer where the values should be restored to the
 * default ones.
 */
void tkbc_set_keymaps_defaults(Key_Maps *keymaps) {
    size_t default_keymaps_count = ARRAY_LENGTH(default_keymaps);
    assert(keymaps->count == default_keymaps_count);
    for (size_t i = 0; i < default_keymaps_count; ++i) {
        for (size_t j = 0; j < keymaps->count; ++j) {
            if (keymaps->elements[j].hash == default_keymaps[i].hash) {
                keymaps->elements[j].mod_key = default_keymaps[i].mod_key;
                keymaps->elements[j].selection_key = default_keymaps[i].selection_key;
                keymaps->elements[j].key = default_keymaps[i].key;
            }
        }
    }
    tkbc_setup_keymaps_strs(keymaps);
}

/**
 * @brief The function sets the corresponding string representations to
 * according to the current keymap values.
 *
 * @param keymaps The keymaps pointer where string values should be updated.
 */
void tkbc_setup_keymaps_strs(Key_Maps *keymaps) {
    for (size_t i = 0; i < keymaps->count; ++i) {
        keymaps->elements[i].mod_key_str = tkbc_key_to_str(keymaps->elements[i].mod_key);
        keymaps->elements[i].selection_key_str = tkbc_key_to_str(keymaps->elements[i].selection_key);
        keymaps->elements[i].key_str = tkbc_key_to_str(keymaps->elements[i].key);
    }
}

/**
 * @brief The function returns the integer representation of the key that
 * corresponds to the provided hash value.
 *
 * @param keymaps The keymaps where the key value is stored.
 * @param hash The hash value that represents the key.
 * @return The to the hash value corresponding key or 0 if the key is not found.
 */
int tkbc_hash_to_key(Key_Maps keymaps, int hash) {
    for (size_t i = 0; i < keymaps.count; ++i) {
        if (hash == keymaps.elements[i].hash) {
            return keymaps.elements[i].key;
        }
    }
    return 0;
}

/**
 * @brief The function can be used to get the complete keymap structure given
 * the corresponding hash value out of the provided keymaps.
 *
 * @param keymaps The keymaps where the key value is stored.
 * @param hash The hash value that represents the key.
 * @return The keymap structure that stores the related key codes for the given
 * hash. If the keymap is not found via the hash a zeroed out structure is
 * returned. Easily detectable by comparing the provided hash with zero.
 */
Key_Map tkbc_hash_to_keymap(Key_Maps keymaps, int hash) {
    for (size_t i = 0; i < keymaps.count; ++i) {
        if (hash == keymaps.elements[i].hash) {
            return keymaps.elements[i];
        }
    }
    return (Key_Map){0};
}

/**
 * @brief The function can be used to get the string representation for a given
 * key.
 *
 * @param key The integer representation of a key.
 * @return The string representation if the key if known or memory is allocated
 * to proved a string representation of the given number. This memory should be
 * freed by the caller, because the case is so unusual that it should not force
 * the caller to provide a buffer for every call of this function.
 */
const char *tkbc_key_to_str(int key) {
    switch (key) {
    case KEY_NULL:  // Key: NULL, used for no key pressed
        return "null";
    // Alphanumeric keys
    case KEY_APOSTROPHE:  // Key: '
        return "apostrophe";
    case KEY_COMMA:  // Key: ,
        return "comma";
    case KEY_MINUS:  // Key: -
        return "minus";
    case KEY_PERIOD:  // Key: .
        return "period";
    case KEY_SLASH:  // Key: /
        return "slash";
    case KEY_ZERO:  // Key: 0
        return "zero";
    case KEY_ONE:  // Key: 1
        return "one";
    case KEY_TWO:  // Key: 2
        return "two";
    case KEY_THREE:  // Key: 3
        return "three";
    case KEY_FOUR:  // Key: 4
        return "four";
    case KEY_FIVE:  // Key: 5
        return "five";
    case KEY_SIX:  // Key: 6
        return "six";
    case KEY_SEVEN:  // Key: 7
        return "seven";
    case KEY_EIGHT:  // Key: 8
        return "eight";
    case KEY_NINE:  // Key: 9
        return "nine";
    case KEY_SEMICOLON:  // Key: ;
        return "semicolon";
    case KEY_EQUAL:  // Key: =
        return "equal";
    case KEY_A:  // Key: A | a
    case KEY_B:  // Key: B | b
    case KEY_C:  // Key: C | c
    case KEY_D:  // Key: D | d
    case KEY_E:  // Key: E | e
    case KEY_F:  // Key: F | f
    case KEY_G:  // Key: G | g
    case KEY_H:  // Key: H | h
    case KEY_I:  // Key: I | i
    case KEY_J:  // Key: J | j
    case KEY_K:  // Key: K | k
    case KEY_L:  // Key: L | l
    case KEY_M:  // Key: M | m
    case KEY_N:  // Key: N | n
    case KEY_O:  // Key: O | o
    case KEY_P:  // Key: P | p
    case KEY_Q:  // Key: Q | q
    case KEY_R:  // Key: R | r
    case KEY_S:  // Key: S | s
    case KEY_T:  // Key: T | t
    case KEY_U:  // Key: U | u
    case KEY_V:  // Key: V | v
    case KEY_W:  // Key: W | w
    case KEY_X:  // Key: X | x
    case KEY_Y:  // Key: Y | y
    case KEY_Z: {  // Key: Z | z
        const char *name = GetKeyName(key);
        if (name && name[0] != '\0') {
            return name;
        }
        // Fallback to US layout names.
        static const char *us[] = {"a","b","c","d","e","f","g","h","i","j","k","l","m",
                                   "n","o","p","q","r","s","t","u","v","w","x","y","z"};
        return us[key - KEY_A];
    }
    case KEY_LEFT_BRACKET:  // Key: [
        return "left_bracket";
    case KEY_BACKSLASH:  // Key: '\'
        return "backslash";
    case KEY_RIGHT_BRACKET:  // Key: ]
        return "right_bracket";
    case KEY_GRAVE:  // Key: `
        return "grave";
    // Function keys
    case KEY_SPACE:  // Key: Space
        return "space";
    case KEY_ESCAPE:  // Key: Esc
        return "escape";
    case KEY_ENTER:  // Key: Enter
        return "enter";
    case KEY_TAB:  // Key: Tab
        return "tab";
    case KEY_BACKSPACE:  // Key: Backspace
        return "backspace";
    case KEY_INSERT:  // Key: Ins
        return "insert";
    case KEY_DELETE:  // Key: Del
        return "delete";
    case KEY_RIGHT:  // Key: Cursor right
        return "right";
    case KEY_LEFT:  // Key: Cursor left
        return "left";
    case KEY_DOWN:  // Key: Cursor down
        return "down";
    case KEY_UP:  // Key: Cursor up
        return "up";
    case KEY_PAGE_UP:  // Key: Page up
        return "page_up";
    case KEY_PAGE_DOWN:  // Key: Page down
        return "page_down";
    case KEY_HOME:  // Key: Home
        return "home";
    case KEY_END:  // Key: End
        return "end";
    case KEY_CAPS_LOCK:  // Key: Caps lock
        return "caps_lock";
    case KEY_SCROLL_LOCK:  // Key: Scroll down
        return "scroll_lock";
    case KEY_NUM_LOCK:  // Key: Num lock
        return "num_lock";
    case KEY_PRINT_SCREEN:  // Key: Print screen
        return "print_screen";
    case KEY_PAUSE:  // Key: Pause
        return "pause";
    case KEY_F1:  // Key: F1
        return "f1";
    case KEY_F2:  // Key: F2
        return "f2";
    case KEY_F3:  // Key: F3
        return "f3";
    case KEY_F4:  // Key: F4
        return "f4";
    case KEY_F5:  // Key: F5
        return "f5";
    case KEY_F6:  // Key: F6
        return "f6";
    case KEY_F7:  // Key: F7
        return "f7";
    case KEY_F8:  // Key: F8
        return "f8";
    case KEY_F9:  // Key: F9
        return "f9";
    case KEY_F10:  // Key: F10
        return "f10";
    case KEY_F11:  // Key: F11
        return "f11";
    case KEY_F12:  // Key: F12
        return "f12";
    case KEY_LEFT_SHIFT:  // Key: Shift left
        return "left_shift";
    case KEY_LEFT_CONTROL:  // Key: Control left
        return "left_control";
    case KEY_LEFT_ALT:  // Key: Alt left
        return "left_alt";
    case KEY_LEFT_SUPER:  // Key: Super left
        return "left_super";
    case KEY_RIGHT_SHIFT:  // Key: Shift right
        return "right_shift";
    case KEY_RIGHT_CONTROL:  // Key: Control right
        return "right_control";
    case KEY_RIGHT_ALT:  // Key: Alt right
        return "right_alt";
    case KEY_RIGHT_SUPER:  // Key: Super right
        return "right_super";
    case KEY_KB_MENU:  // Key: KB menu
        return "kb_menu";
    // Keypad keys
    case KEY_KP_0:  // Key: Keypad 0
        return "kp_0";
    case KEY_KP_1:  // Key: Keypad 1
        return "kp_1";
    case KEY_KP_2:  // Key: Keypad 2
        return "kp_2";
    case KEY_KP_3:  // Key: Keypad 3
        return "kp_3";
    case KEY_KP_4:  // Key: Keypad 4
        return "kp_4";
    case KEY_KP_5:  // Key: Keypad 5
        return "kp_5";
    case KEY_KP_6:  // Key: Keypad 6
        return "kp_6";
    case KEY_KP_7:  // Key: Keypad 7
        return "kp_7";
    case KEY_KP_8:  // Key: Keypad 8
        return "kp_8";
    case KEY_KP_9:  // Key: Keypad 9
        return "kp_9";
    case KEY_KP_DECIMAL:  // Key: Keypad .
        return "kp_decimal";
    case KEY_KP_DIVIDE:  // Key: Keypad /
        return "kp_divide";
    case KEY_KP_MULTIPLY:  // Key: Keypad *
        return "kp_multiply";
    case KEY_KP_SUBTRACT:  // Key: Keypad -
        return "kp_subtract";
    case KEY_KP_ADD:  // Key: Keypad +
        return "kp_add";
    case KEY_KP_ENTER:  // Key: Keypad Enter
        return "kp_enter";
    case KEY_KP_EQUAL:  // Key: Keypad =
        return "kp_equal";
    // Android key buttons
    case KEY_BACK:  // Key: Android back button
        return "back";
    case KEY_MENU:  // Key: Android menu button
        return "menu";
    case KEY_VOLUME_UP:  // Key: Android volume up button
        return "volume_up";
    case KEY_VOLUME_DOWN:  // Key: Android volume down button
        return "volume_down";
    case 161:  // GLFW_KEY_WORLD_1
    case 162: {  // GLFW_KEY_WORLD_2
        const char *name = GetKeyName(key);
        if (name && name[0] != '\0') {
            return name;
        }
        return key == 161 ? "world_1" : "world_2";
    }
    default: {
        const char *name = GetKeyName(key);
        if (name && name[0] != '\0') {
            return name;
        }
        // This leaks memory.
        char *buffer = malloc(sizeof(int));
        sprintf(buffer, "%d", key);
        return buffer;
    }
    }
}

/**
 * @brief Checks if a key is in the given mode state, also checking its
 * left/right counterpart if it is a modifier key (Ctrl/Shift).
 *
 * @param key The key to check.
 * @param mode The mode to check against (DOWN, PRESSED, UP, RELEASED).
 * @return True if the key is in the given mode state, otherwise false.
 */
bool tkbc_check_key(int key, Key_Mode mode) {
    bool result = false;
    bool check = false;
    if (key == KEY_LEFT_SHIFT) {
        result = tkbc_check_key(KEY_RIGHT_SHIFT, mode);
    }
    if (key == KEY_LEFT_CONTROL) {
        result = tkbc_check_key(KEY_RIGHT_CONTROL, mode);
    }

    switch (mode) {
    case MODE_DOWN: check = IsKeyDown(key); break;
    case MODE_PRESSED: check = IsKeyPressed(key); break;
    case MODE_UP: check = IsKeyUp(key); break;
    case MODE_RELEASED: check = IsKeyReleased(key); break;
    case MODE_PRESSED_REPEAT: check = IsKeyPressed(key) || IsKeyPressedRepeat(key); break;
    case MODE_NULL:
    default: return false;
    }

    if (!result) {
        result = check;
    }
    return result;
}

/**
 * @brief Checks a keymap against a given configuration and key selection
 * option.
 *
 * @param keymap The keymap to check.
 * @param cfg The key map check configuration.
 * @param kso The key selection option bitmask.
 * @return True if the keymap matches the configuration, otherwise false.
 */
bool tkbc_check_keymap(Key_Map keymap, Key_Map_Check_Config cfg, int kso) {
    bool key_check = false;
    bool selection_check = false;
    bool mod_check = false;
    bool has_key = false;
    bool has_selection = false;
    bool has_mod = false;

    if (keymap.key && (kso & KEY) && (cfg.key != MODE_NULL)) {
        key_check = tkbc_check_key(keymap.key, cfg.key);
        has_key = true;
    }

    if (keymap.selection_key && (kso & SELECTION_KEY) && (cfg.selection_key != MODE_NULL)) {
        selection_check = tkbc_check_key(keymap.selection_key, cfg.selection_key);
        has_selection = true;
    }

    if (keymap.mod_key && (kso & MOD_KEY) && (cfg.mod_key != MODE_NULL)) {
        mod_check = tkbc_check_key(keymap.mod_key, cfg.mod_key);
        has_mod = true;
    }

    bool base = false;
    if (has_key && has_selection) {
        base = cfg.is_or ? (key_check || selection_check) : (key_check && selection_check);
    } else if (has_key) {
        base = key_check;
    } else if (has_selection) {
        base = selection_check;
    }

    if (has_mod) {
        return (has_key || has_selection) ? (base && mod_check) : mod_check;
    }

    return base;
}

/**
 * @brief Checks a keymap against all key options.
 *
 * @param keymap The keymap to check.
 * @param cfg The key map check configuration.
 * @return True if the keymap matches the full configuration, otherwise false.
 */
bool tkbc_check_keymap_full(Key_Map keymap, Key_Map_Check_Config cfg) {
    return tkbc_check_keymap(keymap, cfg, KEY | MOD_KEY | SELECTION_KEY);
}

/**
 * @brief Looks up a keymap by hash and checks it against a configuration.
 *
 * @param keymaps The keymaps collection.
 * @param hash The hash key to look up the keymap.
 * @param cfg The key map check configuration.
 * @param kso The key selection option bitmask.
 * @return True if the resolved keymap matches, otherwise false.
 */
bool tkbc_check_keymaps(Key_Maps keymaps, int hash, Key_Map_Check_Config cfg, int kso) {
    Key_Map keymap = tkbc_hash_to_keymap(keymaps, hash);
    return tkbc_check_keymap(keymap, cfg, kso);
}

/**
 * @brief Looks up a keymap by hash and checks it against all key options.
 *
 * @param keymaps The keymaps collection.
 * @param hash The hash key to look up the keymap.
 * @param cfg The key map check configuration.
 * @return True if the resolved keymap matches the full configuration, otherwise
 * false,
 */
bool tkbc_check_keymaps_full(Key_Maps keymaps, int hash, Key_Map_Check_Config cfg) {
    return tkbc_check_keymaps(keymaps, hash, cfg, KEY | MOD_KEY | SELECTION_KEY);
}

/**
 * @brief Deletes the selected text range of an input. The cursor is moved to
 * the start of the former selection.
 *
 * @param input The input that holds the selected text.
 */
bool tkbc_is_word_boundary(unsigned char c) {
    if (c >= 128) {
        // UTF-8 multibyte bytes are treated as word characters so layout-local
        // names (e.g. umlauts from GetKeyName) are not split.
        return false;
    }
    return isspace(c) || ispunct(c);
}

/**
 * @brief Returns the smallest of three integer values.
 *
 * @param a The first value.
 * @param b The second value.
 * @param c The third value.
 * @return The smallest of the three values.
 */
static int tkbc_min3(int a, int b, int c) {
    int m = a < b ? a : b;
    return m < c ? m : c;
}

/**
 * @brief Computes the Levenshtein edit distance between two strings.
 *
 * @param s1 The first string.
 * @param s2 The second string.
 * @param case_insensitive Whether characters are compared case-insensitively.
 * @param space The allocator used for the temporary distance rows.
 * @return The edit distance, or -1 on allocation failure or when both strings
 * are NULL.
 */
int tkbc_levenshtein(const char *s1, const char *s2, bool case_insensitive, Space *space) {
    if (!s1) {
        return s2 ? (int) strlen(s2) : -1;
    }
    if (!s2) {
        return s1 ? (int) strlen(s1) : -1;
    }

    size_t len_s1 = strlen(s1), len_s2 = strlen(s2);
    int *prev = space_malloc(space, (len_s2 + 1) * sizeof(*prev));
    int *curr = space_malloc(space, (len_s2 + 1) * sizeof(*curr));
    if (!prev || !curr) {
        free(prev);
        free(curr);
        return -1;
    }

    for (size_t j = 0; j <= len_s2; ++j) prev[j] = (int) j;

    for (size_t i = 1; i <= len_s1; ++i) {
        curr[0] = (int) i;
        for (size_t j = 1; j <= len_s2; ++j) {
            int cost;
            if (case_insensitive) {
                cost = (tolower(s1[i - 1]) == tolower(s2[j - 1])) ? 0 : 1;
            } else {
                cost = (s1[i - 1] == s2[j - 1]) ? 0 : 1;
            }

            curr[j] = tkbc_min3(prev[j] + 1,          // deletion
                                curr[j - 1] + 1,      // insertion
                                prev[j - 1] + cost);  // substitution
        }
        int *tmp = prev;
        prev = curr;
        curr = tmp;
    }

    int dist = prev[len_s2];
    return dist;
}

/**
 * @brief Computes the smallest Levenshtein distance between the needle and any
 * word of the given text.
 *
 * @param str The text that gets split into words at word boundaries.
 * @param needle The search term.
 * @param case_insensitive Whether characters are compared case-insensitively.
 * @param space The allocator used for the temporary word buffer.
 * @return The smallest distance found, or -1 on allocation failure or when
 * both inputs are NULL.
 */
int tkbc_search_subwords_int_text(const char *str, const char *needle, bool case_insensitive, Space *space) {
    if (!str) {
        return needle ? (int) strlen(needle) : -1;
    }
    if (!needle) {
        return str ? (int) strlen(str) : -1;
    }

    int n = strlen(str);
    int result = INT_MAX;
    int distance = INT_MAX;
    int needle_len = strlen(needle);
    distance = result = needle_len < n ? n : needle_len;

    char *base = space_malloc(space, (n + 1) * sizeof(*base));
    if (!base) {
        return -1;
    }
    memcpy(base, str, n + 1);

    const char *first = base;
    char *last = base;

    for (;;) {
        while (*last && !tkbc_is_word_boundary(*last) && last++);

        bool at_end = (*last == '\0');
        *last = 0;

        // Skip empty tokens produced by leading, trailing or repeated spaces.
        if (first < last) {
            distance = tkbc_levenshtein(first, needle, case_insensitive, space);
            result = result < distance ? result : distance;
        }

        if (at_end) {
            break;
        }
        first = ++last;
    }

    return result;
}

/**
 * @brief Computes how well a keymap matches the given search needle by taking
 * the smallest distance over its description, key and modifier strings.
 *
 * @param km The keymap that gets checked.
 * @param needle The search term.
 * @param case_insensitive Whether characters are compared case-insensitively.
 * @param space The allocator used for temporary search data.
 * @return The smallest distance found, or -1 on allocation failure.
 */
int tkbc_search_in_keymap(Key_Map *km, const char *needle, bool case_insensitive, Space *space) {
    int result = INT_MAX;
    int distance = INT_MAX;

    distance = tkbc_levenshtein(km->description, needle, case_insensitive, space);
    result = result < distance ? result : distance;

    distance = tkbc_search_subwords_int_text(km->description, needle, case_insensitive, space);
    result = result < distance ? result : distance;

    distance = tkbc_levenshtein(km->key_str, needle, case_insensitive, space);
    result = result < distance ? result : distance;
    distance = tkbc_levenshtein(km->mod_key_str, needle, case_insensitive, space);
    result = result < distance ? result : distance;
    distance = tkbc_levenshtein(km->selection_key_str, needle, case_insensitive, space);
    result = result < distance ? result : distance;
    return result;
}

/**
 * @brief qsort comparator that orders keymaps by ascending search distance.
 *
 * @param a Pointer to the first keymap.
 * @param b Pointer to the second keymap.
 * @return A negative value, zero or a positive value when the first keymap is
 * closer, equally close or farther away than the second one.
 */
static int sort_keymaps_by_search_distance(const void *a, const void *b) {
    const Key_Map *aa = a;
    const Key_Map *bb = b;
    return aa->search_distance - bb->search_distance;
}

/**
 * @brief Computes the search distance of every keymap, marks far matches as
 * excluded and sorts the collection by distance.
 *
 * @param keymaps The keymap collection that gets updated and sorted.
 * @param needle The search term.
 * @param case_insensitive Whether characters are compared case-insensitively.
 * @param space The allocator used for temporary search data.
 */
void tkbc_search_in_keymaps(Key_Maps *keymaps, const char *needle, bool case_insensitive, Space *space) {
    const int max_difference = 2;
    for (size_t i = 0; i < keymaps->count; ++i) {
        Key_Map *km = &keymaps->elements[i];
        int distance = tkbc_search_in_keymap(km, needle, case_insensitive, space);
        assert(distance != -1);
        km->search_excluded = distance > max_difference;
        km->search_distance = distance;
        space_reset_tspace();
    }

    qsort(keymaps->elements, keymaps->count, sizeof(*keymaps->elements), &sort_keymaps_by_search_distance);
}
