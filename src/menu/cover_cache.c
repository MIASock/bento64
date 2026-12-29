/**
 * @file cover_cache.c
 * @brief Keeps the covers that are on screen in memory, and ready-made copies of all on the card.
 * @ingroup menu
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libspng/spng/spng.h>

#include "cover_cache.h"
#include "cover_image.h"
#include "cover_pack.h"
#include "rom_info.h"

#define MAX_SLOTS           (64)
#define MAX_WANTED          (64)
#define MAX_STORED          (4096)

// Larger files are not box art made for this menu, and may not fit in memory
#define MAX_PNG_SIZE        (512 * 1024)

// Time for one step of work. Leaves enough of a frame for drawing at 60 frames per second.
#define STEP_TICKS          (TICKS_FROM_MS(3))

// Games looked at in one step while searching for one that needs work
#define IDLE_SEARCH         (16)

#define OLD_ART_DIRECTORY   "menu/boxart"
#define ART_FILE            "boxart_front.png"
#define PACK_FILE_PREFIX    "covers-"

// Added to the keys of the two parts of tall covers
#define KEY_TOP             (1ULL << 62)
#define KEY_BOTTOM          (1ULL << 61)

typedef struct {
    uint16_t *pixels;
    uint64_t key;
    uint32_t last_used;
    bool ready;
    bool owned;             // Allocated here, and not part of the borrowed memory
} slot_t;

typedef enum {
    JOB_NONE,
    JOB_DECODE,
    JOB_STORE,
} job_state_t;

/** @brief The one cover that is being decoded. */
typedef struct {
    job_state_t state;
    game_t *game;           // NULL if the library changed since the start
    uint64_t key;           // Without the part
    slot_t *slots[COVER_PARTS];
    int part_count;
    int unstored;           // Parts that are not in the file yet
    uint8_t *png;
    spng_ctx *decoder;
    cover_image_t image;
    uint8_t *row;           // One row, or the whole picture if it is interlaced
    size_t row_size;
    bool interlaced;
    uint32_t ticks;
} job_t;

typedef struct {
    bool open;
    const char *storage_prefix;
    int width;
    int height;
    int stride;             // In bytes
    size_t cover_size;
    slot_t slots[MAX_SLOTS];
    int slot_count;
    uint32_t frame;
    game_t *wanted[MAX_WANTED];
    int wanted_count;
    cover_pack_t pack;
    job_t job;
    int idle_header;        // Next game to read the header of
    int idle_cover;         // Next game to prepare the cover of
    cover_stats_t stats;
} cover_cache_t;

static cover_cache_t cache;
static uint32_t shape_changes;


static uint64_t part_key (uint64_t key, bool tall, int part) {
    return tall ? key ^ ((part == 0) ? KEY_TOP : KEY_BOTTOM) : key;
}

static void set_tall (game_t *game, bool tall) {
    bool before = game_is_tall(game);
    game_library_set_tall(game, tall);
    shape_changes += game_is_tall(game) != before;
}

static void set_no_art (game_t *game) {
    shape_changes += game_is_tall(game);
    game->flags |= GAME_FLAG_NO_ART;
}

static void read_header (game_t *game) {
    bool before = game_is_tall(game);
    game_library_read_header(game);
    shape_changes += game_is_tall(game) != before;
}

uint32_t cover_cache_shape_changes (void) {
    return shape_changes;
}

static void job_end (void) {
    job_t *job = &cache.job;
    if (job->decoder) {
        spng_ctx_free(job->decoder);
    }
    cover_image_end(&job->image);
    free(job->row);
    free(job->png);
    memset(job, 0, sizeof(*job));
}

static void job_fail (void) {
    if (cache.job.game) {
        set_no_art(cache.job.game);
    }
    cache.stats.failed++;
    job_end();
}

