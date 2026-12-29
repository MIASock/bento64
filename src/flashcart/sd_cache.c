/**
 * @file sd_cache.c
 * @brief Keeps parts of the SD card in memory, so that small reads are fast.
 * @ingroup flashcart
 */

#include <stddef.h>
#include <string.h>

#include "sd_cache.h"

// The most sectors SummerCart64 can read at once
#define RUN_SECTORS         (16)
#define RUNS                (4)
#define SINGLES             (32)


/** @brief Sectors in a row. */
typedef struct {
    uint32_t sector;
    int count;                  // 0 if there is nothing in it
    uint32_t last_used;
} block_t;

// The card can write to memory directly, so nothing else may share a cache line with these
static uint8_t run_data[RUNS][RUN_SECTORS * SD_SECTOR_SIZE] __attribute__((aligned(16)));
static uint8_t single_data[SINGLES][SD_SECTOR_SIZE] __attribute__((aligned(16)));
static block_t runs[RUNS];
static block_t singles[SINGLES];
static uint32_t clock;
static uint32_t next_sector;    // The one after the last single read
static bool has_next;


static bool contains (const block_t *block, uint32_t sector) {
    return sector >= block->sector && sector - block->sector < (uint32_t)(block->count);
}

static int find (block_t *blocks, int count, uint32_t sector) {
    for (int i = 0; i < count; i++) {
        if (contains(&blocks[i], sector)) {
            blocks[i].last_used = ++clock;
            return i;
        }
    }
    return -1;
}

static int find_oldest (const block_t *blocks, int count) {
    int oldest = 0;
    for (int i = 0; i < count; i++) {
        if (blocks[i].count == 0) {
            return i;
        }
        if (clock - blocks[i].last_used > clock - blocks[oldest].last_used) {
            oldest = i;
        }
    }
    return oldest;
}

/** @brief Read into a block. It stays empty if that fails. */
static bool fill (sd_cache_read_t read, block_t *block, void *data, uint32_t sector, int count) {
    block->count = 0;
    if (!read(data, sector, count)) {
        return false;
    }
    block->sector = sector;
    block->count = count;
    block->last_used = ++clock;
    return true;
}

void sd_cache_reset (void) {
    memset(runs, 0, sizeof(runs));
    memset(singles, 0, sizeof(singles));
    has_next = false;
}

bool sd_cache_read (sd_cache_read_t read, void *buffer, uint32_t sector, int count) {
    if (count != 1) {
        return read(buffer, sector, count);
    }

    bool in_order = has_next && sector == next_sector;
    has_next = true;
    next_sector = sector + 1;

    int index = find(runs, RUNS, sector);
    if (index >= 0) {
        memcpy(buffer, &run_data[index][(sector - runs[index].sector) * SD_SECTOR_SIZE], SD_SECTOR_SIZE);
        return true;
    }
    index = find(singles, SINGLES, sector);
    if (index >= 0) {
        memcpy(buffer, single_data[index], SD_SECTOR_SIZE);
        return true;
    }

    if (in_order && sector <= UINT32_MAX - RUN_SECTORS) {
        index = find_oldest(runs, RUNS);
        if (fill(read, &runs[index], run_data[index], sector, RUN_SECTORS)) {
            memcpy(buffer, run_data[index], SD_SECTOR_SIZE);
            return true;
        }
        // It may be too close to the end of the card for so many
    }

    index = find_oldest(singles, SINGLES);
    if (!fill(read, &singles[index], single_data[index], sector, 1)) {
        return false;
    }
    memcpy(buffer, single_data[index], SD_SECTOR_SIZE);
    return true;
}

static void invalidate (block_t *blocks, int block_count, uint32_t sector, int count) {
    for (int i = 0; i < block_count; i++) {
        if (blocks[i].count > 0 && (contains(&blocks[i], sector)
                || (blocks[i].sector >= sector && blocks[i].sector - sector < (uint32_t)(count)))) {
            blocks[i].count = 0;
        }
    }
}

void sd_cache_invalidate (uint32_t sector, int count) {
    invalidate(runs, RUNS, sector, count);
    invalidate(singles, SINGLES, sector, count);
}
