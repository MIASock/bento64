/**
 * @file cover_pack.h
 * @brief File with many covers of the same size, ready to be drawn.
 * @ingroup menu
 *
 * Covers are only ever added at the end. Each one starts at a multiple of the sector size and is
 * written before its key, so switching off the console at any time costs at most the last cover.
 */

#ifndef COVER_PACK_H__
#define COVER_PACK_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @brief Size of a sector of the card. Whole sectors are read straight into memory. */
#define COVER_PACK_SECTOR       (512)

/** @brief An open file. */
typedef struct {
    int file;           /**< File descriptor, -1 if not open */
    char *path;         /**< Path of the file */
    size_t cover_size;  /**< Size of a cover, a multiple of the sector size */
    int max_covers;     /**< Covers the file can hold */
    int reserved;       /**< Covers there is already space for in the file */
    int count;          /**< Covers in the file */
    uint64_t *keys;     /**< Key of every cover */
    int unsaved;        /**< Covers written since the file was last closed */
    bool full;          /**< Nothing more can be added, the card may be full or write protected */
} cover_pack_t;

/**
 * @brief Open a file, or make a new one if there is none or if it was made for other covers.
 *
 * @param pack Is filled in.
 * @param path Path of the file.
 * @param width Width of the covers, only used to recognize files with other covers.
 * @param height Height of the covers, same.
 * @param cover_size Size of a cover in bytes. Has to be a multiple of the sector size.
 * @param max_covers Most covers to store.
 * @return false if the file can't be used. The other functions do nothing then.
 */
bool cover_pack_open (cover_pack_t *pack, const char *path, int width, int height, size_t cover_size, int max_covers);

/** @brief Close the file and free the memory. */
void cover_pack_close (cover_pack_t *pack);

/** @brief Find a cover by its key. Returns -1 if it is not in the file. */
int cover_pack_find (const cover_pack_t *pack, uint64_t key);

/** @brief Read a cover. */
bool cover_pack_read (cover_pack_t *pack, int index, void *pixels);

/** @brief Whether there is room for one more cover. */
bool cover_pack_has_room (const cover_pack_t *pack);

/** @brief Add a cover. */
bool cover_pack_add (cover_pack_t *pack, uint64_t key, const void *pixels);

/** @brief Make sure that everything that was added survives switching off the console. */
bool cover_pack_sync (cover_pack_t *pack);

#endif
