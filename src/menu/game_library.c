/**
 * @file game_library.c
 * @brief Finds the games on the card and keeps a sorted list of them.
 * @ingroup menu
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <rdk.h>

#include "game_library.h"

#define CACHE_MAGIC             (0x474C4942) // "GLIB"
#define CACHE_VERSION           (3)
#define CACHE_IO_SIZE           (4096)

#define ARENA_CHUNK_SIZE        (16 * 1024)

#define MAX_DIRECTORIES         (2048)
#define MAX_DEPTH               (8)
#define MAX_NAME_LENGTH         (255)

#define ROM_HEADER_SIZE         (64)
#define ROM_HEADER_TITLE        (0x20)
#define ROM_HEADER_TITLE_LENGTH (20)
#define ROM_HEADER_CODE         (0x3B)
#define ROM_HEADER_VERSION      (0x3F)
#define ROM_VERSION_MAX         (15)
#define ROM_MIN_SIZE            (0x1000)

#define FNV_OFFSET              (0xCBF29CE484222325ULL)
#define FNV_PRIME               (0x100000001B3ULL)

#define ART_KEY_HASH            (1ULL << 63)

#define GAME_FLAGS_SAVED        (GAME_FLAG_HEADER | GAME_FLAG_HIDDEN | GAME_FLAG_TALL)


/** @brief Chunk of memory for strings that are all freed together. */
typedef struct arena_chunk_s {
    struct arena_chunk_s *next;
    size_t used;
    size_t size;
    char data[];
} arena_chunk_t;

typedef struct {
    arena_chunk_t *arena;
    const char **dirs;          // Paths relative to the storage root, without slashes around them
    int dir_count;
    int dir_capacity;
    game_t *games;
    int game_count;
    int game_capacity;
    bool truncated;
} game_list_t;

typedef struct {
    bool running;
    bool dir_open;
    int dir;
    dir_t info;
    game_list_t list;
    int32_t *lookup;            // Hash table with the games of the current list, by path
    uint32_t lookup_mask;
    bool compare_only;          // Don't make a list, only find out if it would be different
    int compare_count;
    uint64_t compare_sum;
    bool info_files;            // Found a file with metadata of a game
} game_scan_t;


typedef struct {
    const char *extension;
    game_system_t system;
    const char *art_folder;
} rom_type_t;

static const rom_type_t rom_types[] = {
    { "z64", SYSTEM_N64, NULL },
    { "n64", SYSTEM_N64, NULL },
    { "v64", SYSTEM_N64, NULL },
    { "rom", SYSTEM_N64, NULL },
    { "sfc", SYSTEM_SNES, "snes" },
    { "smc", SYSTEM_SNES, "snes" },
    { "nes", SYSTEM_NES, "nes" },
    // The same name can be a different game on another handheld or console, so these don't share a folder
    { "gb", SYSTEM_GB, "gb" },
    { "gbc", SYSTEM_GB, "gbc" },
    { "sms", SYSTEM_SEGA, "sms" },
    { "gg", SYSTEM_SEGA, "gg" },
    { "sg", SYSTEM_SEGA, "sg" },
};

// The menu's own folders hold emulators and disk system files, which are ROMs but not games
static const char *skipped_root_dirs[] = { "menu", "ED64", "ED64P", "System Volume Information", NULL };
static const char *skipped_root_files[] = {
    "sc64menu.n64", "N64FlashcartMenu.n64", "menu.n64", "menu.bin", "OS64.v64", "OS64P.v64", NULL
};
static const char *skipped_dirs[] = { "saves", "$RECYCLE.BIN", NULL };

static char *prefix;
static char *cache_path;
static int max_games;
static bool save_memory;
static game_list_t library;
static game_scan_t scan;
static uint32_t generation;
static uint32_t headers_read;
static bool info_files = true;
static bool dirty;


static char *arena_store (game_list_t *list, const char *string, size_t length) {
    arena_chunk_t *chunk = list->arena;

    if (!chunk || (chunk->size - chunk->used) < (length + 1)) {
        size_t size = (length + 1) > ARENA_CHUNK_SIZE ? (length + 1) : ARENA_CHUNK_SIZE;
        chunk = malloc(sizeof(arena_chunk_t) + size);
        if (!chunk) {
            return NULL;
        }
        chunk->next = list->arena;
        chunk->used = 0;
        chunk->size = size;
        list->arena = chunk;
    }

    char *stored = &chunk->data[chunk->used];
    memcpy(stored, string, length);
    stored[length] = '\0';
    chunk->used += length + 1;
    return stored;
}

