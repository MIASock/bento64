/**
 * @file cover_image.h
 * @brief Turns box art of any size into a picture that exactly fills one cell of the cover wall.
 * @ingroup menu
 *
 * Works row by row, so the source picture never has to fit in memory. Every pixel of the result is
 * the average of the source pixels below it, which keeps small text on the boxes readable. Art
 * with other proportions than the cell is shown whole, on top of a dark zoomed copy of itself.
 */

#ifndef COVER_IMAGE_H__
#define COVER_IMAGE_H__

#include <stdbool.h>
#include <stdint.h>

/** @brief Largest source width or height that is accepted. */
#define COVER_SOURCE_MAX        (2048)

/** @brief One scaled copy of the source. */
typedef struct {
    int src_x, src_y, src_w, src_h; /**< Part of the source that is used */
    int dst_x, dst_y, dst_w, dst_h; /**< Place in the result */
    int row;                        /**< Result row being filled, relative to dst_y */
    float scale;                    /**< Turns a sum into a color value, includes the brightness */
    uint32_t *sums;                 /**< Weighted sums for the current row, 3 per pixel */
} cover_layer_t;

/** @brief State of a conversion. */
typedef struct {
    int src_w, src_h;
    int dst_w, dst_h;
    int src_row;                    /**< Next source row */
    cover_layer_t layers[2];        /**< Whole picture, and the backdrop if there is one */
    int layer_count;
    uint32_t *memory;
} cover_image_t;

/**
 * @brief Start a conversion.
 * @return false if the sizes are not supported or memory is short. Nothing has to be freed then.
 */
bool cover_image_begin (cover_image_t *image, int src_w, int src_h, int dst_w, int dst_h);

/**
 * @brief Add the next source row, from top to bottom.
 *
 * @param image Conversion.
 * @param rgba Source row, 8 bits for each of red, green, blue and alpha.
 * @param parts Result, 5 bits per color and one bit alpha. Can be split into parts that are not
 *              next to each other in memory, from top to bottom.
 * @param part_height Rows in every part.
 * @param stride Distance between rows of the result, in pixels.
 */
void cover_image_add_row (cover_image_t *image, const uint8_t *rgba, uint16_t *const *parts, int part_height, int stride);

/** @brief Whether all source rows were added, which means the result is complete. */
bool cover_image_is_done (const cover_image_t *image);

/** @brief Free the memory of a conversion. */
void cover_image_end (cover_image_t *image);

#endif
