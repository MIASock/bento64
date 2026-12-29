/**
 * @file sd_cache.h
 * @brief Keeps parts of the SD card in memory, so that small reads are fast.
 * @ingroup flashcart
 *
 * The file system reads directories one sector at a time, and every read is a request to the SD card
 * that takes up to a millisecond or more. To find a file, or to find out that there is none, it has to
 * go through the whole directory: with hundreds of games in one, that is hundreds of requests.
 *
 * Sectors that are read in order are requested many at once instead. The last sectors that were read
 * out of order are kept too, as these are the directories every path starts with.
 */

#ifndef SD_CACHE_H__
#define SD_CACHE_H__

#include <stdbool.h>
#include <stdint.h>

#define SD_SECTOR_SIZE      (512)

/** @brief Read sectors from the card into memory. Returns false if that failed. */
typedef bool (*sd_cache_read_t) (void *buffer, uint32_t sector, int count);

/** @brief Forget everything. */
void sd_cache_reset (void);

/**
 * @brief Read sectors.
 *
 * @param read Function that reads what is not in memory yet. Always has to be the same card.
 * @param buffer Memory for the sectors.
 * @param sector First sector.
 * @param count Number of sectors. Only single ones are kept, more at once are fast already.
 * @return false if the card could not be read.
 */
bool sd_cache_read (sd_cache_read_t read, void *buffer, uint32_t sector, int count);

/** @brief Forget sectors that change. Has to be called for everything that is written to the card. */
void sd_cache_invalidate (uint32_t sector, int count);

#endif
