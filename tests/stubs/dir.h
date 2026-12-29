#ifndef TESTS_DIR_H
#define TESTS_DIR_H

#include <stdint.h>

// Same as in libdragon, the values are different from those in the dirent.h of the host
#define DT_REG 1
#define DT_DIR 2

typedef struct {
    char d_name[256];
    int d_type;
    int64_t d_size;
    uint32_t d_cookie;
} dir_t;

int dir_findfirst (const char *path, dir_t *dir);
int dir_findnext (const char *path, dir_t *dir);

#endif