static void list_free (game_list_t *list) {
    while (list->arena) {
        arena_chunk_t *next = list->arena->next;
        free(list->arena);
        list->arena = next;
    }
    free(list->dirs);
    free(list->games);
    memset(list, 0, sizeof(*list));
}

static bool grow (void **items, int *capacity, int needed, size_t item_size) {
    if (needed <= *capacity) {
        return true;
    }
    int new_capacity = *capacity ? (*capacity + (*capacity / 2)) : 64;
    if (new_capacity < needed) {
        new_capacity = needed;
    }
    void *grown = realloc(*items, new_capacity * item_size);
    if (!grown) {
        return false;
    }
    *items = grown;
    *capacity = new_capacity;
    return true;
}

static bool list_add_dir (game_list_t *list, const char *path, size_t length) {
    if (list->dir_count >= MAX_DIRECTORIES) {
        return false;
    }
    if (!grow((void **)(&list->dirs), &list->dir_capacity, list->dir_count + 1, sizeof(*list->dirs))) {
        return false;
    }
    const char *stored = arena_store(list, path, length);
    if (!stored) {
        return false;
    }
    list->dirs[list->dir_count++] = stored;
    return true;
}

static bool matches_any (const char *name, const char *const *list) {
    for (int i = 0; list[i]; i++) {
        if (strcasecmp(name, list[i]) == 0) {
            return true;
        }
    }
    return false;
}

static const rom_type_t *find_rom_type (const char *name) {
    const char *extension = strrchr(name, '.');
    if (!extension) {
        return NULL;
    }
    for (size_t i = 0; i < sizeof(rom_types) / sizeof(rom_types[0]); i++) {
        if (strcasecmp(extension + 1, rom_types[i].extension) == 0) {
            return &rom_types[i];
        }
    }
    return NULL;
}

static game_t *list_add_game (game_list_t *list, int dir, const char *name, size_t length, uint32_t size) {
    if (list->game_count >= max_games) {
        list->truncated = true;
        return NULL;
    }
    if (!grow((void **)(&list->games), &list->game_capacity, list->game_count + 1, sizeof(*list->games))) {
        list->truncated = true;
        return NULL;
    }

    game_t *game = &list->games[list->game_count];
    memset(game, 0, sizeof(*game));

    char title[GAME_TITLE_LENGTH];
    game->name = arena_store(list, name, length);
    if (game->name) {
        game_title_from_filename(game->name, title, sizeof(title));
        // Most names without tags are their own title, except for the extension
        game->title = arena_store(list, title, strlen(title));
    }
    if (!game->name || !game->title) {
        list->truncated = true;
        return NULL;
    }
    game->dir = dir;
    game->size = size;
    game->system = find_rom_type(game->name)->system;
    if (game->system != SYSTEM_N64) {
        // Their headers have nothing that box art could be found with
        game->flags = GAME_FLAG_HEADER;
        const char *revision = strstr(name, "(Rev ");
        game->version = revision ? atoi(revision + strlen("(Rev ")) : 0;
    }
    list->game_count++;
    return game;
}


/** @brief Length of an article at the start of a string, with the space after it. */
static size_t article_length (const char *string) {
    static const char *articles[] = { "The ", "A ", "An ", NULL };
    for (int i = 0; articles[i]; i++) {
        size_t length = strlen(articles[i]);
        if (strncasecmp(string, articles[i], length) == 0) {
            return length;
        }
    }
    return 0;
}

/** @brief Turn "Title, The - Subtitle" into "The Title - Subtitle". */
static void restore_article (char *title, size_t size) {
    static const char *articles[] = { "The", "A", "An", NULL };

    for (char *comma = strstr(title, ", "); comma; comma = strstr(comma + 1, ", ")) {
        for (int i = 0; articles[i]; i++) {
            size_t length = strlen(articles[i]);
            char *end = comma + 2 + length;

            if (strncasecmp(comma + 2, articles[i], length) != 0) {
                continue;
            }
            if (*end != '\0' && strncmp(end, " - ", 3) != 0) {
                continue;
            }

            // The new title is one character shorter: ", The" becomes "The "
            char restored[GAME_TITLE_LENGTH];
            snprintf(restored, sizeof(restored), "%.*s %.*s%s",
                (int)(length), comma + 2, (int)(comma - title), title, end);
            snprintf(title, size, "%s", restored);
            return;
        }
    }
}

