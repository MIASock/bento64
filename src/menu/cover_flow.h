/**
 * @file cover_flow.h
 * @brief Places covers of two shapes on a wall without leaving holes.
 * @ingroup menu
 *
 * Wide covers take one cell. Tall covers take two cells on top of each other, which is exactly the
 * shape of a Japanese box. Every cover goes to the first free cell in reading order. The cell below
 * a free cell is always free too, so tall covers fit everywhere and the order of the covers is kept.
 */

#ifndef COVER_FLOW_H__
#define COVER_FLOW_H__

#include <stdbool.h>
#include <stdint.h>

/** @brief Cells next to each other. */
#define COVER_FLOW_COLUMNS      (4)

/** @brief Place of one cover. */
typedef struct {
    uint16_t row;               /**< Row of the cover, the upper one for tall covers */
    uint8_t column;
    bool tall;
} cover_place_t;

/** @brief Places of all covers. */
typedef struct {
    int count;                  /**< Number of covers */
    int rows;                   /**< Number of rows that are used */
    cover_place_t *places;      /**< Place of every cover */
    uint16_t *cells;            /**< Cover in every cell, plus one. 0 for cells that stay empty */
} cover_flow_t;

typedef enum {
    COVER_FLOW_LEFT,
    COVER_FLOW_RIGHT,
    COVER_FLOW_UP,
    COVER_FLOW_DOWN,
} cover_flow_direction_t;

/**
 * @brief Get memory for a number of covers. Has to be followed by #cover_flow_arrange.
 * @return false if there is not enough memory, the wall is empty then.
 */
bool cover_flow_begin (cover_flow_t *flow, int count);

/** @brief Free the memory. */
void cover_flow_end (cover_flow_t *flow);

/** @brief Place all covers. Can be called again when the shape of a cover changes. */
void cover_flow_arrange (cover_flow_t *flow, bool (*is_tall)(int item));

/** @brief Get the cover in a cell, or -1. */
int cover_flow_at (const cover_flow_t *flow, int row, int column);

/** @brief Get the first cover that is in the given row or starts below it. The number of covers if there is none. */
int cover_flow_find_row (const cover_flow_t *flow, int row);

/** @brief Get the row of the cursor, which can be on both halves of a tall cover. */
int cover_flow_cursor_row (const cover_flow_t *flow, int item, int row);

/**
 * @brief Move the cursor.
 *
 * @param flow Places of the covers.
 * @param item Cover the cursor is on.
 * @param[in,out] row Row of the cursor. Keeps it in the same row while it moves over tall covers.
 * @param direction Where to go.
 * @return The cover the cursor is on now, or -1 if there is nothing in that direction.
 */
int cover_flow_move (const cover_flow_t *flow, int item, int *row, cover_flow_direction_t direction);

#endif
