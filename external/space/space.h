#ifndef SPACE_H_
#define SPACE_H_

#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef thread_local
#define thread_local _Thread_local
#endif

#ifdef NDEBUG
#undef SPACE_DEBUGGER
#endif

#define SPACE_METHOD_MALLOC (0x10)
#define SPACE_METHOD_MMAP (0x20)
#define SPACE_METHOD_VIRTUAL_ALLOC (0x40)

#ifndef SPACE_ALLOC_METHOD
#define SPACE_ALLOC_METHOD (SPACE_METHOD_MALLOC)
// #define SPACE_ALLOC_METHOD (SPACE_METHOD_MMAP)
// #define SPACE_ALLOC_METHOD (SPACE_METHOD_MALLOC | SPACE_METHOD_MMAP)
// #define SPACE_ALLOC_METHOD (SPACE_METHOD_MALLOC | SPACE_METHOD_VIRTUAL_ALLOC)
#endif

#ifndef SPACE_ALLOC_METHOD_DEFAULT
#if SPACE_ALLOC_METHOD & SPACE_METHOD_MALLOC
#define SPACE_ALLOC_METHOD_DEFAULT SPACE_METHOD_MALLOC
#elif SPACE_ALLOC_METHOD & SPACE_METHOD_MMAP
#define SPACE_ALLOC_METHOD_DEFAULT SPACE_METHOD_MMAP
#elif SPACE_ALLOC_METHOD & SPACE_METHOD_VIRTUAL_ALLOC
#ifdef _WIN32
#define SPACE_ALLOC_METHOD_DEFAULT SPACE_METHOD_VIRTUAL_ALLOC
#else
#define SPACE_ALLOC_METHOD -1
#endif
#else
#define SPACE_ALLOC_METHOD_DEFAULT -1
#endif
#endif  // SPACE_ALLOC_METHOD_DEFAULT
//
//
//
#if SPACE_ALLOC_METHOD & SPACE_METHOD_MALLOC
#include <stdlib.h>
#endif

#if SPACE_ALLOC_METHOD & SPACE_METHOD_MMAP
#include <sys/mman.h>
#endif

#if SPACE_ALLOC_METHOD & SPACE_METHOD_VIRTUAL_ALLOC
#ifdef _WIN32

#ifndef SPACE_DO_NOT_INCLUDE_WINDOWS_H_NOW
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#else
#undef SPACE_ALLOC_METHOD
#define SPACE_ALLOC_METHOD -1
#endif
#endif

#ifndef SPACE_ALLOC_METHOD
#error "No valid alloc method"
#endif

#if (SPACE_ALLOC_METHOD & SPACE_METHOD_MMAP) && (SPACE_ALLOC_METHOD & SPACE_METHOD_VIRTUAL_ALLOC)
#warning "Are you sure you are on Windows and POSIX at the same time?"
#endif

#ifndef SPACEDECL
#define SPACEDECL static inline
#endif  // SPACEDECL

#ifndef SPACEDEF
#define SPACEDEF static inline
#endif  // SPACEDEF

typedef struct Planet Planet;
struct Planet {
    void *elements;
    size_t count;
    size_t capacity;
    size_t id;
};  // 32 Bytes

typedef struct Big_Planet Big_Planet;
struct Big_Planet {
    Planet planet;
    Big_Planet *prev;
    Big_Planet *next;
};  // 48 Bytes

// MEMORY layout operations
#define SPACE_MEMORY_DOUBLE_LINKED_LIST (0x10)
#define SPACE_MEMORY_DYNAMIC_ARRAY (0x20)
#define SPACE_MEMORY_STUCT_OF_ARRAYS (0x40)

#ifndef SPACE_MEMORY_LAYOUT_METHOD
#define SPACE_MEMORY_LAYOUT_METHOD                                                                                     \
    (SPACE_MEMORY_DOUBLE_LINKED_LIST | SPACE_MEMORY_DYNAMIC_ARRAY | SPACE_MEMORY_STUCT_OF_ARRAYS)

#endif

#ifndef SPACE_MEMORY_LAYOUT_METHOD_DEFAULT
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
#define SPACE_MEMORY_LAYOUT_METHOD_DEFAULT SPACE_MEMORY_DOUBLE_LINKED_LIST
#elif SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
#define SPACE_MEMORY_LAYOUT_METHOD_DEFAULT SPACE_MEMORY_DYNAMIC_ARRAY
#elif SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
#define SPACE_MEMORY_LAYOUT_METHOD_DEFAULT SPACE_MEMORY_STUCT_OF_ARRAYS
#else
#define SPACE_MEMORY_LAYOUT_METHOD_DEFAULT -1
#endif
#endif

#ifndef SPACE_MEMORY_LAYOUT_METHOD
#error "No valid memory layout method"
#endif

#if SPACE_MEMORY_LAYOUT_METHOD_DEFAULT == -1
#error "No valid default memory layout method could be set! Possible wrong value for SPACE_MEMORY_LAYOUT_METHOD"
#endif

// Forward declaration to allow others to declare it without including the file a the current time. This can be useful
// for shared library situations.
typedef struct Space Space;

struct Space {
    union {
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
        Big_Planet *sun;
#endif

#if SPACE_MEMORY_LAYOUT_METHOD & (SPACE_MEMORY_DYNAMIC_ARRAY | SPACE_MEMORY_STUCT_OF_ARRAYS)
        struct {
            union {
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
                Planet *elements;
#endif

#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
                struct {
                    void **planet_elements;
                    size_t *planet_counts;
                    size_t *planet_capacitys;
                    size_t *planet_ids;
                };
#endif
            };

            size_t capacity;
        };
#endif
    };

    size_t count;

    size_t id_counter;
    unsigned int init_size;  // This is intentionally just an INT to save bytes in the structure.
    unsigned char alloc_method;
    unsigned char memory_layout;
#ifdef SPACE_DEBUGGER
    unsigned char was_freed;
    size_t last_count;
    size_t last_capacity;
    size_t debug_id;

    size_t line_of_first_call;
    const char *file_of_first_call;
#endif  // SPACE_DEBUGGER
};  // 64 Bytes

typedef struct {
    Space *elements;
    size_t count;
    size_t capacity;
} Spaces;

SPACEDECL bool space_init_planet(Space *space, size_t size_in_bytes, Planet *planet);
SPACEDECL void space_free_planet(Space *space, Planet planet);
SPACEDECL void space_free_planet_optional_freeing_data(Space *space, Planet planet, bool free_data);
SPACEDECL void space_free_space(Space *space);
SPACEDECL void space_free_space_internals_without_freeing_data(Space *space);

SPACEDECL void space_reset_planet(Space *space, Planet *planet);
SPACEDECL bool space_reset_planet_id(Space *space, size_t id);

// WARNING: Dangerous to use:
// These functions sets the pointer to NULL so memory ownership is passed to
// the caller. That means the caller should free the allocated data.
SPACEDECL void space_reset_planet_and_zero(Space *space, Planet *planet);
SPACEDECL bool space_reset_planet_and_zero_id(Space *space, size_t id);
SPACEDECL void space_reset_space_and_zero(Space *space);

SPACEDECL void space_reset_space(Space *space);

SPACEDECL void *space_malloc_fl(const char *file, const size_t line, Space *space, size_t size_in_bytes);
SPACEDECL void *space_calloc_fl(const char *file, const size_t line, Space *space, size_t nmemb, size_t size);
SPACEDECL void *space_realloc_fl(const char *file, const size_t line, Space *space, void *ptr, size_t old_size,
                                 size_t new_size);
#define space_malloc(space, size_in_bytes) space_malloc_fl(__FILE__, __LINE__, space, size_in_bytes)
#define space_calloc(space, nmemb, size) space_calloc_fl(__FILE__, __LINE__, space, nmemb, size)
#define space_realloc(space, ptr, old_size, new_size)                                                                  \
    space_realloc_fl(__FILE__, __LINE__, space, ptr, old_size, new_size)

SPACEDECL void *space_alloc_planetid_impl(const char *file, const size_t line, Space *space, size_t size_in_bytes,
                                          size_t *planet_id, bool force_new_planet, bool called_from_debuger);
#define space_alloc_planetid_fl(file, line, space, size_in_bytes, planet_id, force_new_planet)                         \
    space_alloc_planetid_impl(file, line, space, size_in_bytes, planet_id, force_new_planet, false)
#define space_alloc_planetid(space, size_in_bytes, planet_id, force_new_planet)                                        \
    space_alloc_planetid_fl(__FILE__, __LINE__, space, size_in_bytes, planet_id, force_new_planet)

SPACEDECL void *space_malloc_planetid_fl(const char *file, const size_t line, Space *space, size_t size_in_bytes,
                                         size_t *planet_id);
SPACEDECL void *space_calloc_planetid_fl(const char *file, const size_t line, Space *space, size_t nmemb, size_t size,
                                         size_t *planet_id);
SPACEDECL void *space_realloc_planetid_fl(const char *file, const size_t line, Space *space, void *ptr, size_t old_size,
                                          size_t new_size, size_t *planet_id);
#define space_malloc_planetid(space, size_in_bytes, planet_id)                                                         \
    space_malloc_planetid_fl(__FILE__, __LINE__, space, size_in_bytes, planet_id)
#define space_calloc_planetid(space, nmemb, size, planet_id)                                                           \
    space_calloc_planetid_fl(__FILE__, __LINE__, space, nmemb, size, planet_id)
#define space_realloc_planetid(space, ptr, old_size, new_size, planet_id)                                              \
    space_realloc_planetid_fl(__FILE__, __LINE__, space, ptr, old_size, new_size, planet_id)

SPACEDECL void *space_malloc_force_new_planet_fl(const char *file, const size_t line, Space *space,
                                                 size_t size_in_bytes);
SPACEDECL void *space_calloc_force_new_planet_fl(const char *file, const size_t line, Space *space, size_t nmemb,
                                                 size_t size);
SPACEDECL void *space_realloc_force_new_planet_fl(const char *file, const size_t line, Space *space, void *ptr,
                                                  size_t old_size, size_t new_size);
#define space_malloc_force_new_planet(space, size_in_bytes)                                                            \
    space_malloc_force_new_planet_fl(__FILE__, __LINE__, space, size_in_bytes)
#define space_calloc_force_new_planet(space, nmemb, size)                                                              \
    space_calloc_force_new_planet_fl(__FILE__, __LINE__, space, nmemb, size)
#define space_realloc_force_new_planet(space, ptr, old_size, new_size)                                                 \
    space_realloc_force_new_planet_fl(__FILE__, __LINE__, space, ptr, old_size, new_size)

SPACEDECL void *space_malloc_planetid_force_new_planet_fl(const char *file, const size_t line, Space *space,
                                                          size_t size_in_bytes, size_t *planet_id);
SPACEDECL void *space_calloc_planetid_force_new_planet_fl(const char *file, const size_t line, Space *space,
                                                          size_t nmemb, size_t size, size_t *planet_id);
SPACEDECL void *space_realloc_planetid_force_new_planet_fl(const char *file, const size_t line, Space *space, void *ptr,
                                                           size_t old_size, size_t new_size, size_t *planet_id);
#define space_malloc_planetid_force_new_planet(space, size_in_bytes, planet_id)                                        \
    space_malloc_planetid_force_new_planet_fl(__FILE__, __LINE__, space, size_in_bytes, planet_id)
#define space_calloc_planetid_force_new_planet(space, nmemb, size, planet_id)                                          \
    space_calloc_planetid_force_new_planet_fl(__FILE__, __LINE__, space, nmemb, size, planet_id)
#define space_realloc_planetid_force_new_planet(space, ptr, old_size, new_size, planet_id)                             \
    space_realloc_planetid_force_new_planet_fl(__FILE__, __LINE__, space, ptr, old_size, new_size, planet_id)

SPACEDECL bool space_init_capacity_fl(const char *file, const size_t line, Space *space, size_t size_in_bytes);
SPACEDECL bool space_init_capacity_in_count_plantes_fl(const char *file, const size_t line, Space *space,
                                                       size_t size_in_bytes, size_t count);
#define space_init_capacity(space, size_in_bytes) space_init_capacity_fl(__FILE__, __LINE__, space, size_in_bytes)
#define space_init_capacity_in_count_plantes(space, size_in_bytes, count)                                              \
    space_init_capacity_in_count_plantes_fl(__FILE__, __LINE__, space, size_in_bytes, count)

SPACEDECL size_t space_find_planet_id_from_ptr(Space *space, void *ptr);
SPACEDECL bool space_find_planet_index_from_planet_id(Space *space, size_t planet_id, size_t *index);
SPACEDECL Planet space_find_planet_from_ptr(Space *space, void *ptr);
SPACEDECL Big_Planet *space_find_big_planet_from_planet_id(Space *space, size_t planet_id);
SPACEDECL bool space_try_to_expand_in_place(Space *space, void *ptr, size_t old_size, size_t new_size,
                                            size_t *planet_id);
SPACEDECL bool space__set_new_count_for_planet(Space *space, size_t new_count, size_t planet_id);

typedef struct {
    size_t planet_count;
    size_t allocated_capacity;
    size_t allocated_count;
} Space_Report;

SPACEDECL bool space_report_allocations(Space *space, Space_Report *report);

#ifndef SPACE_DAP_CAP
#define SPACE_DAP_CAP 64
#endif

#ifndef SPACE_PLANET_MIN_SIZE
#define SPACE_PLANET_MIN_SIZE (4 * 1024)  // getpagesize() is not cross-platform
#endif

