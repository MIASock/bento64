// Tests for the parts of the home screen that don't draw: game list, cover scaler, cover file.

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "acutest.h"
#include "dir.h"

void debugf (const char *format, ...) {
    (void)(format);
}

void *scratch_malloc (size_t size) {
    return malloc(size);
}

void scratch_free (void *pointer) {
    free(pointer);
}

#include "flashcart/sd_cache.h"
#include "menu/cover_flow.c"
#undef COLUMNS
#include "menu/cover_image.c"
#include "menu/cover_pack.c"
#include "menu/game_library.c"
#include "menu/ini_parser.c"
#include "menu/game_filter.c"

extern int test_open_dirs;

static char card[64];

static const char *on_card (const char *name) {
    static char paths[4][512];
    static int next;
    next = (next + 1) % 4;
    snprintf(paths[next], sizeof(paths[next]), "%s%s", card, name);
    return paths[next];
}

static void card_create (void) {
    strcpy(card, "/tmp/menu_home_XXXXXX");
    TEST_ASSERT(mkdtemp(card) != NULL);
    strcat(card, "/");
}

static void card_remove (void) {
    char command[128];
    snprintf(command, sizeof(command), "rm -rf '%s'", card);
    TEST_CHECK(system(command) == 0);
}

typedef enum { ORDER_Z64, ORDER_V64, ORDER_N64 } byte_order_t;

static uint8_t rom_version; // For the next ROMs

static void card_add_rom (const char *name, const char *title, const char *code, byte_order_t order) {
    uint8_t data[0x1000] = { 0x80, 0x37, 0x12, 0x40 };
    memset(&data[0x20], ' ', 20);
    memcpy(&data[0x20], title, strlen(title));
    memcpy(&data[0x3B], code, 4);
    data[0x3F] = rom_version;

    if (order == ORDER_V64) {
        for (size_t i = 0; i < sizeof(data); i += 2) {
            uint8_t a = data[i];
            data[i] = data[i + 1];
            data[i + 1] = a;
        }
    } else if (order == ORDER_N64) {
        for (size_t i = 0; i < sizeof(data); i += 4) {
            uint8_t a = data[i], b = data[i + 1];
            data[i] = data[i + 3];
            data[i + 1] = data[i + 2];
            data[i + 2] = b;
            data[i + 3] = a;
        }
    }

    FILE *f = fopen(on_card(name), "wb");
    TEST_ASSERT(f != NULL);
    TEST_CHECK(fwrite(data, sizeof(data), 1, f) == 1);
    fclose(f);
}

static void search (int step) {
    game_library_scan_start();
    int steps = 0;
    while (!game_library_scan_step(step)) {
        TEST_ASSERT(steps++ < 100000);
    }
    TEST_CHECK(!game_library_is_scanning());
    TEST_CHECK_(test_open_dirs == 0, "%d directories left open", test_open_dirs);
}

static game_t *find (const char *name) {
    return game_library_get(game_library_find(on_card(name)));
}


