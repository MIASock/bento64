/**
 * @file home.c
 * @brief The home screen: a wall of box covers with a tab bar next to it.
 * @ingroup view
 *
 * Unlike the other views this one runs at the full frame rate, moves by time instead of by frame,
 * and reads the controller itself. The tab bar has room for more systems.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../bookkeeping.h"
#include "../cover_cache.h"
#include "../cover_flow.h"
#include "../fonts.h"
#include "../game_filter.h"
#include "../game_library.h"
#include "../sound.h"
#include "../ui_components/constants.h"
#include "utils/fs.h"
#include "views.h"

#define CACHE_DIRECTORY         "menu/cache"
#define LIBRARY_FILE            "games.bin"
#define FILTERS_FILE            "menu/filters.ini"

#define MAX_GAMES               (6000)
#define MAX_GAMES_JUMPER_PAK    (2000)

// Two rows above and below the screen are loaded ahead if there is enough memory
#define COVER_SLOTS             (44)
#define MEMORY_RESERVE          (768 * 1024)
#define MEMORY_RESERVE_JUMPER   (224 * 1024)

#define COLUMNS                 COVER_FLOW_COLUMNS
#define MAX_SHOWN               ((DISPLAY_HEIGHT / 90 + 3) * COLUMNS)
#define BAR_WIDTH               (76)
#define TAB_Y                   (76)
#define TAB_STEP                (37)
#define TAB_ROWS                (10)

#define ZOOM                    (0.13f)
#define ZOOM_BORDER             (4)
#define MAX_ZOOMS               (6)

#define REPEAT_DELAY            (0.28f)
#define REPEAT_SLOW             (0.090f)
#define REPEAT_FAST             (0.045f)
#define REPEAT_FAST_AFTER       (1.2f)
#define IDLE_AFTER              (0.4f)

#define TITLE_CACHE_SIZE        (40)
#define WIDTH_CACHE_SIZE        (32)
#define LABEL_CACHE_SIZE        (16)
#define LABEL_LENGTH            (16)

// Reading the headers of all games takes a while, and changes what is known about their versions
#define VERSIONS_INTERVAL       (0.7f)
#define VERSIONS_INTERVAL_BUSY  (3.0f)

#define COLOR_BACKGROUND        RGBA32(0x2B, 0x2B, 0x2D, 0xFF)
#define COLOR_BRAND             RGBA32(0xD4, 0x0F, 0x18, 0xFF)
#define COLOR_PANEL             RGBA32(0x3A, 0x3A, 0x3D, 0xFF)
#define COLOR_BUTTON            RGBA32(0x4B, 0x4B, 0x4F, 0xFF)
#define COLOR_DARK              RGBA32(0x14, 0x14, 0x16, 0xFF)
#define COLOR_TILE              RGBA32(0x55, 0x55, 0x5B, 0xFF)
#define COLOR_TILE_LOADING      RGBA32(0x38, 0x38, 0x3B, 0xFF)
#define COLOR_STAR              RGBA32(0xFF, 0xD2, 0x3C, 0xFF)
#define COLOR_WHITE             RGBA32(0xFF, 0xFF, 0xFF, 0xFF)
#define COLOR_DIM_TEXT          RGBA32(0xBD, 0xBD, 0xC2, 0xFF)

typedef enum {
    TAB_RECENT,
    TAB_FAVORITES,
    TAB_N64, // The tabs of the systems are in the order of game_system_t
    TAB_SNES,
    TAB_NES,
    TAB_GB,
    TAB_SEGA,
    TAB_FILES,
    TAB_SETTINGS,
    TAB_FILTERS, // One for each filter that can be saved in the sidebar
    TAB_COUNT = TAB_FILTERS + SAVED_FILTERS,
} tab_t;

typedef struct {
    const char *name;
    const char *label;          // Text on the tab, or
    const char *icon;           // picture on the tab
    game_system_t system;
    const char *files;          // ROMs of the system, NULL on the other tabs
} tab_info_t;

static const tab_info_t tabs[TAB_FILTERS] = {
    [TAB_RECENT] = { .name = "Recent", .icon = "icon_recent" },
    [TAB_FAVORITES] = { .name = "Favorites", .icon = "icon_favorites" },
    [TAB_N64] = { .name = "Nintendo 64", .label = "N64", .system = SYSTEM_N64, .files = ".z64, .n64 or .v64" },
    [TAB_SNES] = { .name = "Super Nintendo", .label = "SNES", .system = SYSTEM_SNES, .files = ".sfc or .smc" },
    [TAB_NES] = { .name = "Nintendo (NES)", .label = "NES", .system = SYSTEM_NES, .files = ".nes" },
    [TAB_GB] = { .name = "Game Boy", .label = "GB", .system = SYSTEM_GB, .files = ".gb or .gbc" },
    [TAB_SEGA] = { .name = "Sega", .label = "SEGA", .system = SYSTEM_SEGA, .files = ".sms, .gg or .sg" },
    [TAB_FILES] = { .name = "Files", .icon = "icon_files" },
    [TAB_SETTINGS] = { .name = "Settings", .icon = "icon_settings" },
};

typedef enum {
    SETTING_MENU,
    SETTING_PAKS,
    SETTING_CLOCK,
    SETTING_INFO,
    SETTING_EDGES,
    SETTING_RESCAN,
    SETTING_SYSTEMS, // One for each system except the N64
    SETTING_COUNT = SETTING_SYSTEMS + SYSTEM_COUNT - 1,
} setting_t;

typedef enum {
    ACTION_START,
    ACTION_FAVORITE,
    ACTION_OPTIONS,
    ACTION_COUNT,
} action_t;

/** @brief What is still missing on the details screen. */
typedef enum {
    DETAILS_DONE,
    DETAILS_LOAD_INFO,
    DETAILS_LOAD_ART,
} details_step_t;

typedef enum {
    FILTER_ROW_REGION,
    FILTER_ROW_VERSIONS,
    FILTER_ROW_FAVORITES,
    FILTER_ROW_SIDEBAR,
    FILTER_ROW_RESET,
    FILTER_ROW_COUNT,
} filter_row_t;

/** @brief Places on the screen, they depend on the picture edges setting. */
typedef struct {
    int right;                  // End of the wall
    int top;                    // Start of the first row when it is scrolled to the top
    int foot;                   // Height of the button bar
    int bar_x;                  // Middle of the tab bar
    int cell_w;
    int cell_h;
} layout_t;

/** @brief Buttons that went down in this frame, on any controller. */
typedef struct {
    bool a, b, start, l, r, z_held, c_up, c_down;
    bool up, down, left, right;
} input_t;

typedef struct {
    int item;                   // -1 if unused
    float amount;
} zoom_t;

static struct {
    sprite_t *disc44, *disc22, *pill, *tab, *ring, *corner, *up, *star, *shadow, *filter;
    sprite_t *icons[TAB_FILTERS];
} sprites;

static bool started;            // The library and the sprites are only loaded once
static bool covers_open;
static uint32_t seen_generation;

static layout_t layout;
static tab_t tab = TAB_N64;
static tab_t sidebar[TAB_COUNT]; // The tabs that are shown, from top to bottom
static int sidebar_count;
static bool bar_focused;
static int selected[TAB_COUNT];
static char selected_path[GAME_PATH_LENGTH]; // Finds the selected game again in a new list
static int *items;              // Games on the current tab as library indexes, or -1 - n for saved filter n
static int item_count;
static cover_flow_t flow;       // Places of the games on the wall
static int cursor_row;          // Which half of a tall cover to continue from
static uint32_t seen_shapes;

static game_filters_t filters;
static bool filters_changed;    // They still have to be saved
static int filter_counts[SAVED_FILTERS];
static int game_count;          // All games of the system that can be shown, without a filter
static int open_filter = -1;    // Saved filter that is open on the favorites tab
static uint32_t seen_headers;
static float versions_time;

static struct {
    bool open;
    float shown;                // 0 to 1
    int row;
} panel;

static uint32_t last_ticks;
static float seconds;           // Time since the view was entered
static float idle_time;
static float scroll;
static float tab_label_time;
static zoom_t zooms[MAX_ZOOMS];

static joypad_8way_t held_direction;
static float held_time;
static float repeat_time;

static char toast[96];
static float toast_time;

static struct {
    bool open;
    float shown;                // 0 to 1
    int action;
    game_t *game;
    details_step_t next_step;
    bool drawn;                 // Since the last step
    rom_info_t info;
    component_boxart_t *art;
    char title[GAME_TITLE_LENGTH];
    char released[16];
    char players[16];
    char supports[96];
    char version[8];
    rdpq_paragraph_t *description;
    rdpq_paragraph_t *file;
} details;

static struct {
    const char *title;
    rdpq_paragraph_t *text;
    uint32_t last_used;
} title_cache[TITLE_CACHE_SIZE];
static uint32_t title_cache_clock;

static struct {
    char label[LABEL_LENGTH];
    rdpq_paragraph_t *text;
    uint32_t last_used;
} label_cache[LABEL_CACHE_SIZE];

static struct {
    const char *text;
    int font;
    float width;
} width_cache[WIDTH_CACHE_SIZE];


/* ---- drawing helpers ---- */

static void fill (int x0, int y0, int x1, int y1, color_t color) {
    x0 = (x0 > 0) ? x0 : 0;
    y0 = (y0 > 0) ? y0 : 0;
    if (x1 > x0 && y1 > y0) {
        rdpq_set_mode_fill(color);
        rdpq_fill_rectangle(x0, y0, x1, y1);
    }
}

static void shade (int x0, int y0, int x1, int y1, float amount) {
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
    rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
    rdpq_set_prim_color(RGBA32(0, 0, 0, (int)(255 * amount)));
    rdpq_fill_rectangle(x0, y0, x1, y1);
}

/** @brief Draw a mask in some color. Sizes of 0 mean the size of the picture. */
static void tint (sprite_t *sprite, float x, float y, float w, float h, color_t color, bool flip_x, bool flip_y) {
    bool scaled = w > 0 && h > 0;
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER1((0, 0, 0, PRIM), (TEX0, 0, PRIM, 0)));
    rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
    if (scaled) {
        rdpq_mode_filter(FILTER_BILINEAR);
    }
    rdpq_set_prim_color(color);
    rdpq_sprite_blit(sprite, x, y, &(rdpq_blitparms_t) {
        .scale_x = scaled ? w / sprite->width : 1.0f,
        .scale_y = scaled ? h / sprite->height : 1.0f,
        .flip_x = flip_x,
        .flip_y = flip_y,
        .filtering = scaled,
    });
}