#define space_dap_impl(space, realloc_function, dynamic_array, element)                                                \
    do {                                                                                                               \
        if ((dynamic_array)->capacity <= (dynamic_array)->count) {                                                     \
            size_t old_capacity = (dynamic_array)->capacity;                                                           \
            if ((dynamic_array)->capacity == 0)                                                                        \
                (dynamic_array)->capacity = SPACE_DAP_CAP;                                                             \
            else                                                                                                       \
                (dynamic_array)->capacity = (dynamic_array)->capacity * 2;                                             \
                                                                                                                       \
            (dynamic_array)->elements = realloc_function(                                                              \
                (space), (dynamic_array)->elements, sizeof(*(dynamic_array)->elements) * old_capacity,                 \
                sizeof(*(dynamic_array)->elements) * (dynamic_array)->capacity);                                       \
                                                                                                                       \
            if ((dynamic_array)->elements == NULL) {                                                                   \
                fprintf(stderr, "The allocation for the dynamic array has failed in: %s: %d\n", __FILE__, __LINE__);   \
                abort();                                                                                               \
            }                                                                                                          \
        }                                                                                                              \
                                                                                                                       \
        (dynamic_array)->elements[(dynamic_array)->count] = (element);                                                 \
        (dynamic_array)->count = (dynamic_array)->count + 1;                                                           \
    } while (0)

#define space_dapc_impl(space, realloc_function, dynamic_array, new_elements, new_elements_count)                      \
    do {                                                                                                               \
        if ((new_elements) != NULL) {                                                                                  \
            if ((dynamic_array)->capacity < (dynamic_array)->count + new_elements_count) {                             \
                size_t old_capacity = (dynamic_array)->capacity;                                                       \
                if ((dynamic_array)->capacity == 0) {                                                                  \
                    (dynamic_array)->capacity = SPACE_DAP_CAP;                                                         \
                }                                                                                                      \
                while ((dynamic_array)->capacity < (dynamic_array)->count + new_elements_count) {                      \
                    (dynamic_array)->capacity = (dynamic_array)->capacity * 2;                                         \
                }                                                                                                      \
                (dynamic_array)->elements = realloc_function(                                                          \
                    (space), (dynamic_array)->elements, sizeof(*(dynamic_array)->elements) * old_capacity,             \
                    sizeof(*(dynamic_array)->elements) * (dynamic_array)->capacity);                                   \
                if ((dynamic_array)->elements == NULL) {                                                               \
                    fprintf(stderr, "The allocation for the dynamic array has failed in: %s: %d\n", __FILE__,          \
                            __LINE__);                                                                                 \
                    abort();                                                                                           \
                }                                                                                                      \
            }                                                                                                          \
            memcpy((dynamic_array)->elements + (dynamic_array)->count, (new_elements),                                 \
                   sizeof(*(dynamic_array)->elements) * (new_elements_count));                                         \
            (dynamic_array)->count = (dynamic_array)->count + new_elements_count;                                      \
        }                                                                                                              \
    } while (0)