static void test_titles (void) {
    static const struct { const char *name; const char *title; } cases[] = {
        { "Super Mario 64 (USA).z64", "Super Mario 64" },
        { "Legend of Zelda, The - Ocarina of Time (USA) (Rev 2).z64", "The Legend of Zelda - Ocarina of Time" },
        { "Bug's Life, A (Europe).n64", "A Bug's Life" },
        { "New Tetris, The (USA).z64", "The New Tetris" },
        { "Mario Kart 64 [!].v64", "Mario Kart 64" },
        { "Super_Mario_64_(USA).z64", "Super Mario 64" },
        { "Dr. Mario 64 (USA).z64", "Dr. Mario 64" },
        { "(prototype).z64", "(prototype)" },
        { "[a] (b).z64", "[a] (b)" },
        { "Game ((nested) tag) Name.z64", "Game Name" },
        { "Broken (tag.z64", "Broken" },
        { "Broken) tag.z64", "Broken tag" },
        { "No extension", "No extension" },
        { ".z64", ".z64" },
        { "Hello, Theo.z64", "Hello, Theo" },
        { "Pok\xC3\xA9mon Snap (USA).z64", "Pok\xC3\xA9mon Snap" },
        { "Cash $100 ^ (USA).z64", "Cash $100 ^" },
        { "", "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char title[GAME_TITLE_LENGTH];
        game_title_from_filename(cases[i].name, title, sizeof(title));
        TEST_CHECK_(strcmp(title, cases[i].title) == 0, "%s", cases[i].name);
        TEST_MSG("got '%s'", title);
    }
}

static void test_long_titles (void) {
    char name[300];
    char title[GAME_TITLE_LENGTH];
    // Characters of two and three bytes at every possible place of the cut
    for (int shift = 0; shift < 6; shift++) {
        memset(name, 'a', shift);
        name[shift] = '\0';
        while (strlen(name) < 240) {
            strcat(name, (strlen(name) % 2) ? "\xC3\xA9" : "\xE3\x81\x82");
        }
        strcat(name, ".z64");
        game_title_from_filename(name, title, sizeof(title));
        size_t length = strlen(title);
        TEST_CHECK(length < sizeof(title) && length > sizeof(title) - 6);
        // It has to be a whole number of characters
        size_t i = 0;
        while (i < length) {
            uint8_t c = title[i];
            i += (c < 0x80) ? 1 : (c < 0xE0) ? 2 : 3;
        }
        TEST_CHECK_(i == length, "shift %d: cut inside a character", shift);
    }

    // Long enough that the article has to move in a full buffer
    memset(name, 'b', 150);
    strcpy(&name[118], ", The - Something Else (USA).z64");
    game_title_from_filename(name, title, sizeof(title));
    TEST_CHECK(strlen(title) < sizeof(title));

    char tiny[4];
    game_title_from_filename("Super Mario 64.z64", tiny, sizeof(tiny));
    TEST_CHECK(strcmp(tiny, "Sup") == 0);
}

static void test_order (void) {
    TEST_CHECK(game_title_compare("The Legend of Zelda", "Mario Kart 64") < 0);
    TEST_CHECK(game_title_compare("The Legend of Zelda", "Killer Instinct Gold") > 0);
    TEST_CHECK(game_title_compare("A Bug's Life", "Banjo-Kazooie") < 0);
    TEST_CHECK(game_title_compare("banjo", "BANJO") == 0);
    TEST_CHECK(game_title_compare("Therapy", "Tetris") > 0);

    TEST_CHECK(compare_names("Game (USA).z64", "Game (USA) (Rev 1).z64") < 0);
    TEST_CHECK(compare_names("Game (USA) (Rev 2).z64", "Game (USA) (Rev 1).z64") > 0);
    TEST_CHECK(compare_names("game (usa).z64", "Game (USA).z64") == 0);
    TEST_CHECK(compare_names("Game.n64", "Game.z64") < 0);
    TEST_CHECK(compare_names("Game", "Game 2.z64") < 0);
}

static void test_search (void) {
    card_create();
    mkdir(on_card("N64"), 0777);
    mkdir(on_card("N64/USA"), 0777);
    mkdir(on_card("N64/saves"), 0777);
    mkdir(on_card("menu"), 0777);
    mkdir(on_card("ED64"), 0777);
    mkdir(on_card(".Trashes"), 0777);
    mkdir(on_card("empty"), 0777);
    card_add_rom("N64/USA/Zelda (USA).z64", "THE LEGEND OF ZELDA", "NZLE", ORDER_Z64);
    card_add_rom("N64/USA/Banjo (USA).v64", "BANJO", "NBKE", ORDER_V64);
    card_add_rom("N64/Mario (USA).N64", "MARIO", "NSME", ORDER_N64);
    card_add_rom("Homebrew.z64", "../My/Game", "NEDE", ORDER_Z64);
    card_add_rom("No code.z64", "UNLICENSED", "\0\0\0", ORDER_Z64);
    card_add_rom("N64/renamed menu.z64", "N64FlashcartMenu", "NMNE", ORDER_Z64);
    card_add_rom("sc64menu.n64", "N64FlashcartMenu", "NMNE", ORDER_N64);
    card_add_rom("menu/emulator.z64", "EMULATOR", "NXXE", ORDER_Z64);
    card_add_rom("ED64/OS64.v64", "OS", "NXXE", ORDER_V64);
    card_add_rom("N64/saves/x.z64", "X", "NXXE", ORDER_Z64);
    card_add_rom("._Mario (USA).z64", "X", "NXXE", ORDER_Z64);
    card_add_rom("notes.txt", "X", "NXXE", ORDER_Z64);
    FILE *f = fopen(on_card("tiny.z64"), "wb");
    fclose(f);

    for (int step = 1; step <= 100; step += 33) {
        game_library_init(card, on_card("games.bin"), 100, false);
        TEST_CHECK(game_library_count() == 0);
        search(step);
        TEST_CHECK(game_library_count() == 6);
    }
    TEST_CHECK(!game_library_is_truncated());

    static const char *order[] = { "Banjo", "Homebrew", "Mario", "No code", "renamed menu", "Zelda" };
    for (int i = 0; i < game_library_count(); i++) {
        game_t *game = game_library_get(i);
        TEST_CHECK_(strcmp(game->title, order[i]) == 0, "place %d is %s", i, game->title);
        char path[GAME_PATH_LENGTH];
        TEST_CHECK(game_library_get_path(game, path, sizeof(path)));
        TEST_CHECK_(access(path, R_OK) == 0, "%s", path);
        TEST_CHECK(game_library_find(path) == i);
        char slashes[GAME_PATH_LENGTH + 1];
        snprintf(slashes, sizeof(slashes), "%s/%s", card, &path[strlen(card)]);
        TEST_CHECK(game_library_find(slashes) == i);
        TEST_CHECK(game_get_art_key(game) == 0);
        game_library_read_header(game);
    }

    TEST_CHECK(memcmp(find("N64/USA/Zelda (USA).z64")->code, "NZLE", 4) == 0);
    TEST_CHECK(memcmp(find("N64/USA/Banjo (USA).v64")->code, "NBKE", 4) == 0);
    TEST_CHECK(memcmp(find("N64/Mario (USA).N64")->code, "NSME", 4) == 0);
    TEST_CHECK(game_get_art_key(find("N64/Mario (USA).N64")) != 0);
    TEST_CHECK(game_get_art_key(find("No code.z64")) == 0);
    TEST_CHECK(game_is_homebrew(find("Homebrew.z64")));
    TEST_CHECK(strcmp(find("Homebrew.z64")->header_title, ".._My_Game") == 0);
    TEST_CHECK(find("N64/renamed menu.z64")->flags & GAME_FLAG_HIDDEN);
    TEST_CHECK(!(find("N64/Mario (USA).N64")->flags & GAME_FLAG_HIDDEN));

    TEST_CHECK(game_library_find("sd:/nothing.z64") == -1);
    TEST_CHECK(game_library_find("") == -1);
    TEST_CHECK(game_library_get(-1) == NULL);
    TEST_CHECK(game_library_get(6) == NULL);

    // What was read from the headers is still there after a second search and after a restart
    game_library_get(0)->flags |= GAME_FLAG_NO_ART | GAME_FLAG_FAVORITE;
    TEST_CHECK(game_library_save());
    uint32_t before = game_library_generation();
    search(16);
    TEST_CHECK(game_library_generation() == before);

    game_library_init(card, on_card("games.bin"), 100, false);
    TEST_CHECK(game_library_load());
    TEST_CHECK(game_library_count() == 6);
    TEST_CHECK(memcmp(find("N64/USA/Zelda (USA).z64")->code, "NZLE", 4) == 0);
    TEST_CHECK(find("N64/USA/Zelda (USA).z64")->flags == GAME_FLAG_HEADER);
    TEST_CHECK(game_library_get(0)->flags == GAME_FLAG_HEADER);
    TEST_CHECK(find("N64/renamed menu.z64")->flags == (GAME_FLAG_HEADER | GAME_FLAG_HIDDEN));
    TEST_CHECK(strcmp(find("Homebrew.z64")->header_title, ".._My_Game") == 0);

    // A new game appears, another one goes away, the others keep their headers
    card_add_rom("N64/Aero Gauge (USA).z64", "AERO GAUGE", "NAGE", ORDER_Z64);
    unlink(on_card("Homebrew.z64"));
    before = game_library_generation();
    search(3);
    TEST_CHECK(game_library_generation() != before);
    TEST_CHECK(game_library_count() == 6);
    TEST_CHECK(strcmp(game_library_get(0)->title, "Aero Gauge") == 0);
    TEST_CHECK(!(game_library_get(0)->flags & GAME_FLAG_HEADER));
    TEST_CHECK(find("Homebrew.z64") == NULL);
    TEST_CHECK(find("N64/Mario (USA).N64")->flags & GAME_FLAG_HEADER);

    // Stopping halfway
    game_library_scan_start();
    game_library_scan_step(4);
    game_library_scan_start();
    TEST_CHECK(test_open_dirs == 0);
    game_library_scan_step(4);
    game_library_free();
    TEST_CHECK(test_open_dirs == 0);
    TEST_CHECK(game_library_count() == 0);
    card_remove();
}

static void test_info_files (void) {
    static const struct { const char *name; bool expected; } cases[] = {
        { "Mario (USA).txt", false }, { "Mario (USA).ini", false }, { "metadata.ini", false }, { ".meta", false },
        { "Mario (USA).meta", true }, { "Mario (USA).METADATA.INI", true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        for (int low_memory = 0; low_memory < 2; low_memory++) {
            card_create();
            card_add_rom("Mario (USA).z64", "MARIO", "NSME", ORDER_Z64);
            game_library_init(card, on_card("games.bin"), 100, low_memory);
            TEST_CHECK(game_library_has_info_files()); // Not known yet
            search(3);
            TEST_CHECK(!game_library_has_info_files());
            FILE *f = fopen(on_card(cases[i].name), "wb");
            fclose(f);
            search(3);
            TEST_CHECK_(game_library_has_info_files() == cases[i].expected, "%s", cases[i].name);
            TEST_CHECK(game_library_count() == 1);
            game_library_free();
            card_remove();
        }
    }
}

static void test_limits (void) {
    card_create();
    for (int i = 0; i < 150; i++) {
        char name[32];
        snprintf(name, sizeof(name), "Game %03d.z64", i);
        card_add_rom(name, "GAME", "NAAE", ORDER_Z64);
    }
    char deep[128] = "";
    for (int i = 0; i < 12; i++) {
        strcat(deep, "d/");
        mkdir(on_card(deep), 0777);
        char name[160];
        snprintf(name, sizeof(name), "%sDeep %02d.z64", deep, i + 1);
        card_add_rom(name, "DEEP", "NAAE", ORDER_Z64);
    }

    game_library_init(card, on_card("games.bin"), 1000, false);
    search(16);
    TEST_CHECK_(game_library_count() == 150 + MAX_DEPTH, "found %d", game_library_count());

    game_library_init(card, on_card("games.bin"), 100, false);
    search(16);
    TEST_CHECK(game_library_count() == 100);
    TEST_CHECK(game_library_is_truncated());
    TEST_CHECK(game_library_save());

    // Saved with a higher limit than there is now, for example without the Expansion Pak
    game_library_init(card, on_card("games.bin"), 50, false);
    TEST_CHECK(!game_library_load());
    TEST_CHECK(game_library_count() == 0);

    // A card that is not there
    game_library_init("/nonexistent/", "/nonexistent/games.bin", 50, false);
    TEST_CHECK(!game_library_load());
    search(16);
    TEST_CHECK(game_library_count() == 0);
    game_library_free();
    card_remove();
}

static void test_low_memory (void) {
    card_create();
    mkdir(on_card("dir"), 0777);
    card_add_rom("dir/One.z64", "ONE", "NONE", ORDER_Z64);
    card_add_rom("Two.z64", "TWO", "NTWE", ORDER_Z64);
    game_library_init(card, on_card("games.bin"), 100, true);
    search(1);
    TEST_CHECK(game_library_count() == 2);
    game_library_read_header(game_library_get(0));

    // Nothing changed, so everything stays as it is
    uint32_t before = game_library_generation();
    search(1);
    TEST_CHECK(game_library_generation() == before);
    TEST_CHECK(game_library_count() == 2);
    TEST_CHECK(game_library_get(0)->flags & GAME_FLAG_HEADER);

    // The same number of games, but one was replaced
    TEST_CHECK(rename(on_card("dir/One.z64"), on_card("dir/Won.z64")) == 0);
    search(1);
    TEST_CHECK(game_library_generation() != before);
    TEST_CHECK(game_library_count() == 2);
    TEST_CHECK(find("dir/One.z64") == NULL && find("dir/Won.z64") != NULL);

    // Moved to another directory with the same name
    before = game_library_generation();
    TEST_CHECK(rename(on_card("dir/Won.z64"), on_card("Won.z64")) == 0);
    search(16);
    TEST_CHECK(game_library_generation() != before);
    TEST_CHECK(find("Won.z64") != NULL);

    // All of them are gone
    unlink(on_card("Won.z64"));
    unlink(on_card("Two.z64"));
    search(16);
    TEST_CHECK(game_library_count() == 0);
    game_library_free();
    card_remove();
}

static void test_damaged_list (void) {
    card_create();
    mkdir(on_card("dir"), 0777);
    card_add_rom("dir/One.z64", "ONE", "NEDE", ORDER_Z64);
    card_add_rom("Two.z64", "TWO", "NTWE", ORDER_Z64);
    game_library_init(card, on_card("games.bin"), 100, false);
    search(16);
    for (int i = 0; i < 2; i++) {
        game_library_read_header(game_library_get(i));
    }
    TEST_CHECK(game_library_save());

    uint8_t good[4096];
    FILE *f = fopen(on_card("games.bin"), "rb");
    size_t size = fread(good, 1, sizeof(good), f);
    fclose(f);
    TEST_CHECK(size > 50 && size < sizeof(good));

    // Every single damaged bit and every possible length has to be noticed
    int accepted = 0;
    for (size_t bit = 0; bit < size * 8; bit++) {
        good[bit / 8] ^= 1 << (bit % 8);
        f = fopen(on_card("games.bin"), "wb");
        fwrite(good, size, 1, f);
        fclose(f);
        good[bit / 8] ^= 1 << (bit % 8);
        game_library_init(card, on_card("games.bin"), 100, false);
        accepted += game_library_load();
    }
    TEST_CHECK_(accepted == 0, "%d damaged files were accepted", accepted);
    for (size_t length = 0; length < size; length++) {
        f = fopen(on_card("games.bin"), "wb");
        fwrite(good, length, 1, f);
        fclose(f);
        game_library_init(card, on_card("games.bin"), 100, false);
        TEST_CHECK_(!game_library_load(), "length %zu", length);
        TEST_CHECK(game_library_count() == 0);
    }

    // It works again after the next search
    search(16);
    TEST_CHECK(game_library_count() == 2);
    TEST_CHECK(game_library_save());
    game_library_init(card, on_card("games.bin"), 100, false);
    TEST_CHECK(game_library_load());
    TEST_CHECK(game_library_count() == 2);
    game_library_free();
    card_remove();
}


#define CELL_W 141
#define CELL_H 100
#define STRIDE 144

static uint16_t cell[STRIDE * CELL_H];

static bool convert (int w, int h, void (*paint)(int x, int y, uint8_t *rgba)) {
    cover_image_t image;
    uint16_t *const parts[] = { cell };
    if (!cover_image_begin(&image, w, h, CELL_W, CELL_H)) {
        return false;
    }
    uint8_t *row = malloc(w * 4);
    memset(cell, 0, sizeof(cell));
    for (int y = 0; y < h; y++) {
        TEST_CHECK(!cover_image_is_done(&image));
        for (int x = 0; x < w; x++) {
            paint(x, y, &row[x * 4]);
        }
        cover_image_add_row(&image, row, parts, CELL_H, STRIDE);
    }
    TEST_CHECK(cover_image_is_done(&image));
    cover_image_add_row(&image, row, parts, CELL_H, STRIDE); // Must be ignored
    cover_image_end(&image);
    free(row);

    int missing = 0, outside = 0;
    for (int y = 0; y < CELL_H; y++) {
        for (int x = 0; x < STRIDE; x++) {
            bool set = cell[y * STRIDE + x] & 1;
            missing += (x < CELL_W && !set);
            outside += (x >= CELL_W && cell[y * STRIDE + x] != 0);
        }
    }
    TEST_CHECK_(missing == 0, "%dx%d: %d pixels not drawn", w, h, missing);
    TEST_CHECK_(outside == 0, "%dx%d: %d pixels drawn outside", w, h, outside);
    return true;
}

static int red (int x, int y) { return cell[y * STRIDE + x] >> 11; }
static int green (int x, int y) { return (cell[y * STRIDE + x] >> 6) & 31; }
static int blue (int x, int y) { return (cell[y * STRIDE + x] >> 1) & 31; }

static int image_w, image_h;

static void paint_white (int x, int y, uint8_t *rgba) {
    (void)(x); (void)(y);
    memset(rgba, 0xFF, 4);
}
static void paint_clear (int x, int y, uint8_t *rgba) {
    (void)(x); (void)(y);
    memset(rgba, 0, 4);
}
static void paint_gradient (int x, int y, uint8_t *rgba) {
    rgba[0] = (x * 255) / (image_w - 1 ? image_w - 1 : 1);
    rgba[1] = (y * 255) / (image_h - 1 ? image_h - 1 : 1);
    rgba[2] = 128;
    rgba[3] = 255;
}

static void test_scaler_sizes (void) {
    static const int sizes[][2] = {
        { 158, 112 }, { 112, 158 }, { 129, 112 }, { 141, 100 }, { 1, 1 }, { 1, 2048 }, { 2048, 1 },
        { 2048, 2048 }, { 1000, 700 }, { 64, 64 }, { 7, 5 }, { 142, 101 }, { 140, 99 },
    };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        int w = image_w = sizes[i][0];
        int h = image_h = sizes[i][1];
        TEST_CHECK(convert(w, h, paint_white));
        // The middle belongs to the whole picture, white has to stay white
        int x = (CELL_W - 1) / 2, y = (CELL_H - 1) / 2;
        TEST_CHECK_(red(x, y) == 31 && blue(x, y) == 31, "%dx%d", w, h);
        TEST_CHECK(convert(w, h, paint_clear));
        TEST_CHECK(convert(w, h, paint_gradient));
    }

    cover_image_t image;
    TEST_CHECK(!cover_image_begin(&image, 0, 10, CELL_W, CELL_H));
    TEST_CHECK(!cover_image_begin(&image, 10, -1, CELL_W, CELL_H));
    TEST_CHECK(!cover_image_begin(&image, 2049, 10, CELL_W, CELL_H));
}

static void test_scaler_result (void) {
    // Compare with a slow and simple version of the same thing
    image_w = 158;
    image_h = 112;
    TEST_CHECK(convert(image_w, image_h, paint_gradient));
    int worst = 0;
    for (int y = 0; y < CELL_H; y++) {
        for (int x = 0; x < CELL_W; x++) {
            double expected_r = ((x + 0.5) * image_w / CELL_W - 0.5) * 255 / (image_w - 1);
            double expected_g = ((y + 0.5) * image_h / CELL_H - 0.5) * 255 / (image_h - 1);
            int dr = abs((int)(expected_r / 8) - red(x, y));
            int dg = abs((int)(expected_g / 8) - green(x, y));
            worst = dr > worst ? dr : worst;
            worst = dg > worst ? dg : worst;
        }
    }
    TEST_CHECK_(worst <= 1, "off by %d", worst);

    // A tall picture is shown whole in the middle, on a darker backdrop
    image_w = 112;
    image_h = 158;
    TEST_CHECK(convert(image_w, image_h, paint_white));
    TEST_CHECK(red(CELL_W / 2, 0) == 31 && red(CELL_W / 2, CELL_H - 1) == 31);
    TEST_CHECK(red(0, 50) > 8 && red(0, 50) < 13);
    TEST_CHECK(red(CELL_W - 1, 50) > 8 && red(CELL_W - 1, 50) < 13);
}

static void test_scaler_parts (void) {
    // A tall cover in two parts has to be the same as in one piece, for sizes around the real one
    static uint16_t whole[STRIDE * CELL_H * 2], top[STRIDE * CELL_H + 1], bottom[STRIDE * CELL_H + 1];
    const int sizes[][2] = { { 112, 158 }, { 141, 200 }, { 224, 316 }, { 700, 1000 }, { 50, 71 }, { 3, 4 }, { 100, 101 } };

    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        image_w = sizes[i][0];
        image_h = sizes[i][1];
        uint8_t *row = malloc(image_w * 4);
        memset(whole, 0, sizeof(whole));
        memset(top, 0, sizeof(top));
        memset(bottom, 0, sizeof(bottom));
        uint16_t *const one[] = { whole };
        uint16_t *const two[] = { top, bottom };
        cover_image_t a, b;
        TEST_ASSERT(cover_image_begin(&a, image_w, image_h, CELL_W, 2 * CELL_H));
        TEST_ASSERT(cover_image_begin(&b, image_w, image_h, CELL_W, 2 * CELL_H));
        for (int y = 0; y < image_h; y++) {
            for (int x = 0; x < image_w; x++) {
                paint_gradient(x, y, &row[x * 4]);
            }
            cover_image_add_row(&a, row, one, 2 * CELL_H, STRIDE);
            cover_image_add_row(&b, row, two, CELL_H, STRIDE);
        }
        TEST_CHECK(cover_image_is_done(&a) && cover_image_is_done(&b));
        TEST_CHECK(memcmp(whole, top, STRIDE * CELL_H * 2) == 0);
        TEST_CHECK(memcmp(&whole[STRIDE * CELL_H], bottom, STRIDE * CELL_H * 2) == 0);
        TEST_CHECK(top[STRIDE * CELL_H] == 0 && bottom[STRIDE * CELL_H] == 0);
        TEST_CHECK((whole[0] & 1) && (bottom[STRIDE * (CELL_H - 1) + CELL_W - 1] & 1));
        if (i < 4) {
            TEST_CHECK_(a.layer_count == 1, "%dx%d has a backdrop", image_w, image_h);
        }
        cover_image_end(&a);
        cover_image_end(&b);
        free(row);
    }
}


