/**
 * @file sd_card.h
 * @brief Access to the files on the SD card of a flashcart.
 * @ingroup flashcart
 */

#ifndef SD_CARD_H__
#define SD_CARD_H__

#include <stdbool.h>

/**
 * @brief Find the flashcart and mount its SD card.
 *
 * Does the same as debug_init_sdfs in libdragon, but keeps small reads in memory (see sd_cache.h).
 *
 * @param prefix Prefix for the files, such as "sd:/".
 * @return false if there is no supported flashcart, or no memory. The card itself is only opened when
 *         the first file is used.
 */
bool sd_card_init (const char *prefix);

#endif