static void round_box (int x, int y, int w, int h, int r, color_t color) {
    fill(x + r, y, x + w - r, y + h, color);
    fill(x, y + r, x + r, y + h - r, color);
    fill(x + w - r, y + r, x + w, y + h - r, color);
    tint(sprites.corner, x, y, r, r, color, false, false);
    tint(sprites.corner, x + w - r, y, r, r, color, true, false);
    tint(sprites.corner, x, y + h - r, r, r, color, false, true);
    tint(sprites.corner, x + w - r, y + h - r, r, r, color, true, true);
}

/** @brief Copy a text, so that characters with a special meaning for the text engine are shown. */
static void escape (char *out, size_t size, const char *text) {
    size_t length = 0;
    for (; *text && length + 3 < size; text++) {
        if (*text == '^' || *text == '$') {
            out[length++] = *text;
        }
        out[length++] = *text;
    }
    out[length] = '\0';
}

/** @brief The fonts of this view only have western letters, the default font has more. */
static int font_for (const char *text, int font) {
    for (const uint8_t *c = (const uint8_t *)(text); *c; c++) {
        if (*c >= 0xC4) {
            return FNT_DEFAULT;
        }
    }
    return font;
}

static void write_text (int font, int style, rdpq_align_t align, float x, float y, int width, const char *text) {
    float left = (align == ALIGN_CENTER) ? x - (width / 2) : (align == ALIGN_RIGHT) ? x - width : x;
    rdpq_text_print(&(rdpq_textparms_t) {
        .style_id = style,
        .width = width,
        .align = align,
        .wrap = WRAP_ELLIPSES,
        .disable_aa_fix = true,
    }, font, left, y, text);
}

/** @brief Width of a text that never changes. */
static float text_width (int font, const char *text) {
    for (int i = 0; i < WIDTH_CACHE_SIZE; i++) {
        if (width_cache[i].text == text && width_cache[i].font == font) {
            return width_cache[i].width;
        }
    }

    int length = strlen(text);
    rdpq_paragraph_t *paragraph = rdpq_paragraph_build(NULL, font, text, &length);
    float width = paragraph->advance_x;
    rdpq_paragraph_free(paragraph);

    for (int i = 0; i < WIDTH_CACHE_SIZE; i++) {
        if (width_cache[i].text == NULL) {
            width_cache[i].text = text;
            width_cache[i].font = font;
            width_cache[i].width = width;
            break;
        }
    }
    return width;
}

static float pulse (void) {
    return 0.5f + (0.5f * sinf(seconds * 3.85f));
}

static void show_toast (const char *text, float duration) {
    snprintf(toast, sizeof(toast), "%s", text);
    toast_time = duration;
}


/* ---- titles for games without art ---- */

static void title_cache_clear (void) {
    for (int i = 0; i < TITLE_CACHE_SIZE; i++) {
        if (title_cache[i].text) {
            rdpq_paragraph_free(title_cache[i].text);
        }
    }
    memset(title_cache, 0, sizeof(title_cache));

    for (int i = 0; i < LABEL_CACHE_SIZE; i++) {
        if (label_cache[i].text) {
            rdpq_paragraph_free(label_cache[i].text);
        }
    }
    memset(label_cache, 0, sizeof(label_cache));
}

static rdpq_paragraph_t *title_cache_get (const char *title) {
    int oldest = 0;

    title_cache_clock++;
    for (int i = 0; i < TITLE_CACHE_SIZE; i++) {
        if (title_cache[i].title == title) {
            title_cache[i].last_used = title_cache_clock;
            return title_cache[i].text;
        }
        if (title_cache[i].last_used < title_cache[oldest].last_used) {
            oldest = i;
        }
    }

    if (title_cache[oldest].text) {
        rdpq_paragraph_free(title_cache[oldest].text);
    }

    char text[GAME_TITLE_LENGTH + 32];
    escape(text, sizeof(text), title);
    int length = strlen(text);
    title_cache[oldest].text = rdpq_paragraph_build(&(rdpq_textparms_t) {
        .width = layout.cell_w - 14,
        .height = layout.cell_h - 10,
        .align = ALIGN_CENTER,
        .valign = VALIGN_CENTER,
        .wrap = WRAP_WORD,
        .disable_aa_fix = true, // The menu doesn't use the filter that this is for, and it takes time
    }, FNT_DEFAULT, text, &length);
    title_cache[oldest].title = title;
    title_cache[oldest].last_used = title_cache_clock;
    return title_cache[oldest].text;
}


static rdpq_paragraph_t *label_cache_get (const char *label) {
    int oldest = 0;

    title_cache_clock++;
    for (int i = 0; i < LABEL_CACHE_SIZE; i++) {
        if (label_cache[i].text && strcmp(label_cache[i].label, label) == 0) {
            label_cache[i].last_used = title_cache_clock;
            return label_cache[i].text;
        }
        if (label_cache[i].last_used < label_cache[oldest].last_used) {
            oldest = i;
        }
    }

    if (label_cache[oldest].text) {
        rdpq_paragraph_free(label_cache[oldest].text);
    }
    int length = strlen(label);
    snprintf(label_cache[oldest].label, LABEL_LENGTH, "%s", label);
    label_cache[oldest].text = rdpq_paragraph_build(&(rdpq_textparms_t) { .disable_aa_fix = true },
                                                    FNT_UI_SMALL, label, &length);
    label_cache[oldest].last_used = title_cache_clock;
    return label_cache[oldest].text;
}


/* ---- list of games ---- */

/** @brief Whether the tab has all games of one system. */
static bool is_system_tab (tab_t which) {
    return which < TAB_FILTERS && tabs[which].files != NULL;
}

static bool is_filter_tab (tab_t which) {
    return which >= TAB_FILTERS;
}

static bool tab_has_games (void) {
    return tab == TAB_RECENT || tab == TAB_FAVORITES || is_system_tab(tab) || is_filter_tab(tab);
}

static game_filter_t *system_filter (void) {
    return &filters.current[tabs[tab].system];
}

/** @brief Get the game on a tile. NULL if it is a saved filter. */
static game_t *item_game (int item) {
    return game_library_get(items[item]);
}

/** @brief Get the saved filter on a tile. -1 if it is a game. */
static int item_filter (int item) {
    return (item >= 0 && item < item_count && items[item] < 0) ? -1 - items[item] : -1;
}

static bool item_is_tall (int item) {
    game_t *game = item_game(item);
    return game && game_is_tall(game);
}

/** @brief The list has the favorites themselves, and not the games of a filter. */
static bool in_favorites (void) {
    return tab == TAB_FAVORITES && open_filter < 0;
}

/** @brief Get the filter that is used for the current list, NULL if there is none. */
static const game_filter_t *active_filter (void) {
    if (is_system_tab(tab) && !game_filter_is_empty(system_filter())) {
        return system_filter();
    }
    if (is_filter_tab(tab)) {
        return &filters.sidebar.saved[tab - TAB_FILTERS];
    }
    return (tab == TAB_FAVORITES && open_filter >= 0) ? &filters.favorites.saved[open_filter] : NULL;
}

static int entry_count (void) {
    return (tab == TAB_SETTINGS) ? SETTING_COUNT : (tab == TAB_FILES) ? 1 : item_count;
}

static game_t *selected_game (void) {
    if (!tab_has_games() || selected[tab] < 0 || selected[tab] >= item_count) {
        return NULL;
    }
    return item_game(selected[tab]);
}

static float scroll_target (void) {
    if (!tab_has_games() || item_count == 0) {
        return 0.0f;
    }
    // By row and not by the middle of the cover, or moving sideways to a tall one would scroll.
    // Both halves of a tall cover are visible when one of them is in the middle of the screen.
    float row = cover_flow_cursor_row(&flow, selected[tab], cursor_row);
    // The selected cover is larger, so the last row needs some space below it
    float limit = layout.top + (flow.rows * layout.cell_h) + layout.foot + 14 - DISPLAY_HEIGHT;
    float target = layout.top + ((row + 0.5f) * layout.cell_h) - ((DISPLAY_HEIGHT - layout.foot) / 2);
    target = (target < limit) ? target : limit;
    return (target > 0.0f) ? target : 0.0f;
}

static void remember_selected (void) {
    game_t *game = (is_system_tab(tab) || is_filter_tab(tab)) ? selected_game() : NULL;
    if (game) {
        game_library_get_path(game, selected_path, sizeof(selected_path));
    }
}

static void clear_zooms (void) {
    for (int i = 0; i < MAX_ZOOMS; i++) {
        zooms[i].item = -1;
    }
}

static void add_bookkeeping_items (const bookkeeping_item_t *list, int count) {
    for (int i = 0; i < count; i++) {
        if (!path_has_value(list[i].primary_path)) {
            continue;
        }
        int index = game_library_find(path_get(list[i].primary_path));
        if (index >= 0) {
            items[item_count++] = index;
        }
    }
}

/** @brief List the tabs. The filters of a system are below it, even if its own tab is hidden. */
static void build_sidebar (menu_t *menu) {
    sidebar_count = 0;
    sidebar[sidebar_count++] = TAB_RECENT;
    sidebar[sidebar_count++] = TAB_FAVORITES;
    for (int system = 0; system < SYSTEM_COUNT; system++) {
        if (!(menu->settings.home_hidden_systems & (1 << system))) {
            sidebar[sidebar_count++] = TAB_N64 + system;
        }
        for (int i = 0; i < filters.sidebar.count; i++) {
            if (filters.sidebar.saved[i].system == system) {
                sidebar[sidebar_count++] = TAB_FILTERS + i;
            }
        }
    }
    sidebar[sidebar_count++] = TAB_FILES;
    sidebar[sidebar_count++] = TAB_SETTINGS;
}

static int sidebar_position (void) {
    int position = 0;
    while (position < sidebar_count - 1 && sidebar[position] != tab) {
        position++;
    }
    return position;
}

/** @brief Fill the current tab. */
static void build_items (menu_t *menu) {
    int count = game_library_count();
    int capacity = count + HISTORY_COUNT + FAVORITES_COUNT + SAVED_FILTERS;

    free(items);
    cover_flow_end(&flow);
    item_count = 0;
    items = malloc(capacity * sizeof(*items));
    if (!items) {
        return;
    }

    if (tab == TAB_RECENT) {
        add_bookkeeping_items(menu->bookkeeping.history_items, HISTORY_COUNT);
    } else if (is_filter_tab(tab) || (tab == TAB_FAVORITES && open_filter >= 0)) {
        item_count = game_filter_apply(active_filter(), items);
    } else if (tab == TAB_FAVORITES) {
        for (int i = 0; i < filters.favorites.count; i++) {
            filter_counts[i] = game_filter_apply(&filters.favorites.saved[i], NULL);
            items[item_count++] = -1 - i;
        }
        add_bookkeeping_items(menu->bookkeeping.favorite_items, FAVORITES_COUNT);
    } else if (is_system_tab(tab)) {
        item_count = game_filter_apply(system_filter(), items);
        game_count = game_filter_apply(&(game_filter_t) { .region = REGION_ALL, .system = tabs[tab].system }, NULL);
    }

    if (!cover_flow_begin(&flow, item_count)) {
        item_count = 0;
    }
    cover_flow_arrange(&flow, item_is_tall);

    int last = entry_count() - 1;
    if (selected[tab] > last) {
        selected[tab] = last;
    }
    if (selected[tab] < 0) {
        selected[tab] = 0;
    }
}

