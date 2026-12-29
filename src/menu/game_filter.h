/**
 * @file game_filter.h
 * @brief Tells the versions of a game apart, and picks games by region and version.
 * @ingroup menu
 *
 * The region comes from the last letter of the game code. Until the ROM header was read, and for
 * games without a code, it comes from tags in the file name such as "(USA)" or "(U)".
 */

#ifndef GAME_FILTER_H__
#define GAME_FILTER_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "game_library.h"

/** @brief Most filters that can be saved in one place. */
#define SAVED_FILTERS       (12)

/** @brief Regions to choose from. */
typedef enum {
    REGION_ALL,
    REGION_US,
    REGION_EUROPE,
    REGION_JAPAN,
    REGION_OTHER,               /**< All others, and games where the region is not known */
    REGION_COUNT,
} game_region_t;

/** @brief Which games to show. */
typedef struct {
    game_region_t region;
    bool one_each;              /**< Only show the best version of every game */
    game_region_t first;        /**< Region that is preferred then */
    game_system_t system;
} game_filter_t;

/** @brief Saved filters. */
typedef struct {
    game_filter_t saved[SAVED_FILTERS];
    int count;
} game_filter_list_t;

/** @brief Filters of the tabs with all games of a system, and the ones that were saved. */
typedef struct {
    game_filter_t current[SYSTEM_COUNT];
    game_filter_list_t favorites;
    game_filter_list_t sidebar;     /**< Each of them has a tab */
} game_filters_t;

/** @brief Get the region letter of a game as in game codes, for example 'E' for North America. 0 if unknown. */
char game_region_letter (const game_t *game);

/** @brief Whether a game was sold in a region. */
bool game_is_from (const game_t *game, game_region_t region);

/** @brief Get the name of the country or region of a game, NULL if unknown. */
const char *game_region_name (const game_t *game);

/**
 * @brief Make a short text that tells apart the versions of a game, for example "US" or "EU 1.1".
 *
 * It only has the version number if there is another version from the same region. Empty if there
 * is nothing to say.
 */
void game_version_label (const game_t *game, char *label, size_t size);

/**
 * @brief Find out which games are versions of the same one.
 *
 * Has to be called when the library changed or when headers were read. Sets the `group` of all
 * games, #GAME_FLAG_VERSIONS and #GAME_FLAG_SHOW_VERSION.
 *
 * Games belong together if they have the same title. As titles differ between regions, the game
 * code counts too, but only for files that look like original games: hacks have the code of the
 * game they are made from, and must not be taken for another version of it.
 */
void game_versions_update (void);

/** @brief Whether a filter shows all games of its system. */
bool game_filter_is_empty (const game_filter_t *filter);

/** @brief Whether two filters show the same games. */
bool game_filter_equal (const game_filter_t *a, const game_filter_t *b);

/** @brief Get a name for a filter in two lines. The second one can be empty. */
void game_filter_name (const game_filter_t *filter, const char **line1, const char **line2);

/**
 * @brief Get the games a filter shows, as indexes in the library. Uses the result of #game_versions_update.
 *
 * @param filter Filter.
 * @param result Has to have space for all games in the library. NULL to only count them.
 * @return Number of games.
 */
int game_filter_apply (const game_filter_t *filter, int *result);

/** @brief Find a filter among the saved ones. Returns -1 if it is not there. */
int game_filters_find (const game_filter_list_t *list, const game_filter_t *filter);

/** @brief Save a filter. Returns false if there is no space for it. */
bool game_filters_add (game_filter_list_t *list, const game_filter_t *filter);

/** @brief Remove a saved filter. */
void game_filters_remove (game_filter_list_t *list, int index);

/** @brief Read the filters from a file. Without a file there are none. */
void game_filters_load (game_filters_t *filters, const char *path);

/** @brief Write the filters to a file. */
bool game_filters_store (const game_filters_t *filters, const char *path);

#endif