void game_title_from_filename (const char *name, char *title, size_t size) {
    const char *end = strrchr(name, '.');
    if (!end || end == name) {
        end = name + strlen(name);
    }

    char clean[GAME_TITLE_LENGTH];
    size_t limit = (size < sizeof(clean)) ? size : sizeof(clean);
    bool has_spaces = memchr(name, ' ', end - name) != NULL;

    for (int keep_tags = 0; keep_tags < 2; keep_tags++) {
        size_t length = 0;
        int depth = 0;

        for (const char *c = name; c < end; c++) {
            char character = *c;
            if (!keep_tags && (character == '(' || character == '[')) {
                depth++;
                continue;
            }
            if (!keep_tags && (character == ')' || character == ']')) {
                depth = (depth > 0) ? depth - 1 : 0;
                continue;
            }
            if (depth > 0) {
                continue;
            }
            if (character == '_' && !has_spaces) {
                character = ' ';
            }
            if (character == ' ' && (length == 0 || clean[length - 1] == ' ')) {
                continue;
            }
            if (length + 1 >= limit) {
                // Don't leave half of a UTF-8 character behind
                while (length > 0 && ((unsigned char)(*c) & 0xC0) == 0x80) {
                    c--;
                    length--;
                }
                break;
            }
            clean[length++] = character;
        }
        while (length > 0 && clean[length - 1] == ' ') {
            length--;
        }
        clean[length] = '\0';

        if (length > 0) {
            break;
        }
    }

    restore_article(clean, sizeof(clean));
    snprintf(title, size, "%s", clean);
}

int game_title_compare (const char *a, const char *b) {
    // Only skip "The": most titles starting with "A" are looked for under A
    if (strncasecmp(a, "The ", 4) == 0) {
        a += article_length(a);
    }
    if (strncasecmp(b, "The ", 4) == 0) {
        b += article_length(b);
    }
    return strcasecmp(a, b);
}

/** @brief Compare file names without the extension, so that "Game (USA)" comes before "Game (USA) (Rev 1)". */
static int compare_names (const char *a, const char *b) {
    const char *dot_a = strrchr(a, '.');
    const char *dot_b = strrchr(b, '.');
    size_t length_a = dot_a ? (size_t)(dot_a - a) : strlen(a);
    size_t length_b = dot_b ? (size_t)(dot_b - b) : strlen(b);
    int order = strncasecmp(a, b, (length_a < length_b) ? length_a : length_b);
    if (order == 0 && length_a != length_b) {
        order = (length_a < length_b) ? -1 : 1;
    }
    return (order != 0) ? order : strcasecmp(a, b);
}

static int compare_games (const void *pa, const void *pb) {
    const game_t *a = pa;
    const game_t *b = pb;

    int order = (int)(a->system) - (int)(b->system);
    if (order == 0) {
        order = game_title_compare(a->title, b->title);
    }
    if (order == 0) {
        order = compare_names(a->name, b->name);
    }
    if (order == 0) {
        order = (int)(a->dir) - (int)(b->dir);
    }
    return order;
}


static uint64_t fnv_add (uint64_t hash, const void *data, size_t length) {
    const uint8_t *bytes = data;
    for (size_t i = 0; i < length; i++) {
        hash = (hash ^ bytes[i]) * FNV_PRIME;
    }
    return hash;
}

static uint32_t hash_game (const char *dir, const char *name) {
    uint64_t hash = FNV_OFFSET;
    hash = fnv_add(hash, dir, strlen(dir));
    hash = fnv_add(hash, "/", 1);
    hash = fnv_add(hash, name, strlen(name));
    return (uint32_t)(hash ^ (hash >> 32));
}