/** @brief Place the covers again after the shape of one changed. */
static void rearrange (void) {
    seen_shapes = cover_cache_shape_changes();
    if (!tab_has_games() || item_count == 0) {
        return;
    }

    // The selected cover stays where it is on the screen
    int before = flow.places[selected[tab]].row;
    cover_flow_arrange(&flow, item_is_tall);
    int moved = flow.places[selected[tab]].row - before;
    cursor_row += moved;
    scroll += moved * layout.cell_h;
    scroll = (scroll > 0.0f) ? scroll : 0.0f;
}

/** @brief Fill the current tab again, and stay on the same game if it is still there. */
static void refresh_items (menu_t *menu) {
    if (!tab_has_games()) {
        return;
    }
    int before = selected[tab];
    int count = item_count;
    int game = (item_count > 0) ? items[before] : 0;
    int row = (item_count > 0) ? flow.places[before].row : 0;

    build_items(menu);
    if (item_count > 0) {
        // Otherwise go to the next one that is still there
        int item = 0;
        while (item < item_count - 1 && items[item] != game && (in_favorites() || items[item] < game)) {
            item++;
        }
        selected[tab] = item;
        int moved = flow.places[item].row - row;
        cursor_row += moved;
        scroll += moved * layout.cell_h;
        scroll = (scroll > 0.0f) ? scroll : 0.0f;
    }
    if (selected[tab] != before || item_count != count) {
        clear_zooms();
    }
}

/** @brief Find out what belongs together, after more ROM headers were read. */
static void update_versions (void) {
    seen_headers = game_library_headers_read();
    versions_time = seconds;
    game_versions_update();
}

static void save_filters (menu_t *menu) {
    if (filters_changed) {
        path_t *path = path_init(menu->storage_prefix, FILTERS_FILE);
        game_filters_store(&filters, path_get(path));
        path_free(path);
        filters_changed = false;
    }
}

static void mark_favorites (menu_t *menu) {
    for (int i = 0; i < game_library_count(); i++) {
        game_library_get(i)->flags &= ~GAME_FLAG_FAVORITE;
    }
    for (int i = 0; i < FAVORITES_COUNT; i++) {
        bookkeeping_item_t *item = &menu->bookkeeping.favorite_items[i];
        if (path_has_value(item->primary_path)) {
            game_t *game = game_library_get(game_library_find(path_get(item->primary_path)));
            if (game) {
                game->flags |= GAME_FLAG_FAVORITE;
            }
        }
    }
}

static void details_close (void) {
    if (!details.open && !details.game) {
        return;
    }
    if (details.art) {
        ui_components_boxart_free(details.art);
    }
    if (details.description) {
        rdpq_paragraph_free(details.description);
    }
    if (details.file) {
        rdpq_paragraph_free(details.file);
    }
    rom_info_free_meta(&details.info);
    memset(&details, 0, sizeof(details));
}

/** @brief Drop everything that points into the old list, and find the selected game in the new one. */
static void library_changed (menu_t *menu) {
    seen_generation = game_library_generation();
    seen_shapes = cover_cache_shape_changes();
    cover_cache_library_changed();
    title_cache_clear();
    details_close();
    clear_zooms();
    mark_favorites(menu);
    update_versions();

    build_items(menu);
    if ((is_system_tab(tab) || is_filter_tab(tab)) && selected_path[0] != '\0') {
        int index = game_library_find(selected_path);
        for (int i = 0; i < item_count; i++) {
            if (items[i] == index) {
                selected[tab] = i;
                break;
            }
        }
    }
    scroll = scroll_target();
}

static void toggle_favorite (menu_t *menu, game_t *game) {
    char path[GAME_PATH_LENGTH];
    if (!game || !game_library_get_path(game, path, sizeof(path))) {
        return;
    }

    if (game->flags & GAME_FLAG_FAVORITE) {
        for (int i = FAVORITES_COUNT - 1; i >= 0; i--) {
            bookkeeping_item_t *item = &menu->bookkeeping.favorite_items[i];
            if (path_has_value(item->primary_path)
                    && game_library_get(game_library_find(path_get(item->primary_path))) == game) {
                bookkeeping_favorite_remove(&menu->bookkeeping, i);
            }
        }
        show_toast("Removed from Favorites", 1.4f);
    } else {
        if (menu->bookkeeping.favorite_items[FAVORITES_COUNT - 1].bookkeeping_type != BOOKKEEPING_TYPE_EMPTY) {
            sound_play_effect(SFX_ERROR);
            show_toast("Favorites is full, remove one first", 2.4f);
            return;
        }
        path_t *favorite = path_create(path);
        bookkeeping_favorite_add(&menu->bookkeeping, favorite, NULL,
            (game->system == SYSTEM_N64) ? BOOKKEEPING_TYPE_ROM : BOOKKEEPING_TYPE_EMULATOR);
        path_free(favorite);
        show_toast("Added to Favorites", 1.4f);
    }

    sound_play_effect(SFX_SETTING);
    mark_favorites(menu);
    if (in_favorites()) {
        clear_zooms();
        build_items(menu);
    }
}

/** @brief Save a filter on the favorites tab or in the sidebar, or remove it from there. */
static void toggle_filter (menu_t *menu, game_filter_list_t *list, const game_filter_t *filter) {
    bool in_sidebar = list == &filters.sidebar;
    int index = game_filters_find(list, filter);
    if (index >= 0) {
        game_filters_remove(list, index);
        show_toast(in_sidebar ? "Filter removed from the sidebar" : "Filter removed from Favorites", 1.4f);
    } else if (game_filters_add(list, filter)) {
        show_toast(in_sidebar ? "Filter added to the sidebar" : "Filter added to Favorites", 1.4f);
    } else {
        sound_play_effect(SFX_ERROR);
        show_toast("There are too many filters, remove one first", 2.4f);
        return;
    }
    filters_changed = true;
    save_filters(menu);
    build_sidebar(menu);
    sound_play_effect(SFX_SETTING);
    if (in_favorites()) {
        clear_zooms();
        build_items(menu);
    }
}


/* ---- details ---- */

static void add_support (const char *name, bool supported) {
    if (supported) {
        size_t length = strlen(details.supports);
        snprintf(details.supports + length, sizeof(details.supports) - length, "%s%s", length ? ", " : "", name);
    }
}

/** @brief Whether a text needs no more than a number of lines when it only breaks between words. */
static bool fits_in_words (const char *text, int columns, int lines) {
    int column = 0;
    while (*text) {
        int length = strcspn(text, " ");
        if (length > columns) {
            return false;
        }
        if (column > 0 && column + 1 + length > columns) {
            lines--;
            column = 0;
        }
        column += length + (column > 0 ? 1 : 0);
        text += length;
        text += strspn(text, " ");
    }
    return lines > 0;
}

/** @brief Make the text with the name of the file. The tags at its end tell versions apart, so they stay. */
static rdpq_paragraph_t *build_file_text (const game_t *game, const char *path) {
    char name[80];
    const char *text = strstr(path, ":/") ? strstr(path, ":/") + 2 : path;
    if (strlen(text) > 72) {
        text = game->name;
    }
    size_t length = strlen(text);
    if (length > 72) {
        // Don't start or stop in the middle of a letter with more than one byte
        size_t start = 28, end = length - 40;
        while (start > 0 && (text[start] & 0xC0) == 0x80) {
            start--;
        }
        while (end < length && (text[end] & 0xC0) == 0x80) {
            end++;
        }
        snprintf(name, sizeof(name), "%.*s...%s", (int)(start), text, &text[end]);
        text = name;
    }

    const int width = 204;
    int columns = width / (text_width(FNT_UI_SMALL, "games") / 5);
    char escaped[160];
    escape(escaped, sizeof(escaped), text);
    int bytes = strlen(escaped);
    return rdpq_paragraph_build(&(rdpq_textparms_t) {
        .style_id = STL_GRAY,
        .width = width,
        .height = 58,
        .wrap = fits_in_words(text, columns, 3) ? WRAP_WORD : WRAP_CHAR,
        .disable_aa_fix = true,
    }, font_for(escaped, FNT_UI_SMALL), escaped, &bytes);
}

static void details_open (game_t *game) {
    char path[GAME_PATH_LENGTH];
    if (!game || !game_library_get_path(game, path, sizeof(path))) {
        return;
    }

    details_close();
    toast_time = 0.0f;
    details.open = true;
    details.game = game;
    details.file = build_file_text(game, path);
    if ((game->code[0] != '\0' && !game_is_homebrew(game)) || game->system != SYSTEM_N64) {
        snprintf(details.version, sizeof(details.version), "1.%d", game->version);
    }

    escape(details.title, sizeof(details.title), game->title);
    details.next_step = (game->system == SYSTEM_N64) ? DETAILS_LOAD_INFO : DETAILS_DONE;
    sound_play_effect(SFX_SETTING);
}

static bool details_are_loading (void) {
    return details.open && (details.next_step != DETAILS_DONE || (details.art && details.art->loading));
}

/** @brief Load the rest of the details. The screen is there already, so do one part after each frame. */
static void details_load (menu_t *menu) {
    if (!details.open || !details.drawn || details.next_step == DETAILS_DONE) {
        return;
    }
    details.drawn = false;

    if (details.next_step == DETAILS_LOAD_ART) {
        details.next_step = DETAILS_DONE;
        details.art = ui_components_boxart_init(
            menu->storage_prefix, details.info.game_code, details.info.title, IMAGE_BOXART_FRONT);
        return;
    }

    char path[GAME_PATH_LENGTH];
    bool known = false;
    if (game_library_get_path(details.game, path, sizeof(path))) {
        path_t *rom_path = path_create(path);
        known = rom_info_load(rom_path, &details.info, game_library_has_info_files()) == ROM_OK;
        path_free(rom_path);
    }
    details.next_step = known ? DETAILS_LOAD_ART : DETAILS_DONE;

    if (known) {
        if (details.info.meta.name && details.info.meta.name[0] != '\0') {
            escape(details.title, sizeof(details.title), details.info.meta.name);
        }

        const char *date = details.info.meta.release_date;
        if (date && date[0] >= '0' && date[0] <= '9') {
            escape(details.released, sizeof(details.released), date);
        }
        // Homebrew and games without information count as single player, so that says nothing
        if (details.info.meta.num_players > 1) {
            snprintf(details.players, sizeof(details.players), "1-%lu", (unsigned long)(details.info.meta.num_players));
        } else if (details.released[0] != '\0') {
            strcpy(details.players, "1");
        }
        add_support("Rumble Pak", details.info.features.rumble_pak);
        add_support("Controller Pak", details.info.features.controller_pak);
        add_support("Transfer Pak", details.info.features.transfer_pak);
        if (details.info.features.expansion_pak == EXPANSION_PAK_REQUIRED) {
            add_support("Expansion Pak (needed)", true);
        } else {
            add_support("Expansion Pak", details.info.features.expansion_pak == EXPANSION_PAK_RECOMMENDED);
        }

        const char *text = details.info.meta.short_description;
        if (text && text[0] != '\0') {
            char escaped[600];
            escape(escaped, sizeof(escaped), text);
            int length = strlen(escaped);
            details.description = rdpq_paragraph_build(&(rdpq_textparms_t) {
                .width = 284,
                .height = 134,
                .wrap = WRAP_WORD,
                .line_spacing = 3,
                .disable_aa_fix = true,
            }, font_for(escaped, FNT_UI_SMALL), escaped, &length);
        }
    }
}