bool cover_cache_open (const char *storage_prefix, const char *cache_directory, int width, int height,
                       void *borrowed, size_t borrowed_size, int slots, size_t reserve) {
    cover_cache_close();

    cache.storage_prefix = storage_prefix;
    cache.width = width;
    cache.height = height;
    cache.stride = ((width * sizeof(uint16_t)) + 7) & ~7;
    cache.cover_size = cache.stride * height;
    cache.cover_size = (cache.cover_size + COVER_PACK_SECTOR - 1) / COVER_PACK_SECTOR * COVER_PACK_SECTOR;
    cache.frame = 2; // So that empty slots don't look like they were used in the last frame

    slots = (slots < MAX_SLOTS) ? slots : MAX_SLOTS;

    uint8_t *memory = borrowed;
    while (memory && cache.slot_count < slots && borrowed_size >= cache.cover_size) {
        cache.slots[cache.slot_count++].pixels = (uint16_t *)(memory);
        memory += cache.cover_size;
        borrowed_size -= cache.cover_size;
    }

    while (cache.slot_count < slots) {
        heap_stats_t heap;
        sys_get_heap_stats(&heap);
        if ((size_t)(heap.total - heap.used) < cache.cover_size + reserve) {
            break;
        }
        void *pixels = malloc_uncached_aligned(64, cache.cover_size);
        if (!pixels) {
            break;
        }
        cache.slots[cache.slot_count].pixels = pixels;
        cache.slots[cache.slot_count].owned = true;
        cache.slot_count++;
    }

    if (cache.slot_count == 0) {
        return false;
    }

    // Without this file everything still works, but every cover is decoded again when needed
    char path[128];
    snprintf(path, sizeof(path), "%s/" PACK_FILE_PREFIX "%dx%d.bin", cache_directory, width, height);
    if (!cover_pack_open(&cache.pack, path, width, height, cache.cover_size, MAX_STORED)) {
        debugf("[COVERS] No file for ready-made covers: %s\n", path);
    }

    cache.open = true;
    debugf("[COVERS] %d covers in memory, %d in the file\n", cache.slot_count, cache.pack.count);
    return true;
}

void cover_cache_close (void) {
    if (!cache.open && cache.slot_count == 0) {
        return;
    }

    job_end();
    cover_pack_close(&cache.pack);
    for (int i = 0; i < cache.slot_count; i++) {
        if (cache.slots[i].owned) {
            free_uncached(cache.slots[i].pixels);
        }
    }
    memset(&cache, 0, sizeof(cache));
    cache.pack.file = -1;
}

void cover_cache_library_changed (void) {
    cache.wanted_count = 0;
    cache.job.game = NULL;
    cache.idle_header = 0;
    cache.idle_cover = 0;
}

void cover_cache_frame (void) {
    cache.frame++;
    cache.wanted_count = 0;
}

static slot_t *find_slot (uint64_t key) {
    for (int i = 0; i < cache.slot_count; i++) {
        if (cache.slots[i].ready && cache.slots[i].key == key) {
            return &cache.slots[i];
        }
    }
    return NULL;
}

/**
 * @brief Find the slot that was not needed for the longest time. NULL if all of them are in use.
 *
 * @param taken Slot that can't be used, or NULL.
 */
static slot_t *find_free_slot (const slot_t *taken) {
    slot_t *oldest = NULL;
    uint32_t oldest_age = 0;

    for (int i = 0; i < cache.slot_count; i++) {
        slot_t *slot = &cache.slots[i];
        uint32_t age = cache.frame - slot->last_used;
        if (slot == taken) {
            continue;
        }
        if (!slot->ready) {
            return slot;
        }
        // The RDP can still be drawing the last frame
        if (age >= 2 && age > oldest_age) {
            oldest = slot;
            oldest_age = age;
        }
    }
    return oldest;
}

cover_state_t cover_cache_get (game_t *game, cover_t *cover) {
    if (cover) {
        cover->part_count = 0;
    }
    if (!cache.open || (game->flags & GAME_FLAG_NO_ART)) {
        return COVER_NONE;
    }

    if (game->flags & GAME_FLAG_HEADER) {
        uint64_t key = game_get_art_key(game);
        if (key == 0) {
            return COVER_NONE;
        }
        bool tall = game_is_tall(game);
        int part_count = tall ? 2 : 1;
        int found = 0;
        for (int part = 0; part < part_count; part++) {
            slot_t *slot = find_slot(part_key(key, tall, part));
            if (!slot) {
                continue;
            }
            // Also keeps the first part while the second one is loading
            slot->last_used = cache.frame;
            found++;
            if (cover) {
                static surface_t surfaces[MAX_SLOTS];
                surface_t *surface = &surfaces[slot - cache.slots];
                *surface = surface_make(slot->pixels, FMT_RGBA16, cache.width, cache.height, cache.stride);
                cover->parts[part] = surface;
            }
        }
        if (found == part_count) {
            if (cover) {
                cover->part_count = part_count;
            }
            return COVER_READY;
        }
    }

    if (cache.wanted_count < MAX_WANTED) {
        cache.wanted[cache.wanted_count++] = game;
    }
    return COVER_LOADING;
}