static void lookup_build (void) {
    uint32_t size = 64;
    while (size < (uint32_t)(library.game_count) * 2) {
        size *= 2;
    }

    scan.lookup = malloc(size * sizeof(*scan.lookup));
    if (!scan.lookup) {
        return; // Headers will be read again, which is slower but works
    }
    scan.lookup_mask = size - 1;
    memset(scan.lookup, 0xFF, size * sizeof(*scan.lookup));

    for (int i = 0; i < library.game_count; i++) {
        const game_t *game = &library.games[i];
        uint32_t slot = hash_game(library.dirs[game->dir], game->name) & scan.lookup_mask;
        while (scan.lookup[slot] >= 0) {
            slot = (slot + 1) & scan.lookup_mask;
        }
        scan.lookup[slot] = i;
    }
}

static const game_t *lookup_find (const char *dir, const char *name) {
    if (!scan.lookup) {
        return NULL;
    }
    uint32_t slot = hash_game(dir, name) & scan.lookup_mask;
    while (scan.lookup[slot] >= 0) {
        const game_t *game = &library.games[scan.lookup[slot]];
        if (strcmp(game->name, name) == 0 && strcmp(library.dirs[game->dir], dir) == 0) {
            return game;
        }
        slot = (slot + 1) & scan.lookup_mask;
    }
    return NULL;
}


void game_library_init (const char *storage_prefix, const char *cache_file, int limit, bool low_memory) {
    game_library_free();
    save_memory = low_memory;
    prefix = strdup(storage_prefix);
    cache_path = strdup(cache_file);
    max_games = limit;
}

/** @brief Number for a file. The sum over all files doesn't depend on the order they are found in. */
static uint64_t file_number (const char *dir, const char *name, uint32_t size) {
    uint64_t hash = fnv_add(FNV_OFFSET, dir, strlen(dir));
    hash = fnv_add(hash, "/", 1);
    hash = fnv_add(hash, name, strlen(name));
    return fnv_add(hash, &size, sizeof(size));
}

static bool compare_with_library (void) {
    if (library.truncated || scan.compare_count != library.game_count) {
        return false;
    }
    uint64_t sum = 0;
    for (int i = 0; i < library.game_count; i++) {
        const game_t *game = &library.games[i];
        sum += file_number(library.dirs[game->dir], game->name, game->size);
    }
    return sum == scan.compare_sum;
}

static void scan_free (void) {
    if (scan.dir_open) {
        // The directory can only be closed by reading it to the end
        char path[GAME_PATH_LENGTH];
        snprintf(path, sizeof(path), "%s%s", prefix, scan.list.dirs[scan.dir]);
        while (dir_findnext(path, &scan.info) == 0) {}
    }
    list_free(&scan.list);
    free(scan.lookup);
    memset(&scan, 0, sizeof(scan));
}

void game_library_free (void) {
    scan_free();
    list_free(&library);
    free(prefix);
    free(cache_path);
    prefix = NULL;
    cache_path = NULL;
    dirty = false;
    info_files = true;
    generation++;
}

void game_library_scan_start (void) {
    scan_free();
    if (!prefix || !list_add_dir(&scan.list, "", 0)) {
        return;
    }
    if (save_memory && library.game_count > 0) {
        // There may not be enough memory for two lists
        scan.compare_only = true;
    } else {
        lookup_build();
    }
    scan.running = true;
}

static int path_depth (const char *path) {
    int depth = (*path != '\0') ? 1 : 0;
    for (; *path; path++) {
        if (*path == '/') {
            depth++;
        }
    }
    return depth;
}

static bool has_ending (const char *name, size_t length, const char *ending) {
    size_t ending_length = strlen(ending);
    return length > ending_length && strcasecmp(&name[length - ending_length], ending) == 0;
}