static void open_game (menu_t *menu, game_t *game, bool start) {
    char path[GAME_PATH_LENGTH];
    if (!game || !game_library_get_path(game, path, sizeof(path))) {
        return;
    }
    path_free(menu->load.direct_path);
    menu->load.direct_path = path_create(path);
    menu->load.direct_start = start;
    menu->next_mode = (game->system == SYSTEM_N64) ? MENU_MODE_LOAD_ROM : MENU_MODE_LOAD_EMULATOR;
    sound_play_effect(SFX_ENTER);
}


/* ---- controls ---- */

/** @brief Only up, down, left and right. Diagonals count as up and down. */
static joypad_8way_t simple_direction (joypad_8way_t direction) {
    switch (direction) {
        case JOYPAD_8WAY_UP_LEFT:
        case JOYPAD_8WAY_UP_RIGHT:
            return JOYPAD_8WAY_UP;
        case JOYPAD_8WAY_DOWN_LEFT:
        case JOYPAD_8WAY_DOWN_RIGHT:
            return JOYPAD_8WAY_DOWN;
        default:
            return direction;
    }
}

static input_t read_input (float dt) {
    input_t input = { 0 };
    joypad_8way_t direction = JOYPAD_8WAY_NONE;

    JOYPAD_PORT_FOREACH (port) {
        joypad_buttons_t pressed = joypad_get_buttons_pressed(port);
        input.a |= pressed.a;
        input.b |= pressed.b;
        input.start |= pressed.start;
        input.l |= pressed.l;
        input.r |= pressed.r;
        input.c_up |= pressed.c_up;
        input.c_down |= pressed.c_down;
        input.z_held |= joypad_get_buttons_held(port).z;
        if (direction == JOYPAD_8WAY_NONE) {
            direction = simple_direction(joypad_get_direction(port, JOYPAD_2D_DPAD | JOYPAD_2D_STICK));
        }
    }

    bool move = false;
    if (direction != held_direction) {
        held_direction = direction;
        held_time = 0.0f;
        repeat_time = REPEAT_DELAY;
        move = true;
    } else if (direction != JOYPAD_8WAY_NONE) {
        held_time += dt;
        repeat_time -= dt;
        if (repeat_time <= 0.0f) {
            repeat_time += (held_time > REPEAT_FAST_AFTER) ? REPEAT_FAST : REPEAT_SLOW;
            repeat_time = (repeat_time > 0.0f) ? repeat_time : 0.0f;
            move = true;
        }
    }
    if (move) {
        input.up = direction == JOYPAD_8WAY_UP;
        input.down = direction == JOYPAD_8WAY_DOWN;
        input.left = direction == JOYPAD_8WAY_LEFT;
        input.right = direction == JOYPAD_8WAY_RIGHT;
    }

    if (direction != JOYPAD_8WAY_NONE || input.a || input.b || input.start || input.l || input.r || input.c_up
            || input.c_down) {
        idle_time = 0.0f;
    } else {
        idle_time += dt;
    }
    return input;
}

static void open_tab (menu_t *menu, int position) {
    if (open_filter >= 0) {
        selected[TAB_FAVORITES] = open_filter;
        open_filter = -1;
    }
    tab = sidebar[(position + sidebar_count) % sidebar_count];
    tab_label_time = 1.6f;
    clear_zooms();
    build_items(menu);
    scroll = scroll_target();
    sound_play_effect(SFX_CURSOR);
}

static void select_item (int item) {
    if (item != selected[tab]) {
        selected[tab] = item;
        remember_selected();
        sound_play_effect(SFX_CURSOR);
    }
}

static void choose_setting (menu_t *menu) {
    sound_play_effect(SFX_ENTER);
    switch ((setting_t)(selected[TAB_SETTINGS])) {
        case SETTING_MENU: menu->next_mode = MENU_MODE_SETTINGS_EDITOR; break;
        case SETTING_PAKS: menu->next_mode = MENU_MODE_CONTROLLER_PAKFS; break;
        case SETTING_CLOCK: menu->next_mode = MENU_MODE_RTC; break;
        case SETTING_INFO: menu->next_mode = MENU_MODE_CREDITS; break;
        case SETTING_EDGES:
            menu->settings.home_old_tv = !menu->settings.home_old_tv;
            settings_save(&menu->settings);
            menu->home.reload = true;
            break;
        case SETTING_RESCAN:
            menu->home.reload = true;
            menu->home.rescan = true;
            menu->home.forget_covers = true;
            show_toast("Looking for new games and covers", 2.4f);
            break;
        default:
            menu->settings.home_hidden_systems ^= 1 << (SYSTEM_SNES + selected[TAB_SETTINGS] - SETTING_SYSTEMS);
            settings_save(&menu->settings);
            build_sidebar(menu);
            break;
    }
}

/** @brief Open a saved filter on the favorites tab, or go back to the favorites with -1. */
static void show_filter (menu_t *menu, int index) {
    int back = open_filter;
    open_filter = index;
    selected[TAB_FAVORITES] = (index >= 0) ? 0 : back;
    tab_label_time = 1.6f;
    clear_zooms();
    build_items(menu);
    scroll = scroll_target();
    sound_play_effect(index >= 0 ? SFX_ENTER : SFX_EXIT);
}

static void change_filter (menu_t *menu, int step) {
    game_filter_t *filter = system_filter();
    if (panel.row == FILTER_ROW_REGION) {
        filter->region = (filter->region + step + REGION_COUNT) % REGION_COUNT;
    } else if (panel.row == FILTER_ROW_VERSIONS && filter->region != REGION_ALL) {
        filter->one_each = !filter->one_each;
    } else if (panel.row == FILTER_ROW_VERSIONS) {
        // All versions, or one of each with one of three regions first
        int value = filter->one_each ? (int)(filter->first) - REGION_US + 1 : 0;
        value = (value + step + 4) % 4;
        filter->one_each = value > 0;
        filter->first = (value > 0) ? (game_region_t)(REGION_US + value - 1) : REGION_US;
    }
    filters_changed = true;
    sound_play_effect(SFX_CURSOR);
    refresh_items(menu);
}

static void process_panel (menu_t *menu, const input_t *input) {
    int last = game_filter_is_empty(system_filter()) ? FILTER_ROW_VERSIONS : FILTER_ROW_COUNT - 1;

    if (input->b || input->start || input->c_down) {
        panel.open = false;
        panel.shown = 0.0f;
        tab_label_time = 1.6f;
        save_filters(menu);
        sound_play_effect(SFX_EXIT);
    } else if (input->up && panel.row > 0) {
        panel.row--;
        sound_play_effect(SFX_CURSOR);
    } else if (input->down && panel.row < last) {
        panel.row++;
        sound_play_effect(SFX_CURSOR);
    } else if (panel.row <= FILTER_ROW_VERSIONS && (input->left || input->right || input->a)) {
        change_filter(menu, input->left ? -1 : 1);
    } else if (panel.row == FILTER_ROW_FAVORITES && input->a) {
        toggle_filter(menu, &filters.favorites, system_filter());
    } else if (panel.row == FILTER_ROW_SIDEBAR && input->a) {
        toggle_filter(menu, &filters.sidebar, system_filter());
    } else if (panel.row == FILTER_ROW_RESET && input->a) {
        *system_filter() = (game_filter_t) { .region = REGION_ALL, .first = REGION_US, .system = tabs[tab].system };
        filters_changed = true;
        panel.row = FILTER_ROW_REGION;
        sound_play_effect(SFX_SETTING);
        refresh_items(menu);
    }
}

/** @brief Emulated games have no options, which are the last action. */
static int details_action_count (void) {
    return (details.game->system == SYSTEM_N64) ? ACTION_COUNT : ACTION_OPTIONS;
}

static void process_details (menu_t *menu, const input_t *input) {
    if (input->b || input->start) {
        details_close();
        sound_play_effect(SFX_EXIT);
    } else if (input->c_up) {
        toggle_favorite(menu, details.game);
    } else if (input->up && details.action > 0) {
        details.action--;
        sound_play_effect(SFX_CURSOR);
    } else if (input->down && details.action < details_action_count() - 1) {
        details.action++;
        sound_play_effect(SFX_CURSOR);
    } else if (input->a) {
        switch ((action_t)(details.action)) {
            case ACTION_START: open_game(menu, details.game, true); break;
            case ACTION_FAVORITE: toggle_favorite(menu, details.game); break;
            case ACTION_OPTIONS: open_game(menu, details.game, false); break;
            default: break;
        }
    }
}

static void move_cursor (cover_flow_direction_t direction) {
    int item = cover_flow_move(&flow, selected[tab], &cursor_row, direction);
    if (item >= 0) {
        select_item(item);
    }
}

static void process_games (menu_t *menu, const input_t *input) {
    int filter = item_filter(selected[tab]);

    if (input->c_down && is_system_tab(tab)) {
        panel.open = true;
        panel.shown = 0.0f;
        panel.row = FILTER_ROW_REGION;
        toast_time = 0.0f;
        sound_play_effect(SFX_SETTING);
    } else if (input->b && tab == TAB_FAVORITES && open_filter >= 0) {
        show_filter(menu, -1);
    } else if (input->left && (item_count == 0 || flow.places[selected[tab]].column == 0)) {
        bar_focused = true;
        sound_play_effect(SFX_CURSOR);
    } else if (item_count == 0) {
        return;
    } else if (input->left) {
        move_cursor(COVER_FLOW_LEFT);
    } else if (input->right) {
        move_cursor(COVER_FLOW_RIGHT);
    } else if (input->up) {
        move_cursor(COVER_FLOW_UP);
    } else if (input->down) {
        move_cursor(COVER_FLOW_DOWN);
    } else if (filter >= 0 && input->a) {
        show_filter(menu, filter);
    } else if (filter >= 0 && input->c_up) {
        toggle_filter(menu, &filters.favorites, &filters.favorites.saved[filter]);
    } else if (input->a) {
        open_game(menu, selected_game(), true);
    } else if (input->start) {
        details_open(selected_game());
    } else if (input->c_up) {
        toggle_favorite(menu, selected_game());
    } else if (input->b) {
        select_item(0);
    }
}

