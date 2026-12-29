/**
 * @file game_library.h
 * @brief Finds the games on the card and keeps a sorted list of them.
 * @ingroup menu
 *
 * The list is built in small steps, so the menu keeps drawing while the card is searched. It is
 * also saved on the card, which lets the next start show the games at once. Only the file names
 * are needed for the list; the game codes (used to find box art) are read from the ROM headers
 * one by one, when somebody asks for them.
 */

#ifndef GAME_LIBRARY_H__
#define GAME_LIBRARY_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @brief Longest title kept for a game, including the terminator. */
#define GAME_TITLE_LENGTH       (128)
/** @brief Longest path #game_library_get_path can return, including the terminator. */
#define GAME_PATH_LENGTH        (1024)

/** @brief The ROM header was read, `code` and `header_title` are valid. */
#define GAME_FLAG_HEADER        (1 << 0)
/** @brief No box art was found for this game. Not saved, art can be added at any time. */
#define GAME_FLAG_NO_ART        (1 << 1)
/** @brief The game is one of the favorites. Not saved, whoever shows the list has to set it. */
#define GAME_FLAG_FAVORITE      (1 << 3)
/** @brief Not a game (for example a copy of this menu), should not be shown. */
#define GAME_FLAG_HIDDEN        (1 << 2)

/** @brief The box is higher than wide. A guess until the box art was opened for the first time. */
#define GAME_FLAG_TALL          (1 << 4)
/** @brief There are other versions of this game. Not saved, see #game_versions_update. */
#define GAME_FLAG_VERSIONS      (1 << 5)
/** @brief One of the other versions only differs in the version number. Not saved either. */
#define GAME_FLAG_SHOW_VERSION  (1 << 6)

/** @brief Console a game is for. */
typedef enum {
    SYSTEM_N64,
    SYSTEM_SNES,
    SYSTEM_NES,
    SYSTEM_GB,                  /**< Game Boy and Game Boy Color */
    SYSTEM_SEGA,                /**< Master System, Game Gear and SG-1000 */
    SYSTEM_COUNT,
} game_system_t;

/** @brief One game on the card. */
typedef struct {
    const char *name;           /**< File name */
    const char *title;          /**< File name without extension, region tags and the like */
    const char *header_title;   /**< Title from the ROM header, only for homebrew (NULL otherwise) */
    uint32_t size;              /**< File size in bytes */
    uint16_t dir;               /**< Index of the directory the file is in */
    uint8_t flags;              /**< GAME_FLAG_* */
    uint8_t version;            /**< 0 for 1.0, 1 for 1.1 and so on. Emulated games have it in the file name */
    uint8_t system;             /**< A #game_system_t */
    char code[4];               /**< Game code from the ROM header, zeros if there is none */
    uint16_t group;             /**< Index of the first version of this game, see #game_versions_update */
} game_t;

/**
 * @brief Prepare an empty list.
 *
 * @param storage_prefix Prefix of the storage to search, such as "sd:/".
 * @param cache_path File the list is saved in.
 * @param max_games Most games to list, to keep the memory use predictable.
 * @param low_memory Never keep two lists in memory. If the card has changed, the list is empty until
 *                   the search is done.
 */
void game_library_init (const char *storage_prefix, const char *cache_path, int max_games, bool low_memory);

/** @brief Free everything. */
void game_library_free (void);

/**
 * @brief Load the list saved by an earlier run.
 * @return true if a valid list was loaded.
 */
bool game_library_load (void);

/**
 * @brief Save the list, if it changed since it was loaded or saved.
 * @return false if the file could not be written.
 */
bool game_library_save (void);

/** @brief Start searching the card. The current list stays valid until the search ends. */
void game_library_scan_start (void);

/**
 * @brief Continue searching the card.
 *
 * @param max_entries Most directory entries to look at in this call.
 * @return true if the search ended in this call.
 */
bool game_library_scan_step (int max_entries);

/** @brief Whether a search is running. */
bool game_library_is_scanning (void);

/** @brief Number of games the running search has found so far. */
int game_library_scan_found (void);

/** @brief Whether the last search stopped listing games because of the limit. */
bool game_library_is_truncated (void);

/**
 * @brief Changes every time the list is replaced or a game gets hidden.
 *
 * Pointers to games and strings in them are only valid until then.
 */
uint32_t game_library_generation (void);

/** @brief Number of games in the list. */
int game_library_count (void);

/** @brief Get a game from the list, sorted by system and title. NULL if out of range. */
game_t *game_library_get (int index);

/** @brief Write the full path of a game into a buffer. Returns false if it does not fit. */
bool game_library_get_path (const game_t *game, char *buffer, size_t size);

/** @brief Find a game by its full path. Returns its index, or -1. */
int game_library_find (const char *path);

/** @brief Read the ROM header of a game, if that did not happen yet. */
void game_library_read_header (game_t *game);

/** @brief Whether there are metadata files next to games, or it is not known yet if there are any. */
bool game_library_has_info_files (void);

/** @brief Changes every time a ROM header was read. */
uint32_t game_library_headers_read (void);

/** @brief Set the shape of the box, see #GAME_FLAG_TALL. */
void game_library_set_tall (game_t *game, bool tall);

/** @brief Whether to show this game with a tall box. Games without box art never are. */
bool game_is_tall (const game_t *game);

/** @brief Whether this is a homebrew game, which has its art filed under its title. */
bool game_is_homebrew (const game_t *game);

/** @brief Folder with the box art of an emulated game, which is named like the game's file. NULL for N64 games. */
const char *game_get_art_folder (const game_t *game);

/** @brief Number that is the same for all games that share their box art. 0 if there can't be any. */
uint64_t game_get_art_key (const game_t *game);

/**
 * @brief Make a readable title from a file name.
 *
 * Drops the extension and tags in brackets and puts articles back to the front:
 * "Legend of Zelda, The - Majora's Mask (USA).z64" gives "The Legend of Zelda - Majora's Mask".
 */
void game_title_from_filename (const char *name, char *title, size_t size);

/** @brief Compare two titles for sorting. Ignores case and a "The" at the start. */
int game_title_compare (const char *a, const char *b);

#endif
