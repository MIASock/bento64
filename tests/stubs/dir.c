// Directory functions of libdragon on top of those of the host. Prefixes such as "sd:/" are not
// known here, tests use directories on the host instead.

#include <dirent.h>
#undef DT_REG
#undef DT_DIR
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "dir.h"

#define MAX_OPEN 8

static DIR *open_dirs[MAX_OPEN];
int test_open_dirs;

static int next (const char *path, dir_t *dir) {
    DIR *d = open_dirs[dir->d_cookie];
    struct dirent *entry;
    do {
        entry = readdir(d);
    } while (entry && (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0));

    if (!entry) {
        closedir(d);
        open_dirs[dir->d_cookie] = NULL;
        test_open_dirs--;
        return -1;
    }

    char full[2048];
    struct stat info;
    snprintf(full, sizeof(full), "%s/%s", path, entry->d_name);
    if (stat(full, &info)) {
        return -2;
    }
    snprintf(dir->d_name, sizeof(dir->d_name), "%s", entry->d_name);
    dir->d_type = S_ISDIR(info.st_mode) ? DT_DIR : DT_REG;
    dir->d_size = info.st_size;
    return 0;
}

int dir_findfirst (const char *path, dir_t *dir) {
    for (int i = 0; i < MAX_OPEN; i++) {
        if (!open_dirs[i]) {
            open_dirs[i] = opendir(path);
            if (!open_dirs[i]) {
                return -2;
            }
            test_open_dirs++;
            dir->d_cookie = i;
            return next(path, dir);
        }
    }
    return -2;
}

int dir_findnext (const char *path, dir_t *dir) {
    return next(path, dir);
}