static void scan_entry (const char *dir) {
    const char *name = scan.info.d_name;
    size_t length = strlen(name);
    bool is_root = (*dir == '\0');

    if (length == 0 || length > MAX_NAME_LENGTH || name[0] == '.') {
        return; // Hidden, or left behind by macOS ("._" files)
    }

    if (scan.info.d_type == DT_DIR) {
        if (matches_any(name, skipped_dirs) || (is_root && matches_any(name, skipped_root_dirs))) {
            return;
        }
        if (path_depth(dir) >= MAX_DEPTH) {
            return;
        }
        char path[GAME_PATH_LENGTH];
        int written = snprintf(path, sizeof(path), "%s%s%s", dir, is_root ? "" : "/", name);
        if (written > 0 && (size_t)(written) < sizeof(path) - MAX_NAME_LENGTH - 16) {
            list_add_dir(&scan.list, path, written);
        }
        return;
    }

    if (has_ending(name, length, ".meta") || has_ending(name, length, ".metadata.ini")) {
        scan.info_files = true;
        return;
    }
    if (!find_rom_type(name) || (is_root && matches_any(name, skipped_root_files))) {
        return;
    }
    if (scan.info.d_size >= 0 && scan.info.d_size < ROM_MIN_SIZE) {
        return;
    }

    uint32_t size = (scan.info.d_size > 0) ? scan.info.d_size : 0;
    if (scan.compare_only) {
        scan.compare_count++;
        scan.compare_sum += file_number(dir, name, size);
        return;
    }

    const game_t *known = lookup_find(dir, name);
    bool same = known && known->size == size;

    game_t *game = list_add_game(&scan.list, scan.dir, name, length, size);
    if (game && same && (known->flags & GAME_FLAG_HEADER)) {
        memcpy(game->code, known->code, sizeof(game->code));
        game->version = known->version;
        if (known->header_title) {
            game->header_title = arena_store(&scan.list, known->header_title, strlen(known->header_title));
        }
        game->flags |= known->flags & GAME_FLAGS_SAVED;
    }
}

static bool lists_equal (const game_list_t *a, const game_list_t *b) {
    if (a->game_count != b->game_count) {
        return false;
    }
    for (int i = 0; i < a->game_count; i++) {
        const game_t *ga = &a->games[i];
        const game_t *gb = &b->games[i];
        if (ga->size != gb->size || strcmp(ga->name, gb->name) != 0
                || strcmp(a->dirs[ga->dir], b->dirs[gb->dir]) != 0) {
            return false;
        }
    }
    return true;
}

static void scan_finish (void) {
    if (scan.list.game_count > 0) {
        qsort(scan.list.games, scan.list.game_count, sizeof(game_t), compare_games);
    }

    if (lists_equal(&scan.list, &library)) {
        library.truncated = scan.list.truncated;
    } else {
        list_free(&library);
        library = scan.list;
        memset(&scan.list, 0, sizeof(scan.list));
        generation++;
        dirty = true;
    }

    scan.running = false;
    scan_free();
}

bool game_library_scan_step (int max_entries) {
    if (!scan.running) {
        return false;
    }

    char path[GAME_PATH_LENGTH];

    for (int i = 0; i < max_entries; i++) {
        if (scan.dir >= scan.list.dir_count) {
            if (scan.compare_only) {
                info_files = scan.info_files;
                if (compare_with_library()) {
                    scan_free();
                    return true;
                }
                // Something is different, so start over and make a new list without the old one
                list_free(&library);
                generation++;
                game_library_scan_start();
                return !scan.running;
            }
            info_files = scan.info_files;
            scan_finish();
            return true;
        }

        const char *dir = scan.list.dirs[scan.dir];
        snprintf(path, sizeof(path), "%s%s", prefix, dir);

        int result = scan.dir_open ? dir_findnext(path, &scan.info) : dir_findfirst(path, &scan.info);
        if (result != 0) {
            // End of the directory, or it can't be read. The other ones may still be fine.
            scan.dir_open = false;
            scan.dir++;
            continue;
        }

        scan.dir_open = true;
        scan_entry(dir);
    }

    return false;
}

bool game_library_is_scanning (void) {
    return scan.running;
}

int game_library_scan_found (void) {
    return scan.running ? scan.list.game_count : library.game_count;
}

bool game_library_is_truncated (void) {
    return library.truncated;
}

uint32_t game_library_generation (void) {
    return generation;
}

int game_library_count (void) {
    return library.game_count;
}

game_t *game_library_get (int index) {
    if (index < 0 || index >= library.game_count) {
        return NULL;
    }
    return &library.games[index];
}

bool game_library_get_path (const game_t *game, char *buffer, size_t size) {
    const char *dir = library.dirs[game->dir];
    int length = snprintf(buffer, size, "%s%s%s%s", prefix, dir, *dir ? "/" : "", game->name);
    return length > 0 && (size_t)(length) < size;
}