static void process_page (menu_t *menu, const input_t *input) {
    if (input->left) {
        bar_focused = true;
        sound_play_effect(SFX_CURSOR);
    } else if (input->up && selected[tab] > 0) {
        select_item(selected[tab] - 1);
    } else if (input->down && selected[tab] < entry_count() - 1) {
        select_item(selected[tab] + 1);
    } else if (input->a && tab == TAB_SETTINGS) {
        choose_setting(menu);
    } else if (input->a && tab == TAB_FILES) {
        menu->home.in_files = true;
        menu->next_mode = MENU_MODE_BROWSER;
        sound_play_effect(SFX_ENTER);
    }
}

static void process (menu_t *menu, const input_t *input) {
    if (panel.open) {
        process_panel(menu, input);
    } else if (details.open) {
        process_details(menu, input);
    } else if (input->l) {
        open_tab(menu, sidebar_position() - 1);
    } else if (input->r) {
        open_tab(menu, sidebar_position() + 1);
    } else if (bar_focused) {
        if (input->up) {
            open_tab(menu, sidebar_position() - 1);
        } else if (input->down) {
            open_tab(menu, sidebar_position() + 1);
        } else if (input->c_up && is_filter_tab(tab)) {
            // The filters behind it move up in the list, so find the next tab by its place
            int position = sidebar_position();
            toggle_filter(menu, &filters.sidebar, active_filter());
            open_tab(menu, position - 1);
        } else if (input->right || input->a || input->b) {
            bar_focused = false;
            sound_play_effect(SFX_CURSOR);
        }
    } else if (tab_has_games()) {
        process_games(menu, input);
    } else {
        process_page(menu, input);
    }
}

static void animate (float dt) {
    scroll += (scroll_target() - scroll) * (1.0f - expf(-dt * 16.0f));

    int target = (bar_focused || !tab_has_games() || item_count == 0) ? -1 : selected[tab];
    float speed = 1.0f - expf(-dt * 20.0f);
    int weakest = 0;
    bool found = false;

    for (int i = 0; i < MAX_ZOOMS; i++) {
        zoom_t *zoom = &zooms[i];
        if (zoom->item < 0) {
            zoom->amount = 0.0f;
        } else {
            bool is_target = zoom->item == target;
            found |= is_target;
            zoom->amount += ((is_target ? 1.0f : 0.0f) - zoom->amount) * speed;
            if (!is_target && zoom->amount < 0.03f) {
                zoom->item = -1;
                zoom->amount = 0.0f;
            }
        }
        if (zoom->amount < zooms[weakest].amount) {
            weakest = i;
        }
    }
    if (target >= 0 && !found) {
        zooms[weakest] = (zoom_t) { .item = target, .amount = speed };
    }

    if (details.open) {
        details.shown += (1.0f - details.shown) * speed;
        details.shown = (details.shown > 0.97f) ? 1.0f : details.shown;
    }
    if (panel.open) {
        panel.shown += (1.0f - panel.shown) * speed;
        panel.shown = (panel.shown > 0.97f) ? 1.0f : panel.shown;
    }
    tab_label_time -= dt;
    toast_time -= dt;
    seconds += dt;
}


/* ---- drawing ---- */

static int row_y (int row) {
    return layout.top + (row * layout.cell_h) - (int)(scroll + 0.5f);
}

static int item_y (int item) {
    return row_y(flow.places[item].row);
}

static int item_x (int item) {
    return BAR_WIDTH + (flow.places[item].column * layout.cell_w);
}

static int item_height (int item) {
    return flow.places[item].tall ? 2 * layout.cell_h : layout.cell_h;
}

/** @brief Draw a cover in any size. */
static void draw_scaled (const cover_t *cover, int x0, int y0, int x1, int y1) {
    rdpq_set_mode_standard();
    rdpq_mode_filter(FILTER_BILINEAR);
    for (int part = 0; part < cover->part_count; part++) {
        const surface_t *image = cover->parts[part];
        int top = y0 + (((y1 - y0) * part) / cover->part_count);
        int bottom = y0 + (((y1 - y0) * (part + 1)) / cover->part_count);
        rdpq_tex_blit(image, x0, top, &(rdpq_blitparms_t) {
            .scale_x = (float)(x1 - x0) / image->width,
            .scale_y = (float)(bottom - top) / image->height,
            .filtering = true,
        });
    }
}

static void draw_star_badge (int right, int bottom) {
    fill(right - 20, bottom - 20, right, bottom, COLOR_DARK);
    tint(sprites.star, right - 17, bottom - 17, 0, 0, COLOR_STAR, false, false);
}

/** @brief Tell apart the versions of a game, in the lower left corner of its cover. */
static void draw_version_badge (const game_t *game, int left, int bottom) {
    char label[LABEL_LENGTH];
    game_version_label(game, label, sizeof(label));
    if (label[0] != '\0') {
        rdpq_paragraph_t *text = label_cache_get(label);
        fill(left, bottom - 18, left + (int)(text->advance_x) + 10, bottom, COLOR_DARK);
        rdpq_paragraph_render(text, left + 5, bottom - 5);
    }
}

/** @brief Draw the tile of a saved filter. */
static void draw_filter_tile (int index, int x0, int y0, int x1, int y1) {
    const char *line1, *line2;
    const game_filter_t *filter = &filters.favorites.saved[index];
    game_filter_name(filter, &line1, &line2);
    char count[24];
    snprintf(count, sizeof(count), "%d %s %s", filter_counts[index],
        tabs[TAB_N64 + filter->system].label, filter_counts[index] == 1 ? "game" : "games");

    int middle = (x0 + x1) / 2;
    int y = ((y0 + y1) / 2) - 50;
    fill(x0, y0, x1, y1, COLOR_BACKGROUND);
    fill(x0 + 1, y0 + 1, x1 - 1, y1 - 1, COLOR_BRAND);
    tint(sprites.filter, middle - 12, y + 10, 0, 0, COLOR_WHITE, false, false);
    write_text(FNT_UI, STL_DEFAULT, ALIGN_CENTER, middle, y + 54, layout.cell_w - 4, line1);
    write_text(FNT_UI_SMALL, STL_DEFAULT, ALIGN_CENTER, middle, y + 70, layout.cell_w - 4, line2);
    write_text(FNT_UI_SMALL, STL_DEFAULT, ALIGN_CENTER, middle, y + 88, layout.cell_w - 4, count);
}

static void draw_wall (void) {
    int first_row = (int)(scroll - layout.top) / layout.cell_h;
    first_row = (first_row > 0) ? first_row : 0;
    int last_row = (int)(scroll + DISPLAY_HEIGHT - layout.top) / layout.cell_h;
    last_row = (last_row < flow.rows) ? last_row : flow.rows - 1;

    // Tall covers that start one row above the screen are still visible, wide ones are not
    int first = cover_flow_find_row(&flow, first_row - 1);
    int end = cover_flow_find_row(&flow, last_row + 1);
    end = (end - first > MAX_SHOWN) ? first + MAX_SHOWN : end;
    int shown[MAX_SHOWN];
    int count = 0;
    for (int i = first; i < end; i++) {
        if (item_y(i) + item_height(i) > 0) {
            shown[count++] = i;
        }
    }

    // Ask for the covers in the order in which they should appear
    game_t *current = selected_game();
    if (current) {
        cover_cache_get(current, NULL);
    }

    cover_t covers[MAX_SHOWN];
    cover_state_t states[MAX_SHOWN];
    int spare = cover_cache_get_stats().slots - COLUMNS;
    for (int i = 0; i < count; i++) {
        game_t *game = item_game(shown[i]);
        if (!game) {
            covers[i].part_count = 0;
            continue;
        }
        states[i] = cover_cache_get(game, &covers[i]);
        spare -= flow.places[shown[i]].tall ? 2 : 1;
    }

    // Then the rows that come next, as far as there is memory for them
    for (int distance = 0; distance < 2 * COLUMNS && spare >= 2 * COVER_PARTS; distance++) {
        int next[2] = { end + distance, first - 1 - distance };
        for (int i = 0; i < 2; i++) {
            if (next[i] >= 0 && next[i] < item_count && item_game(next[i])) {
                cover_cache_get(item_game(next[i]), NULL);
                spare -= flow.places[next[i]].tall ? 2 : 1;
            }
        }
    }

    // The fast copy mode can't clip, so rows at the edge are cut here
    rdpq_set_mode_copy(false);
    for (int i = 0; i < count; i++) {
        for (int part = 0; part < covers[i].part_count; part++) {
            int y = item_y(shown[i]) + (part * layout.cell_h);
            int cut = (y < 0) ? -y : 0;
            int height = layout.cell_h - cut;
            height = (y + cut + height > DISPLAY_HEIGHT) ? DISPLAY_HEIGHT - y - cut : height;
            if (height > 0) {
                rdpq_tex_blit(covers[i].parts[part], item_x(shown[i]), y + cut, &(rdpq_blitparms_t) {
                    .t0 = cut,
                    .width = layout.cell_w,
                    .height = height,
                });
            }
        }
    }

    for (int i = 0; i < count; i++) {
        if (covers[i].part_count > 0) {
            continue;
        }
        int x = item_x(shown[i]);
        int y = item_y(shown[i]);
        int height = item_height(shown[i]);
        if (!item_game(shown[i])) {
            draw_filter_tile(item_filter(shown[i]), x, y, x + layout.cell_w, y + height);
            continue;
        }
        fill(x, y, x + layout.cell_w, y + height, COLOR_BACKGROUND);
        fill(x + 1, y + 1, x + layout.cell_w - 1, y + height - 1,
             (states[i] == COVER_NONE) ? COLOR_TILE : COLOR_TILE_LOADING);
    }
    for (int i = 0; i < count; i++) {
        if (item_game(shown[i]) && states[i] == COVER_NONE) {
            rdpq_paragraph_render(title_cache_get(item_game(shown[i])->title), item_x(shown[i]) + 7,
                item_y(shown[i]) + ((item_height(shown[i]) - layout.cell_h) / 2) + 5);
        }
    }
    for (int i = 0; i < count; i++) {
        const game_t *game = item_game(shown[i]);
        if (game && (game->flags & GAME_FLAG_FAVORITE) && !in_favorites()) {
            draw_star_badge(item_x(shown[i]) + layout.cell_w, item_y(shown[i]) + item_height(shown[i]));
        }
        if (game && (game->flags & GAME_FLAG_VERSIONS)) {
            draw_version_badge(game, item_x(shown[i]), item_y(shown[i]) + item_height(shown[i]));
        }
    }

    // Whatever the covers leave open
    fill(BAR_WIDTH, 0, layout.right, row_y(first_row), COLOR_BACKGROUND);
    for (int row = first_row; row <= last_row; row++) {
        for (int column = 0; column < COLUMNS; column++) {
            int start = column;
            while (column < COLUMNS && cover_flow_at(&flow, row, column) < 0) {
                column++;
            }
            if (column > start) {
                fill(BAR_WIDTH + (start * layout.cell_w), row_y(row), BAR_WIDTH + (column * layout.cell_w),
                     row_y(row + 1), COLOR_BACKGROUND);
            }
        }
    }
    fill(BAR_WIDTH, row_y(last_row + 1), layout.right, DISPLAY_HEIGHT, COLOR_BACKGROUND);
}

