/**
 * @file cover_pack.c
 * @brief File with many covers of the same size, ready to be drawn.
 * @ingroup menu
 *
 * Layout: one sector with the header, the keys (8 bytes each, 0 for unused), then the covers.
 */

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cover_pack.h"

#define PACK_MAGIC      (0x43505632) // "CPV2"

// Making the file longer changes the file system, so it is done rarely and in large steps
#define GROW_COVERS     (64)

typedef struct {
    uint32_t magic;
    uint32_t width;
    uint32_t height;
    uint32_t cover_size;
    uint32_t max_covers;
    uint8_t padding[COVER_PACK_SECTOR - (5 * sizeof(uint32_t))];
} pack_header_t;

_Static_assert(sizeof(pack_header_t) == COVER_PACK_SECTOR, "header has to be one sector");


static size_t keys_size (const cover_pack_t *pack) {
    size_t size = pack->max_covers * sizeof(uint64_t);
    return (size + COVER_PACK_SECTOR - 1) / COVER_PACK_SECTOR * COVER_PACK_SECTOR;
}

static off_t cover_offset (const cover_pack_t *pack, int index) {
    return sizeof(pack_header_t) + keys_size(pack) + (off_t)(index) * pack->cover_size;
}

static bool read_at (int file, off_t offset, void *data, size_t size) {
    if (lseek(file, offset, SEEK_SET) != offset) {
        return false;
    }
    uint8_t *bytes = data;
    while (size > 0) {
        ssize_t done = read(file, bytes, size);
        if (done <= 0) {
            return false;
        }
        bytes += done;
        size -= done;
    }
    return true;
}

static bool write_at (int file, off_t offset, const void *data, size_t size) {
    if (lseek(file, offset, SEEK_SET) != offset) {
        return false;
    }
    const uint8_t *bytes = data;
    while (size > 0) {
        ssize_t done = write(file, bytes, size);
        if (done <= 0) {
            return false;
        }
        bytes += done;
        size -= done;
    }
    return true;
}

static bool open_existing (cover_pack_t *pack, const pack_header_t *expected) {
    pack->file = open(pack->path, O_RDWR);
    if (pack->file < 0) {
        return false;
    }

    pack_header_t header;
    if (!read_at(pack->file, 0, &header, sizeof(header)) || memcmp(&header, expected, sizeof(header)) != 0
            || !read_at(pack->file, sizeof(header), pack->keys, keys_size(pack))) {
        close(pack->file);
        pack->file = -1;
        return false;
    }

    off_t size = lseek(pack->file, 0, SEEK_END);
    off_t covers = (size - cover_offset(pack, 0)) / (off_t)(pack->cover_size);
    pack->reserved = (covers < pack->max_covers) ? covers : pack->max_covers;
    pack->reserved = (pack->reserved > 0) ? pack->reserved : 0;

    // Keys without a cover are possible if the console was switched off at the wrong moment
    pack->count = 0;
    while (pack->count < pack->reserved && pack->keys[pack->count] != 0) {
        pack->count++;
    }

    // Clear them, or they would belong to whatever cover is stored there next
    for (int i = pack->count; i < pack->max_covers; i++) {
        if (pack->keys[i] != 0) {
            size_t offset = pack->count * sizeof(uint64_t);
            memset(&pack->keys[pack->count], 0, keys_size(pack) - offset);
            pack->unsaved = 1;
            if (!write_at(pack->file, sizeof(header), pack->keys, keys_size(pack)) || !cover_pack_sync(pack)) {
                pack->full = true;
            }
            break;
        }
    }
    return true;
}

static bool create_new (cover_pack_t *pack, const pack_header_t *header) {
    pack->file = open(pack->path, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (pack->file < 0) {
        return false;
    }
    memset(pack->keys, 0, keys_size(pack));
    pack->count = 0;
    pack->reserved = 0;

    // The header goes last, a file without one is not used
    if (!write_at(pack->file, sizeof(*header), pack->keys, keys_size(pack))
            || !write_at(pack->file, 0, header, sizeof(*header))) {
        close(pack->file);
        pack->file = -1;
        unlink(pack->path);
        return false;
    }
    pack->unsaved = 1;
    return cover_pack_sync(pack);
}

bool cover_pack_open (cover_pack_t *pack, const char *path, int width, int height, size_t cover_size, int max_covers) {
    memset(pack, 0, sizeof(*pack));
    pack->file = -1;
    pack->cover_size = cover_size;
    pack->max_covers = max_covers;
    pack->path = strdup(path);
    pack->keys = calloc(1, keys_size(pack));

    pack_header_t header = {
        .magic = PACK_MAGIC,
        .width = width,
        .height = height,
        .cover_size = cover_size,
        .max_covers = max_covers,
    };

    if (!pack->path || !pack->keys || (cover_size % COVER_PACK_SECTOR) != 0
            || (!open_existing(pack, &header) && !create_new(pack, &header))) {
        cover_pack_close(pack);
        return false;
    }
    return true;
}

void cover_pack_close (cover_pack_t *pack) {
    if (pack->file >= 0) {
        close(pack->file);
    }
    free(pack->path);
    free(pack->keys);
    memset(pack, 0, sizeof(*pack));
    pack->file = -1;
}

int cover_pack_find (const cover_pack_t *pack, uint64_t key) {
    if (key == 0) {
        return -1;
    }
    for (int i = 0; i < pack->count; i++) {
        if (pack->keys[i] == key) {
            return i;
        }
    }
    return -1;
}

bool cover_pack_read (cover_pack_t *pack, int index, void *pixels) {
    if (pack->file < 0 || index < 0 || index >= pack->count) {
        return false;
    }
    return read_at(pack->file, cover_offset(pack, index), pixels, pack->cover_size);
}

bool cover_pack_has_room (const cover_pack_t *pack) {
    return pack->file >= 0 && !pack->full && pack->count < pack->max_covers;
}

static bool reserve_covers (cover_pack_t *pack) {
    int reserved = pack->reserved + GROW_COVERS;
    reserved = (reserved < pack->max_covers) ? reserved : pack->max_covers;

    // Writing the last byte is enough to get space for everything before it
    uint8_t last = 0;
    if (!write_at(pack->file, cover_offset(pack, reserved) - 1, &last, sizeof(last))) {
        return false;
    }
    pack->unsaved++;
    if (!cover_pack_sync(pack)) {
        return false;
    }
    pack->reserved = reserved;
    return true;
}

bool cover_pack_add (cover_pack_t *pack, uint64_t key, const void *pixels) {
    if (!cover_pack_has_room(pack) || key == 0) {
        return false;
    }
    if (pack->count >= pack->reserved && !reserve_covers(pack)) {
        // The card is full or write protected. Reading what is there still works.
        pack->full = true;
        return false;
    }

    off_t key_offset = sizeof(pack_header_t) + pack->count * sizeof(key);
    if (!write_at(pack->file, cover_offset(pack, pack->count), pixels, pack->cover_size)
            || !write_at(pack->file, key_offset, &key, sizeof(key))) {
        pack->full = true;
        return false;
    }

    pack->keys[pack->count++] = key;
    pack->unsaved++;
    return true;
}

bool cover_pack_sync (cover_pack_t *pack) {
    if (pack->file < 0 || pack->unsaved == 0) {
        return pack->file >= 0;
    }
    // There is no other way to write out what the file system keeps in memory
    close(pack->file);
    pack->file = open(pack->path, O_RDWR);
    pack->unsaved = 0;
    return pack->file >= 0;
}
