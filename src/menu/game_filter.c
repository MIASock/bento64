/**
 * @file game_filter.c
 * @brief Tells the versions of a game apart, and picks games by region and version.
 * @ingroup menu
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "game_filter.h"
#include "ini_parser.h"

#define SECTION             "filters"

// More games than this with the same code are not versions of one game
#define MAX_SAME_CODE       (32)

typedef struct {
    game_region_t region;
    const char *label;
    const char *name;
} region_info_t;

// 'A' was sold in two regions, see game_is_from
static const region_info_t regions[26] = {
    ['A' - 'A'] = { REGION_US, "JP/US", "Japan and North America" },
    ['B' - 'A'] = { REGION_OTHER, "BR", "Brazil" },
    ['C' - 'A'] = { REGION_OTHER, "CN", "China" },
    ['D' - 'A'] = { REGION_EUROPE, "DE", "Germany" },
    ['E' - 'A'] = { REGION_US, "US", "North America" },
    ['F' - 'A'] = { REGION_EUROPE, "FR", "France" },
    ['G' - 'A'] = { REGION_US, "US", "North America" },
    ['H' - 'A'] = { REGION_EUROPE, "NL", "Netherlands" },
    ['I' - 'A'] = { REGION_EUROPE, "IT", "Italy" },
    ['J' - 'A'] = { REGION_JAPAN, "JP", "Japan" },
    ['K' - 'A'] = { REGION_OTHER, "KR", "Korea" },
    ['L' - 'A'] = { REGION_EUROPE, "EU", "Europe" },
    ['N' - 'A'] = { REGION_US, "CA", "Canada" },
    ['P' - 'A'] = { REGION_EUROPE, "EU", "Europe" },
    ['S' - 'A'] = { REGION_EUROPE, "ES", "Spain" },
    ['U' - 'A'] = { REGION_EUROPE, "AU", "Australia" },
    ['W' - 'A'] = { REGION_EUROPE, "NO/SE", "Scandinavia" },
    ['X' - 'A'] = { REGION_EUROPE, "EU", "Europe" },
    ['Y' - 'A'] = { REGION_EUROPE, "EU", "Europe" },
};

static const struct {
    const char *tag;
    char letter;
} name_tags[] = {
    { "USA", 'E' }, { "US", 'E' }, { "NTSC", 'E' },
    { "Europe", 'P' }, { "EUR", 'P' }, { "EU", 'P' }, { "PAL", 'P' },
    { "Japan", 'J' }, { "JPN", 'J' }, { "JP", 'J' },
    { "World", 'A' }, { "Germany", 'D' }, { "France", 'F' }, { "Italy", 'I' }, { "Spain", 'S' },
    { "Australia", 'U' }, { "Canada", 'N' }, { "Brazil", 'B' }, { "Korea", 'K' }, { "China", 'C' },
    { "Netherlands", 'H' }, { "Scandinavia", 'W' }, { "Sweden", 'W' },
};

static const char *system_keys[SYSTEM_COUNT] = {
    [SYSTEM_N64] = "n64",
    [SYSTEM_SNES] = "snes",
    [SYSTEM_NES] = "nes",
    [SYSTEM_GB] = "gb",
    [SYSTEM_SEGA] = "sega",
};

static const char *region_keys[REGION_COUNT] = {
    [REGION_ALL] = "all",
    [REGION_US] = "us",
    [REGION_EUROPE] = "europe",
    [REGION_JAPAN] = "japan",
    [REGION_OTHER] = "other",
};


/* ---- regions ---- */

static const region_info_t *region_find (char letter) {
    if (letter < 'A' || letter > 'Z' || !regions[letter - 'A'].label) {
        return NULL;
    }
    return &regions[letter - 'A'];
}

/** @brief Get the letter for two regions together. */
static char combine (char a, char b) {
    if (a == 0 || a == b) {
        return b;
    }
    bool japan = a == 'J' || b == 'J' || a == 'A' || b == 'A';
    bool us = a == 'E' || b == 'E' || a == 'A' || b == 'A';
    return (japan && us) ? 'A' : us ? 'E' : a;
}