static bool flow_shapes[600];

static bool flow_is_tall (int item) {
    return flow_shapes[item];
}

static void check_flow (const cover_flow_t *flow) {
    int cells = 0, wrong = 0;
    for (int i = 0; i < flow->count; i++) {
        const cover_place_t *place = &flow->places[i];
        cells += place->tall ? 2 : 1;
        wrong += place->tall != flow_shapes[i];
        wrong += cover_flow_at(flow, place->row, place->column) != i;
        wrong += place->tall && cover_flow_at(flow, place->row + 1, place->column) != i;
        // In reading order, and without skipping a free cell
        int start = (place->row * 4) + place->column;
        if (i > 0) {
            int before = (flow->places[i - 1].row * 4) + flow->places[i - 1].column;
            wrong += start <= before;
            for (int cell = before + 1; cell < start; cell++) {
                wrong += flow->cells[cell] == 0;
            }
        } else {
            wrong += start != 0;
        }
    }
    int used = 0, last = 0;
    for (int row = 0; row < flow->rows; row++) {
        for (int column = 0; column < 4; column++) {
            if (cover_flow_at(flow, row, column) >= 0) {
                used++;
                last = row;
            }
        }
        int first = cover_flow_find_row(flow, row);
        wrong += first < flow->count && flow->places[first].row < row;
        wrong += first > 0 && flow->places[first - 1].row >= row;
    }
    TEST_CHECK_(wrong == 0, "%d covers: %d things wrong", flow->count, wrong);
    TEST_CHECK(used == cells && last == flow->rows - 1);
}

