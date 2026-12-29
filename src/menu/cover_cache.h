/**
 * @file cover_cache.h
 * @brief Keeps the covers that are on screen in memory, and ready-made copies of all on the card.
 * @ingroup menu
 *
 * Decoding a PNG takes several frames, so every cover is only decoded once. The scaled result is
 * added to a file on the card, from which it loads in a few milliseconds from then on.
 *
 * Every frame starts with #cover_cache_frame, followed by one #cover_cache_get for every cover that
 * is needed, most important first. The work happens in #cover_cache_poll, in small steps.
 *
 * Tall covers, as most Japanese games have them, are as wide as the others and twice as high. They
 * are kept as two parts with the size of a normal cover, so everything can be stored the same way.
 */

#ifndef COVER_CACHE_H__
#define COVER_CACHE_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <rdk.h>

#include "game_library.h"

/** @brief What is known about a cover. */
typedef enum {
    COVER_LOADING,  /**< It will be loaded, or it is not known yet if there is one */
    COVER_READY,    /**< It is in memory */
    COVER_NONE,     /**< This game has no box art on the card */
} cover_state_t;

/** @brief Most parts a cover can have. */
#define COVER_PARTS     (2)

/** @brief A cover that is in memory. */
typedef struct {
    surface_t *parts[COVER_PARTS];  /**< Pictures of the same size, from top to bottom */
    int part_count;                 /**< 1, 2 for tall covers, or 0 if the cover is not there */
} cover_t;

/** @brief Counters to check how well things work. Tall covers count twice, except for `decoded`. */
typedef struct {
    int slots;          /**< Covers that fit in memory */
    int stored;         /**< Covers in the file on the card */
    int loaded;         /**< Covers loaded from the file since the start */
    int decoded;        /**< Covers decoded from PNG since the start */
    int failed;         /**< Pictures that could not be decoded */
    uint32_t load_us;   /**< Time the last load took */
    uint32_t decode_us; /**< Time the last decode took, without the frames drawn in between */
} cover_stats_t;

/**
 * @brief Set up the cache for covers of one size.
 *
 * @param storage_prefix Prefix of the storage, such as "sd:/".
 * @param cache_directory Directory for the file with the ready-made covers.
 * @param width Width of a cover in pixels.
 * @param height Height of a cover in pixels.
 * @param borrowed Memory that can be used until #cover_cache_close, or NULL.
 * @param borrowed_size Size of the borrowed memory in bytes.
 * @param slots Number of covers to keep in memory, if there is enough of it.
 * @param reserve Bytes of memory to leave free for others.
 * @return false if there is not even memory for a single cover.
 */
bool cover_cache_open (const char *storage_prefix, const char *cache_directory, int width, int height,
                       void *borrowed, size_t borrowed_size, int slots, size_t reserve);

/** @brief Finish writing and free all memory. The covers must not be in use by the RDP anymore. */
void cover_cache_close (void);

/** @brief Start a new frame. */
void cover_cache_frame (void);

/**
 * @brief Get the cover of a game, or ask for it to be loaded.
 *
 * @param game Game from the library.
 * @param[out] cover The cover, valid for this frame. Has no parts unless it is COVER_READY. Can be NULL.
 */
cover_state_t cover_cache_get (game_t *game, cover_t *cover);

/** @brief Changes every time a game turns out to have a box of another shape, see #game_is_tall. */
uint32_t cover_cache_shape_changes (void);

/**
 * @brief Do one small step of work.
 *
 * @param idle Nobody is waiting, so it is a good moment to prepare covers that were not asked for.
 */
void cover_cache_poll (bool idle);

/** @brief Forget the games. Has to be called when the game library changes. */
void cover_cache_library_changed (void);

/** @brief Delete the ready-made covers in a directory, so that changed art is picked up. */
void cover_cache_delete_files (const char *cache_directory);

/** @brief Get the counters. */
cover_stats_t cover_cache_get_stats (void);

#endif