#define space_dapf_impl(space, realloc_function, dynamic_array, fmt, ...)                                              \
    do {                                                                                                               \
        int n = snprintf(NULL, 0, (fmt), ##__VA_ARGS__);                                                               \
        if (n == -1) {                                                                                                 \
            assert(0 && "snprintf failed!");                                                                           \
        }                                                                                                              \
        n += 1;                                                                                                        \
        if ((dynamic_array)->capacity < (dynamic_array)->count + n) {                                                  \
            size_t old_capacity = (dynamic_array)->capacity;                                                           \
            if ((dynamic_array)->capacity == 0) {                                                                      \
                (dynamic_array)->capacity = SPACE_DAP_CAP;                                                             \
            }                                                                                                          \
            while ((dynamic_array)->capacity < (dynamic_array)->count + n) {                                           \
                (dynamic_array)->capacity = (dynamic_array)->capacity * 2;                                             \
            }                                                                                                          \
            (dynamic_array)->elements = realloc_function(                                                              \
                (space), (dynamic_array)->elements, sizeof(*(dynamic_array)->elements) * old_capacity,                 \
                sizeof(*(dynamic_array)->elements) * (dynamic_array)->capacity);                                       \
            if ((dynamic_array)->elements == NULL) {                                                                   \
                fprintf(stderr, "The allocation for the dynamic array has failed in: %s: %d\n", __FILE__, __LINE__);   \
                abort();                                                                                               \
            }                                                                                                          \
        }                                                                                                              \
                                                                                                                       \
        int err = snprintf((dynamic_array)->elements + (dynamic_array)->count, n, (fmt), ##__VA_ARGS__);               \
        if (err == -1) {                                                                                               \
            assert(0 && "snprintf failed!");                                                                           \
        }                                                                                                              \
        (dynamic_array)->count += err;                                                                                 \
    } while (0)

#define space_dap(space, dynamic_array, element) space_dap_impl(space, space_realloc, dynamic_array, element)

#define space_ndap(space, dynamic_array, element)                                                                      \
    space_dap_impl(space, space_realloc_force_new_planet, dynamic_array, element)

#define space_dapc(space, dynamic_array, new_elements, new_elements_count)                                             \
    space_dapc_impl(space, space_realloc, dynamic_array, new_elements, new_elements_count)

#define space_ndapc(space, dynamic_array, new_elements, new_elements_count)                                            \
    space_dapc_impl(space, space_realloc_force_new_planet, dynamic_array, new_elements, new_elements_count)

#define space_dapf(space, dynamic_array, fmt, ...)                                                                     \
    space_dapf_impl(space, space_realloc, dynamic_array, fmt, ##__VA_ARGS__)

#define space_ndapf(space, dynamic_array, fmt, ...)                                                                    \
    space_dapf_impl(space, space_realloc_force_new_planet, dynamic_array, fmt, ##__VA_ARGS__)

SPACEDECL void *space_printf_fl(const char *file, const size_t line, Space *space, const char *fmt, ...);
SPACEDECL void *space_snprintf_fl(const char *file, const size_t line, Space *space, int n, const char *fmt, ...);
SPACEDECL void *space_catf_fl(const char *file, const size_t line, Space *space, const void *first, size_t first_len,
                              const char *fmt, ...);
SPACEDECL void *space_strcat_fl(const char *file, const size_t line, Space *space, const char *first,
                                const char *second);
SPACEDECL void *space_strdup_fl(const char *file, const size_t line, Space *space, const char *buf);
SPACEDECL void *space_strcpy_fl(const char *file, const size_t line, Space *space, const char *buf);
SPACEDECL void *space_strncpy_fl(const char *file, const size_t line, Space *space, const char *buf, size_t n);
SPACEDECL void *space_stpcpy_fl(const char *file, const size_t line, Space *space, const char *buf);
SPACEDECL void *space_stpncpy_fl(const char *file, const size_t line, Space *space, const char *buf, size_t n);
SPACEDECL void *space_memcpy_fl(const char *file, const size_t line, Space *space, const void *buf, size_t n);
SPACEDECL void *space_memmove_fl(const char *file, const size_t line, Space *space, const void *buf, size_t n);
SPACEDECL void *space_vstrcat_impl_fl(const char *file, const size_t line, Space *space, const char *first, ...);
SPACEDECL void *space_vcat_impl_fl(const char *file, const size_t line, Space *space, ...);

#define space_printf(space, fmt, ...) space_printf_fl(__FILE__, __LINE__, space, fmt, ##__VA_ARGS__)
#define space_snprintf(space, n, fmt, ...) space_snprintf_fl(__FILE__, __LINE__, space, n, fmt, ##__VA_ARGS__)
#define space_catf(space, first, first_len, fmt, ...)                                                                  \
    space_catf_fl(__FILE__, __LINE__, space, first, first_len, fmt, ##__VA_ARGS__)
#define space_strcat(space, first, second) space_strcat_fl(__FILE__, __LINE__, space, first, second)
#define space_strdup(space, buf) space_strdup_fl(__FILE__, __LINE__, space, buf)
#define space_strcpy(space, buf) space_strcpy_fl(__FILE__, __LINE__, space, buf)
#define space_strncpy(space, buf, n) space_strncpy_fl(__FILE__, __LINE__, space, buf, n)
#define space_stpcpy(space, buf) space_stpcpy_fl(__FILE__, __LINE__, space, buf)
#define space_stpncpy(space, buf, n) space_stpncpy_fl(__FILE__, __LINE__, space, buf, n)
#define space_memcpy(space, buf, n) space_memcpy_fl(__FILE__, __LINE__, space, buf, n)
#define space_memmove(space, buf, n) space_memmove_fl(__FILE__, __LINE__, space, buf, n)
#define space_vstrcat_impl(space, first, ...) space_vstrcat_impl_fl(__FILE__, __LINE__, space, first, ##__VA_ARGS__)

#define space_vcat_impl(space, ...) space_vcat_impl_fl(__FILE__, __LINE__, space, ##__VA_ARGS__)

#define space_sprintf(space, fmt, ...) space_printf(space, fmt, ##__VA_ARGS__)
#define space_strcatf(space, first_str, fmt, ...)                                                                      \
    space_catf(space, first_str, first_str ? strlen(first_str) : 0, (fmt), ##__VA_ARGS__)
#define space_vstrcat(space, first, ...) space_vstrcat_impl(space, first, ##__VA_ARGS__, NULL)
#define space_vcat(space, ...) space_vcat_impl(space, ##__VA_ARGS__, NULL)

SPACEDECL bool space__is_ptr_last_allocation_in_planet(Planet p, void *ptr, size_t ptr_size);
SPACEDECL size_t space_align(size_t alignment, size_t value);
SPACEDECL size_t space_align_power2(size_t alignment, size_t value);

// Temporary space allocator =================================================
SPACEDECL Space *space_get_tspace(void);

#define space_free_tspace() space_free_space(space_get_tspace())
#define space_reset_tspace() space_reset_space(space_get_tspace())
#define space_tmalloc(size_in_bytes) space_malloc(space_get_tspace(), size_in_bytes)
#define space_tcalloc(nmemb, size) space_calloc(space_get_tspace(), nmemb, size)
#define space_trealloc(ptr, old_size, new_size) space_realloc(space_get_tspace(), ptr, old_size, new_size)

#define space_talloc_planetid(size_in_bytes, planet_id, force_new_planet)                                              \
    space_alloc_planetid(space_get_tspace(), size_in_bytes, planet_id, force_new_planet)
#define space_tmalloc_planetid(size_in_bytes, planet_id)                                                               \
    space_malloc_planetid(space_get_tspace(), size_in_bytes, planet_id)
#define space_tcalloc_planetid(nmemb, size, planet_id) space_calloc_planetid(space_get_tspace(), nmemb, size, planet_id)
#define space_trealloc_planetid(ptr, old_size, new_size, planet_id)                                                    \
    space_realloc_planetid(space_get_tspace(), ptr, old_size, new_size, planet_id)
#define space_tmalloc_force_new_planet(size_in_bytes) space_malloc_force_new_planet(space_get_tspace(), size_in_bytes)
#define space_tcalloc_force_new_planet(nmemb, size) space_calloc_force_new_planet(space_get_tspace(), nmemb, size)
#define space_trealloc_force_new_planet(ptr, old_size, new_size)                                                       \
    space_realloc_force_new_planet(space_get_tspace(), ptr, old_size, new_size)
#define space_tmalloc_planetid_force_new_planet(size_in_bytes, planet_id)                                              \
    space_malloc_planetid_force_new_planet(space_get_tspace(), size_in_bytes, planet_id)
#define space_tcalloc_planetid_force_new_planet(nmemb, size, planet_id)                                                \
    space_calloc_planetid_force_new_planet(space_get_tspace(), nmemb, size, planet_id)
#define space_trealloc_planetid_force_new_planet(ptr, old_size, new_size, planet_id)                                   \
    space_realloc_planetid_force_new_planet(space_get_tspace(), ptr, old_size, new_size, planet_id)

#define space_tdap(dynamic_array, element) space_dap_impl(space_get_tspace(), space_realloc, dynamic_array, element)
#define space_tndap(dynamic_array, element)                                                                            \
    space_dap_impl(space_get_tspace(), space_realloc_force_new_planet, dynamic_array, element)
#define space_tdapc(dynamic_array, new_elements, new_elements_count)                                                   \
    space_dapc_impl(space_get_tspace(), space_realloc, dynamic_array, new_elements, new_elements_count)
#define space_tndapc(dynamic_array, new_elements, new_elements_count)                                                  \
    space_dapc_impl(space_get_tspace(), space_realloc_force_new_planet, dynamic_array, new_elements, new_elements_count)
#define space_tdapf(dynamic_array, fmt, ...)                                                                           \
    space_dapf_impl(space_get_tspace(), space_realloc, dynamic_array, fmt, ##__VA_ARGS__)
#define space_tndapf(dynamic_array, fmt, ...)                                                                          \
    space_dapf_impl(space_get_tspace(), space_realloc_force_new_planet, dynamic_array, fmt, ##__VA_ARGS__)

#define space_tprintf(fmt, ...) space_printf(space_get_tspace(), fmt, ##__VA_ARGS__)
#define space_tsprintf(fmt, ...) space_sprintf(space_get_tspace(), fmt, ##__VA_ARGS__)
#define space_tsnprintf(n, fmt, ...) space_snprintf(space_get_tspace(), n, fmt, ##__VA_ARGS__)
#define space_tcatf(first, first_len, fmt, ...) space_catf(space_get_tspace(), first, first_len, fmt, ##__VA_ARGS__)
#define space_tstrcat(first, second) space_strcat(space_get_tspace(), first, second)
#define space_tstrdup(buf) space_strdup(space_get_tspace(), buf)
#define space_tstrcpy(buf) space_strcpy(space_get_tspace(), buf)
#define space_tstrncpy(buf, n) space_strncpy(space_get_tspace(), buf, n)
#define space_tstpcpy(buf) space_stpcpy(space_get_tspace(), buf)
#define space_tstpncpy(buf, n) space_stpncpy(space_get_tspace(), buf, n)
#define space_tmemcpy(buf, n) space_memcpy(space_get_tspace(), buf, n)
#define space_tmemmove(buf, n) space_memmove(space_get_tspace(), buf, n)

#define space_tstrcatf(first_str, fmt, ...)                                                                            \
    space_catf(space_get_tspace(), first_str, first_str ? strlen(first_str) : 0, (fmt), ##__VA_ARGS__)
#define space_tvstrcat(first, ...) space_vstrcat_impl(space_get_tspace(), first, ##__VA_ARGS__, NULL)
#define space_tvcat(...) space_vcat_impl(space_get_tspace(), ##__VA_ARGS__, NULL)

// ===========================================================================

#ifdef SPACE_DEBUGGER
SPACEDECL Space *space_get_debug_space(void);
SPACEDECL void space_free_debug_space(void);
SPACEDECL Spaces *space_get_debug_array(void);
SPACEDECL bool space_is_space_known(Spaces debug_array, Space *space);
SPACEDECL bool space_update_debug_array(Spaces *debug_array, Space space);
#endif  // SPACE_DEBUGGER

#endif  // SPACE_H_

// ===========================================================================

#ifdef SPACE_IMPLEMENTATION

#ifdef SPACE_DEBUGGER
SPACEDEF Space *space_get_debug_space(void) {
    thread_local static Space space = {0};
    return &space;
}

SPACEDEF void space_free_debug_space(void) {
    space_free_space(space_get_debug_space());
}

SPACEDEF Spaces *space_get_debug_array(void) {
    thread_local static Spaces debug_array = {0};
    return &debug_array;
}

SPACEDEF bool space_is_space_known(Spaces debug_array, Space *space) {
    for (size_t i = 0; i < debug_array.count; ++i) {
        if (debug_array.elements[i].debug_id == space->debug_id) {
            return true;
        }
    }
    return false;
}

SPACEDEF bool space_update_debug_array(Spaces *debug_array, Space space) {
    if (!debug_array) {
        return false;
    }
    for (size_t i = 0; i < debug_array->count; ++i) {
        if (debug_array->elements[i].debug_id == space.debug_id) {
            debug_array->elements[i] = space;
            return true;
        }
    }
    return false;
}
#endif  // SPACE_DEBUGGER

/**
 * @brief Gets a pointer to the thread-local temporary space allocator.
 *
 * This function returns a static Space instance that can be used for
 * temporary allocations without needing to create and manage a Space
 * structure manually. The temporary space persists across calls and should
 * be reset or freed when no longer needed using space_reset_tspace() or
 * space_free_tspace().
 *
 * @return Pointer to the static temporary Space structure.
 */
SPACEDEF Space *space_get_tspace(void) {
    thread_local static Space space = {0};
    return &space;
}

/**
 * @brief Checks whether a given pointer represents the last allocation in a
 * planet.
 *
 * This internal function determines if a pointer points to the most recently
 * allocated memory block within a planet. This is useful for operations like
 * in-place reallocation or string concatenation that can modify memory
 * directly if the pointer is at the end of the used space.
 *
 * @param p The Planet to check.
 * @param ptr The pointer to verify.
 * @param ptr_size The size of the memory block pointed to by ptr.
 * @return true if ptr is the last allocation in the planet and can be modified
 * in place, false otherwise.
 */
SPACEDEF bool space__is_ptr_last_allocation_in_planet(Planet p, void *ptr, size_t ptr_size) {
    if (!ptr || ptr_size > p.count) {
        return false;
    }
    return (char *) p.elements + p.count - ptr_size == ptr;
}

/**
 * @brief Allocates memory in the space and writes a formatted string into it.
 *
 * This function works similarly to snprintf but allocates memory from
 * the space allocator instead of a static buffer. The formatted string is
 * stored in allocated memory that will be freed when the space is reset or
 * freed.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param n Maximum number of characters that should be part of the
 * null-terminated resulting string.
 * @param fmt A null-terminated format string following printf conventions.
 * @return Pointer to the allocated formatted string, or NULL on failure.
 */
SPACEDEF void *space_snprintf_fl(const char *file, const size_t line, Space *space, int n, const char *fmt, ...) {
    if (!space || !fmt || n == 0) {
        return NULL;
    }

    va_list args;
    va_start(args, fmt);
    int sn = vsnprintf(NULL, 0, fmt, args);
    va_end(args);
    if (sn == -1) {
        return NULL;
    }
    if (sn < n) {
        n = sn;
    }
    n += 1;

    char *ptr = space_malloc_fl(file, line, space, sizeof(*ptr) * n);
    if (ptr == NULL) {
        return NULL;
    }

    va_start(args, fmt);
    int err = vsnprintf(ptr, n, fmt, args);
    va_end(args);
    if (err == -1) {
        return NULL;
    }

    return ptr;
}

/**
 * @brief Allocates memory in the space and writes a formatted string into it.
 *
 * This function works similarly to sprintf/snprintf but allocates memory from
 * the space allocator instead of a static buffer. The formatted string is
 * stored in allocated memory that will be freed when the space is reset or
 * freed.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param fmt A null-terminated format string following printf conventions.
 * @return Pointer to the allocated formatted string, or NULL on failure.
 */
SPACEDEF void *space_printf_fl(const char *file, const size_t line, Space *space, const char *fmt, ...) {
    if (!space || !fmt) {
        return NULL;
    }

    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(NULL, 0, fmt, args);
    va_end(args);
    if (n == -1) {
        return NULL;
    }

    n += 1;

    char *ptr = space_malloc_fl(file, line, space, sizeof(*ptr) * n);
    if (ptr == NULL) {
        return NULL;
    }

    va_start(args, fmt);
    int err = vsnprintf(ptr, n, fmt, args);
    va_end(args);
    if (err == -1) {
        return NULL;
    }

    return ptr;
}

/**
 * @brief Concatenates multiple buffers with explicit lengths in the space.
 *
 * This is a variadic helper function that takes pointers to buffers followed
 * by their lengths. It attempts to append subsequent buffers to the first
 * buffer in-place if there is sufficient capacity, otherwise it allocates new
 * memory. This is used by the space_vcat macro.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @return Pointer to the concatenated buffer, or NULL on failure.
 */
SPACEDEF void *space_vcat_impl_fl(const char *file, const size_t line, Space *space, ...) {
    if (!space) {
        return NULL;
    }

    va_list args;
    va_start(args, space);
    char *first = va_arg(args, char *);
    if (first == NULL) {
        va_end(args);
        return NULL;
    }
    size_t first_len = va_arg(args, size_t);
    if (first_len == 0) {
        va_end(args);
        return NULL;
    }
    va_end(args);

    Planet p = space_find_planet_from_ptr(space, (void *) first);
    if (p.id && space__is_ptr_last_allocation_in_planet(p, (void *) first, first_len)) {
        size_t save = p.count;

        va_start(args, space);
        char *arg = va_arg(args, char *);  // The first one
        size_t arg_len = va_arg(args, size_t);
        arg = va_arg(args, char *);
        while (arg != NULL) {
            arg_len = va_arg(args, size_t);

            if (p.count + arg_len > p.capacity) {
                // Restore the old allocation size to be consistent with the
                // space_strcat function.
                p.count = save;
                space__set_new_count_for_planet(space, p.count, p.id);
                va_end(args);
                goto alloc;
            }

            memcpy(((char *) p.elements) + p.count, arg, arg_len);
            p.count += arg_len;
            space__set_new_count_for_planet(space, p.count, p.id);

            arg = va_arg(args, char *);
        }
        va_end(args);
        return (void *) first;
    }

alloc:
    {
    }
    size_t count = first_len;
    {
        va_start(args, space);
        first = va_arg(args, char *);
        first_len = va_arg(args, size_t);
        char *arg = va_arg(args, char *);
        while (arg != NULL) {
            count += va_arg(args, size_t);
            arg = va_arg(args, char *);
        }
        va_end(args);
    }

    void *ptr = space_malloc_fl(file, line, space, count);
    if (ptr == NULL) {
        return NULL;
    }
    p = space_find_planet_from_ptr(space, ptr);
    p.count -= count;
    space__set_new_count_for_planet(space, p.count, p.id);

    memcpy(ptr, first, first_len);
    p.count += first_len;
    space__set_new_count_for_planet(space, p.count, p.id);

    va_start(args, space);
    first = va_arg(args, char *);
    first_len = va_arg(args, size_t);
    char *arg = va_arg(args, char *);
    while (arg != NULL) {
        size_t arg_len = va_arg(args, size_t);
        memcpy((char *) p.elements + p.count, arg, arg_len);
        p.count += arg_len;
        space__set_new_count_for_planet(space, p.count, p.id);
        arg = va_arg(args, char *);
    }
    va_end(args);

    return ptr;
}

/**
 * @brief Concatenates multiple null-terminated strings in the space.
 *
 * This is a variadic helper function that takes null-terminated string
 * pointers. It calculates string lengths automatically using strlen. It
 * attempts to append subsequent strings to the first string in-place if there
 * is sufficient capacity in the planet, otherwise it allocates new memory.
 * This is used by the space_vstrcat macro.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param first The first null-terminated string to concatenate.
 * @return Pointer to the concatenated null-terminated string, or NULL on
 * failure.
 */
SPACEDEF void *space_vstrcat_impl_fl(const char *file, const size_t line, Space *space, const char *first, ...) {
    if (!space) {
        return NULL;
    }
    size_t first_len = first ? strlen(first) : 0;
    va_list args;

    Planet p = space_find_planet_from_ptr(space, (void *) first);
    if (p.id && space__is_ptr_last_allocation_in_planet(p, (void *) first, first_len + 1)) {
        size_t save = p.count;

        va_start(args, first);
        char *arg = va_arg(args, char *);

        // This is needed to ensure the first arg can be part of the va_args.
        // And the call in va_args does not expand with the previous state of
        // concatenation.
        char *place = (char *) first + first_len;
        char replace = '\0';
        if (arg) {
            replace = arg[0];
        }

        while (arg != NULL) {
            size_t arg_len = strlen(arg);
            if (p.count + arg_len > p.capacity) {
                // Restore the old allocation size to be consistent with the
                // space_strcat function.
                p.count = save;
                space__set_new_count_for_planet(space, p.count, p.id);
                va_end(args);
                goto alloc;
            }
            memmove((char *) p.elements + p.count - (first ? 1 : 0), arg, arg_len + 1);

            *place = '\0';
            p.count += arg_len;
            space__set_new_count_for_planet(space, p.count, p.id);

            arg = va_arg(args, char *);
        }
        *place = replace;

        va_end(args);
        return (void *) first;
    }

alloc:
    {
    }
    size_t count = first_len + 1;
    {
        va_start(args, first);
        char *arg = va_arg(args, char *);
        while (arg != NULL) {
            size_t arg_len = strlen(arg);
            count += arg_len;
            arg = va_arg(args, char *);
        }
        va_end(args);
    }

    void *ptr = NULL;
    if (count == 1) {
        return ptr;
    } else {
        ptr = space_malloc_fl(file, line, space, count);
        if (ptr == NULL) {
            return NULL;
        }
        p = space_find_planet_from_ptr(space, ptr);
        p.count -= count;
        space__set_new_count_for_planet(space, p.count, p.id);
    }

    if (first) {
        memcpy(ptr, first, first_len + 1);
        p.count += first_len;
        space__set_new_count_for_planet(space, p.count, p.id);
    }

    va_start(args, first);
    char *arg = va_arg(args, char *);
    while (arg != NULL) {
        size_t arg_len = strlen(arg);  // This is slow to compute the length again.
        memmove((char *) p.elements + p.count, arg, arg_len + 1);
        p.count += arg_len;
        space__set_new_count_for_planet(space, p.count, p.id);
        arg = va_arg(args, char *);
    }
    p.count += 1;
    space__set_new_count_for_planet(space, p.count, p.id);
    va_end(args);
    return ptr;
}

/**
 * @brief Concatenates an existing buffer with a formatted string in the space.
 *
 * This function appends a formatted string to an existing buffer pointer.
 * If the original pointer is at the end of a planet's used memory and there
 * is sufficient capacity, it may extend the memory in place. Otherwise, it
 * allocates new combined memory.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param first Pointer to the existing buffer to append to.
 * @param first_len Length of the first buffer.
 * @param fmt Format string to create the string to append.
 * @return Pointer to the concatenated buffer, or NULL on failure.
 */
SPACEDEF void *space_catf_fl(const char *file, const size_t line, Space *space, const void *first, size_t first_len,
                             const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(NULL, 0, fmt, args);
    va_end(args);
    if (n == -1) {
        return NULL;
    }

    size_t max_count = n + 1;
    Planet p = space_find_planet_from_ptr(space, (void *) first);
    if (p.id && (p.count + n <= p.capacity) && space__is_ptr_last_allocation_in_planet(p, (void *) first, first_len)) {
        va_start(args, fmt);
        int err = vsnprintf((char *) first + first_len, max_count, fmt, args);
        va_end(args);
        if (err == -1) {
            return NULL;
        }

        p.count += err;
        space__set_new_count_for_planet(space, p.count, p.id);
        return (void *) first;
    }

    size_t combind_size = max_count + first_len;
    if (combind_size == 1) {
        return NULL;
    }
    void *ptr = space_malloc_fl(file, line, space, combind_size);
    if (ptr == NULL) {
        return NULL;
    }
    if (first) {
        memcpy(ptr, first, first_len);
    }
    va_start(args, fmt);
    int err = vsnprintf((char *) ptr + first_len, max_count, fmt, args);
    va_end(args);
    if (err == -1) {
        return NULL;
    }
    return ptr;
}

/**
 * @brief Concatenates two null-terminated strings in the space.
 *
 * This function combines two strings into a single string allocated from the
 * space. If the first string pointer is at the end of a planet's used memory
 * and there is sufficient capacity, it may append in place. Otherwise, it
 * allocates new combined memory.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param first The first null-terminated string.
 * @param second The second null-terminated string to append to first.
 * @return Pointer to the concatenated null-terminated string, or NULL on
 * failure.
 */
SPACEDEF void *space_strcat_fl(const char *file, const size_t line, Space *space, const char *first,
                               const char *second) {
    void *ptr = NULL;
    if (!space || (!first && !second)) {
        return ptr;
    }
    size_t first_len = first ? strlen(first) : 0;
    size_t second_len = second ? strlen(second) : 0;

    Planet p = space_find_planet_from_ptr(space, (void *) first);
    if (p.id && (p.count + second_len <= p.capacity) &&
        space__is_ptr_last_allocation_in_planet(p, (void *) first, first_len)) {

        memmove((char *) first + first_len, second, second_len + 1);
        p.count += second_len;
        space__set_new_count_for_planet(space, p.count, p.id);
        return (void *) first;
    }

    int n = first_len + second_len + 1;
    ptr = space_malloc_fl(file, line, space, n);
    if (ptr == NULL) {
        return NULL;
    }
    if (first) {
        memcpy(ptr, first, first_len + 1);
    }
    if (second) {
        memmove((char *) ptr + first_len, second, second_len + 1);
    }
    return ptr;
}

/**
 * @brief Creates a copy of a string in the space.
 *
 * This function allocates memory in the space and copies the entire string
 * including its null terminator into the newly allocated memory. The original
 * string remains unchanged.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param buf The null-terminated string to duplicate.
 * @return Pointer to the newly allocated copy of the string, or NULL on
 * failure.
 */
SPACEDEF void *space_strdup_fl(const char *file, const size_t line, Space *space, const char *buf) {
    if (!space || !buf) {
        return NULL;
    }
    size_t n = strlen(buf) + 1;
    return space_memcpy_fl(file, line, space, buf, n);
}

/**
 * @brief Copies a null-terminated string into newly allocated space memory.
 *
 * This function allocates enough memory in the space to hold the string
 * including its null terminator, then copies the entire string into the
 * allocated memory. This is similar to strdup but implemented using
 * space_memcpy internally.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param buf The null-terminated string to copy.
 * @return Pointer to the newly allocated copy of the string, or NULL on
 * failure.
 */
SPACEDEF void *space_strcpy_fl(const char *file, const size_t line, Space *space, const char *buf) {
    if (!space || !buf) {
        return NULL;
    }
    size_t n = strlen(buf) + 1;
    return space_memcpy_fl(file, line, space, buf, n);
}

/**
 * @brief Copies up to n characters into newly allocated space memory.
 *
 * This function works like the standard strncpy function but allocates memory
 * from the space allocator instead. It copies at most n characters from the
 * source string. If the source is longer or equal than n, the result will not
 * be null-terminated. If the source is shorter than n, then the resulting
 * buffer will be just the length of buf plus the null byte.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param buf The null-terminated string to copy.
 * @param n Maximum number of characters to copy from buf.
 * @return Pointer to the newly allocated copy of the string, or NULL on
 * failure.
 */
SPACEDEF void *space_strncpy_fl(const char *file, const size_t line, Space *space, const char *buf, size_t n) {
    if (!space || !buf || n == 0) {
        return NULL;
    }
    size_t nn = strlen(buf) + 1;
    size_t len = nn > n ? n : nn;
    return space_memcpy_fl(file, line, space, buf, len);
}

/**
 * @brief Copies a string into the space and returns a pointer to its null
 * terminator.
 *
 * This function works like the standard stpcpy function but allocates memory
 * from the space allocator. It copies the entire source string including the
 * null terminator and returns a pointer to the null terminator of the new
 * string, allowing for immediate string continuation.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param buf The null-terminated string to copy.
 * @return Pointer to the null terminator of the newly allocated string, or
 * NULL on failure.
 */
SPACEDEF void *space_stpcpy_fl(const char *file, const size_t line, Space *space, const char *buf) {
    if (!space || !buf) {
        return NULL;
    }
    size_t n = strlen(buf) + 1;
    char *result = space_strncpy_fl(file, line, space, buf, n);
    if (!result) {
        return NULL;
    }
    return result + n - 1;
}

/**
 * @brief Copies up to n characters into the space and returns a pointer to the
 * end.
 *
 * This function works like the standard stpncpy function but allocates memory
 * from the space allocator. It copies at most n characters from the source
 * string and returns a pointer to either the null terminator (if reached) or
 * n characters into the destination.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param buf The null-terminated string to copy.
 * @param n Maximum number of characters to copy from buf.
 * @return Pointer to the null terminator (or n characters if no null
 * terminator), or NULL on failure.
 */
SPACEDEF void *space_stpncpy_fl(const char *file, const size_t line, Space *space, const char *buf, size_t n) {
    if (!space || !buf || n == 0) {
        return NULL;
    }
    size_t nn = strlen(buf) + 1;
    size_t len = nn > n ? n : nn;
    char *result = space_strncpy_fl(file, line, space, buf, len);
    if (!result) {
        return NULL;
    }
    if (nn > n) {
        return result + len;
    }
    return result + len - 1;
}

/**
 * @brief Allocates memory in the space and copies raw bytes into it.
 *
 * This function allocates the specified number of bytes in the space and
 * copies the given memory content into the newly allocated buffer. This is
 * the most general-purpose function for copying any type of data into space
 * memory, similar to the standard memcpy function.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param buf Pointer to the memory to copy.
 * @param n Number of bytes to copy from buf.
 * @return Pointer to the newly allocated copy of the memory, or NULL on
 * failure.
 */
SPACEDEF void *space_memcpy_fl(const char *file, const size_t line, Space *space, const void *buf, size_t n) {
    if (!space || !buf || n == 0) {
        return NULL;
    }
    void *ptr = space_malloc_fl(file, line, space, n);
    if (ptr == NULL) {
        return NULL;
    }
    memcpy(ptr, buf, n);
    return ptr;
}

/**
 * @brief Allocates memory in the space and copies bytes, handling overlapping
 * regions.
 *
 * This function allocates the specified number of bytes in the space and
 * copies the given memory content into the newly allocated buffer. Unlike
 * memcpy, this function correctly handles cases where the source and
 * destination memory regions overlap.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure used for allocation.
 * @param buf Pointer to the memory to copy.
 * @param n Number of bytes to copy from buf.
 * @return Pointer to the newly allocated copy of the memory, or NULL on
 * failure.
 */
SPACEDEF void *space_memmove_fl(const char *file, const size_t line, Space *space, const void *buf, size_t n) {
    if (!space || !buf || n == 0) {
        return NULL;
    }
    void *ptr = space_malloc_fl(file, line, space, n);
    if (ptr == NULL) {
        return NULL;
    }
    memmove(ptr, buf, n);
    return ptr;
}

/////////////////////////////////////////////////////////////////////////

/**
 * @brief Frees a buffer previously allocated through the space.
 *
 * This internal function releases a memory buffer using the allocation
 * method configured on the space.
 *
 * @param space Pointer to the Space structure that owns the buffer.
 * @param buffer Pointer to the memory to free.
 * @param size_in_bytes The size of the buffer in bytes.
 */
static inline void space__free_memory(Space *space, void *buffer, size_t size_in_bytes) {

layout_rerun:
    switch (space->alloc_method) {
    case 0: space->alloc_method = SPACE_ALLOC_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_ALLOC_METHOD & SPACE_METHOD_MALLOC
    case SPACE_METHOD_MALLOC:
        free(buffer);
        break;
        (void) size_in_bytes;
#endif
#if SPACE_ALLOC_METHOD & SPACE_METHOD_MMAP
    case SPACE_METHOD_MMAP: munmap(buffer, size_in_bytes); break;
#endif
#if SPACE_ALLOC_METHOD & SPACE_METHOD_VIRTUAL_ALLOC
    case SPACE_METHOD_VIRTUAL_ALLOC:
        VirtualFreeEx(GetCurrentProcess(), (LPVOID) buffer, size_in_bytes, MEM_RELEASE);
        break;
#endif
    default: assert(false && "UNREACHABLE: This allocation method is not supported");
    }
}

/**
 * @brief Allocates a raw memory buffer through the space.
 *
 * This internal function allocates memory using the allocation method
 * configured on the space (malloc, mmap, or virtual alloc). The returned
 * memory is uninitialized and is not yet associated with any planet.
 *
 * @param space Pointer to the Space structure that will own the buffer.
 * @param size_in_bytes The number of bytes to allocate.
 * @return Pointer to the freshly allocated memory, or NULL on failure.
 */
static inline void *space__alloc_memory(Space *space, size_t size_in_bytes) {
    void *result = NULL;
rerun:
    switch (space->alloc_method) {
    case 0: space->alloc_method = SPACE_ALLOC_METHOD_DEFAULT; goto rerun;
#if SPACE_ALLOC_METHOD & SPACE_METHOD_MALLOC
    case SPACE_METHOD_MALLOC:
        result = malloc(size_in_bytes);
        if (!result) {
            return NULL;
        }
        break;
#endif
#if SPACE_ALLOC_METHOD & SPACE_METHOD_MMAP
    case SPACE_METHOD_MMAP:
        result = mmap(NULL, size_in_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (result == MAP_FAILED) {
            return NULL;
        }
        break;
#endif
#if SPACE_ALLOC_METHOD & SPACE_METHOD_VIRTUAL_ALLOC
    case SPACE_METHOD_VIRTUAL_ALLOC:
        result = VirtualAllocEx(GetCurrentProcess(), NULL, size_in_bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);

        if (result == NULL) {
            return NULL;
        }
        break;
#endif
    default: assert(false && "UNREACHABLE: This allocation method is not supported");
    }
    return result;
}

/**
 * @brief Copies a buffer to a freshly allocated memory block.
 *
 * This internal helper allocates a new buffer through the space and copies
 * the given memory into it, returning the newly allocated copy.
 *
 * @param space Pointer to the Space structure that will own the new buffer.
 * @param buffer Pointer to the source memory to copy.
 * @param size_in_bytes The number of bytes to copy.
 * @return Pointer to the newly allocated copy, or NULL on failure.
 */
static inline void *space__copy_buffer_to_heap(Space *space, void *buffer, size_t size_in_bytes) {
    void *result = space__alloc_memory(space, size_in_bytes);
    if (result == NULL) {
        return NULL;
    }
    return memcpy(result, buffer, size_in_bytes);
}

/**
 * @brief Resizes a buffer using the space's allocation method.
 *
 * This internal function changes the size of an existing buffer, copying the
 * data across when the backend cannot grow in place. It behaves like the
 * standard realloc function, optionally freeing the old buffer.
 *
 * @param space Pointer to the Space structure that owns the buffer.
 * @param buffer Pointer to the memory to resize, or NULL to allocate fresh.
 * @param old_size_in_bytes The current size of the buffer in bytes.
 * @param new_size_in_bytes The desired new size of the buffer in bytes.
 * @return Pointer to the resized memory, or NULL on failure.
 */
static inline void *space_realloc_memory(Space *space, void *buffer, size_t old_size_in_bytes,
                                         size_t new_size_in_bytes) {

    if (!space) {
        return NULL;
    }

    void *result = NULL;
rerun:
    switch (space->alloc_method) {
    case 0: space->alloc_method = SPACE_ALLOC_METHOD_DEFAULT; goto rerun;
#if SPACE_ALLOC_METHOD & SPACE_METHOD_MALLOC
    case SPACE_METHOD_MALLOC:
        result = realloc(buffer, new_size_in_bytes);
        break;
        (void) old_size_in_bytes;
#endif
#if SPACE_ALLOC_METHOD & SPACE_METHOD_MMAP
    case SPACE_METHOD_MMAP:
        if (new_size_in_bytes == 0) {
            munmap(buffer, old_size_in_bytes);
            return NULL;
        }
        if (old_size_in_bytes > new_size_in_bytes) {
            result = mmap(NULL, new_size_in_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (result == MAP_FAILED) {
                return NULL;
            }
            if (new_size_in_bytes > 0 && buffer) {
                memcpy(result, buffer, new_size_in_bytes);
            }
            munmap(buffer, old_size_in_bytes);
            return result;
        }

        result = mmap(NULL, new_size_in_bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (result == MAP_FAILED) {
            return NULL;
        }

        if (old_size_in_bytes > 0 && buffer) {
            memcpy(result, buffer, old_size_in_bytes);
            munmap(buffer, old_size_in_bytes);
        }
        break;
#endif
#if SPACE_ALLOC_METHOD & SPACE_METHOD_VIRTUAL_ALLOC
    case SPACE_METHOD_VIRTUAL_ALLOC:
        if (new_size_in_bytes == 0) {
            VirtualFreeEx(GetCurrentProcess(), (LPVOID) buffer, old_size_in_bytes, MEM_RELEASE);
            return NULL;
        }
        if (old_size_in_bytes > new_size_in_bytes) {
            result =
                VirtualAllocEx(GetCurrentProcess(), NULL, new_size_in_bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (result == NULL) {
                return NULL;
            }
            if (new_size_in_bytes > 0 && buffer) {
                memcpy(result, buffer, new_size_in_bytes);
            }
            VirtualFreeEx(GetCurrentProcess(), (LPVOID) buffer, old_size_in_bytes, MEM_RELEASE);
            return result;
        }

        result = VirtualAllocEx(GetCurrentProcess(), NULL, new_size_in_bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);

        if (result == NULL) {
            return NULL;
        }
        if (old_size_in_bytes > 0 && buffer) {
            memcpy(result, buffer, old_size_in_bytes);
        }
        VirtualFreeEx(GetCurrentProcess(), (LPVOID) buffer, old_size_in_bytes, MEM_RELEASE);

        break;
#endif
    default: assert(false && "UNREACHABLE: This allocation method is not supported");
    }
    return result;
}

/**
 * @brief Appends a planet to the dynamic-array layout.
 *
 * This internal helper stores a planet's metadata into the space's dynamic
 * array, growing the backing array when its capacity is exhausted.
 *
 * @param space Pointer to the Space structure configured for the dynamic-array layout.
 * @param planet The planet to append.
 * @return true on success, false if the backing array could not be grown.
 */
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
static inline bool space__os_dap_planet(Space *space, Planet planet) {
    if (!space) {
        return false;
    }

    if (space->capacity <= space->count) {
        size_t old_capacity = space->capacity;
        space->capacity = space->capacity == 0 ? SPACE_DAP_CAP : space->capacity * 2;

        space->elements = space_realloc_memory(space, space->elements, sizeof(*space->elements) * old_capacity,
                                               sizeof(*space->elements) * space->capacity);

        if (space->elements == NULL) {
            return false;
        }
    }

    space->elements[space->count++] = planet;
    return true;
}
#endif

/**
 * @brief Appends a planet to the structure-of-arrays layout.
 *
 * This internal helper stores a planet's metadata across the four parallel
 * arrays of the space (elements, counts, capacitys, and ids). All four arrays
 * are grown transactionally: if any allocation fails, the space is left
 * completely untouched.
 *
 * @param space Pointer to the Space structure configured for the structure-of-arrays layout.
 * @param planet The planet to append.
 * @return true on success, false if the arrays could not be grown.
 */
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
static inline bool space__os_soa_dap_planet(Space *space, Planet planet) {
    if (!space) {
        return false;
    }

    if (space->capacity <= space->count) {
        size_t old_capacity = space->capacity;
        size_t old_count = space->count;
        size_t new_capacity = space->capacity == 0 ? SPACE_DAP_CAP : space->capacity * 2;

        // Allocate all four buffers fresh first, so that a failure here leaves
        // the space completely untouched (no dangling/freed pointers committed).
        //
        // This is needed because the functions like mmap and VirtualAlloc need the correct size when deallocating.
        // So deallocating less memory by just leaving the old capacity will leak memory that can never be reached
        // again.
        //
        // This is the reason why a manually realloc via space__alloc_memory and space__free_memory is needed.
        //
        //
        // Marvin Frohwitter 03.09.2026

        void **new_elements = space__alloc_memory(space, sizeof(*new_elements) * new_capacity);
        if (new_elements == NULL) return false;
        size_t *new_counts = space__alloc_memory(space, sizeof(*new_counts) * new_capacity);
        if (new_counts == NULL) {
            space__free_memory(space, new_elements, sizeof(*new_elements) * new_capacity);
            return false;
        }
        size_t *new_capacitys = space__alloc_memory(space, sizeof(*new_capacitys) * new_capacity);
        if (new_capacitys == NULL) {
            space__free_memory(space, new_elements, sizeof(*new_elements) * new_capacity);
            space__free_memory(space, new_counts, sizeof(*new_counts) * new_capacity);
            return false;
        }
        size_t *new_ids = space__alloc_memory(space, sizeof(*new_ids) * new_capacity);
        if (new_ids == NULL) {
            space__free_memory(space, new_elements, sizeof(*new_elements) * new_capacity);
            space__free_memory(space, new_counts, sizeof(*new_counts) * new_capacity);
            space__free_memory(space, new_capacitys, sizeof(*new_capacitys) * new_capacity);
            return false;
        }

        if (old_count) {
            memcpy(new_elements, space->planet_elements, sizeof(*new_elements) * old_count);
            memcpy(new_counts, space->planet_counts, sizeof(*new_counts) * old_count);
            memcpy(new_capacitys, space->planet_capacitys, sizeof(*new_capacitys) * old_count);
            memcpy(new_ids, space->planet_ids, sizeof(*new_ids) * old_count);

            space__free_memory(space, space->planet_elements, sizeof(*space->planet_elements) * old_capacity);
            space__free_memory(space, space->planet_counts, sizeof(*space->planet_counts) * old_capacity);
            space__free_memory(space, space->planet_capacitys, sizeof(*space->planet_capacitys) * old_capacity);
            space__free_memory(space, space->planet_ids, sizeof(*space->planet_ids) * old_capacity);
        }

        space->planet_elements = new_elements;
        space->planet_counts = new_counts;
        space->planet_capacitys = new_capacitys;
        space->planet_ids = new_ids;
        space->capacity = new_capacity;
    }

    space->planet_elements[space->count] = planet.elements;
    space->planet_counts[space->count] = planet.count;
    space->planet_capacitys[space->count] = planet.capacity;
    space->planet_ids[space->count] = planet.id;

    space->count++;
    return true;
}
#endif

/////////////////////////////////////////////////////////////////////////

/**
 * @brief Creates and initializes a new planet memory area with the specified
 * capacity.
 *
 * A planet is a memory area that can hold multiple allocations. This function
 * allocates new memory for its data buffer
 * with the specified capacity. The planet is assigned a unique ID that can be
 * used to identify allocations from this planet.
 *
 * @param space Pointer to the Space structure that will contain this planet.
 * @param size_in_bytes The initial capacity of the planet's data buffer in
 * @param planet The structure to fill.
 * bytes.
 * @return True if the allocation has succeeded, otherwise false.
 */
SPACEDEF bool space_init_planet(Space *space, size_t size_in_bytes, Planet *planet) {

    planet->id = 0;
    planet->count = 0;
    size_t min_capacity = space->init_size == 0 ? SPACE_PLANET_MIN_SIZE : space->init_size;
    if (size_in_bytes < min_capacity) {
        size_in_bytes = min_capacity;
    }
    planet->capacity = size_in_bytes;
    planet->elements = space__alloc_memory(space, size_in_bytes);
    if (!planet->elements) {
        return false;
    }

    // The '1+' is needed because 0 is an invalid id and
    // space_find_planet_id_from_ptr() returns 0 if it could not be found.
    // This allows to use size_t and still return an error value.
    planet->id = 1 + space->id_counter++;
    return true;
}

/**
 * @brief Frees a planet and all its allocated data from the space.
 *
 * This function removes the planet from the space's linked list and frees
 * both the planet structure and its data buffer. All allocations within this
 * planet become invalid after this call.
 *
 * @param space Pointer to the Space structure containing the planet.
 * @param planet Planet to free.
 */
SPACEDEF void space_free_planet(Space *space, Planet planet) {

    space_free_planet_optional_freeing_data(space, planet, true);
}

/**
 * @brief Frees a planet with control over whether to free the underlying data
 * buffer.
 *
 * This function removes the planet from the space's linked list. The
 * free_data parameter controls whether the planet's data buffer is also
 * freed. When false, only the planet structure is freed, leaving the data
 * buffer allocated
 * - useful for scenarios where the caller wants to take ownership of the
 * data.
 *
 * @param space Pointer to the Space structure containing the planet.
 * @param planet Planet to free.
 * @param free_data If true, frees both the planet structure and its data
 * buffer; if false, only frees the planet structure itself.
 */
SPACEDEF void space_free_planet_optional_freeing_data(Space *space, Planet planet, bool free_data) {

    if (planet.id == 0 || !space) {
        return;
    }

layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        if (!space->sun) {
            return;
        }

        Big_Planet *big_planet = space_find_big_planet_from_planet_id(space, planet.id);
        if (!big_planet) {
            return;
        }
        if (space->sun == big_planet) {
            space->sun = big_planet->next;
        }
        if (big_planet->prev) {
            big_planet->prev->next = big_planet->next;
        }
        if (big_planet->next) {
            big_planet->next->prev = big_planet->prev;
        }

        if (free_data) {
            space__free_memory(space, big_planet->planet.elements, big_planet->planet.capacity);

            big_planet->planet.elements = NULL;
        }
        big_planet->planet.count = 0;
        big_planet->planet.capacity = 0;
        big_planet->next = NULL;
        big_planet->prev = NULL;
        big_planet->planet.id = 0;

        space__free_memory(space, big_planet, sizeof(*big_planet));
        big_planet = NULL;

    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        if (!space->elements) {
            return;
        }

        if (free_data) {
            space__free_memory(space, planet.elements, planet.capacity);
            planet.elements = NULL;
        }

        if (space->count == 1 && space->elements[0].id == planet.id) {
            space__free_memory(space, space->elements, space->capacity);
            space->elements = NULL;
        } else {
            bool found = false;
            for (size_t i = 0; i < space->count; ++i) {
                if (space->elements[i].id == planet.id) {
                    if (i + 1 < space->count) {
                        memmove(&space->elements[i], &space->elements[i + 1],
                                (space->count - i - 1) * sizeof(*space->elements));
                    }
                    // Do not zero the planet because they point at the next planet after
                    // memmove(). The next planet values would be changed.
                    found = true;
                    break;
                }
            }

            if (!found) {
                return;
            }
        }

    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        if (!space->planet_elements) {
            return;
        }
        if (!space->planet_counts) {
            return;
        }
        if (!space->planet_capacitys) {
            return;
        }
        if (!space->planet_ids) {
            return;
        }

        if (free_data) {
            space__free_memory(space, planet.elements, planet.capacity);
            planet.elements = NULL;
        }

        if (space->count == 1 && space->planet_ids[0] == planet.id) {
            space__free_memory(space, space->planet_elements, space->capacity);
            space__free_memory(space, space->planet_counts, space->capacity);
            space__free_memory(space, space->planet_capacitys, space->capacity);
            space__free_memory(space, space->planet_ids, space->capacity);
            space->planet_elements = NULL;
            space->planet_counts = NULL;
            space->planet_capacitys = NULL;
            space->planet_ids = NULL;
        } else {
            bool found = false;
            for (size_t i = 0; i < space->count; ++i) {
                if (space->planet_ids[i] == planet.id) {
                    if (i + 1 < space->count) {
                        memmove(&space->planet_elements[i], &space->planet_elements[i + 1],
                                (space->count - i - 1) * sizeof(*space->planet_elements));
                        memmove(&space->planet_counts[i], &space->planet_counts[i + 1],
                                (space->count - i - 1) * sizeof(*space->planet_counts));
                        memmove(&space->planet_capacitys[i], &space->planet_capacitys[i + 1],
                                (space->count - i - 1) * sizeof(*space->planet_capacitys));
                        memmove(&space->planet_ids[i], &space->planet_ids[i + 1],
                                (space->count - i - 1) * sizeof(*space->planet_ids));
                    }
                    // Do not zero the planet because they point at the next planet after
                    // memmove(). The next planet values would be changed.
                    found = true;
                    break;
                }
            }

            if (!found) {
                return;
            }
        }

    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }

    space->count--;
}

/**
 * @brief Frees all planets in the space and releases all allocated memory.
 *
 * This function iterates through all planets in the space, freeing each
 * planet and its data buffer. After this call, all memory managed by the
 * space is released and the space is left in an empty state with zero
 * planets.
 *
 * @param space Pointer to the Space structure to free.
 */
SPACEDEF void space_free_space(Space *space) {
    if (!space) {
        return;
    }
    size_t amount = space->count;
layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        for (size_t i = 0; i < amount; ++i) {
            space_free_planet(space, space->sun->planet);
        }
        assert(space->count == 0);
        // This ensures that even when calling mmap the freed value is NULL.
        space->sun = NULL;
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        for (size_t i = 0; i < amount; ++i) {
            space_free_planet(space, space->elements[0]);
        }
        assert(space->count == 0);
        // This ensures that even when calling mmap the freed value is NULL.
        space->elements = NULL;
        space->capacity = 0;
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        Planet planet = {0};
        for (size_t i = 0; i < amount; ++i) {
            planet.elements = space->planet_elements[0];
            planet.count = space->planet_counts[0];
            planet.capacity = space->planet_capacitys[0];
            planet.id = space->planet_ids[0];
            space_free_planet(space, planet);
        }
        assert(space->count == 0);
        // This ensures that even when calling mmap the freed value is NULL.
        space->planet_elements = NULL;
        space->planet_counts = NULL;
        space->planet_capacitys = NULL;
        space->planet_ids = NULL;
        space->capacity = 0;

    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }

#ifdef SPACE_DEBUGGER
    space->was_freed = true;
    Spaces *debug_array = space_get_debug_array();
    space_update_debug_array(debug_array, *space);
#endif  // SPACE_DEBUGGER
}

/**
 * @brief Frees the internal structures of the space without freeing the
 * allocated data.
 *
 * The function is useful if you have to unit test a function that depends on
 * the space allocator, but you want to be sure to track every memory
 * allocated manually, so you free manually. But as a result calling
 * space_free_space() would result in double free so just free the structure.
 *
 * @param space Pointer to the Space structure.
 */
SPACEDEF void space_free_space_internals_without_freeing_data(Space *space) {
    size_t amount = space->count;
layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        for (size_t i = 0; i < amount; ++i) {
            space_free_planet_optional_freeing_data(space, space->sun->planet, false);
        }
        assert(space->count == 0);
        // This ensures that even when calling mmap the freed value is NULL.
        space->sun = NULL;
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        for (size_t i = 0; i < amount; ++i) {
            space_free_planet_optional_freeing_data(space, space->elements[0], false);
        }
        assert(space->count == 0);
        // This ensures that even when calling mmap the freed value is NULL.
        space->elements = NULL;
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {

        Planet planet = {0};
        for (size_t i = 0; i < amount; ++i) {
            planet.elements = space->planet_elements[0];
            planet.count = space->planet_counts[0];
            planet.capacity = space->planet_capacitys[0];
            planet.id = space->planet_ids[0];
            space_free_planet_optional_freeing_data(space, planet, false);
        }

        assert(space->count == 0);
        // This ensures that even when calling mmap the freed value is NULL.
        space->planet_elements = NULL;
        space->planet_counts = NULL;
        space->planet_capacitys = NULL;
        space->planet_ids = NULL;

    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }
}

/**
 * @brief Resets a planet's used count to zero, making all its memory
 * available for reuse.
 *
 * This function resets the planet's internal counter to zero without freeing
 * any memory. All previously allocated data in the planet becomes
 * inaccessible but the memory remains allocated. This is useful for reusing a
 * planet's capacity without the overhead of reallocation.
 *
 * @param space Pointer to the Space structure.
 * @param planet Pointer to the Planet to reset.
 */
SPACEDEF void space_reset_planet(Space *space, Planet *planet) {
    if (!planet) {
        return;
    }

#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    if (space->memory_layout == SPACE_MEMORY_STUCT_OF_ARRAYS) {
        for (size_t i = 0; i < space->count; ++i) {
            if (space->planet_ids[i] == planet->id) {
                space->planet_counts[i] = 0;
                break;
            }
        }
    }
#endif

    planet->count = 0;
}

/**
 * @brief Resets a planet and zeros out all its memory, passing ownership to
 * the caller.
 *
 * WARNING: This function zeros all memory in the planet and sets internal
 * pointers to NULL so that memory ownership is effectively transferred to the
 * caller. After calling this function, the caller is responsible for freeing
 * the allocated data that was previously managed by the space. This is useful
 * for taking snapshots or when you need to manually manage memory lifecycle.
 *
 * @param planet Pointer to the Planet to reset and zero.
 */
SPACEDEF void space_reset_planet_and_zero(Space *space, Planet *planet) {
    if (!planet) {
        return;
    }

#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    if (space->memory_layout == SPACE_MEMORY_STUCT_OF_ARRAYS) {
        for (size_t i = 0; i < space->count; ++i) {
            if (space->planet_ids[i] == planet->id) {
                space->planet_counts[i] = 0;
            }
        }
    }
#endif

    if (planet->elements) {
        // NOTE: This depends on that the planet_elements is the first filed in the structure.
        memset(planet->elements, 0, planet->capacity);
    }
    planet->count = 0;
}

/**
 * @brief Resets a planet by looking it up using its unique identifier.
 *
 * This function searches the space for a planet with the specified ID and
 * resets its used count to zero, making all its memory available for reuse.
 * The planet retains its capacity and allocated data buffer.
 *
 * @param space Pointer to the Space structure to search.
 * @param id The unique identifier of the planet to reset.
 * @return true if a planet with the given ID was found and reset; false
 * otherwise.
 */
SPACEDEF bool space_reset_planet_id(Space *space, size_t id) {
layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        size_t i = 0;
        for (Big_Planet *big_planet = space->sun; big_planet && i < space->count; big_planet = big_planet->next, ++i) {
            if (big_planet->planet.id == id) {
                space_reset_planet(space, &big_planet->planet);
                return true;
            }
        }
        assert(i == space->count);

    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        for (size_t i = 0; i < space->count; ++i) {
            if (space->elements[i].id == id) {
                space_reset_planet(space, &space->elements[i]);
                return true;
            }
        }
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        for (size_t i = 0; i < space->count; ++i) {
            if (space->planet_ids[i] == id) {
                space->planet_counts[i] = 0;
                return true;
            }
        }

    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }

    return false;
}

/**
 * @brief Resets and zeros a planet by its ID.
 *
 * WARNING: This sets the pointer to NULL so memory ownership is passed to the
 * caller. The caller should free the allocated data.
 *
 * @param space Pointer to the Space structure.
 * @param id The ID of the planet to reset and zero.
 * @return true if the planet was found and reset, false otherwise.
 */
SPACEDEF bool space_reset_planet_and_zero_id(Space *space, size_t id) {
layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        size_t i = 0;
        for (Big_Planet *big_planet = space->sun; big_planet && i < space->count; big_planet = big_planet->next, ++i) {
            if (big_planet->planet.id == id) {
                space_reset_planet_and_zero(space, &big_planet->planet);
                return true;
            }
        }
        assert(i == space->count);

    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        for (size_t i = 0; i < space->count; ++i) {
            if (space->elements[i].id == id) {
                space_reset_planet_and_zero(space, &space->elements[i]);
                return true;
            }
        }
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        for (size_t i = 0; i < space->count; ++i) {
            if (space->planet_ids[i] == id) {
                space->planet_counts[i] = 0;

                if (space->planet_elements[i]) {
                    memset(space->planet_elements[i], 0, space->planet_capacitys[i]);
                }

                return true;
            }
        }

    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }

    return false;
}

/**
 * @brief Resets all planets in the space, making all memory available for
 * reuse.
 *
 * This function iterates through all planets in the space and resets each
 * one's used count to zero. This makes all previously allocated memory in all
 * planets available for new allocations without freeing and reallocating. The
 * data in the planets is not cleared but becomes inaccessible until
 * overwritten.
 *
 * @param space Pointer to the Space structure to reset.
 */
SPACEDEF void space_reset_space(Space *space) {
layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        size_t i = 0;
        for (Big_Planet *big_planet = space->sun; big_planet && i < space->count; big_planet = big_planet->next, ++i) {
            space_reset_planet(space, &big_planet->planet);
        }
        assert(i == space->count);

    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        for (size_t i = 0; i < space->count; ++i) {
            space_reset_planet(space, &space->elements[i]);
        }

    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        memset(space->planet_counts, 0, space->count * sizeof(*space->planet_counts));
    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }
}

/**
 * @brief Resets all planets in the space and zeros out all their memory.
 *
 * WARNING: This function zeros all memory in all planets and sets internal
 * pointers to NULL so that memory ownership is effectively transferred to the
 * caller. After calling this function, the caller is responsible for freeing
 * all data that was previously managed by the space. This is useful for
 * taking snapshots or when you need to manually manage the memory lifecycle
 * of all allocations.
 *
 * @param space Pointer to the Space structure to reset and zero.
 */
SPACEDEF void space_reset_space_and_zero(Space *space) {
layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        size_t i = 0;
        for (Big_Planet *big_planet = space->sun; big_planet && i < space->count; big_planet = big_planet->next, ++i) {
            space_reset_planet_and_zero(space, &big_planet->planet);
        }
        assert(i == space->count);
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        for (size_t i = 0; i < space->count; ++i) {
            space_reset_planet_and_zero(space, &space->elements[i]);
        }

    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        memset(space->planet_counts, 0, space->count * sizeof(*space->planet_counts));
        for (size_t i = 0; i < space->count; ++i) {
            memset(space->planet_elements[i], 0, space->planet_capacitys[i]);
        }
    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }
}

/**
 * @brief Allocates memory using the double-linked-list layout.
 *
 * This internal helper searches the linked list of planets for free capacity
 * and allocates from it, creating a new planet when none has room. It sets
 * the planet id of the allocation, or 0 on failure.
 *
 * @param space Pointer to the Space structure configured for the double-linked-list layout.
 * @param size_in_bytes The number of bytes to allocate.
 * @param planet_id Pointer to store the id of the planet the allocation landed in.
 * @param force_new_planet If true, always create a new planet.
 * @return Pointer to the allocated memory, or NULL on failure.
 */
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
static inline void *space__dll_alloc(Space *space, size_t size_in_bytes, size_t *planet_id, bool force_new_planet) {

    *planet_id = 0;
    Big_Planet *big_planet = space->sun;
    Big_Planet *_prev = space->count == 0 ? space->sun : space->sun->prev;
    for (size_t i = 0; big_planet && i < space->count; ++i) {
        if (force_new_planet) {
            break;
        }

        size_t align_pcount = space_align_power2(8, big_planet->planet.count);
        if (align_pcount + size_in_bytes > big_planet->planet.capacity) {
            _prev = big_planet;
            big_planet = big_planet->next;
            continue;
        }

        // TODO: Think about handling this by deleting the planet chunk in
        // between. We can't get the original pointer at this point anyway.
        // Recovery is outside the traditional behavior of this lib, which is
        // freeing the complete space at once and be sure that every allocated
        // memory is freed.
        //
        // We can't distinguish between an actual free call or destroying our
        // reference by setting it to NULL.
        //
        // Marvin Frohwitter 01.12.2025
        assert(big_planet->planet.elements && "ERROR:SPACE: Memory inside a space was freed or set to NULL"
                                              "by an external call outside the space api!");

        big_planet->planet.count = align_pcount;
        void *place = &((char *) big_planet->planet.elements)[big_planet->planet.count];
        big_planet->planet.count += size_in_bytes;
        *planet_id = big_planet->planet.id;
        return place;
    }

    Big_Planet temp_bp = {0};
    big_planet = space__copy_buffer_to_heap(space, &temp_bp, sizeof(temp_bp));
    if (!big_planet) {
        return NULL;
    }
    if (!space_init_planet(space, size_in_bytes, &big_planet->planet)) {
        space__free_memory(space, big_planet, sizeof(*big_planet));
        return NULL;
    }

    big_planet->planet.count = size_in_bytes;
    *planet_id = big_planet->planet.id;

    if (space->count == 0) {
        space->sun = big_planet;
        _prev = space->sun;
    }

    big_planet->prev = _prev;
    big_planet->next = space->sun;
    _prev->next = big_planet;
    space->sun->prev = big_planet;

    space->count++;
    return big_planet->planet.elements;
}
#endif

/**
 * @brief Allocates memory using the dynamic-array layout.
 *
 * This internal helper searches the array of planets for free capacity and
 * allocates from it, creating and appending a new planet when none has room.
 * It sets the planet id of the allocation, or 0 on failure.
 *
 * @param space Pointer to the Space structure configured for the dynamic-array layout.
 * @param size_in_bytes The number of bytes to allocate.
 * @param planet_id Pointer to store the id of the planet the allocation landed in.
 * @param force_new_planet If true, always create a new planet.
 * @return Pointer to the allocated memory, or NULL on failure.
 */
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
static inline void *space__da_alloc(Space *space, size_t size_in_bytes, size_t *planet_id, bool force_new_planet) {
    *planet_id = 0;
    for (size_t i = 0; i < space->count; ++i) {
        Planet *planet = &space->elements[i];
        if (force_new_planet) {
            break;
        }

        size_t align_pcount = space_align_power2(8, planet->count);
        if (align_pcount + size_in_bytes > planet->capacity) {
            continue;
        }

        // TODO: Think about handling this by deleting the planet chunk in
        // between. We can't get the original pointer at this point anyway.
        // Recovery is outside the traditional behavior of this lib, which is
        // freeing the complete space at once and be sure that every allocated
        // memory is freed.
        //
        // We can't distinguish between an actual free call or destroying our
        // reference by setting it to NULL.
        //
        // Marvin Frohwitter 01.12.2025
        assert(planet->elements && "ERROR:SPACE: Memory inside a space was freed or set to NULL"
                                   "by an external call outside the space api!");

        planet->count = align_pcount;
        void *place = &((char *) planet->elements)[planet->count];
        planet->count += size_in_bytes;
        *planet_id = planet->id;
        return place;
    }

    Planet p;
    if (!space_init_planet(space, size_in_bytes, &p)) {
        return NULL;
    }
    p.count = size_in_bytes;

    if (!space__os_dap_planet(space, p)) {
        space__free_memory(space, p.elements, p.capacity);
        return NULL;
    }

    *planet_id = p.id;
    return p.elements;
}
#endif

/**
 * @brief Allocates memory using the structure-of-arrays layout.
 *
 * This internal helper searches the parallel arrays of planets for free
 * capacity and allocates from it, creating and appending a new planet when
 * none has room. It sets the planet id of the allocation, or 0 on failure.
 *
 * @param space Pointer to the Space structure configured for the structure-of-arrays layout.
 * @param size_in_bytes The number of bytes to allocate.
 * @param planet_id Pointer to store the id of the planet the allocation landed in.
 * @param force_new_planet If true, always create a new planet.
 * @return Pointer to the allocated memory, or NULL on failure.
 */
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
static inline void *space__soa_alloc(Space *space, size_t size_in_bytes, size_t *planet_id, bool force_new_planet) {

    *planet_id = 0;
    for (size_t i = 0; i < space->count; ++i) {
        if (force_new_planet) {
            break;
        }

        size_t align_pcount = space_align_power2(8, space->planet_counts[i]);
        if (align_pcount + size_in_bytes > space->planet_capacitys[i]) {
            continue;
        }

        // TODO: Think about handling this by deleting the planet chunk in
        // between. We can't get the original pointer at this point anyway.
        // Recovery is outside the traditional behavior of this lib, which is
        // freeing the complete space at once and be sure that every allocated
        // memory is freed.
        //
        // We can't distinguish between an actual free call or destroying our
        // reference by setting it to NULL.
        //
        // Marvin Frohwitter 01.12.2025
        assert((char *) space->planet_elements[i] && "ERROR:SPACE: Memory inside a space was freed or set to NULL"
                                                     "by an external call outside the space api!");

        space->planet_counts[i] = align_pcount;
        void *place = &((char *) space->planet_elements[i])[space->planet_counts[i]];
        space->planet_counts[i] += size_in_bytes;
        *planet_id = space->planet_ids[i];
        return place;
    }

    Planet p;
    if (!space_init_planet(space, size_in_bytes, &p)) {
        return NULL;
    }
    p.count = size_in_bytes;

    if (!space__os_soa_dap_planet(space, p)) {
        space__free_memory(space, p.elements, p.capacity);
        return NULL;
    }

    *planet_id = p.id;
    return p.elements;
}
#endif

/**
 * @brief Core allocation function that allocates memory and optionally
 * returns the planet ID.
 *
 * This is the main internal allocation function that handles memory
 * allocation from the space. It searches existing planets for sufficient free
 * space, and if found, allocates from there. If force_new_planet is true or
 * no existing planet has enough space, a new planet is created. The planet ID
 * is useful for tracking which planet an allocation came from.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param size_in_bytes The number of bytes to allocate.
 * @param planet_id Pointer to store the ID of the planet where memory was
 * allocated; this value is set to 0 on failure.
 * @param force_new_planet If true, always allocates in a new planet; if
 * false, attempts to use existing planet space first.
 * @param called_from_debuger Flag indicating if called from debugger (internal use).
 * @return Pointer to the allocated memory, or NULL on failure.
 */
SPACEDEF void *space_alloc_planetid_impl(const char *file, const size_t line, Space *space, size_t size_in_bytes,
                                         size_t *planet_id, bool force_new_planet, bool called_from_debuger) {
    if (!space) {
        *planet_id = 0;
        return NULL;
    }

    void *out_ptr = NULL;

layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        out_ptr = space__dll_alloc(space, size_in_bytes, planet_id, force_new_planet);
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        out_ptr = space__da_alloc(space, size_in_bytes, planet_id, force_new_planet);
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        out_ptr = space__soa_alloc(space, size_in_bytes, planet_id, force_new_planet);
    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }

#ifdef SPACE_DEBUGGER
    if (space->memory_layout == SPACE_MEMORY_DOUBLE_LINKED_LIST) {
        space->last_capacity = space->count;
    } else {
        space->last_capacity = space->capacity;
    }
    space->last_count = space->count;
    if (!called_from_debuger) {
        Space *debug_space = space_get_debug_space();
        Spaces *debug_array = space_get_debug_array();
        if (!space_update_debug_array(debug_array, *space)) {
            if (debug_array->capacity <= debug_array->count) {
                size_t old_capacity = debug_array->capacity;
                void *old_ptr = debug_array->elements;
                debug_array->capacity = debug_array->capacity ? debug_array->capacity * 2 : 64;

                size_t id;
                debug_array->elements =
                    space_alloc_planetid_impl(__FILE__, __LINE__, debug_space,
                                              debug_array->capacity * sizeof(*debug_array->elements), &id, false, true);
                if (debug_array->elements == NULL) {
                    fprintf(stderr, "The allocation for the dynamic array has failed in: %s: %d\n", __FILE__, __LINE__);
                    abort();
                }

                if (old_capacity) {
                    memcpy(debug_array->elements, old_ptr, old_capacity * sizeof(*debug_array->elements));
                }
            }
            static size_t debug_id_counter = 0;
            space->debug_id = ++debug_id_counter;
            if (!space->file_of_first_call) {
                space->line_of_first_call = line;
                space->file_of_first_call = file;
            }
            debug_array->elements[debug_array->count++] = *space;
        }
    }
#endif  // SPACE_DEBUGGER
    (void) called_from_debuger;
    (void) file;
    (void) line;

    return out_ptr;
}

/**
 * @brief Allocates memory in a brand new planet, bypassing existing planet
 * capacity.
 *
 * This function always creates a new planet for the allocation rather than
 * using available space in existing planets. This is useful when you need to
 * isolate an allocation into its own memory area, which can be freed
 * independently.
 *
 * @param space Pointer to the Space structure.
 * @param size_in_bytes The number of bytes to allocate.
 * @param planet_id Pointer to store the ID of the newly created planet.
 * @return Pointer to the allocated memory, or NULL on failure.
 */
SPACEDEF void *space_malloc_planetid_force_new_planet_fl(const char *file, const size_t line, Space *space,
                                                         size_t size_in_bytes, size_t *planet_id) {
    return space_alloc_planetid_fl(file, line, space, size_in_bytes, planet_id, true);
}

/**
 * @brief Allocates zero-initialized memory array in a brand new planet.
 *
 * This function allocates an array of nmemb elements, each of the specified
 * size, in a newly created planet. All bytes are initialized to zero, making
 * this useful for allocating arrays, structures, or any data that needs to be
 * initially zeroed.
 *
 * @param space Pointer to the Space structure.
 * @param nmemb Number of elements to allocate.
 * @param size Size of each element in bytes.
 * @param planet_id Pointer to store the ID of the newly created planet.
 * @return Pointer to the allocated zero-initialized memory, or NULL on
 * failure.
 */
SPACEDEF void *space_calloc_planetid_force_new_planet_fl(const char *file, const size_t line, Space *space,
                                                         size_t nmemb, size_t size, size_t *planet_id) {
    size_t size_in_bytes = nmemb * size;
    void *ptr = space_malloc_planetid_force_new_planet_fl(file, line, space, size_in_bytes, planet_id);
    if (ptr) {
        memset(ptr, 0, size_in_bytes);
    }
    return ptr;
}

/**
 * @brief Reallocates memory in a new planet, copying data if necessary.
 *
 * @param space Pointer to the Space structure.
 * @param ptr Pointer to the existing memory to reallocate.
 * @param old_size The size of the existing memory.
 * @param new_size The new size to allocate.
 * @param planet_id Pointer to store the ID of the newly created planet.
 * @return Pointer to the reallocated memory, or NULL on failure.
 */
SPACEDEF void *space_realloc_planetid_force_new_planet_fl(const char *file, const size_t line, Space *space, void *ptr,
                                                          size_t old_size, size_t new_size, size_t *planet_id) {

    char *new_ptr = space_malloc_planetid_force_new_planet_fl(file, line, space, new_size, planet_id);
    if (new_ptr) {
        // This is to ensure memcpy() does not copy from NULL, this is undefended
        // behavior and a memory corruption.
        if (ptr) {
            // This is need if the this function shrinks the size to 0 and then the
            // caller wants to realloc a lager pointer. In the mean time another
            // allocation has taken the planet and a new planet was allocated to
            // provided the requested space.
            if (old_size) {
                memcpy(new_ptr, ptr, old_size > new_size ? new_size : old_size);
            }
        }
    }
    return new_ptr;
}

/**
 * @brief Allocates memory in the space and returns the planet ID for
 * tracking.
 *
 * This function allocates memory from the space, attempting to use existing
 * planet capacity first before creating new planets. The returned planet ID
 * can be used to identify which planet the allocation came from, which is
 * useful for debugging or memory management.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param size_in_bytes The number of bytes to allocate.
 * @param planet_id Pointer to store the ID of the planet where memory was
 * allocated; this value is set to 0 on failure.
 * @return Pointer to the allocated memory, or NULL on failure.
 */
SPACEDEF void *space_malloc_planetid_fl(const char *file, const size_t line, Space *space, size_t size_in_bytes,
                                        size_t *planet_id) {
    return space_alloc_planetid_fl(file, line, space, size_in_bytes, planet_id, false);
}

/**
 * @brief Allocates a zero-initialized array in the space and returns the
 * planet ID.
 *
 * This function allocates an array of nmemb elements, each of the specified
 * size, from the space. All bytes are initialized to zero. This is useful for
 * allocating arrays, structures, or any data that needs to start in a zeroed
 * state.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param nmemb Number of elements to allocate.
 * @param size Size of each element in bytes.
 * @param planet_id Pointer to store the ID of the planet where memory was
 * allocated; this value is set to 0 on failure.
 * @return Pointer to the allocated zero-initialized memory, or NULL on
 * failure.
 */
SPACEDEF void *space_calloc_planetid_fl(const char *file, const size_t line, Space *space, size_t nmemb, size_t size,
                                        size_t *planet_id) {
    size_t size_in_bytes = nmemb * size;
    void *ptr = space_malloc_planetid_fl(file, line, space, size_in_bytes, planet_id);
    if (ptr) {
        memset(ptr, 0, size_in_bytes);
    }
    return ptr;
}

/**
 * @brief Changes the size of an existing allocation, potentially moving it.
 *
 * This function attempts to resize an existing allocation to a new size. If
 * the current allocation is at the end of a planet with enough free space
 * following it, it may be expanded in place. Otherwise, a new allocation is
 * made and the old data is copied. This is similar to the standard realloc
 * function.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param ptr Pointer to the existing memory to resize.
 * @param old_size The size of the existing memory block.
 * @param new_size The new desired size.
 * @param planet_id Pointer to store the ID of the planet where memory is
 * allocated; this value is set to 0 on failure.
 * @return Pointer to the resized memory, or NULL on failure.
 */
SPACEDEF void *space_realloc_planetid_fl(const char *file, const size_t line, Space *space, void *ptr, size_t old_size,
                                         size_t new_size, size_t *planet_id) {
    if (old_size >= new_size) {
        Planet p = space_find_planet_from_ptr(space, ptr);
        if (p.id) {
            //
            // This is needed to ensure just this one allocation is in the planet.
            // If there is more than just one allocation the shrinking is not
            // possible, without keeping better track of the resulting holes and in
            // general the allocator assumes freeing all at once and not partial.
            //
            if (p.count == old_size) {
                // This is needed to achieve the free functionality that realloc
                // provides.
                p.count = new_size;
                space__set_new_count_for_planet(space, p.count, p.id);
            }
            *planet_id = p.id;
            return ptr;
        }
        *planet_id = 0;
        return NULL;
    }

    if (space_try_to_expand_in_place(space, ptr, old_size, new_size, planet_id)) {
        return ptr;
    }

    Planet old_p = space_find_planet_from_ptr(space, ptr);
    if (old_p.id && space__is_ptr_last_allocation_in_planet(old_p, ptr, old_size)) {
        // Prevent holes if the allocation was not possible in place.
        old_p.count -= old_size;
        space__set_new_count_for_planet(space, old_p.count, old_p.id);
    }

    char *new_ptr = space_malloc_planetid_fl(file, line, space, new_size, planet_id);
    if (new_ptr) {
        // This is to ensure memcpy() does not copy from NULL, this is undefended
        // behavior and a memory corruption.
        if (ptr) {
            // This is need if the this function shrinks the size to 0 and then the
            // caller wants to realloc a lager pointer. In the mean time another
            // allocation has taken the planet and a new planet was allocated to
            // provided the requested space.
            if (old_size) {
                if (ptr == new_ptr) {
                    memmove(new_ptr, ptr, old_size);
                } else {
                    memcpy(new_ptr, ptr, old_size);
                }
            }
        }
    }
    return new_ptr;
}

/**
 * @brief Allocates memory in a newly created planet, isolating the
 * allocation.
 *
 * This function always creates a new planet for the allocation rather than
 * using available space in existing planets. This ensures the allocation is
 * isolated in its own memory area, which can be useful for independent
 * lifetime management.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param size_in_bytes The number of bytes to allocate.
 * @return Pointer to the allocated memory, or NULL on failure.
 */
SPACEDEF void *space_malloc_force_new_planet_fl(const char *file, const size_t line, Space *space,
                                                size_t size_in_bytes) {
    size_t id = 0;
    return space_malloc_planetid_force_new_planet_fl(file, line, space, size_in_bytes, &id);
}

/**
 * @brief Allocates a zero-initialized array in a newly created planet.
 *
 * This function allocates an array of nmemb elements in a new planet, with
 * all bytes initialized to zero. This is useful for allocating arrays or
 * structures that need to start in a zeroed state while keeping the
 * allocation isolated.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param nmemb Number of elements to allocate.
 * @param size Size of each element in bytes.
 * @return Pointer to the allocated zero-initialized memory, or NULL on
 * failure.
 */
SPACEDEF void *space_calloc_force_new_planet_fl(const char *file, const size_t line, Space *space, size_t nmemb,
                                                size_t size) {
    size_t id = 0;
    return space_calloc_planetid_force_new_planet_fl(file, line, space, nmemb, size, &id);
}

/**
 * @brief Resizes an allocation by creating a new planet and copying data.
 *
 * This function always allocates new memory in a fresh planet rather than
 * trying to expand in place or use existing planet space. The old data is
 * copied to the new location. This ensures the allocation is isolated in its
 * own area.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param ptr Pointer to the existing memory to resize.
 * @param old_size The size of the existing memory block.
 * @param new_size The new desired size.
 * @return Pointer to the resized memory, or NULL on failure.
 */
SPACEDEF void *space_realloc_force_new_planet_fl(const char *file, const size_t line, Space *space, void *ptr,
                                                 size_t old_size, size_t new_size) {
    size_t id = 0;
    return space_realloc_planetid_force_new_planet_fl(file, line, space, ptr, old_size, new_size, &id);
}

/**
 * @brief Allocates raw memory from the space allocator.
 *
 * This is the primary allocation function for the space allocator. It
 * searches existing planets for available space and uses that first, creating
 * a new planet only when necessary. The allocated memory is uninitialized and
 * contains garbage values, similar to the standard malloc function.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param size_in_bytes The number of bytes to allocate.
 * @return Pointer to the allocated uninitialized memory, or NULL on failure.
 */
SPACEDEF void *space_malloc_fl(const char *file, const size_t line, Space *space, size_t size_in_bytes) {
    size_t id = 0;
    return space_malloc_planetid_fl(file, line, space, size_in_bytes, &id);
}

/**
 * @brief Allocates a zero-initialized array from the space.
 *
 * This function allocates an array of nmemb elements, each of the specified
 * size, from the space allocator. All bytes are initialized to zero. This is
 * useful for allocating arrays, structures, or any data that needs to start
 * in a cleared state.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param nmemb Number of elements to allocate.
 * @param size Size of each element in bytes.
 * @return Pointer to the allocated zero-initialized memory, or NULL on
 * failure.
 */
SPACEDEF void *space_calloc_fl(const char *file, const size_t line, Space *space, size_t nmemb, size_t size) {
    size_t id = 0;
    return space_calloc_planetid_fl(file, line, space, nmemb, size, &id);
}

/**
 * @brief Resizes an existing allocation within the space.
 *
 * This function changes the size of a previously allocated memory block. If
 * the current allocation is at the end of a planet with enough free space, it
 * may be expanded in place without copying. Otherwise, new memory is
 * allocated and the old data is copied over. This behaves similarly to the
 * standard realloc.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param ptr Pointer to the existing memory to resize.
 * @param old_size The size of the existing memory block.
 * @param new_size The new desired size.
 * @return Pointer to the resized memory, or NULL on failure.
 */
SPACEDEF void *space_realloc_fl(const char *file, const size_t line, Space *space, void *ptr, size_t old_size,
                                size_t new_size) {
    size_t id = 0;
    return space_realloc_planetid_fl(file, line, space, ptr, old_size, new_size, &id);
}

/**
 * @brief Pre-allocates a planet with the specified capacity in the space.
 *
 * This function creates a new planet with enough space for the specified
 * number of bytes, then immediately resets it to make the memory available
 * for use. This is useful for preparing the space with a known capacity
 * before performing multiple allocations, which can improve performance by
 * reducing reallocation.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param size_in_bytes The capacity to pre-allocate in bytes.
 * @return true if capacity was successfully initialized, false otherwise.
 */
SPACEDEF bool space_init_capacity_fl(const char *file, const size_t line, Space *space, size_t size_in_bytes) {
    if (!space || size_in_bytes == 0) {
        return false;
    }

    size_t planet_id = 0;
    if (space_malloc_planetid_fl(file, line, space, size_in_bytes, &planet_id)) {
        space_reset_planet_id(space, planet_id);
        return true;
    }
    return false;
}

/**
 * @brief Pre-allocates multiple planets with the specified capacity.
 *
 * This function creates multiple planets, each with the specified capacity,
 * then immediately resets them to make all the memory available. This is
 * useful for preparing the space with a known number of planet before
 * performing multiple allocations, which can improve performance by reducing
 * reallocation.
 *
 * @param file Source file name for debugging.
 * @param line Source line number for debugging.
 * @param space Pointer to the Space structure.
 * @param size_in_bytes The capacity for each planet in bytes.
 * @param count The number of planets to create and initialize.
 * @return true if all planets were successfully initialized, false otherwise.
 */
SPACEDEF bool space_init_capacity_in_count_plantes_fl(const char *file, const size_t line, Space *space,
                                                      size_t size_in_bytes, size_t count) {
    if (!space || count == 0 || size_in_bytes == 0) {
        return false;
    }

    if (count <= 16) {
        size_t ids[count];
        for (size_t i = 0; i < count; ++i) {
            if (!space_malloc_planetid_fl(file, line, space, size_in_bytes, &ids[i])) {
                return false;
            }
        }
        for (size_t i = 0; i < count; ++i) {
            if (!space_reset_planet_id(space, ids[i])) {
                return false;
            }
        }
    } else {
        void *ids = NULL;
        size_t size_to_alloc = sizeof(*(size_t *) ids) * count;

        ids = space__alloc_memory(space, size_to_alloc);
        if (ids == NULL) {
            return false;
        }

        for (size_t i = 0; i < count; ++i) {
            if (!space_malloc_planetid_fl(file, line, space, size_in_bytes, &((size_t *) ids)[i])) {
                space__free_memory(space, ids, size_to_alloc);
                return false;
            }
        }
        for (size_t i = 0; i < count; ++i) {
            if (!space_reset_planet_id(space, ((size_t *) ids)[i])) {
                space__free_memory(space, ids, size_to_alloc);
                return false;
            }
        }

        space__free_memory(space, ids, size_to_alloc);
    }

    return true;
}

/**
 * @brief Looks up which planet a pointer belongs to and returns its ID.
 *
 * This function searches through all planets in the space to find which one
 * contains the given pointer. It checks if the pointer falls within the
 * memory range of any planet's data buffer. Returns 0 if the pointer is not
 * found in any planet.
 *
 * @param space Pointer to the Space structure to search.
 * @param ptr Pointer to the memory address to find the planet for.
 * @return The unique ID of the planet containing the pointer, or 0 if not
 * found.
 */
SPACEDEF size_t space_find_planet_id_from_ptr(Space *space, void *ptr) {
    if (!ptr || !space) {
        return 0;
    }
    if (!space->count) {
        return 0;
    }

layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        if (!space->sun || !space->sun->planet.elements) {
            return 0;
        }

        size_t i = 0;
        for (Big_Planet *big_planet = space->sun; big_planet && i < space->count; big_planet = big_planet->next, ++i) {
            if ((char *) big_planet->planet.elements <= (char *) ptr &&
                (char *) big_planet->planet.elements + big_planet->planet.capacity > (char *) ptr) {
                return big_planet->planet.id;
            }
        }
        assert(i == space->count);
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        if (!space->elements) {
            return 0;
        }

        for (size_t i = 0; i < space->count; ++i) {
            if ((char *) space->elements[i].elements <= (char *) ptr &&
                (char *) space->elements[i].elements + space->elements[i].capacity > (char *) ptr) {
                return space->elements[i].id;
            }
        }

    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        if (!space->planet_elements) {
            return 0;
        }

        for (size_t i = 0; i < space->count; ++i) {
            if ((char *) (space->planet_elements[i]) <= (char *) ptr &&
                (char *) (space->planet_elements[i]) + space->planet_capacitys[i] > (char *) ptr) {
                return space->planet_ids[i];
            }
        }

    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }

    return 0;
}

/**
 * @brief Finds the index of a planet given its unique id.
 *
 * This internal function searches the space for a planet with the given id
 * and stores its position in the internal storage into the index pointer.
 *
 * @param space Pointer to the Space structure to search.
 * @param planet_id The unique id of the planet to look up.
 * @param index Pointer to store the position of the found planet.
 * @return true if a planet with the given id was found, false otherwise.
 */
SPACEDEF bool space_find_planet_index_from_planet_id(Space *space, size_t planet_id, size_t *index) {
    if (!space) {
        return false;
    }

layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        if (!space->sun) {
            return false;
        }

        size_t i = 0;
        for (Big_Planet *big_planet = space->sun;; big_planet = big_planet->next) {
            if (i >= space->count) return false;
            if (!big_planet) return false;
            if (big_planet->planet.id == planet_id) break;
            ++i;
        }

        *index = i;
        return true;
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        if (!space->elements) {
            return false;
        }

        for (size_t i = 0; i < space->count; ++i) {
            if (planet_id == space->elements[i].id) {
                *index = i;
                return true;
            }
        }

        return false;
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        if (!space->planet_elements) {
            return false;
        }
        for (size_t i = 0; i < space->count; ++i) {
            if (planet_id == space->planet_ids[i]) {
                *index = i;
                return true;
            }
        }

        return false;

    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }

    return false;
}

/**
 * @brief Looks up and returns the planet structure containing a pointer.
 *
 * This function searches through all planets in the space to find which one
 * contains the given pointer. It checks if the pointer falls within the
 * memory range of any planet's data buffer. Returns NULL if the pointer is
 * not found.
 *
 * @param space Pointer to the Space structure to search.
 * @param ptr Pointer to the memory address to find the planet for.
 * @return Pointer to the Planet structure containing the pointer, or NULL if
 * not found.
 */
SPACEDEF Planet space_find_planet_from_ptr(Space *space, void *ptr) {
    if (!ptr || !space) {
        return (Planet){0};
    }
    if (!space->count) {
        return (Planet){0};
    }

layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        if (!space->sun || !space->sun->planet.elements) {
            return (Planet){0};
        }

        size_t i = 0;
        for (Big_Planet *big_planet = space->sun; big_planet && i < space->count; big_planet = big_planet->next, ++i) {
            if ((char *) big_planet->planet.elements <= (char *) ptr &&
                (char *) big_planet->planet.elements + big_planet->planet.capacity > (char *) ptr) {
                return big_planet->planet;
            }
        }
        assert(i == space->count);
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        if (!space->elements) {
            return (Planet){0};
        }

        for (size_t i = 0; i < space->count; ++i) {
            if ((char *) space->elements[i].elements <= (char *) ptr &&
                (char *) space->elements[i].elements + space->elements[i].capacity > (char *) ptr) {
                return space->elements[i];
            }
        }

    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        if (!space->planet_elements) {
            return (Planet){0};
        }

        for (size_t i = 0; i < space->count; ++i) {
            if ((char *) (space->planet_elements[i]) <= (char *) ptr &&
                (char *) (space->planet_elements[i]) + space->planet_capacitys[i] > (char *) ptr) {
                return (Planet){
                    .elements = space->planet_elements[i],
                    .count = space->planet_counts[i],
                    .capacity = space->planet_capacitys[i],
                    .id = space->planet_ids[i],
                };
            }
        }

    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }

    return (Planet){0};
}

/**
 * @brief Looks up and returns the Big_Planet structure containing a pointer.
 *
 * This function searches through all big_planets in the space to find which
 * one contains the given planet. Returns NULL if the pointer is not found.
 *
 *
 * @param space Pointer to the Space structure to search.
 * @param planet_id The planet_id where the meta data is searched for.
 * @return Pointer to the Big_Planet structure containing the Planet, or NULL
 * if not found.
 */
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
SPACEDECL Big_Planet *space_find_big_planet_from_planet_id(Space *space, size_t planet_id) {

    if (planet_id == 0 || !space) {
        return NULL;
    }
    if (space->memory_layout != SPACE_MEMORY_DOUBLE_LINKED_LIST) {
        return NULL;
    }

    if (!space->count) {
        return NULL;
    }
    if (!space->sun || !space->sun->planet.elements) {
        return NULL;
    }

    size_t i = 0;
    for (Big_Planet *big_planet = space->sun; big_planet && i < space->count; big_planet = big_planet->next, ++i) {
        if (planet_id == big_planet->planet.id) {
            return big_planet;
        }
    }

    assert(i == space->count);
    return NULL;
}
#endif

/**
 * @brief Attempts to expand a memory allocation in place without moving it.
 *
 * This function checks if an existing allocation can be extended without
 * reallocating and moving the data. It succeeds only if the pointer is at
 * the end of a planet's used memory and there is enough free capacity
 * following it. This is more efficient than a full reallocation when
 * possible.
 *
 * @param space Pointer to the Space structure.
 * @param ptr Pointer to the existing memory to expand.
 * @param old_size The current size of the allocation in bytes.
 * @param new_size The desired new size in bytes.
 * @param planet_id Pointer to store the planet ID if expansion succeeds;
 *                 set to 0 if expansion fails.
 * @return true if the memory was successfully expanded in place; false
 * otherwise.
 */
SPACEDEF bool space_try_to_expand_in_place(Space *space, void *ptr, size_t old_size, size_t new_size,
                                           size_t *planet_id) {

    Planet p = space_find_planet_from_ptr(space, ptr);
    if (p.id == 0 || !space__is_ptr_last_allocation_in_planet(p, ptr, old_size) ||
        (p.count - old_size + new_size > p.capacity)) {
        *planet_id = 0;
        return false;
    }

    if (!space__set_new_count_for_planet(space, p.count - old_size + new_size, p.id)) {
        return false;
    }

    *planet_id = p.id;
    return true;
}

/**
 * @brief The function sets a new value in the count filed for the planet with the given id.
 *
 * @param space Pointer to the Space structure.
 * @param new_count The count that should be set in the planet.
 * @param planet_id The id of the planet where the new value should be set.
 * @return True if setting the new count was successful, otherwise false.
 */
SPACEDEF bool space__set_new_count_for_planet(Space *space, size_t new_count, size_t planet_id) {
    size_t index;
    if (!space_find_planet_index_from_planet_id(space, planet_id, &index)) {
        return false;
    }

layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        Big_Planet *big_planet = space_find_big_planet_from_planet_id(space, planet_id);
        big_planet->planet.count = new_count;
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        space->elements[index].count = new_count;
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        space->planet_counts[index] = new_count;
    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }
    return true;
}