static void draw_zoomed (const zoom_t *zoom) {
    if (zoom->item < 0 || zoom->item >= item_count) {
        return;
    }

    float scale = 1.0f + (zoom->amount * ZOOM);
    int border = (int)(ZOOM_BORDER * zoom->amount + 0.5f);
    float w = layout.cell_w * scale;
    float h = item_height(zoom->item) * scale;
    float x = item_x(zoom->item) - ((w - layout.cell_w) / 2);
    float y = item_y(zoom->item) - ((h - item_height(zoom->item)) / 2);
    x = fminf(x, layout.right - w - border);
    x = fmaxf(x, BAR_WIDTH + border);

    // Stay on the screen, except for a cover that is being left behind
    if (zoom->item == selected[tab]) {
        y = fminf(y, DISPLAY_HEIGHT - layout.foot - h - border);
        y = fmaxf(y, layout.top + border);
    } else if (y + h < 0 || y > DISPLAY_HEIGHT) {
        return;
    }

    tint(sprites.shadow, x - (w * 0.2f), y - (h * 0.17f), w * 1.4f, h * 1.46f,
         RGBA32(0, 0, 0, (int)(230 * zoom->amount)), false, false);

    int x0 = (int)(x);
    int y0 = (int)(y);
    int x1 = (int)(x + w + 0.5f);
    int y1 = (int)(y + h + 0.5f);
    if (border > 0) {
        int red = 185 + (int)(70 * pulse());
        fill(x0 - border, y0 - border, x1 + border, y1 + border, RGBA32(red, 0xFF, 0xFF, 0xFF));
    }

    game_t *game = item_game(zoom->item);
    if (!game) {
        draw_filter_tile(item_filter(zoom->item), x0, y0, x1, y1);
        return;
    }
    cover_t cover;
    cover_state_t state = cover_cache_get(game, &cover);
    if (cover.part_count > 0) {
        draw_scaled(&cover, x0, y0, x1, y1);
    } else {
        fill(x0, y0, x1, y1, (state == COVER_NONE) ? COLOR_TILE : COLOR_TILE_LOADING);
        if (state == COVER_NONE) {
            rdpq_paragraph_render(title_cache_get(game->title),
                x0 + ((x1 - x0 - layout.cell_w) / 2) + 7, y0 + ((y1 - y0 - layout.cell_h) / 2) + 5);
        }
    }
    if ((game->flags & GAME_FLAG_FAVORITE) && !in_favorites()) {
        draw_star_badge(x1, y1);
    }
    if (game->flags & GAME_FLAG_VERSIONS) {
        draw_version_badge(game, x0, y1);
    }
}

static void draw_message (const char *title, const char *line1, const char *line2) {
    int middle = (BAR_WIDTH + layout.right) / 2;
    int width = layout.right - BAR_WIDTH - 40;
    write_text(FNT_UI_BIG, STL_DEFAULT, ALIGN_CENTER, middle, 206, width, title);
    write_text(FNT_UI, STL_GRAY, ALIGN_CENTER, middle, 238, width, line1);
    write_text(FNT_UI, STL_GRAY, ALIGN_CENTER, middle, 260, width, line2);
}

static void draw_games (void) {
    if (item_count > 0) {
        draw_wall();
        for (int i = 0; i < MAX_ZOOMS; i++) {
            if (zooms[i].item != selected[tab]) {
                draw_zoomed(&zooms[i]);
            }
        }
        for (int i = 0; i < MAX_ZOOMS; i++) {
            if (zooms[i].item == selected[tab]) {
                draw_zoomed(&zooms[i]);
            }
        }
        return;
    }

    fill(BAR_WIDTH, 0, layout.right, DISPLAY_HEIGHT, COLOR_BACKGROUND);
    if (tab == TAB_RECENT) {
        draw_message("Nothing here yet", "Games you start show up here.", "");
    } else if (tab == TAB_FAVORITES && open_filter >= 0) {
        draw_message("No games", "Nothing on this card fits this filter.", "Press B to go back.");
    } else if (tab == TAB_FAVORITES) {
        draw_message("No favorites yet", "Press C-Up on a game to add it.", "Filters can be added from the tab of a system.");
    } else if (game_library_is_scanning()) {
        char found[32];
        snprintf(found, sizeof(found), "%d found so far", game_library_scan_found());
        draw_message("Looking for games", found, "");
    } else if (is_filter_tab(tab)) {
        draw_message("No games", "Nothing on this card fits this filter.", "");
    } else if (active_filter() && game_count > 0) {
        draw_message("No games", "Nothing on this card fits this filter.", "Press C-Down to change it.");
    } else {
        char title[40], line[56];
        snprintf(title, sizeof(title), "No %s games on this card", tabs[tab].label);
        snprintf(line, sizeof(line), "Copy %s files to any folder", tabs[tab].files);
        draw_message(title, line, "on the SD card.");
    }
}

static void draw_settings (menu_t *menu) {
    static const char *names[SETTING_SYSTEMS] = {
        [SETTING_MENU] = "Menu settings",
        [SETTING_PAKS] = "Controller Paks",
        [SETTING_CLOCK] = "Clock",
        [SETTING_INFO] = "About this menu, cartridge and console",
        [SETTING_EDGES] = "Picture edges",
        [SETTING_RESCAN] = "Look for new games and covers",
    };

    fill(BAR_WIDTH, 0, layout.right, DISPLAY_HEIGHT, COLOR_BACKGROUND);
    for (int i = 0; i < SETTING_COUNT; i++) {
        int y = layout.top + 14 + (i * 36);
        bool active = i == selected[TAB_SETTINGS] && !bar_focused;
        if (active) {
            round_box(BAR_WIDTH + 12, y, layout.right - BAR_WIDTH - 24, 34, 6, COLOR_WHITE);
        }
        int system = (i >= SETTING_SYSTEMS) ? SYSTEM_SNES + i - SETTING_SYSTEMS : SYSTEM_N64;
        const char *name = (i >= SETTING_SYSTEMS) ? tabs[TAB_N64 + system].name : names[i];
        const char *value = "";
        if (i == SETTING_EDGES) {
            value = menu->settings.home_old_tv ? "Old TV" : "Flat screen";
        } else if (i >= SETTING_SYSTEMS) {
            value = (menu->settings.home_hidden_systems & (1 << system)) ? "Hidden" : "In the sidebar";
        }
        write_text(FNT_UI, active ? STL_BLACK : STL_DEFAULT, ALIGN_LEFT, BAR_WIDTH + 28, y + 23, 400, name);
        write_text(FNT_UI, active ? STL_BRAND : STL_GRAY, ALIGN_RIGHT, layout.right - 28, y + 23, 200, value);
    }
}

static void draw_hint (float *x, int y, const char *button, const char *label) {
    int middle = y - 5;
    if (strcmp(button, "START") == 0) {
        tint(sprites.pill, *x, middle - 10, 0, 0, COLOR_WHITE, false, false);
        write_text(FNT_UI_SMALL, STL_BLACK, ALIGN_CENTER, *x + 28, middle + 5, 56, button);
        *x += 56 + 6;
    } else {
        tint(sprites.disc22, *x, middle - 11, 0, 0, COLOR_WHITE, false, false);
        if (strcmp(button, "C-Up") == 0 || strcmp(button, "C-Down") == 0) {
            bool down = strcmp(button, "C-Down") == 0;
            tint(sprites.up, *x + 5, middle - (down ? 4 : 6), 0, 0, COLOR_DARK, false, down);
        } else {
            write_text(FNT_UI, STL_BLACK, ALIGN_CENTER, *x + 11, middle + 6, 22, button);
        }
        *x += 22 + 6;
    }
    write_text(FNT_UI, STL_DEFAULT, ALIGN_LEFT, *x, y + 1, 200, label);
    *x += text_width(FNT_UI, label) + 16;
}

typedef struct {
    const char *button;
    const char *label;
} hint_t;

/** @brief Draw button hints that end at the given position. Returns where they start. */
static float hints_start (const hint_t *hints, int count, float right) {
    float width = -16;
    for (int i = 0; i < count; i++) {
        width += (strcmp(hints[i].button, "START") == 0 ? 62 : 28) + text_width(FNT_UI, hints[i].label) + 16;
    }
    return right - width;
}

static void draw_hints (const hint_t *hints, int count, float right, int y) {
    float x = hints_start(hints, count, right);
    for (int i = 0; i < count; i++) {
        draw_hint(&x, y, hints[i].button, hints[i].label);
    }
}

static void draw_button_bar (void) {
    hint_t hints[4];
    int count = 0;
    game_t *game = selected_game();

    if (bar_focused && is_filter_tab(tab)) {
        hints[count++] = (hint_t) { "C-Up", "Remove" };
    }
    if (bar_focused || tab == TAB_FILES || tab == TAB_SETTINGS) {
        hints[count++] = (hint_t) { "A", "Open" };
    } else if (item_filter(selected[tab]) >= 0) {
        hints[count++] = (hint_t) { "C-Up", "Remove" };
        hints[count++] = (hint_t) { "A", "Open" };
    } else if (is_system_tab(tab) && game_count > 0) {
        hints[count++] = (hint_t) { "C-Down", active_filter() ? "Filtered" : "Filter" };
    } else if (tab == TAB_FAVORITES && open_filter >= 0) {
        hints[count++] = (hint_t) { "B", "Back" };
    }
    if (game && !bar_focused) {
        hints[count++] = (hint_t) { "C-Up", (game->flags & GAME_FLAG_FAVORITE) ? "Unfavorite" : "Favorite" };
        hints[count++] = (hint_t) { "START", "Details" };
        hints[count++] = (hint_t) { "A", "Start" };
    }
    if (count == 0) {
        return;
    }

    float right = layout.right - 16;
    int x = (int)(hints_start(hints, count, right)) - 18;
    int y = DISPLAY_HEIGHT - layout.foot;
    fill(x + 12, y, DISPLAY_WIDTH, DISPLAY_HEIGHT, COLOR_DARK);
    fill(x, y + 12, x + 12, DISPLAY_HEIGHT, COLOR_DARK);
    tint(sprites.corner, x, y, 0, 0, COLOR_DARK, false, false);
    draw_hints(hints, count, right, y + 25);
}