int game_library_find (const char *path) {
    // Other parts of the menu are not consistent about the number of slashes after the prefix
    size_t prefix_length = prefix ? strlen(prefix) : 0;
    while (prefix_length > 0 && prefix[prefix_length - 1] == '/') {
        prefix_length--;
    }
    const char *relative = path;
    if (prefix_length > 0 && strncmp(path, prefix, prefix_length) == 0) {
        relative += prefix_length;
    }
    while (*relative == '/') {
        relative++;
    }

    const char *name = strrchr(relative, '/');
    size_t dir_length = name ? (size_t)(name - relative) : 0;
    name = name ? name + 1 : relative;
    while (dir_length > 0 && relative[dir_length - 1] == '/') {
        dir_length--;
    }

    for (int i = 0; i < library.game_count; i++) {
        const game_t *game = &library.games[i];
        const char *dir = library.dirs[game->dir];
        if (strcmp(game->name, name) == 0 && strlen(dir) == dir_length
                && strncmp(dir, relative, dir_length) == 0) {
            return i;
        }
    }
    return -1;
}


static void parse_header (game_t *game, uint8_t *header) {
    // Dumps come in three byte orders, told apart by the first byte of the ROM
    if (header[0] == 0x40) {
        for (int i = 0; i < ROM_HEADER_SIZE; i += 4) {
            uint8_t a = header[i], b = header[i + 1];
            header[i] = header[i + 3];
            header[i + 1] = header[i + 2];
            header[i + 2] = b;
            header[i + 3] = a;
        }
    } else if (header[0] == 0x37) {
        for (int i = 0; i < ROM_HEADER_SIZE; i += 2) {
            uint8_t a = header[i];
            header[i] = header[i + 1];
            header[i + 1] = a;
        }
    }

    char title[ROM_HEADER_TITLE_LENGTH + 1];
    memcpy(title, &header[ROM_HEADER_TITLE], ROM_HEADER_TITLE_LENGTH);
    title[ROM_HEADER_TITLE_LENGTH] = '\0';
    for (int i = strlen(title) - 1; i >= 0 && title[i] == ' '; i--) {
        title[i] = '\0';
    }

    if (strcmp(title, "N64FlashcartMenu") == 0) {
        game->flags |= GAME_FLAG_HIDDEN;
        generation++;
    }

    memcpy(game->code, &header[ROM_HEADER_CODE], sizeof(game->code));
    for (size_t i = 0; i < sizeof(game->code); i++) {
        if (!isalnum((unsigned char)(game->code[i]))) {
            // Unlicensed games and some hacks have no usable code
            memset(game->code, 0, sizeof(game->code));
            break;
        }
    }

    // Homebrew keeps settings there, and hacks can have anything
    if (game->code[0] != '\0' && !game_is_homebrew(game) && header[ROM_HEADER_VERSION] <= ROM_VERSION_MAX) {
        game->version = header[ROM_HEADER_VERSION];
    }

    if (game_is_homebrew(game) && title[0] != '\0') {
        // The title becomes part of a path, so it must not lead anywhere else
        for (char *c = title; *c; c++) {
            if (*c == '/' || *c == '\\' || *c == ':' || (unsigned char)(*c) < 0x20) {
                *c = '_';
            }
        }
        if (strcmp(title, ".") != 0 && strcmp(title, "..") != 0) {
            game->header_title = arena_store(&library, title, strlen(title));
        }
    }
}

void game_library_read_header (game_t *game) {
    if (game->flags & GAME_FLAG_HEADER) {
        return;
    }

    char path[GAME_PATH_LENGTH];
    uint8_t header[ROM_HEADER_SIZE] __attribute__((aligned(16)));

    if (game_library_get_path(game, path, sizeof(path))) {
        FILE *f = fopen(path, "rb");
        if (f) {
            setbuf(f, NULL);
            if (fread(header, sizeof(header), 1, f) == 1) {
                parse_header(game, header);
            }
            fclose(f);
        }
    }

    // Set even if it failed: a file that can't be read now won't be readable in the next frame
    game->flags |= GAME_FLAG_HEADER;
    headers_read++;
    dirty = true;

    // Almost all Japanese boxes are tall, and nearly no others
    game_library_set_tall(game, game->code[3] == 'J' && !game_is_homebrew(game));
}

bool game_library_has_info_files (void) {
    return info_files;
}

uint32_t game_library_headers_read (void) {
    return headers_read;
}

void game_library_set_tall (game_t *game, bool tall) {
    if (((game->flags & GAME_FLAG_TALL) != 0) != tall) {
        game->flags ^= GAME_FLAG_TALL;
        dirty = true;
    }
}