static FILE *open_art_in (const char *directory, const char *subdirectory) {
    char path[160];
    int length = snprintf(path, sizeof(path), "%s%s/%s/" ART_FILE, cache.storage_prefix, directory, subdirectory);
    if (length <= 0 || (size_t)(length) >= sizeof(path)) {
        return NULL;
    }
    return fopen(path, "rb");
}

/** @brief Find the box art of a game. Looks in the same places as the ROM information screen. */
static FILE *open_art (const game_t *game) {
    char subdirectory[48];
    FILE *f;

    const char *folder = game_get_art_folder(game);
    if (folder) {
        char path[320];
        snprintf(path, sizeof(path), "%s" METADATA_BASE_DIRECTORY "/%s/%.*s.png", cache.storage_prefix, folder,
            (int)(strrchr(game->name, '.') - game->name), game->name);
        return fopen(path, "rb");
    }

    if (game_is_homebrew(game)) {
        snprintf(subdirectory, sizeof(subdirectory), HOMEBREW_ID_SUBDIRECTORY "/%s", game->header_title);
        return open_art_in(METADATA_BASE_DIRECTORY, subdirectory);
    }

    const char *code = game->code;
    static const char *directories[] = { METADATA_BASE_DIRECTORY, OLD_ART_DIRECTORY };
    for (int i = 0; i < 2; i++) {
        snprintf(subdirectory, sizeof(subdirectory), "%c/%c/%c/%c", code[0], code[1], code[2], code[3]);
        if ((f = open_art_in(directories[i], subdirectory))) {
            return f;
        }
        snprintf(subdirectory, sizeof(subdirectory), "%c/%c/%c", code[0], code[1], code[2]);
        if ((f = open_art_in(directories[i], subdirectory))) {
            return f;
        }
    }

    // The box of another region is better than no box
    for (const char *region = "EPUJ"; *region; region++) {
        if (*region != code[3]) {
            snprintf(subdirectory, sizeof(subdirectory), "%c/%c/%c/%c", code[0], code[1], code[2], *region);
            if ((f = open_art_in(METADATA_BASE_DIRECTORY, subdirectory))) {
                return f;
            }
        }
    }
    return NULL;
}

static bool job_read_file (job_t *job, FILE *f, size_t *size) {
    setbuf(f, NULL);
    if (fseek(f, 0, SEEK_END)) {
        return false;
    }
    long length = ftell(f);
    if (length <= 0 || length > MAX_PNG_SIZE || fseek(f, 0, SEEK_SET)) {
        return false;
    }
    job->png = malloc(length);
    if (!job->png || fread(job->png, length, 1, f) != 1) {
        return false;
    }
    *size = length;
    return true;
}

static bool job_start_decoder (job_t *job, size_t size) {
    struct spng_ihdr header;

    job->decoder = spng_ctx_new(SPNG_CTX_IGNORE_ADLER32);
    if (!job->decoder
            || spng_set_crc_action(job->decoder, SPNG_CRC_USE, SPNG_CRC_USE) != SPNG_OK
            || spng_set_image_limits(job->decoder, COVER_SOURCE_MAX, COVER_SOURCE_MAX) != SPNG_OK
            || spng_set_png_buffer(job->decoder, job->png, size) != SPNG_OK
            || spng_get_ihdr(job->decoder, &header) != SPNG_OK) {
        return false;
    }

    // Game Boy boxes are squares give or take a few pixels, all of them have to end up with the same shape
    set_tall(job->game, header.width * 10 < header.height * 9);
    job->part_count = game_is_tall(job->game) ? 2 : 1;
    if (!cover_image_begin(&job->image, header.width, header.height, cache.width, cache.height * job->part_count)) {
        return false;
    }

    size_t image_size;
    if (spng_decoded_image_size(job->decoder, SPNG_FMT_RGBA8, &image_size) != SPNG_OK) {
        return false;
    }

    // Rows of interlaced pictures don't come in order, so there is no way around decoding all of it
    job->interlaced = header.interlace_method != 0;
    job->row_size = header.width * 4;
    job->row = malloc(job->interlaced ? image_size : job->row_size);
    if (!job->row) {
        return false;
    }
    if (job->interlaced) {
        return spng_decode_image(job->decoder, job->row, image_size, SPNG_FMT_RGBA8, SPNG_DECODE_TRNS) == SPNG_OK;
    }
    return spng_decode_image(job->decoder, NULL, image_size, SPNG_FMT_RGBA8,
                             SPNG_DECODE_PROGRESSIVE | SPNG_DECODE_TRNS) == SPNG_OK;
}