/** Every cover can be reached from the first one, and every step ends next to where it started. */
static void check_moves (const cover_flow_t *flow) {
    static bool reached[600];
    static struct { int item, row; } queue[1300];
    static bool seen[600][2];
    int head = 0, tail = 0, wrong = 0, count = 0;
    memset(reached, 0, sizeof(reached));
    memset(seen, 0, sizeof(seen));
    queue[tail].item = 0;
    queue[tail++].row = 0;
    seen[0][0] = true;
    while (head < tail) {
        int item = queue[head].item, row = queue[head++].row;
        const cover_place_t *from = &flow->places[item];
        count += !reached[item];
        reached[item] = true;
        for (int direction = 0; direction < 4; direction++) {
            int next_row = row;
            int next = cover_flow_move(flow, item, &next_row, direction);
            if (next < 0) {
                wrong += next_row != row;
                wrong += direction == COVER_FLOW_UP && from->row > 0;
                wrong += direction == COVER_FLOW_LEFT && from->column > 0;
                wrong += direction == COVER_FLOW_DOWN && from->row + from->tall + 1 < flow->rows;
                continue;
            }
            const cover_place_t *to = &flow->places[next];
            wrong += next == item;
            wrong += cover_flow_at(flow, next_row, to->column) != next;
            wrong += cover_flow_cursor_row(flow, next, next_row) != next_row;
            wrong += direction == COVER_FLOW_LEFT && to->column != from->column - 1;
            wrong += direction == COVER_FLOW_RIGHT && to->column != from->column + 1;
            wrong += direction == COVER_FLOW_UP && (next_row != from->row - 1 || to->column != from->column);
            wrong += direction == COVER_FLOW_DOWN && next_row != from->row + from->tall + 1;
            int half = next_row - to->row;
            if (!seen[next][half]) {
                seen[next][half] = true;
                queue[tail].item = next;
                queue[tail++].row = next_row;
            }
        }
    }
    TEST_CHECK_(wrong == 0, "%d covers: %d moves wrong", flow->count, wrong);
    TEST_CHECK_(count == flow->count, "%d of %d covers reached", count, flow->count);
}

