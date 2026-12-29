/**
 * @file cover_flow.c
 * @brief Places covers of two shapes on a wall without leaving holes.
 * @ingroup menu
 */

#include <stdlib.h>
#include <string.h>

#include "cover_flow.h"

#define COLUMNS         COVER_FLOW_COLUMNS

/** @brief Cells that are needed if all covers are tall, with the last row filled up. */
static size_t cell_count (int count) {
    return (2 * (size_t)(count)) + (3 * COLUMNS);
}

bool cover_flow_begin (cover_flow_t *flow, int count) {
    cover_flow_end(flow);
    if (count <= 0 || count >= UINT16_MAX) {
        return count == 0;
    }
    flow->places = calloc(count, sizeof(*flow->places));
    flow->cells = calloc(cell_count(count), sizeof(*flow->cells));
    if (!flow->places || !flow->cells) {
        cover_flow_end(flow);
        return false;
    }
    flow->count = count;
    return true;
}

void cover_flow_end (cover_flow_t *flow) {
    free(flow->places);
    free(flow->cells);
    memset(flow, 0, sizeof(*flow));
}

void cover_flow_arrange (cover_flow_t *flow, bool (*is_tall)(int item)) {
    if (flow->count == 0) {
        return;
    }

    memset(flow->cells, 0, cell_count(flow->count) * sizeof(*flow->cells));
    int cell = 0;
    int last = 0;

    for (int i = 0; i < flow->count; i++) {
        while (flow->cells[cell] != 0) {
            cell++;
        }
        bool tall = is_tall(i);
        flow->places[i] = (cover_place_t) { .row = cell / COLUMNS, .column = cell % COLUMNS, .tall = tall };
        flow->cells[cell] = i + 1;
        if (tall) {
            flow->cells[cell + COLUMNS] = i + 1;
        }
        int end = tall ? cell + COLUMNS : cell;
        last = (end > last) ? end : last;
    }
    flow->rows = (last / COLUMNS) + 1;
}

int cover_flow_at (const cover_flow_t *flow, int row, int column) {
    if (row < 0 || row >= flow->rows || column < 0 || column >= COLUMNS) {
        return -1;
    }
    return (int)(flow->cells[(row * COLUMNS) + column]) - 1;
}

int cover_flow_find_row (const cover_flow_t *flow, int row) {
    int low = 0;
    int high = flow->count;
    while (low < high) {
        int middle = (low + high) / 2;
        if (flow->places[middle].row < row) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

int cover_flow_cursor_row (const cover_flow_t *flow, int item, int row) {
    if (item < 0 || item >= flow->count) {
        return 0;
    }
    const cover_place_t *place = &flow->places[item];
    return (place->tall && row == place->row + 1) ? row : place->row;
}

int cover_flow_move (const cover_flow_t *flow, int item, int *row, cover_flow_direction_t direction) {
    if (item < 0 || item >= flow->count) {
        return -1;
    }

    const cover_place_t *place = &flow->places[item];
    int top = place->row;
    int bottom = top + (place->tall ? 1 : 0);
    int next = -1;
    int next_row = 0;

    if (direction == COVER_FLOW_LEFT || direction == COVER_FLOW_RIGHT) {
        int column = place->column + ((direction == COVER_FLOW_LEFT) ? -1 : 1);
        next_row = cover_flow_cursor_row(flow, item, *row);
        next = cover_flow_at(flow, next_row, column);
        if (next < 0 && place->tall) {
            // At the end of the wall there can be a cover next to only one half
            next_row = top + bottom - next_row;
            next = cover_flow_at(flow, next_row, column);
        }
    } else if (direction == COVER_FLOW_UP) {
        next_row = top - 1;
        next = cover_flow_at(flow, next_row, place->column);
    } else {
        // The last rows are not always complete, take the closest cover there
        next_row = bottom + 1;
        for (int distance = 0; distance < COLUMNS && next < 0; distance++) {
            next = cover_flow_at(flow, next_row, place->column - distance);
            if (next < 0) {
                next = cover_flow_at(flow, next_row, place->column + distance);
            }
        }
    }

    if (next >= 0) {
        *row = next_row;
    }
    return next;
}