/**
 * @brief Gathers statistics about current memory usage in the space.
 *
 * This function collects information about all planets in the space,
 * including the total number of planets, the total allocated capacity across
 * all planets, and the total used memory (count). This is useful for
 * debugging, logging, or implementing memory usage tracking.
 *
 * @param space Pointer to the Space structure to report on.
 * @param report Pointer to the Space_Report structure that will be filled
 *               with the current memory statistics.
 * @return true if the report was successfully generated; false if space is
 * NULL or if the statistics would overflow.
 */
SPACEDEF bool space_report_allocations(Space *space, Space_Report *report) {
    if (!space) {
        return false;
    }
    report->planet_count = space->count;

layout_rerun:
    switch (space->memory_layout) {
    case 0: space->memory_layout = SPACE_MEMORY_LAYOUT_METHOD_DEFAULT; goto layout_rerun;
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DOUBLE_LINKED_LIST
    case SPACE_MEMORY_DOUBLE_LINKED_LIST: {
        size_t i = 0;
        for (Big_Planet *big_planet = space->sun; big_planet && i < space->count; big_planet = big_planet->next, ++i) {
            if (report->allocated_capacity + big_planet->planet.capacity > SIZE_MAX ||
                report->allocated_count + big_planet->planet.count > SIZE_MAX) {
                return false;
            }

            report->allocated_capacity += big_planet->planet.capacity;
            report->allocated_count += big_planet->planet.count;
        }
        assert(i == space->count);
    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_DYNAMIC_ARRAY
    case SPACE_MEMORY_DYNAMIC_ARRAY: {
        for (size_t i = 0; i < space->count; ++i) {
            if (report->allocated_capacity + space->elements[i].capacity > SIZE_MAX ||
                report->allocated_count + space->elements[i].count > SIZE_MAX) {
                return false;
            }

            report->allocated_capacity += space->elements[i].capacity;
            report->allocated_count += space->elements[i].count;
        }

    } break;
#endif
#if SPACE_MEMORY_LAYOUT_METHOD & SPACE_MEMORY_STUCT_OF_ARRAYS
    case SPACE_MEMORY_STUCT_OF_ARRAYS: {
        for (size_t i = 0; i < space->count; ++i) {
            if (report->allocated_capacity + space->planet_capacitys[i] > SIZE_MAX ||
                report->allocated_count + space->planet_counts[i] > SIZE_MAX) {
                return false;
            }

            report->allocated_capacity += space->planet_capacitys[i];
            report->allocated_count += space->planet_counts[i];
        }

    } break;
#endif
    default: assert(false && "UNREACHABLE: This memory layout is not supported");
    }

    return true;
}

/**
 * @brief Aligns a value up to the specified alignment boundary.
 *
 * This function rounds up the given value to the next multiple of the
 * alignment. For example, with alignment of 8, a value of 5 becomes 8, 8
 * becomes 8, and 9 becomes 16. This is useful for ensuring memory or index
 * alignment.
 *
 * @param alignment The alignment boundary to use (must be > 0).
 * @param value The value to align.
 * @return The smallest value >= the input value that is a multiple of
 * alignment.
 */
SPACEDEF size_t space_align(size_t alignment, size_t value) {
    if (alignment == 0) {
        return value;
    }
    return ((value + alignment - 1) / alignment) * alignment;
}

/**
 * @brief Aligns a value to a power-of-two alignment boundary using bitwise
 * operations.
 *
 * This function efficiently rounds up the value to the next multiple of a
 * power-of-two alignment using bitwise AND. This is faster than
 * division-based alignment for power-of-two values. The alignment must be a
 * power of 2.
 *
 * @param alignment The power-of-two alignment boundary to use.
 * @param value The value to align.
 * @return The smallest value >= the input value that is a multiple of
 * alignment.
 */
SPACEDEF size_t space_align_power2(size_t alignment, size_t value) {
    if (alignment == 0) {
        return value;
    }
    assert((alignment & (alignment - 1)) == 0 && "INCORRECT ALLIMENT VALUE");
    return (value + alignment - 1) & ~(alignment - 1);
}

#endif  // SPACE_IMPLEMENTATION