static void test_flow (void) {
    cover_flow_t flow = { 0 };

    // Wide, tall, wide, wide, wide, wide, wide, tall, wide: like on the drawing this was made after
    const bool drawing[] = { false, true, false, false, false, false, false, true, false };
    memcpy(flow_shapes, drawing, sizeof(drawing));
    TEST_ASSERT(cover_flow_begin(&flow, 9));
    cover_flow_arrange(&flow, flow_is_tall);
    check_flow(&flow);
    check_moves(&flow);
    TEST_CHECK(flow.rows == 4);
    TEST_CHECK(cover_flow_at(&flow, 1, 0) == 4 && cover_flow_at(&flow, 1, 1) == 1 && cover_flow_at(&flow, 1, 2) == 5);
    TEST_CHECK(cover_flow_at(&flow, 2, 0) == 7 && cover_flow_at(&flow, 2, 1) == 8 && cover_flow_at(&flow, 2, 2) == -1);

    // The cursor stays in its row on the way over a tall cover
    int row = 1;
    TEST_CHECK(cover_flow_move(&flow, 4, &row, COVER_FLOW_RIGHT) == 1 && row == 1);
    TEST_CHECK(cover_flow_move(&flow, 1, &row, COVER_FLOW_RIGHT) == 5 && row == 1);

    srand(1);
    for (int run = 0; run < 3000; run++) {
        int count = 1 + (rand() % (run % 10 == 0 ? 600 : 24));
        int tall = rand() % 101;
        for (int i = 0; i < count; i++) {
            flow_shapes[i] = rand() % 100 < tall;
        }
        TEST_ASSERT(cover_flow_begin(&flow, count));
        cover_flow_arrange(&flow, flow_is_tall);
        check_flow(&flow);
        check_moves(&flow);

        // One cover changes its shape
        flow_shapes[rand() % count] ^= true;
        cover_flow_arrange(&flow, flow_is_tall);
        check_flow(&flow);
    }

    TEST_CHECK(cover_flow_begin(&flow, 0));
    cover_flow_arrange(&flow, flow_is_tall);
    row = 0;
    TEST_CHECK(flow.rows == 0 && cover_flow_at(&flow, 0, 0) == -1 && cover_flow_find_row(&flow, 0) == 0);
    TEST_CHECK(cover_flow_move(&flow, 0, &row, COVER_FLOW_DOWN) == -1);
    cover_flow_end(&flow);
}

static void test_shapes (void) {
    card_create();
    card_add_rom("Japan.z64", "JAPAN", "NJPJ", ORDER_Z64);
    card_add_rom("Usa.z64", "USA", "NUSE", ORDER_Z64);
    game_library_init(card, on_card("games.bin"), 100, false);
    search(1);
    game_t *japan = game_library_get(game_library_find(on_card("Japan.z64")));
    game_t *usa = game_library_get(game_library_find(on_card("Usa.z64")));
    TEST_ASSERT(japan && usa);
    TEST_CHECK(!game_is_tall(japan) && !game_is_tall(usa));
    game_library_read_header(japan);
    game_library_read_header(usa);
    TEST_CHECK(game_is_tall(japan) && !game_is_tall(usa));

    // Without box art there is only a tile with the title
    japan->flags |= GAME_FLAG_NO_ART;
    TEST_CHECK(!game_is_tall(japan));
    japan->flags &= ~GAME_FLAG_NO_ART;

    // What was found out later is kept, also when the card is searched again
    game_library_set_tall(japan, false);
    game_library_set_tall(usa, true);
    TEST_CHECK(game_library_save());
    game_library_init(card, on_card("games.bin"), 100, false);
    TEST_CHECK(game_library_load());
    TEST_CHECK(!game_is_tall(game_library_get(0)) && game_is_tall(game_library_get(1)));
    card_add_rom("Another.z64", "ANOTHER", "NANE", ORDER_Z64);
    search(1);
    TEST_CHECK(game_library_count() == 3);
    TEST_CHECK(!game_is_tall(game_library_get(1)) && game_is_tall(game_library_get(2)));
    game_library_free();
    card_remove();
}


#define COVER_SIZE (COVER_PACK_SECTOR * 57)

static uint8_t cover[COVER_SIZE];

/** @brief Add a ROM with a code and version. */
static void add_version (const char *name, const char *code, uint8_t version) {
    rom_version = version;
    card_add_rom(name, "GAME", code, ORDER_Z64);
    rom_version = 0;
}

static void read_all_headers (void) {
    for (int i = 0; i < game_library_count(); i++) {
        game_library_read_header(game_library_get(i));
    }
    game_versions_update();
}

