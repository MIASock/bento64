/**
 * @file sd_card.c
 * @brief Access to the files on the SD card of a flashcart.
 * @ingroup flashcart
 */

#include <stdint.h>

#include <fatfs/ff.h>
#include <fatfs/diskio.h>
#include <libcart/cart.h>
#include <rdk.h>

#include "sd_cache.h"
#include "sd_card.h"

#define RDRAM_END           (0x00800000)

_Static_assert(FF_MIN_SS == SD_SECTOR_SIZE && FF_MAX_SS == SD_SECTOR_SIZE, "sectors have another size");


static int disk_init (void) {
    sd_cache_reset();
    return cart_card_init() ? STA_NOINIT : 0;
}

static int disk_get_status (void) {
    return 0;
}

static bool read_to_memory (void *buffer, uint32_t sector, int count) {
    return cart_card_rd_dram(buffer, sector, count) == 0;
}

static int disk_read_sectors (uint8_t *buffer, int64_t sector, int count) {
    if (sector < 0 || sector > UINT32_MAX) {
        return RES_PARERR;
    }
    if (PhysicalAddr(buffer) < RDRAM_END) {
        return sd_cache_read(read_to_memory, buffer, sector, count) ? RES_OK : RES_ERROR;
    }
    // ROMs are loaded directly into the memory of the flashcart
    if (io_accessible(PhysicalAddr(buffer))) {
        return cart_card_rd_cart(PhysicalAddr(buffer), sector, count) ? RES_ERROR : RES_OK;
    }
    return RES_PARERR;
}

static int disk_write_sectors (const uint8_t *buffer, int64_t sector, int count) {
    if (sector < 0 || sector > UINT32_MAX) {
        return RES_PARERR;
    }
    sd_cache_invalidate(sector, count);
    return cart_card_wr_dram(buffer, sector, count) ? RES_ERROR : RES_OK;
}

static int disk_control (uint8_t command, void *buffer) {
    (void)(buffer);
    return (command == CTRL_SYNC) ? RES_OK : RES_PARERR;
}

static const fat_disk_t disk = {
    .disk_initialize = disk_init,
    .disk_status = disk_get_status,
    .disk_read = disk_read_sectors,
    .disk_write = disk_write_sectors,
    .disk_ioctl = disk_control,
};

bool sd_card_init (const char *prefix) {
    if (cart_init() < 0) {
        return false;
    }
    return fat_mount(prefix, &disk, FAT_MOUNT_DEFERRED) >= 0;
}