static void job_start (game_t *game, uint64_t key) {
    job_t *job = &cache.job;
    uint32_t start = TICKS_READ();

    slot_t *first = find_free_slot(NULL);
    slot_t *second = first ? find_free_slot(first) : NULL;
    if (!first || (!second && game_is_tall(game))) {
        return;
    }

    FILE *f = open_art(game);
    if (!f) {
        set_no_art(game);
        return;
    }

    job->state = JOB_DECODE;
    job->game = game;
    job->key = key;

    size_t size = 0;
    bool ok = job_read_file(job, f, &size);
    fclose(f);
    if (!ok || !job_start_decoder(job, size)) {
        debugf("[COVERS] Can't use the box art of %s\n", game->name);
        job_fail();
        return;
    }
    if (job->part_count > 1 && !second) {
        job_end(); // Now that the shape is known, it is tried again once there is room for it
        return;
    }

    job->slots[0] = first;
    job->slots[1] = second;
    for (int part = 0; part < job->part_count; part++) {
        job->slots[part]->ready = false;
    }
    job->ticks = TICKS_SINCE(start);
}

static void job_step (void) {
    job_t *job = &cache.job;
    uint32_t start = TICKS_READ();

    if (job->state == JOB_STORE) {
        // The top goes last. If that is in the file, then the rest is too
        int part = --job->unstored;
        uint64_t key = part_key(job->key, job->part_count > 1, part);
        if (cover_pack_find(&cache.pack, key) < 0 && cover_pack_add(&cache.pack, key, job->slots[part]->pixels)) {
            debugf("[COVERS] Stored cover %d\n", cache.pack.count);
        }
        if (job->unstored == 0) {
            job_end();
        }
        return;
    }

    uint16_t *parts[COVER_PARTS] = { job->slots[0]->pixels, (job->part_count > 1) ? job->slots[1]->pixels : NULL };

    while (!cover_image_is_done(&job->image)) {
        uint8_t *row = job->row;
        if (job->interlaced) {
            row += job->image.src_row * job->row_size;
        } else {
            int result = spng_decode_row(job->decoder, row, job->row_size);
            if (result != SPNG_OK && result != SPNG_EOI) {
                job_fail();
                return;
            }
        }
        cover_image_add_row(&job->image, row, parts, cache.height, cache.stride / sizeof(uint16_t));

        if (TICKS_SINCE(start) > STEP_TICKS) {
            break;
        }
    }
    job->ticks += TICKS_SINCE(start);

    if (cover_image_is_done(&job->image)) {
        for (int part = 0; part < job->part_count; part++) {
            job->slots[part]->key = part_key(job->key, job->part_count > 1, part);
            job->slots[part]->last_used = cache.frame;
            job->slots[part]->ready = true;
        }
        cache.stats.decoded++;
        cache.stats.decode_us = TICKS_TO_US(job->ticks);
        // Writing it to the card takes a while too, so that is left for the next step
        job->unstored = job->part_count;
        job->state = JOB_STORE;
    }
}

/** @brief Whether the cover is in the file. What is stored there also tells the shape. */
static bool is_stored (game_t *game, uint64_t key) {
    bool tall = (game->flags & GAME_FLAG_TALL) != 0;
    if (cover_pack_find(&cache.pack, part_key(key, tall, 0)) >= 0) {
        return true;
    }
    if (cover_pack_find(&cache.pack, part_key(key, !tall, 0)) >= 0) {
        set_tall(game, !tall);
        return true;
    }
    return false;
}