/** @brief Get the letter for a part of a tag, 0 if it is about something else. */
static char letter_from_tag (const char *tag, size_t length) {
    for (size_t i = 0; i < sizeof(name_tags) / sizeof(name_tags[0]); i++) {
        // Most tags already differ in the first letter
        if (((tag[0] ^ name_tags[i].tag[0]) & ~0x20) == 0 && strlen(name_tags[i].tag) == length
                && strncasecmp(tag, name_tags[i].tag, length) == 0) {
            return name_tags[i].letter;
        }
    }

    // Older names use single letters: (U), (E), (J), (JU), (JUE)
    if (length == 1) {
        switch (tag[0]) {
            case 'G': return 'D';
            case 'F': return 'F';
            case 'I': return 'I';
            case 'S': return 'S';
            case 'A': return 'U';
            case 'B': return 'B';
            case 'W': return 'A';
            default: break;
        }
    }
    char letter = 0;
    for (size_t i = 0; i < length; i++) {
        if (length > 3 || (tag[i] != 'J' && tag[i] != 'U' && tag[i] != 'E')) {
            return 0;
        }
        letter = combine(letter, (tag[i] == 'J') ? 'J' : (tag[i] == 'U') ? 'E' : 'P');
    }
    return letter;
}

/** @brief Get the region from tags such as "(Japan, USA)" in a file name, 0 if there are none. */
static char letter_from_name (const char *name) {
    for (const char *open = strchr(name, '('); open; open = strchr(open + 1, '(')) {
        const char *close = strchr(open, ')');
        if (!close) {
            break;
        }
        char letter = 0;
        for (const char *start = open + 1; start < close; ) {
            const char *end = start;
            while (end < close && *end != ',') {
                end++;
            }
            letter = combine(letter, letter_from_tag(start, end - start));
            start = end + 1;
            while (start < close && *start == ' ') {
                start++;
            }
        }
        if (letter) {
            return letter;
        }
    }
    return 0;
}

static bool has_code (const game_t *game) {
    return (game->flags & GAME_FLAG_HEADER) && game->code[0] != '\0' && !game_is_homebrew(game);
}

static bool has_version (const game_t *game) {
    return has_code(game) || game->system != SYSTEM_N64;
}

char game_region_letter (const game_t *game) {
    if (has_code(game) && region_find(game->code[3])) {
        return game->code[3];
    }
    return letter_from_name(game->name);
}

bool game_is_from (const game_t *game, game_region_t region) {
    if (region == REGION_ALL) {
        return true;
    }
    char letter = game_region_letter(game);
    if (letter == 'A' && region == REGION_JAPAN) {
        return true;
    }
    const region_info_t *info = region_find(letter);
    return region == (info ? info->region : REGION_OTHER);
}

const char *game_region_name (const game_t *game) {
    const region_info_t *info = region_find(game_region_letter(game));
    return info ? info->name : NULL;
}

void game_version_label (const game_t *game, char *label, size_t size) {
    const region_info_t *info = region_find(game_region_letter(game));
    const char *region = info ? info->label : "";
    if (game->flags & GAME_FLAG_SHOW_VERSION) {
        snprintf(label, size, "%s%s1.%d", region, info ? " " : "", game->version);
    } else {
        snprintf(label, size, "%s", region);
    }
}


/* ---- versions ---- */

/** @brief Whether the tags in a file name say that this is not the finished game as it was sold. */
static bool is_unusual (const char *name) {
    static const char *tags[] = {
        "Beta", "Demo", "Proto", "Sample", "Kiosk", "Debug", "Hack", "Mod", "Pirate", "Unl", "Translat", "Patch", NULL
    };

    for (const char *c = name; *c; c++) {
        // [!] marks a good copy. Everything else in such brackets is about changes or defects
        if (*c == '[' && c[1] != '!') {
            return true;
        }
        if (*c != '(') {
            continue;
        }
        for (int i = 0; tags[i]; i++) {
            if (strncasecmp(c + 1, tags[i], strlen(tags[i])) == 0) {
                return true;
            }
        }
    }
    return false;
}

/** @brief Whether the game code can be trusted, see #game_versions_update. */
static bool is_original (const game_t *game) {
    return has_code(game) && !(game->flags & GAME_FLAG_HIDDEN)
        && letter_from_name(game->name) != 0 && !is_unusual(game->name);
}