bool game_is_tall (const game_t *game) {
    return (game->flags & (GAME_FLAG_TALL | GAME_FLAG_NO_ART)) == GAME_FLAG_TALL;
}

bool game_is_homebrew (const game_t *game) {
    return game->code[1] == 'E' && game->code[2] == 'D';
}

const char *game_get_art_folder (const game_t *game) {
    return find_rom_type(game->name)->art_folder;
}

uint64_t game_get_art_key (const game_t *game) {
    const char *folder = game_get_art_folder(game);
    if (folder) {
        uint64_t key = fnv_add(FNV_OFFSET, folder, strlen(folder));
        return fnv_add(key, game->name, strrchr(game->name, '.') - game->name) | ART_KEY_HASH;
    }
    if (!(game->flags & GAME_FLAG_HEADER) || game->code[0] == '\0') {
        return 0;
    }
    if (game_is_homebrew(game)) {
        if (!game->header_title) {
            return 0;
        }
        return fnv_add(FNV_OFFSET, game->header_title, strlen(game->header_title)) | ART_KEY_HASH;
    }
    uint64_t key = 0;
    for (size_t i = 0; i < sizeof(game->code); i++) {
        key = (key << 8) | (uint8_t)(game->code[i]);
    }
    return key;
}


/** @brief Buffered file access that keeps a checksum of everything that passed through. */
typedef struct {
    FILE *f;
    uint8_t *buffer;
    size_t position;
    size_t available;
    uint64_t hash;
    bool error;
} cache_io_t;

static void cache_flush (cache_io_t *io) {
    if (io->position > 0 && fwrite(io->buffer, io->position, 1, io->f) != 1) {
        io->error = true;
    }
    io->position = 0;
}

static void cache_write (cache_io_t *io, const void *data, size_t length) {
    const uint8_t *bytes = data;
    io->hash = fnv_add(io->hash, data, length);
    while (length > 0 && !io->error) {
        size_t part = CACHE_IO_SIZE - io->position;
        part = (part < length) ? part : length;
        memcpy(&io->buffer[io->position], bytes, part);
        io->position += part;
        bytes += part;
        length -= part;
        if (io->position == CACHE_IO_SIZE) {
            cache_flush(io);
        }
    }
}

static void cache_write_u32 (cache_io_t *io, uint32_t value) {
    uint8_t bytes[4] = { value >> 24, value >> 16, value >> 8, value };
    cache_write(io, bytes, sizeof(bytes));
}

static void cache_write_string (cache_io_t *io, const char *string) {
    size_t length = string ? strlen(string) : 0;
    uint8_t bytes[2] = { length >> 8, length };
    cache_write(io, bytes, sizeof(bytes));
    cache_write(io, string, length);
}

static bool cache_read (cache_io_t *io, void *data, size_t length) {
    uint8_t *bytes = data;
    size_t left = length;
    while (left > 0 && !io->error) {
        if (io->position == io->available) {
            io->position = 0;
            io->available = fread(io->buffer, 1, CACHE_IO_SIZE, io->f);
            if (io->available == 0) {
                io->error = true;
                break;
            }
        }
        size_t part = io->available - io->position;
        part = (part < left) ? part : left;
        memcpy(bytes, &io->buffer[io->position], part);
        io->position += part;
        bytes += part;
        left -= part;
    }
    if (io->error) {
        memset(data, 0, length);
        return false;
    }
    io->hash = fnv_add(io->hash, data, length);
    return true;
}

static uint32_t cache_read_u32 (cache_io_t *io) {
    uint8_t bytes[4];
    cache_read(io, bytes, sizeof(bytes));
    return ((uint32_t)(bytes[0]) << 24) | (bytes[1] << 16) | (bytes[2] << 8) | bytes[3];
}

/** @brief Read a string into a buffer. Returns its length, or -1 if it does not fit. */
static int cache_read_string (cache_io_t *io, char *buffer, size_t size) {
    uint8_t bytes[2];
    cache_read(io, bytes, sizeof(bytes));
    size_t length = (bytes[0] << 8) | bytes[1];
    if (length >= size || !cache_read(io, buffer, length)) {
        io->error = true;
        buffer[0] = '\0';
        return -1;
    }
    buffer[length] = '\0';
    if (strlen(buffer) != length) {
        io->error = true;
        return -1;
    }
    return length;
}