static void draw_tab_bar (menu_t *menu) {
    int x = layout.bar_x;
    fill(0, 0, BAR_WIDTH, DISPLAY_HEIGHT, COLOR_BRAND);

    tint(sprites.disc44, x - 22, 20, 0, 0, COLOR_WHITE, false, false);
    struct tm *now = (menu->current_time >= 0) ? localtime(&menu->current_time) : NULL;
    char clock[8] = "--:--";
    if (now) {
        strftime(clock, sizeof(clock), "%H:%M", now);
    }
    write_text(FNT_UI_SMALL, STL_BLACK, ALIGN_CENTER, x, 47, 48, clock);

    int position = sidebar_position();
    int first = (position < TAB_ROWS) ? 0 : position - TAB_ROWS + 1;
    if (first > 0) {
        tint(sprites.up, x - 6, TAB_Y - 10, 0, 0, COLOR_WHITE, false, false);
    }
    if (first + TAB_ROWS < sidebar_count) {
        tint(sprites.up, x - 6, TAB_Y + (TAB_ROWS * TAB_STEP) + 2, 0, 0, COLOR_WHITE, false, true);
    }
    for (int row = 0; row < TAB_ROWS && first + row < sidebar_count; row++) {
        tab_t which = sidebar[first + row];
        int y = TAB_Y + (row * TAB_STEP);
        bool active = which == tab;
        if (active) {
            if (bar_focused) {
                tint(sprites.ring, x - 28, y - 5, 0, 0, RGBA32(0xFF, 0xFF, 0xFF, (int)(140 + 115 * pulse())), false, false);
            }
            tint(sprites.tab, x - 24, y, 0, 0, COLOR_WHITE, false, false);
        }
        if (is_filter_tab(which)) {
            static const char *regions[REGION_COUNT] = { "", "US", "EU", "JP", "Etc" };
            const game_filter_t *filter = &filters.sidebar.saved[which - TAB_FILTERS];
            bool any_region = filter->region == REGION_ALL;
            char label[12]; // Only 5 letters fit on the tab
            snprintf(label, sizeof(label), "%s%s%s", filter->one_each ? "1x" : "",
                     regions[any_region ? filter->first : filter->region], any_region ? "+" : "");
            write_text(FNT_UI_SMALL, active ? STL_BRAND : STL_DEFAULT, ALIGN_CENTER, x, y + 15, 60,
                       tabs[TAB_N64 + filter->system].label);
            write_text(FNT_UI_SMALL, active ? STL_BRAND : STL_DEFAULT, ALIGN_CENTER, x, y + 28, 60, label);
        } else if (tabs[which].label) {
            write_text(FNT_UI, active ? STL_BRAND : STL_DEFAULT, ALIGN_CENTER, x, y + 23, 60, tabs[which].label);
        } else {
            tint(sprites.icons[which], x - 12, y + 5, 0, 0, active ? COLOR_BRAND : COLOR_WHITE, false, false);
        }
        if (is_system_tab(which) && !game_filter_is_empty(&filters.current[tabs[which].system])) {
            // Not all games are shown
            tint(sprites.disc22, x + 14, y + 3, 7, 7, active ? COLOR_BRAND : COLOR_WHITE, false, false);
        }
    }

    if (bar_focused || tab_label_time > 0.0f) {
        int y = TAB_Y + ((position - first) * TAB_STEP) - 1;
        const char *name = tabs[is_filter_tab(tab) ? TAB_N64 + active_filter()->system : tab].name;
        float width = text_width(FNT_UI, name);
        char count[80] = "";
        float count_width = 0.0f;
        if (tab_has_games()) {
            const game_filter_t *filter = active_filter();
            const char *line1 = "", *line2 = "";
            if (filter) {
                game_filter_name(filter, &line1, &line2);
            }
            // Saved filters are on the favorites tab too, but are no games
            int games = item_count - (in_favorites() ? filters.favorites.count : 0);
            if (games == 0 && item_count > 0) {
                snprintf(count, sizeof(count), "%d %s", item_count, item_count == 1 ? "filter" : "filters");
            } else {
                snprintf(count, sizeof(count), "%d %s%s%s%s%s", games, games == 1 ? "game" : "games",
                         filter ? ", " : "", line1, line2[0] ? ", " : "", line2);
            }
            // The digits are as wide as the letters
            count_width = strlen(count) * (text_width(FNT_UI_SMALL, "games") / 5) + 12;
        }
        round_box(BAR_WIDTH + 8, y, width + count_width + 28, 36, 6, COLOR_DARK);
        write_text(FNT_UI, STL_DEFAULT, ALIGN_LEFT, BAR_WIDTH + 22, y + 24, 300, name);
        write_text(FNT_UI_SMALL, STL_GRAY, ALIGN_LEFT, BAR_WIDTH + 22 + width + 12, y + 23, 440, count);
    }
}

static void draw_filter_panel (void) {
    const game_filter_t *filter = system_filter();
    float shown = panel.shown;
    int offset = (int)((1.0f - shown) * 30);
    int top = 76 + offset;
    bool empty = game_filter_is_empty(filter);

    shade(0, 0, DISPLAY_WIDTH, top + 8, 0.7f * shown);
    shade(0, top + 8, 108, top + 314, 0.7f * shown);
    shade(532, top + 8, DISPLAY_WIDTH, top + 314, 0.7f * shown);
    shade(0, top + 314, DISPLAY_WIDTH, DISPLAY_HEIGHT, 0.7f * shown);
    round_box(100, top, 440, 322, 8, COLOR_PANEL);

    char count[40];
    snprintf(count, sizeof(count), "%d of %d games", item_count, game_count);
    write_text(FNT_UI_BIG, STL_DEFAULT, ALIGN_LEFT, 124, top + 38, 200, "Filter");
    write_text(FNT_UI_SMALL, STL_GRAY, ALIGN_RIGHT, 516, top + 36, 220, count);

    static const char *region_names[REGION_COUNT] = {
        [REGION_ALL] = "All",
        [REGION_US] = "North America",
        [REGION_EUROPE] = "Europe",
        [REGION_JAPAN] = "Japan",
        [REGION_OTHER] = "Other",
    };
    const char *versions = "All";
    if (filter->one_each && filter->region != REGION_ALL) {
        versions = "One of each game";
    } else if (filter->one_each) {
        versions = (filter->first == REGION_JAPAN) ? "One each, Japan first"
            : (filter->first == REGION_EUROPE) ? "One each, Europe first" : "One each, US first";
    }
    const struct { const char *name; const char *value; } rows[FILTER_ROW_COUNT] = {
        [FILTER_ROW_REGION] = { "Region", region_names[filter->region] },
        [FILTER_ROW_VERSIONS] = { "Versions", versions },
        [FILTER_ROW_FAVORITES] = { game_filters_find(&filters.favorites, filter) >= 0 ? "Remove from Favorites" : "Add to Favorites", NULL },
        [FILTER_ROW_SIDEBAR] = { game_filters_find(&filters.sidebar, filter) >= 0 ? "Remove from sidebar" : "Add to sidebar", NULL },
        [FILTER_ROW_RESET] = { "Show all games", NULL },
    };
    for (int i = 0; i < FILTER_ROW_COUNT; i++) {
        int y = top + 58 + (i * 42);
        bool active = i == panel.row;
        bool enabled = !empty || i <= FILTER_ROW_VERSIONS;
        if (enabled) {
            round_box(116, y, 408, 36, 5, active ? COLOR_WHITE : COLOR_BUTTON);
        }
        write_text(FNT_UI, !enabled ? STL_GRAY : active ? STL_BRAND : STL_DEFAULT, ALIGN_LEFT, 130, y + 24, 300, rows[i].name);
        if (rows[i].value) {
            char value[40];
            snprintf(value, sizeof(value), active ? "< %s >" : "%s", rows[i].value);
            write_text(FNT_UI, active ? STL_BLACK : STL_DEFAULT, ALIGN_RIGHT, 510, y + 24, 290, value);
        }
    }

    const hint_t hints[] = { { "B", "Done" }, { "A", (panel.row <= FILTER_ROW_VERSIONS) ? "Change" : "Choose" } };
    draw_hints(hints, 2, 516, top + 302);
}

static void draw_details (void) {
    float shown = details.shown;
    int offset = (int)((1.0f - shown) * 30);
    game_t *game = details.game;

    // Only what the panel leaves visible, darkening the whole screen takes too long
    int panel_y0 = 40 + offset + 8;
    int panel_y1 = 440 + offset - 8;
    shade(0, 0, DISPLAY_WIDTH, panel_y0, 0.7f * shown);
    shade(0, panel_y0, 52, panel_y1, 0.7f * shown);
    shade(588, panel_y0, DISPLAY_WIDTH, panel_y1, 0.7f * shown);
    shade(0, panel_y1, DISPLAY_WIDTH, DISPLAY_HEIGHT, 0.7f * shown);
    round_box(44, 40 + offset, 552, 400, 8, COLOR_PANEL);

    // The small picture from the wall is there right away, the better one follows
    cover_t cover;
    cover_state_t state = cover_cache_get(game, &cover);
    if (details.art && !details.art->loading && details.art->image) {
        surface_t *image = details.art->image;
        float scale = fminf(200.0f / image->width, 142.0f / image->height);
        rdpq_set_mode_standard();
        rdpq_mode_filter(FILTER_BILINEAR);
        rdpq_mode_alphacompare(128); // Many covers have see-through edges
        rdpq_tex_blit(image, 68 + ((200 - (image->width * scale)) / 2), 64 + offset + ((142 - (image->height * scale)) / 2),
            &(rdpq_blitparms_t) { .scale_x = scale, .scale_y = scale, .filtering = true });
    } else if (cover.part_count > 0) {
        int width = (cover.part_count > 1) ? (142 * layout.cell_w) / (2 * layout.cell_h) : 200;
        draw_scaled(&cover, 168 - (width / 2), 64 + offset, 168 - (width / 2) + width, 206 + offset);
    } else {
        fill(68, 64 + offset, 268, 206 + offset, (state == COVER_NONE) ? COLOR_TILE : COLOR_TILE_LOADING);
        if (state == COVER_NONE) {
            rdpq_paragraph_render(title_cache_get(game->title),
                68 + ((200 - layout.cell_w) / 2) + 7, 64 + offset + ((142 - layout.cell_h) / 2) + 5);
        }
    }

    const char *actions[ACTION_COUNT] = {
        [ACTION_START] = "Start",
        [ACTION_FAVORITE] = (game->flags & GAME_FLAG_FAVORITE) ? "Remove favorite" : "Add favorite",
        [ACTION_OPTIONS] = "Cheats and options",
    };
    for (int i = 0; i < details_action_count(); i++) {
        int y = 222 + offset + (i * 38);
        bool active = i == details.action;
        round_box(68, y, 200, 33, 4, active ? COLOR_WHITE : COLOR_BUTTON);
        write_text(FNT_UI, active ? STL_BRAND : STL_DEFAULT, ALIGN_LEFT, 78, y + 22, 188, actions[i]);
    }

    // Texts with a height start at their top edge, texts without one at the baseline
    rdpq_textmetrics_t title = rdpq_text_print(&(rdpq_textparms_t) {
        .width = 284, .height = 62, .wrap = WRAP_WORD, .line_spacing = 2, .disable_aa_fix = true,
    }, font_for(details.title, FNT_UI_BIG), 292, 60 + offset, details.title);

    int y = 60 + offset + (int)(title.advance_y) + 28;
    const char *region = game_region_name(game);
    const struct { const char *name; const char *value; } facts[] = {
        { "Region", region ? region : "" },
        { "Version", details.version },
        { "Released", details.released },
        { "Players", details.players },
        { "Supports", details.supports },
    };
    for (size_t i = 0; i < sizeof(facts) / sizeof(facts[0]); i++) {
        if (facts[i].value[0] != '\0') {
            write_text(FNT_UI_SMALL, STL_GRAY, ALIGN_LEFT, 292, y, 78, facts[i].name);
            rdpq_textmetrics_t value = rdpq_text_print(&(rdpq_textparms_t) {
                .width = 206, .wrap = WRAP_WORD, .line_spacing = 2, .disable_aa_fix = true,
            }, FNT_UI_SMALL, 372, y, facts[i].value);
            y += (int)(value.advance_y) + 21;
        }
    }
    if (details.description) {
        rdpq_paragraph_render(details.description, 292, y - 8);
    }
    if (details.file) {
        rdpq_paragraph_render(details.file, 68, 340 + offset);
    }

    const hint_t hints[] = { { "B", "Back" }, { "A", "Choose" } };
    draw_hints(hints, 2, 576, 420 + offset);
    details.drawn = true;
}