static bool same_code (const game_t *a, const game_t *b) {
    return memcmp(a->code, b->code, 3) == 0;
}

/** @brief Join all games in a chain with the same game code. */
static void join_chain (const uint16_t *next, int first) {
    int members[MAX_SAME_CODE];
    int count = 0;

    for (int i = first; i >= 0; i = (int)(next[i]) - 1) {
        if (count == MAX_SAME_CODE) {
            return;
        }
        members[count++] = i;
    }

    // Two different titles from one region mean that at least one of them is something else
    for (int i = 0; i < count; i++) {
        const game_t *a = game_library_get(members[i]);
        for (int j = 0; j < i; j++) {
            const game_t *b = game_library_get(members[j]);
            if (a->code[3] == b->code[3] && game_title_compare(a->title, b->title) != 0) {
                return;
            }
        }
    }

    for (int i = 1; i < count; i++) {
        int a = members[0], b = members[i];
        while (game_library_get(a)->group != a) {
            a = game_library_get(a)->group;
        }
        while (game_library_get(b)->group != b) {
            b = game_library_get(b)->group;
        }
        // The first game of a group always is the one with the lowest index
        game_library_get(a > b ? a : b)->group = (a > b) ? b : a;
    }
}

static bool same_label (const game_t *a, const game_t *b) {
    const region_info_t *ra = region_find(game_region_letter(a));
    const region_info_t *rb = region_find(game_region_letter(b));
    return (ra && rb) ? strcmp(ra->label, rb->label) == 0 : ra == rb;
}

void game_versions_update (void) {
    int count = game_library_count();

    // Games are sorted by title, so the same titles are next to each other
    const game_t *before = NULL;
    for (int i = 0; i < count; i++) {
        game_t *game = game_library_get(i);
        game->flags &= ~(GAME_FLAG_VERSIONS | GAME_FLAG_SHOW_VERSION);
        game->group = i;
        if (game->flags & GAME_FLAG_HIDDEN) {
            continue;
        }
        if (before && before->system == game->system && game_title_compare(before->title, game->title) == 0) {
            game->group = before->group;
        }
        before = game;
    }

    uint32_t size = 64;
    while (size < (uint32_t)(count) * 2) {
        size *= 2;
    }
    uint16_t *table = calloc(size, sizeof(*table)); // Hash table with the first game of every chain, plus one
    uint16_t *next = calloc(count + 1, sizeof(*next)); // Next game in the chain, plus one
    if (!table || !next) {
        free(table);
        free(next);
        return;
    }

    for (int i = 0; i < count; i++) {
        const game_t *game = game_library_get(i);
        if (!is_original(game)) {
            continue;
        }
        uint32_t code = ((uint32_t)(game->code[0]) << 16) | ((uint32_t)(game->code[1]) << 8) | (uint32_t)(game->code[2]);
        uint32_t slot = (code * 2654435761u) >> 8;
        while (table[slot &= size - 1] != 0 && !same_code(game_library_get(table[slot] - 1), game)) {
            slot++;
        }
        next[i] = table[slot];
        table[slot] = i + 1;
    }
    for (uint32_t slot = 0; slot < size; slot++) {
        if (table[slot] != 0 && next[table[slot] - 1] != 0) {
            join_chain(next, table[slot] - 1);
        }
    }

    // Groups point to lower indexes, so one pass in order leads all games to the first one
    memset(next, 0, (count + 1) * sizeof(*next));
    memset(table, 0, size * sizeof(*table));
    for (int i = 0; i < count; i++) {
        game_t *game = game_library_get(i);
        game->group = game_library_get(game->group)->group;
        next[i] = table[game->group];
        table[game->group] = i + 1;
    }

    for (int i = 0; i < count; i++) {
        game_t *game = game_library_get(i);
        for (int j = (int)(next[i]) - 1; j >= 0; j = (int)(next[j]) - 1) {
            game_t *other = game_library_get(j);
            game->flags |= GAME_FLAG_VERSIONS;
            other->flags |= GAME_FLAG_VERSIONS;
            if (has_version(game) && has_version(other) && game->version != other->version && same_label(game, other)) {
                game->flags |= GAME_FLAG_SHOW_VERSION;
                other->flags |= GAME_FLAG_SHOW_VERSION;
            }
        }
    }

    free(table);
    free(next);
}