static bool cache_read_list (cache_io_t *io, game_list_t *list) {
    if (cache_read_u32(io) != CACHE_MAGIC || cache_read_u32(io) != CACHE_VERSION) {
        return false;
    }

    uint32_t dir_count = cache_read_u32(io);
    uint32_t game_count = cache_read_u32(io);
    list->truncated = cache_read_u32(io) != 0;
    if (io->error || dir_count > MAX_DIRECTORIES || game_count > (uint32_t)(max_games)) {
        return false;
    }

    char string[GAME_PATH_LENGTH];

    for (uint32_t i = 0; i < dir_count; i++) {
        int length = cache_read_string(io, string, sizeof(string) - MAX_NAME_LENGTH - 16);
        if (length < 0 || !list_add_dir(list, string, length)) {
            return false;
        }
    }

    for (uint32_t i = 0; i < game_count; i++) {
        uint32_t dir = cache_read_u32(io);
        uint32_t size = cache_read_u32(io);
        uint32_t flags = cache_read_u32(io);
        uint32_t version = cache_read_u32(io);
        char code[4];
        cache_read(io, code, sizeof(code));

        int length = cache_read_string(io, string, MAX_NAME_LENGTH + 1);
        if (length <= 0 || dir >= dir_count || !find_rom_type(string)) {
            return false;
        }
        game_t *game = list_add_game(list, dir, string, length, size);
        if (!game) {
            return false;
        }
        memcpy(game->code, code, sizeof(code));
        game->flags |= flags & GAME_FLAGS_SAVED;
        game->version = version;

        length = cache_read_string(io, string, ROM_HEADER_TITLE_LENGTH + 1);
        if (length < 0) {
            return false;
        }
        if (length > 0 && !(game->header_title = arena_store(list, string, length))) {
            return false;
        }
    }

    uint64_t hash = io->hash;
    uint32_t high = cache_read_u32(io);
    uint32_t low = cache_read_u32(io);
    return !io->error && high == (uint32_t)(hash >> 32) && low == (uint32_t)(hash);
}

bool game_library_load (void) {
    cache_io_t io = { .hash = FNV_OFFSET };
    game_list_t list = { 0 };
    bool ok = false;

    if (!cache_path || !(io.f = fopen(cache_path, "rb"))) {
        return false;
    }
    setbuf(io.f, NULL);

    io.buffer = malloc(CACHE_IO_SIZE);
    if (io.buffer) {
        ok = cache_read_list(&io, &list);
        free(io.buffer);
    }
    fclose(io.f);

    if (!ok) {
        list_free(&list);
        return false;
    }

    list_free(&library);
    library = list;
    generation++;
    dirty = false;
    return true;
}

bool game_library_save (void) {
    if (!dirty) {
        return true;
    }

    cache_io_t io = { .hash = FNV_OFFSET };
    if (!cache_path || !(io.buffer = malloc(CACHE_IO_SIZE))) {
        return false;
    }
    if (!(io.f = fopen(cache_path, "wb"))) {
        free(io.buffer);
        return false;
    }
    setbuf(io.f, NULL);

    cache_write_u32(&io, CACHE_MAGIC);
    cache_write_u32(&io, CACHE_VERSION);
    cache_write_u32(&io, library.dir_count);
    cache_write_u32(&io, library.game_count);
    cache_write_u32(&io, library.truncated);

    for (int i = 0; i < library.dir_count; i++) {
        cache_write_string(&io, library.dirs[i]);
    }
    for (int i = 0; i < library.game_count; i++) {
        const game_t *game = &library.games[i];
        cache_write_u32(&io, game->dir);
        cache_write_u32(&io, game->size);
        cache_write_u32(&io, game->flags & GAME_FLAGS_SAVED);
        cache_write_u32(&io, game->version);
        cache_write(&io, game->code, sizeof(game->code));
        cache_write_string(&io, game->name);
        cache_write_string(&io, game->header_title);
    }

    uint64_t hash = io.hash;
    cache_write_u32(&io, hash >> 32);
    cache_write_u32(&io, hash);
    cache_flush(&io);
    free(io.buffer);

    if (fclose(io.f)) {
        io.error = true;
    }
    if (io.error) {
        remove(cache_path);
        return false;
    }
    dirty = false;
    return true;
}