static void draw_toast (void) {
    int y = panel.open ? 404 : 352; // Below the panel, which shows what else can be done
    int length = strlen(toast);
    rdpq_paragraph_t *text = rdpq_paragraph_build(&(rdpq_textparms_t) { .style_id = STL_BLACK }, FNT_UI, toast, &length);
    int width = (int)(text->advance_x) + 36;
    int x = (DISPLAY_WIDTH - width) / 2;
    round_box(x, y, width, 36, 12, COLOR_WHITE);
    rdpq_paragraph_render(text, x + 18, y + 24);
    rdpq_paragraph_free(text);
}

/** @brief Numbers about speed and memory, shown while Z is held. */
static void draw_numbers (void) {
    cover_stats_t stats = cover_cache_get_stats();
    heap_stats_t heap;
    sys_get_heap_stats(&heap);

    char text[256];
    snprintf(text, sizeof(text),
        "%.1f frames per second\n"
        "%d games%s\n"
        "Cover tiles: %d in memory, %d on card\n"
        "Loaded %d, last in %lu.%lu ms\n"
        "Decoded %d, last in %lu.%lu ms\n"
        "Failed %d\n"
        "%d of %d KB free",
        display_get_fps(),
        game_library_count(), game_library_is_scanning() ? ", looking for more" : "",
        stats.slots, stats.stored,
        stats.loaded, (unsigned long)(stats.load_us / 1000), (unsigned long)((stats.load_us / 100) % 10),
        stats.decoded, (unsigned long)(stats.decode_us / 1000), (unsigned long)((stats.decode_us / 100) % 10),
        stats.failed,
        (heap.total - heap.used) / 1024, heap.total / 1024);

    fill(BAR_WIDTH + 16, 24, BAR_WIDTH + 336, 168, COLOR_DARK);
    rdpq_text_print(&(rdpq_textparms_t) { .width = 300, .height = 140, .line_spacing = 2 },
                    FNT_UI_SMALL, BAR_WIDTH + 28, 44, text);
}

static void draw (menu_t *menu, surface_t *display, const input_t *input) {
    rdpq_attach(display, NULL);
    cover_cache_frame();

    if (tab_has_games()) {
        draw_games();
    } else if (tab == TAB_SETTINGS) {
        draw_settings(menu);
    } else {
        fill(BAR_WIDTH, 0, layout.right, DISPLAY_HEIGHT, COLOR_BACKGROUND);
        draw_message("All files on the card", "Hacks, patches, 64DD disks, emulator games,", "music, pictures and saves");
    }
    fill(layout.right, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, COLOR_BACKGROUND);

    draw_button_bar();
    draw_tab_bar(menu);
    if (details.open) {
        draw_details();
    }
    if (panel.open) {
        draw_filter_panel();
    }
    if (toast_time > 0.0f) {
        draw_toast();
    }
    if (input->z_held) {
        draw_numbers();
    }

    rdpq_detach_show();
}


/* ---- view ---- */

static sprite_t *load_sprite (const char *name) {
    char path[64];
    snprintf(path, sizeof(path), "rom:/menu/sprites/home_%s.sprite", name);
    return sprite_load(path);
}

static void load_sprites (void) {
    sprites.disc44 = load_sprite("disc44");
    sprites.disc22 = load_sprite("disc22");
    sprites.pill = load_sprite("pill");
    sprites.tab = load_sprite("tab");
    sprites.ring = load_sprite("ring");
    sprites.corner = load_sprite("corner");
    sprites.up = load_sprite("up");
    sprites.star = load_sprite("star");
    sprites.shadow = load_sprite("shadow");
    sprites.filter = load_sprite("filter");
    for (int i = 0; i < TAB_FILTERS; i++) {
        if (tabs[i].icon) {
            sprites.icons[i] = load_sprite(tabs[i].icon);
        }
    }
}

static void set_layout (bool old_tv) {
    // Old TVs hide the edges of the picture
    layout.right = old_tv ? 620 : DISPLAY_WIDTH;
    layout.top = old_tv ? 16 : 0;
    layout.foot = old_tv ? 54 : 40;
    layout.bar_x = old_tv ? 46 : 40;
    layout.cell_w = (layout.right - BAR_WIDTH) / COLUMNS;
    layout.cell_h = ((layout.cell_w * BOXART_HEIGHT) + (BOXART_WIDTH / 2)) / BOXART_WIDTH;
}

static void close_covers (void) {
    if (covers_open) {
        rspq_wait();
        cover_cache_close();
        covers_open = false;
    }
}

static void open_covers (menu_t *menu) {
    char directory[64];
    snprintf(directory, sizeof(directory), "%s" CACHE_DIRECTORY, menu->storage_prefix);

    if (menu->home.forget_covers) {
        menu->home.forget_covers = false;
        cover_cache_delete_files(directory);
        for (int i = 0; i < game_library_count(); i++) {
            game_library_get(i)->flags &= ~GAME_FLAG_NO_ART;
        }
    }

    void *borrowed = NULL;
    size_t borrowed_size = 0;
    if (!is_memory_expanded()) {
        // The background picture is not visible here, and its memory is needed for the covers
        ui_components_background_image_free_only();
        surface_t *buffer = ui_components_background_get_decode_buffer();
        if (buffer) {
            borrowed = buffer->buffer;
            borrowed_size = buffer->stride * buffer->height;
        }
    }

    covers_open = cover_cache_open(menu->storage_prefix, directory, layout.cell_w, layout.cell_h,
        borrowed, borrowed_size, COVER_SLOTS, is_memory_expanded() ? MEMORY_RESERVE : MEMORY_RESERVE_JUMPER);
}

static void deinit (menu_t *menu) {
    details_close();
    panel.open = false;
    save_filters(menu);
    close_covers();
    title_cache_clear();
    game_library_save();
    if (!is_memory_expanded()) {
        ui_components_background_reload();
    }
    display_set_fps_limit(MENU_FPS_LIMIT);
}

void view_home_init (menu_t *menu) {
    if (!started) {
        started = true;
        load_sprites();

        path_t *cache = path_init(menu->storage_prefix, CACHE_DIRECTORY "/" LIBRARY_FILE);
        game_library_init(menu->storage_prefix, path_get(cache), is_memory_expanded() ? MAX_GAMES : MAX_GAMES_JUMPER_PAK,
            !is_memory_expanded());
        path_free(cache);
        game_library_load();

        path_t *saved = path_init(menu->storage_prefix, FILTERS_FILE);
        game_filters_load(&filters, path_get(saved));
        path_free(saved);
        menu->home.rescan = true;

        path_t *metadata = path_init(menu->storage_prefix, METADATA_BASE_DIRECTORY);
        if (!directory_exists(path_get(metadata))) {
            show_toast("No box art yet. Copy the art pack to menu/metadata", 6.0f);
        }
        path_free(metadata);
    }

    menu->home.in_files = false;
    menu->home.reload = false;
    set_layout(menu->settings.home_old_tv);
    build_sidebar(menu);
    open_covers(menu);
    if (menu->home.rescan) {
        menu->home.rescan = false;
        game_library_scan_start();
    }
    library_changed(menu);

    held_direction = JOYPAD_8WAY_NONE;
    idle_time = 0.0f;
    last_ticks = TICKS_READ();
    display_set_fps_limit(0);
}

void view_home_display (menu_t *menu, surface_t *display) {
    float dt = (float)(TICKS_SINCE(last_ticks)) / TICKS_PER_SECOND;
    last_ticks = TICKS_READ();
    dt = (dt < 0.1f) ? dt : 0.1f; // Don't jump after something slow

    input_t input = read_input(dt);
    process(menu, &input);
    animate(dt);
    draw(menu, display, &input);

    if (menu->next_mode != MENU_MODE_HOME) {
        deinit(menu);
    } else if (menu->home.reload) {
        details_close();
        close_covers();
        title_cache_clear();
        view_home_init(menu);
    }
}

void view_home_poll (menu_t *menu) {
    bool scanning = game_library_is_scanning();

    details_load(menu);
    // Someone is waiting for the picture on the details screen, the wall behind it can wait
    if (!details_are_loading()) {
        cover_cache_poll(!scanning && idle_time > IDLE_AFTER);
    }
    if (scanning && game_library_scan_step(16) && game_library_is_truncated()) {
        show_toast("Too many games, not all of them are shown", 4.0f);
    }
    if (game_library_generation() != seen_generation) {
        library_changed(menu);
    } else if (cover_cache_shape_changes() != seen_shapes) {
        rearrange();
    }
    // This can take longer than a frame with many games, so do it less often while someone moves around
    float interval = (idle_time > IDLE_AFTER) ? VERSIONS_INTERVAL : VERSIONS_INTERVAL_BUSY;
    if (game_library_headers_read() != seen_headers && seconds - versions_time > interval) {
        update_versions();
        if (active_filter() || in_favorites()) {
            refresh_items(menu);
        }
    }
}