/* ---- filters ---- */

bool game_filter_is_empty (const game_filter_t *filter) {
    return filter->region == REGION_ALL && !filter->one_each;
}

bool game_filter_equal (const game_filter_t *a, const game_filter_t *b) {
    if (a->system != b->system || a->region != b->region || a->one_each != b->one_each) {
        return false;
    }
    // The preferred region only matters if there are several
    return !a->one_each || a->region != REGION_ALL || a->first == b->first;
}

void game_filter_name (const game_filter_t *filter, const char **line1, const char **line2) {
    static const char *names[REGION_COUNT] = {
        [REGION_ALL] = "All games",
        [REGION_US] = "North America",
        [REGION_EUROPE] = "Europe",
        [REGION_JAPAN] = "Japan",
        [REGION_OTHER] = "Other regions",
    };
    if (filter->region != REGION_ALL || !filter->one_each) {
        *line1 = names[filter->region];
        *line2 = filter->one_each ? "one of each" : "";
        return;
    }
    *line1 = "One of each";
    *line2 = (filter->first == REGION_JAPAN) ? "Japan first" : (filter->first == REGION_EUROPE) ? "Europe first" : "US first";
}

/** @brief How well a version fits, more is better. */
static int rate (const game_t *game, game_region_t first) {
    static const char main_letters[REGION_COUNT] = { [REGION_US] = 'E', [REGION_EUROPE] = 'P', [REGION_JAPAN] = 'J' };

    int rating = is_unusual(game->name) ? 0 : 10000;
    if (game_is_from(game, first)) {
        rating += 1000;
    } else if (game_is_from(game, REGION_US)) {
        rating += 300;
    } else if (game_is_from(game, REGION_EUROPE)) {
        rating += 200;
    } else if (game_is_from(game, REGION_JAPAN)) {
        rating += 100;
    }
    // European games also came in versions for one country
    char letter = game_region_letter(game);
    for (int i = REGION_US; i <= REGION_JAPAN; i++) {
        rating += (letter == main_letters[i]) ? 50 : 0;
    }
    rating += (letter == 'X' || letter == 'Y') ? 40 : (letter == 'U') ? 30 : 0;
    return rating + game->version;
}

int game_filter_apply (const game_filter_t *filter, int *result) {
    int count = game_library_count();
    int found = 0;

    struct {
        uint16_t game;          // Plus one, 0 if there is none yet
        int16_t rating;
    } *best = filter->one_each ? calloc(count + 1, sizeof(*best)) : NULL; // For every group
    if (best) {
        game_region_t first = (filter->region != REGION_ALL) ? filter->region : filter->first;
        for (int i = 0; i < count; i++) {
            const game_t *game = game_library_get(i);
            if (game->system != filter->system || (game->flags & GAME_FLAG_HIDDEN) || !game_is_from(game, filter->region)) {
                continue;
            }
            int rating = (game->flags & GAME_FLAG_VERSIONS) ? rate(game, first) : 0;
            if (best[game->group].game == 0 || rating > best[game->group].rating) {
                best[game->group].game = i + 1;
                best[game->group].rating = rating;
            }
        }
    }

    for (int i = 0; i < count; i++) {
        const game_t *game = game_library_get(i);
        if (game->system != filter->system || (game->flags & GAME_FLAG_HIDDEN) || !game_is_from(game, filter->region)
                || (best && best[game->group].game != i + 1)) {
            continue;
        }
        if (result) {
            result[found] = i;
        }
        found++;
    }
    free(best);
    return found;
}

int game_filters_find (const game_filter_list_t *list, const game_filter_t *filter) {
    for (int i = 0; i < list->count; i++) {
        if (game_filter_equal(&list->saved[i], filter)) {
            return i;
        }
    }
    return -1;
}

bool game_filters_add (game_filter_list_t *list, const game_filter_t *filter) {
    if (game_filters_find(list, filter) >= 0) {
        return true;
    }
    if (list->count >= SAVED_FILTERS) {
        return false;
    }
    list->saved[list->count++] = *filter;
    return true;
}