static bool is_loaded (const game_t *game, uint64_t key) {
    bool tall = game_is_tall(game);
    return find_slot(part_key(key, tall, 0)) && (!tall || find_slot(part_key(key, tall, 1)));
}

/** @brief Load a cover from the file, or start decoding it. */
static void load_cover (game_t *game, uint64_t key) {
    bool stored = is_stored(game, key);
    bool tall = game_is_tall(game);

    for (int part = 0; stored && part < (tall ? 2 : 1); part++) {
        uint64_t stored_key = part_key(key, tall, part);
        if (find_slot(stored_key)) {
            continue;
        }

        slot_t *slot = find_free_slot(NULL);
        if (!slot) {
            return;
        }
        uint32_t start = TICKS_READ();
        int index = cover_pack_find(&cache.pack, stored_key);
        slot->ready = false;
        if (cover_pack_read(&cache.pack, index, slot->pixels)) {
            slot->key = stored_key;
            slot->last_used = cache.frame;
            slot->ready = true;
            cache.stats.loaded++;
            cache.stats.load_us = TICKS_TO_US(TICKS_SINCE(start));
            return; // The second part is for the next step
        }
        debugf("[COVERS] Can't read cover %d\n", index);
        stored = false;
    }

    if (!stored) {
        job_start(game, key);
    }
}

static void idle_step (void) {
    int count = game_library_count();

    for (int i = 0; i < IDLE_SEARCH && cache.idle_header < count; i++) {
        game_t *game = game_library_get(cache.idle_header++);
        if (!(game->flags & GAME_FLAG_HEADER)) {
            read_header(game);
            return;
        }
    }
    if (cache.idle_header < count) {
        return;
    }
    if (cache.idle_header == count) {
        cache.idle_header++;
        game_library_save();
        return;
    }

    for (int i = 0; i < IDLE_SEARCH && cache.idle_cover < count && cover_pack_has_room(&cache.pack); i++) {
        game_t *game = game_library_get(cache.idle_cover++);
        uint64_t key = game_get_art_key(game);
        if (key != 0 && !(game->flags & (GAME_FLAG_NO_ART | GAME_FLAG_HIDDEN))
                && !is_stored(game, key)) {
            load_cover(game, key);
            return;
        }
    }
    if (cache.idle_cover >= count) {
        cover_pack_sync(&cache.pack);
    }
    if (cache.idle_cover == count) {
        cache.idle_cover++;
        game_library_save(); // The shapes of the covers may have changed
    }
}

void cover_cache_poll (bool idle) {
    if (!cache.open) {
        return;
    }
    if (cache.job.state != JOB_NONE) {
        job_step();
        return;
    }

    for (int i = 0; i < cache.wanted_count; i++) {
        game_t *game = cache.wanted[i];
        if (!(game->flags & GAME_FLAG_HEADER)) {
            uint32_t generation = game_library_generation();
            read_header(game);
            if (game_library_generation() != generation) {
                cache.wanted_count = 0;
            }
            return;
        }
        uint64_t key = game_get_art_key(game);
        if (key == 0 || (game->flags & GAME_FLAG_NO_ART) || is_loaded(game, key)) {
            continue;
        }
        load_cover(game, key);
        return;
    }

    if (idle) {
        idle_step();
    }
}

void cover_cache_delete_files (const char *cache_directory) {
    char names[8][64];
    int count = 0;
    dir_t info;

    int result = dir_findfirst(cache_directory, &info);
    while (result == 0) {
        if (count < 8 && info.d_type == DT_REG && strlen(info.d_name) < sizeof(names[0])
                && strncmp(info.d_name, PACK_FILE_PREFIX, strlen(PACK_FILE_PREFIX)) == 0) {
            strcpy(names[count++], info.d_name);
        }
        result = dir_findnext(cache_directory, &info);
    }

    for (int i = 0; i < count; i++) {
        char path[192];
        snprintf(path, sizeof(path), "%s/%s", cache_directory, names[i]);
        remove(path);
    }
}

cover_stats_t cover_cache_get_stats (void) {
    cover_stats_t stats = cache.stats;
    stats.slots = cache.slot_count;
    stats.stored = cache.pack.count;
    return stats;
}