static void test_regions (void) {
    static const struct { const char *name; const char *code; char letter; } cases[] = {
        // The code counts more than the name
        { "Game (USA).z64", "NSMP", 'P' },
        { "Game.z64", "NSMJ", 'J' },
        // Without a usable code the name has to do
        { "Game (USA).z64", NULL, 'E' },
        { "Game (Europe) (En,Fr,De).z64", NULL, 'P' },
        { "Game (En,Fr,De) (Germany).z64", NULL, 'D' },
        { "Game (Japan, USA).z64", NULL, 'A' },
        { "Game (USA, Europe).z64", NULL, 'E' },
        { "Game (USA) (Rev 1).z64", "NED\1", 'E' },
        { "Game (U) (V1.1) [!].z64", NULL, 'E' },
        { "Game (E) (M3) [!].z64", NULL, 'P' },
        { "Game (JU) [!].z64", NULL, 'A' },
        { "Game (J).z64", NULL, 'J' },
        { "Game (G).z64", NULL, 'D' },
        { "Game (M3).z64", NULL, 0 },
        { "Game (Rev 1).z64", NULL, 0 },
        { "Game (USA.z64", NULL, 0 },
        { "Game ().z64", NULL, 0 },
        { "Game.z64", NULL, 0 },
        { "Homebrew.z64", "NEDE", 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        game_t game = { .name = cases[i].name, .title = "Game" };
        if (cases[i].code) {
            game.flags = GAME_FLAG_HEADER;
            memcpy(game.code, cases[i].code, sizeof(game.code));
            if (!isalnum((unsigned char)(game.code[3]))) {
                memset(game.code, 0, sizeof(game.code));
            }
        }
        char letter = game_region_letter(&game);
        TEST_CHECK_(letter == cases[i].letter, "%s", cases[i].name);
        TEST_MSG("got '%c'", letter ? letter : '-');
        int found = 0;
        for (int region = REGION_US; region < REGION_COUNT; region++) {
            found += game_is_from(&game, region);
        }
        TEST_CHECK_(found == ((letter == 'A') ? 2 : 1), "%s is in %d regions", cases[i].name, found);
        TEST_CHECK(game_is_from(&game, REGION_ALL));
        TEST_CHECK((game_region_name(&game) != NULL) == (letter != 0));
    }
}

static void check_label (const char *name, const char *expected) {
    char label[16];
    const game_t *game = find(name);
    TEST_ASSERT_(game != NULL, "%s", name);
    game_version_label(game, label, sizeof(label));
    const char *shown = (game->flags & GAME_FLAG_VERSIONS) ? label : "-";
    TEST_CHECK_(strcmp(shown, expected) == 0, "%s", name);
    TEST_MSG("got '%s'", shown);
}

static void check_filter (game_filter_t filter, const char *const *expected) {
    int shown[64];
    int count = game_filter_apply(&filter, shown);
    int wanted = 0;
    while (expected[wanted]) {
        wanted++;
    }
    TEST_CHECK_(count == wanted, "region %d, one %d, first %d: %d games", filter.region, filter.one_each, filter.first, count);
    TEST_CHECK(game_filter_apply(&filter, NULL) == count);
    for (int i = 0; i < count && i < wanted; i++) {
        TEST_CHECK_(strcmp(game_library_get(shown[i])->name, expected[i]) == 0, "place %d is %s, not %s", i,
                    game_library_get(shown[i])->name, expected[i]);
    }
}

static void test_versions (void) {
    card_create();
    add_version("Star Fox 64 (USA).z64", "NFXE", 0);
    add_version("Star Fox 64 (USA) (Rev 1).z64", "NFXE", 1);
    add_version("Star Fox 64 (Japan).z64", "NFXJ", 0);
    add_version("Lylat Wars (Europe) (En,Fr,De).z64", "NFXP", 0);
    add_version("Lylat Wars (Australia) (En,Fr,De).z64", "NFXU", 0);
    // Hacks have the code of the game they are made from
    add_version("Super Mario 64 (USA).z64", "NSME", 0);
    add_version("Super Mario 64 (USA) [Hack].z64", "NSME", 0);
    add_version("Star Road.z64", "NSME", 0);
    add_version("Last Impact (USA).z64", "NQQE", 0);
    add_version("Another Hack (USA).z64", "NQQE", 0);
    add_version("Another Game (Japan).z64", "NQQJ", 0);
    add_version("Only Once (Europe).z64", "NOOP", 1);
    add_version("Bio (USA) (Beta).z64", "NBIE", 3);
    add_version("Bio (Europe).z64", "NBIP", 0);
    add_version("Unknown A.z64", "\0\0\0", 0);
    add_version("menu.z64", "NSME", 0);
    card_add_rom("menu.z64", "N64FlashcartMenu", "NSME", ORDER_Z64);
    game_library_init(card, on_card("games.bin"), 100, false);
    search(10);

    // Before any header was read, the names have to do
    game_versions_update();
    check_label("Star Fox 64 (USA).z64", "US");
    check_label("Star Fox 64 (Japan).z64", "JP");
    check_label("Lylat Wars (Europe) (En,Fr,De).z64", "EU");
    uint32_t before = game_library_headers_read();
    read_all_headers();
    TEST_CHECK(game_library_headers_read() != before);

    check_label("Star Fox 64 (USA).z64", "US 1.0");
    check_label("Star Fox 64 (USA) (Rev 1).z64", "US 1.1");
    check_label("Star Fox 64 (Japan).z64", "JP");
    check_label("Lylat Wars (Europe) (En,Fr,De).z64", "EU");
    check_label("Lylat Wars (Australia) (En,Fr,De).z64", "AU");
    check_label("Super Mario 64 (USA).z64", "US");
    check_label("Star Road.z64", "-");
    check_label("Last Impact (USA).z64", "-");
    check_label("Another Hack (USA).z64", "-");
    check_label("Another Game (Japan).z64", "-");
    check_label("Only Once (Europe).z64", "-");
    check_label("Unknown A.z64", "-");
    check_label("menu.z64", "-");
    TEST_CHECK(find("Lylat Wars (Europe) (En,Fr,De).z64")->group == find("Star Fox 64 (USA).z64")->group);
    TEST_CHECK(find("Super Mario 64 (USA).z64")->group != find("Star Road.z64")->group);

    check_filter((game_filter_t) { REGION_ALL, true, REGION_US, SYSTEM_N64 }, (const char *const []) {
        "Another Game (Japan).z64", "Another Hack (USA).z64", "Bio (Europe).z64", "Last Impact (USA).z64",
        "Only Once (Europe).z64", "Star Fox 64 (USA) (Rev 1).z64", "Star Road.z64", "Super Mario 64 (USA).z64",
        "Unknown A.z64", NULL });
    check_filter((game_filter_t) { REGION_ALL, true, REGION_EUROPE, SYSTEM_N64 }, (const char *const []) {
        "Another Game (Japan).z64", "Another Hack (USA).z64", "Bio (Europe).z64", "Last Impact (USA).z64",
        "Lylat Wars (Europe) (En,Fr,De).z64", "Only Once (Europe).z64", "Star Road.z64", "Super Mario 64 (USA).z64",
        "Unknown A.z64", NULL });
    check_filter((game_filter_t) { REGION_JAPAN, false, REGION_US, SYSTEM_N64 }, (const char *const []) {
        "Another Game (Japan).z64", "Star Fox 64 (Japan).z64", NULL });
    check_filter((game_filter_t) { REGION_EUROPE, true, REGION_US, SYSTEM_N64 }, (const char *const []) {
        "Bio (Europe).z64", "Lylat Wars (Europe) (En,Fr,De).z64", "Only Once (Europe).z64", NULL });
    check_filter((game_filter_t) { REGION_OTHER, false, REGION_US, SYSTEM_N64 }, (const char *const []) { "Unknown A.z64", NULL });

    // The version has to be there again after a restart, without reading the headers
    TEST_CHECK(game_library_save());
    game_library_free();
    game_library_init(card, on_card("games.bin"), 100, false);
    TEST_CHECK(game_library_load());
    game_versions_update();
    check_label("Star Fox 64 (USA) (Rev 1).z64", "US 1.1");
    search(10);
    game_versions_update();
    check_label("Star Fox 64 (USA) (Rev 1).z64", "US 1.1");
    game_library_free();
    card_remove();
}

/** @brief Compare with a slow and simple way to do the same, for many random collections. */
static void test_random_versions (void) {
    static const char *tags[] = { "(USA)", "(Europe)", "(Japan)", "(U)", "(Germany)", "(USA) [h1]", "", "(Japan, USA)" };
    static const char letters[] = "EPJEDEEA";

    for (int run = 0; run < 60; run++) {
        srand(run);
        game_list_t list = { 0 };
        max_games = 600;
        TEST_ASSERT(list_add_dir(&list, "", 0));
        int count = rand() % 500;
        for (int i = 0; i < count; i++) {
            char name[64];
            int tag = rand() % 8;
            int title = rand() % (1 + count / 3);
            // Some games have another title in Europe
            snprintf(name, sizeof(name), "%s %d %s%d.z64", (letters[tag] == 'P' && title % 3 == 0) ? "Euro" : "Game",
                     title, tags[tag], i);
            game_t *game = list_add_game(&list, 0, name, strlen(name), i);
            TEST_ASSERT(game != NULL);
            game->title = arena_store(&list, name, strcspn(name, "(") - (strchr(name, '(') ? 1 : 0));
            if (rand() % 10) {
                game->flags = GAME_FLAG_HEADER;
                game->version = rand() % 3;
                game->code[0] = 'N';
                game->code[1] = 'A' + title / 26 % 26;
                game->code[2] = 'A' + title % 26;
                game->code[3] = letters[tag];
            }
            if (rand() % 50 == 0) {
                game->flags |= GAME_FLAG_HIDDEN;
            }
        }
        if (count > 0) {
            qsort(list.games, count, sizeof(game_t), compare_games);
        }
        library = list;
        game_versions_update();

        for (int i = 0; i < count; i++) {
            const game_t *a = game_library_get(i);
            int members = 0;
            TEST_CHECK(a->group <= i && game_library_get(a->group)->group == a->group);
            for (int j = 0; j < count; j++) {
                const game_t *b = game_library_get(j);
                bool hidden = (a->flags | b->flags) & GAME_FLAG_HIDDEN;
                members += a->group == b->group;
                if (i != j && !hidden && game_title_compare(a->title, b->title) == 0) {
                    TEST_CHECK(a->group == b->group);
                }
                if (i != j && hidden) {
                    TEST_CHECK(a->group != b->group);
                }
            }
            TEST_CHECK(((a->flags & GAME_FLAG_VERSIONS) != 0) == (members > 1));
        }

        for (int region = REGION_ALL; region < REGION_COUNT; region++) {
            game_filter_t filter = { region, true, REGION_US + rand() % 3, SYSTEM_N64 };
            int shown[600];
            bool seen[600] = { false };
            int found = game_filter_apply(&filter, shown);
            for (int i = 0; i < found; i++) {
                const game_t *game = game_library_get(shown[i]);
                TEST_CHECK(!seen[game->group] && game_is_from(game, region) && !(game->flags & GAME_FLAG_HIDDEN));
                TEST_CHECK(i == 0 || shown[i] > shown[i - 1]);
                seen[game->group] = true;
            }
            for (int i = 0; i < count; i++) {
                const game_t *game = game_library_get(i);
                TEST_CHECK(seen[game->group] || !game_is_from(game, region) || (game->flags & GAME_FLAG_HIDDEN));
            }
        }
        list_free(&library);
    }
}

static void test_filters_file (void) {
    card_create();
    const char *path = on_card("filters.ini");
    game_filters_t filters, loaded;

    game_filters_load(&filters, path);
    TEST_CHECK(filters.favorites.count == 0 && filters.sidebar.count == 0 && game_filter_is_empty(&filters.current[SYSTEM_N64]));

    // All that can be chosen
    for (int region = REGION_ALL; region < REGION_COUNT; region++) {
        for (int first = REGION_US; first <= REGION_JAPAN; first++) {
            game_filter_t filter = { region, true, first, SYSTEM_N64 };
            bool is_new = game_filters_find(&filters.favorites, &filter) < 0;
            TEST_CHECK(is_new == (region == REGION_ALL || first == REGION_US));
            TEST_CHECK(game_filters_add(&filters.favorites, &filter));
        }
        game_filter_t all = { region, false, REGION_US, SYSTEM_N64 };
        if (region != REGION_ALL) {
            TEST_CHECK(game_filters_add(&filters.favorites, &all));
        }
    }
    TEST_CHECK_(filters.favorites.count == 11 && filters.favorites.count <= SAVED_FILTERS, "%d filters", filters.favorites.count);
    TEST_CHECK(game_filters_add(&filters.sidebar, &(game_filter_t) { REGION_JAPAN, true, REGION_US, SYSTEM_SNES }));
    filters.current[SYSTEM_N64] = (game_filter_t) { REGION_ALL, true, REGION_JAPAN, SYSTEM_N64 };
    TEST_CHECK(game_filters_store(&filters, path));
    game_filters_load(&loaded, path);
    TEST_CHECK(loaded.favorites.count == filters.favorites.count);
    TEST_CHECK(loaded.sidebar.count == 1 && game_filter_equal(&loaded.sidebar.saved[0], &filters.sidebar.saved[0]));
    TEST_CHECK(game_filter_equal(&loaded.current[SYSTEM_N64], &filters.current[SYSTEM_N64]));
    for (int i = 0; i < loaded.favorites.count; i++) {
        const char *a1, *a2, *b1, *b2;
        TEST_CHECK_(game_filter_equal(&loaded.favorites.saved[i], &filters.favorites.saved[i]), "filter %d", i);
        game_filter_name(&loaded.favorites.saved[i], &a1, &a2);
        TEST_CHECK(a1[0] != '\0');
        for (int j = 0; j < i; j++) {
            game_filter_name(&loaded.favorites.saved[j], &b1, &b2);
            TEST_CHECK_(strcmp(a1, b1) != 0 || strcmp(a2, b2) != 0, "%s %s is there twice", a1, a2);
        }
    }

    game_filters_remove(&loaded.favorites, 0);
    game_filters_remove(&loaded.favorites, loaded.favorites.count);
    game_filters_remove(&loaded.favorites, -1);
    TEST_CHECK(loaded.favorites.count == filters.favorites.count - 1
        && game_filter_equal(&loaded.favorites.saved[0], &filters.favorites.saved[1]));

    // Someone can have changed the file
    FILE *f = fopen(path, "wb");
    fputs("[filters]\nn64 = , , one,\nfavorite_0 = nowhere\nfavorite_1 = japan, one, other first\nfavorite_3 =\nfavorite_7 = EUROPE\n", f);
    fclose(f);
    game_filters_load(&loaded, path);
    TEST_CHECK_(loaded.favorites.count == 2, "%d filters", loaded.favorites.count);
    TEST_CHECK(loaded.current[SYSTEM_N64].one_each && loaded.current[SYSTEM_N64].first == REGION_US);
    TEST_CHECK(loaded.favorites.saved[0].region == REGION_JAPAN && loaded.favorites.saved[0].one_each);
    TEST_CHECK(loaded.favorites.saved[1].region == REGION_EUROPE && !loaded.favorites.saved[1].one_each);

    // All favorites have to fit in their file: 40 with 3 values each
    ini_t *ini = ini_create();
    for (int i = 0; i < 120; i++) {
        char key[16];
        snprintf(key, sizeof(key), "%d", i);
        ini_set_int(ini, "favorite", key, i + 1);
    }
    TEST_CHECK(ini_save(ini, path));
    ini_free(ini);
    ini = ini_try_load(path);
    TEST_ASSERT(ini != NULL);
    for (int i = 0; i < 120; i++) {
        char key[16];
        snprintf(key, sizeof(key), "%d", i);
        TEST_CHECK_(ini_get_int(ini, "favorite", key, 0) == i + 1, "value %d is lost", i);
    }
    ini_free(ini);
    card_remove();
}

#define DISK_SECTORS    (3000)

static uint32_t disk[DISK_SECTORS];     // What is in every sector
static int disk_requests;
static bool disk_broken;

static bool read_disk (void *buffer, uint32_t sector, int count) {
    disk_requests++;
    if (disk_broken || sector >= DISK_SECTORS || count > (int)(DISK_SECTORS - sector)) {
        memset(buffer, 0xEE, count * SD_SECTOR_SIZE); // Garbage must not be kept
        return false;
    }
    for (int i = 0; i < count * SD_SECTOR_SIZE / 4; i++) {
        ((uint32_t *)(buffer))[i] = disk[sector + (i / (SD_SECTOR_SIZE / 4))] + i % (SD_SECTOR_SIZE / 4);
    }
    return true;
}

static bool read_and_check (uint32_t sector, int count) {
    static uint32_t buffer[64 * SD_SECTOR_SIZE / 4];
    if (!sd_cache_read(read_disk, buffer, sector, count)) {
        return false;
    }
    for (int i = 0; i < count * SD_SECTOR_SIZE / 4; i++) {
        uint32_t expected = disk[sector + (i / (SD_SECTOR_SIZE / 4))] + i % (SD_SECTOR_SIZE / 4);
        if (buffer[i] != expected) {
            TEST_CHECK_(false, "sector %d of %d + %d is wrong", i / (SD_SECTOR_SIZE / 4), (int)(sector), count);
            break;
        }
    }
    return true;
}

static void test_sd_cache (void) {
    for (int i = 0; i < DISK_SECTORS; i++) {
        disk[i] = i * 1000;
    }

    // A directory from start to end
    sd_cache_reset();
    disk_requests = 0;
    for (int i = 100; i < 400; i++) {
        TEST_CHECK(read_and_check(i, 1));
    }
    TEST_CHECK_(disk_requests <= 1 + (300 + 15) / 16, "%d requests", disk_requests);

    // Paths that start with the same directories
    disk_requests = 0;
    for (int i = 0; i < 100; i++) {
        TEST_CHECK(read_and_check(2000, 1) && read_and_check(1000, 1) && read_and_check(1500 + i % 5 * 20, 1));
    }
    TEST_CHECK_(disk_requests == 7, "%d requests", disk_requests);

    // Up to the end of the card, and not further
    for (int i = DISK_SECTORS - 40; i < DISK_SECTORS; i++) {
        TEST_CHECK(read_and_check(i, 1));
    }
    TEST_CHECK(!read_and_check(DISK_SECTORS, 1) && !read_and_check(DISK_SECTORS - 1, 2));
    TEST_CHECK(!read_and_check(UINT32_MAX, 1) && !read_and_check(0xFFFFFFF0, 1) && !read_and_check(0xFFFFFFF1, 1));

    // Anything can happen in any order
    srand(1);
    uint32_t sector = 0;
    for (int i = 0; i < 400000; i++) {
        int what = rand() % 100;
        int count = (rand() % 8 == 0) ? 1 + rand() % 60 : 1;
        sector = (what < 70) ? sector + 1 : (what < 80) ? (uint32_t)(rand() % 40 * 7) : (what < 90) ? (uint32_t)(rand() % DISK_SECTORS) : sector;
        if (sector + count > DISK_SECTORS) {
            sector = 0;
        }
        if (what >= 90) {
            sd_cache_invalidate(sector, count);
            for (int k = 0; k < count; k++) {
                disk[sector + k] = rand();
            }
        } else if (rand() % 200 == 0) {
            disk_broken = true;
            read_and_check(sector, count); // Can still work if it is in memory
            disk_broken = false;
        } else {
            TEST_CHECK(read_and_check(sector, count));
        }
    }
}

static void make_cover (uint64_t key) {
    for (size_t i = 0; i < sizeof(cover); i++) {
        cover[i] = (key * 31 + i * 7 + (i >> 8)) & 0xFF;
    }
}

static bool is_cover (uint64_t key) {
    static uint8_t read[COVER_SIZE];
    memcpy(read, cover, sizeof(cover));
    make_cover(key);
    return memcmp(read, cover, sizeof(cover)) == 0;
}

static void check_covers (cover_pack_t *pack, int count) {
    TEST_CHECK_(pack->count == count, "%d instead of %d", pack->count, count);
    for (int i = 0; i < count; i++) {
        int index = cover_pack_find(pack, 1000 + i);
        TEST_CHECK_(index == i, "cover %d is at %d", i, index);
        TEST_CHECK(cover_pack_read(pack, index, cover));
        TEST_CHECK_(is_cover(1000 + i), "content of cover %d", i);
    }
    TEST_CHECK(cover_pack_find(pack, 1000 + count) == -1);
    TEST_CHECK(cover_pack_find(pack, 0) == -1);
    TEST_CHECK(!cover_pack_read(pack, count, cover));
    TEST_CHECK(!cover_pack_read(pack, -1, cover));
}

static void add_covers (cover_pack_t *pack, int from, int to) {
    for (int i = from; i < to; i++) {
        make_cover(1000 + i);
        TEST_CHECK(cover_pack_has_room(pack));
        TEST_CHECK(cover_pack_add(pack, 1000 + i, cover));
    }
}

static void test_cover_file (void) {
    card_create();
    const char *path = on_card("covers.bin");
    cover_pack_t pack;

    TEST_CHECK(cover_pack_open(&pack, path, 141, 100, COVER_SIZE, 150));
    check_covers(&pack, 0);
    add_covers(&pack, 0, 70);
    TEST_CHECK(cover_pack_sync(&pack));
    check_covers(&pack, 70);
    cover_pack_close(&pack);

    TEST_CHECK(cover_pack_open(&pack, path, 141, 100, COVER_SIZE, 150));
    check_covers(&pack, 70);
    add_covers(&pack, 70, 150);
    TEST_CHECK(!cover_pack_has_room(&pack));
    TEST_CHECK(!cover_pack_add(&pack, 5, cover));
    check_covers(&pack, 150);
    cover_pack_close(&pack);

    TEST_CHECK(cover_pack_open(&pack, path, 141, 100, COVER_SIZE, 150));
    check_covers(&pack, 150);
    cover_pack_close(&pack);

    // Covers of another size are not mixed up with these
    TEST_CHECK(cover_pack_open(&pack, path, 136, 96, COVER_SIZE, 150));
    check_covers(&pack, 0);
    cover_pack_close(&pack);

    TEST_CHECK(!cover_pack_open(&pack, "/nonexistent/covers.bin", 141, 100, COVER_SIZE, 150));
    TEST_CHECK(!cover_pack_has_room(&pack));
    TEST_CHECK(!cover_pack_add(&pack, 5, cover));
    TEST_CHECK(!cover_pack_read(&pack, 0, cover));
    TEST_CHECK(cover_pack_find(&pack, 5) == -1);
    TEST_CHECK(!cover_pack_sync(&pack));
    cover_pack_close(&pack);
    card_remove();
}

static void test_cover_file_cut_off (void) {
    // Switching off at any moment leaves a file that ends anywhere
    card_create();
    const char *path = on_card("covers.bin");
    cover_pack_t pack;
    TEST_CHECK(cover_pack_open(&pack, path, 141, 100, COVER_SIZE, 100));
    add_covers(&pack, 0, 10);
    cover_pack_close(&pack);

    off_t covers = 512 + 1024;
    off_t lengths[] = { 0, 1, 511, 512, 600, covers, covers + 1, covers + COVER_SIZE - 1, covers + COVER_SIZE,
                        covers + 3 * COVER_SIZE + 100 };
    for (int i = sizeof(lengths) / sizeof(lengths[0]) - 1; i >= 0; i--) {
        TEST_CHECK(truncate(path, lengths[i]) == 0);
        TEST_CHECK(cover_pack_open(&pack, path, 141, 100, COVER_SIZE, 100));
        off_t whole = (lengths[i] - covers) / COVER_SIZE;
        check_covers(&pack, (lengths[i] > covers) ? (int)(whole) : 0);
        cover_pack_close(&pack);
    }

    TEST_CHECK(cover_pack_open(&pack, path, 141, 100, COVER_SIZE, 100));
    add_covers(&pack, 0, 5);
    check_covers(&pack, 5);
    cover_pack_close(&pack);
    card_remove();
}

static void test_cover_file_after_cut (void) {
    // Keys of covers that were lost must not come back with the wrong picture
    card_create();
    const char *path = on_card("covers.bin");
    cover_pack_t pack;
    TEST_CHECK(cover_pack_open(&pack, path, 141, 100, COVER_SIZE, 100));
    add_covers(&pack, 0, 10);
    cover_pack_close(&pack);
    TEST_CHECK(truncate(path, 512 + 1024 + 4 * COVER_SIZE) == 0);

    TEST_CHECK(cover_pack_open(&pack, path, 141, 100, COVER_SIZE, 100));
    check_covers(&pack, 4);
    make_cover(77);
    TEST_CHECK(cover_pack_add(&pack, 77, cover));
    cover_pack_close(&pack);

    TEST_CHECK(cover_pack_open(&pack, path, 141, 100, COVER_SIZE, 100));
    for (int i = 0; i < pack.count; i++) {
        TEST_CHECK(cover_pack_read(&pack, i, cover));
        TEST_CHECK_(is_cover(pack.keys[i]), "cover %d has the wrong picture", i);
    }
    cover_pack_close(&pack);
    card_remove();
}

TEST_LIST = {
    { "titles", test_titles },
    { "long titles", test_long_titles },
    { "order", test_order },
    { "search", test_search },
    { "information files", test_info_files },
    { "limits", test_limits },
    { "card in memory", test_sd_cache },
    { "low memory", test_low_memory },
    { "damaged list", test_damaged_list },
    { "scaler sizes", test_scaler_sizes },
    { "scaler result", test_scaler_result },
    { "scaler parts", test_scaler_parts },
    { "wall layout", test_flow },
    { "cover shapes", test_shapes },
    { "regions", test_regions },
    { "versions", test_versions },
    { "random versions", test_random_versions },
    { "filters file", test_filters_file },
    { "cover file", test_cover_file },
    { "cover file cut off", test_cover_file_cut_off },
    { "cover file after cut", test_cover_file_after_cut },
    { NULL, NULL }
};