void game_filters_remove (game_filter_list_t *list, int index) {
    if (index < 0 || index >= list->count) {
        return;
    }
    list->count--;
    memmove(&list->saved[index], &list->saved[index + 1], (list->count - index) * sizeof(list->saved[0]));
}

static game_region_t region_from_key (const char *key, size_t length, game_region_t fallback) {
    for (int i = 0; i < REGION_COUNT; i++) {
        if (strlen(region_keys[i]) == length && strncasecmp(key, region_keys[i], length) == 0) {
            return i;
        }
    }
    return fallback;
}

/** @brief Read a filter such as "japan", "europe, one", "all, one, us first" or "snes japan". */
static game_filter_t filter_parse (const char *text) {
    game_filter_t filter = { .region = REGION_ALL, .first = REGION_US };
    size_t length = strcspn(text, ", ");
    for (int i = SYSTEM_N64 + 1; i < SYSTEM_COUNT; i++) {
        if (length == strlen(system_keys[i]) && strncmp(text, system_keys[i], length) == 0) {
            filter.system = i;
            text += length + strspn(text + length, " ");
            length = strcspn(text, ", ");
            break;
        }
    }
    filter.region = region_from_key(text, length, REGION_ALL);
    filter.one_each = strstr(text, "one") != NULL;
    const char *comma = strrchr(text, ',');
    if (filter.one_each && comma) {
        comma += strspn(comma, ", ");
        filter.first = region_from_key(comma, strcspn(comma, " "), REGION_US);
    }
    if (filter.first == REGION_ALL || filter.first == REGION_OTHER) {
        filter.first = REGION_US;
    }
    return filter;
}

static void filter_format (const game_filter_t *filter, char *text, size_t size) {
    // N64 filters have been saved without a system before there were others
    const char *system = (filter->system == SYSTEM_N64) ? "" : system_keys[filter->system];
    const char *space = (filter->system == SYSTEM_N64) ? "" : " ";
    snprintf(text, size, "%s%s%s", system, space, region_keys[filter->region]);
    if (filter->one_each) {
        snprintf(text, size, "%s%s%s, one, %s first", system, space, region_keys[filter->region], region_keys[filter->first]);
    }
}

static void list_load (game_filter_list_t *list, ini_t *ini, const char *name) {
    for (int i = 0; i < SAVED_FILTERS; i++) {
        char key[24];
        snprintf(key, sizeof(key), "%s_%d", name, i);
        game_filter_t filter = filter_parse(ini_get_string(ini, SECTION, key, "all"));
        if (!game_filter_is_empty(&filter)) {
            game_filters_add(list, &filter);
        }
    }
}

static void list_store (const game_filter_list_t *list, ini_t *ini, const char *name) {
    for (int i = 0; i < list->count; i++) {
        char key[24], text[48];
        snprintf(key, sizeof(key), "%s_%d", name, i);
        filter_format(&list->saved[i], text, sizeof(text));
        ini_set_string(ini, SECTION, key, text);
    }
}

void game_filters_load (game_filters_t *filters, const char *path) {
    memset(filters, 0, sizeof(*filters));
    for (int i = 0; i < SYSTEM_COUNT; i++) {
        filters->current[i] = (game_filter_t) { .region = REGION_ALL, .first = REGION_US, .system = i };
    }

    ini_t *ini = ini_try_load(path);
    if (!ini) {
        return;
    }
    for (int i = 0; i < SYSTEM_COUNT; i++) {
        filters->current[i] = filter_parse(ini_get_string(ini, SECTION, system_keys[i], "all"));
        filters->current[i].system = i;
    }
    list_load(&filters->favorites, ini, "favorite");
    list_load(&filters->sidebar, ini, "sidebar");
    ini_free(ini);
}

bool game_filters_store (const game_filters_t *filters, const char *path) {
    ini_t *ini = ini_create();
    if (!ini) {
        return false;
    }
    char text[48];
    for (int i = 0; i < SYSTEM_COUNT; i++) {
        filter_format(&filters->current[i], text, sizeof(text));
        ini_set_string(ini, SECTION, system_keys[i], text);
    }
    list_store(&filters->favorites, ini, "favorite");
    list_store(&filters->sidebar, ini, "sidebar");
    bool ok = ini_save(ini, path);
    ini_free(ini);
    return ok;
}
