/**
 * @file cover_image.c
 * @brief Turns box art of any size into a picture that exactly fills one cell of the cover wall.
 * @ingroup menu
 */

#include <stdlib.h>
#include <string.h>

#include "cover_image.h"

// Art that is this close to the shape of the cell gets stretched to fill it, nobody can tell
#define SHAPE_TOLERANCE     (0.06f)
#define BACKDROP_BRIGHTNESS (0.33f)

// Color behind transparent parts of the art
#define EMPTY_LEVEL         (0x55)

// Ordered dither, hides the steps of 5 bit colors in smooth gradients
static const uint8_t dither[4][4] = {
    { 0, 4, 1, 5 },
    { 6, 2, 7, 3 },
    { 1, 5, 0, 4 },
    { 7, 3, 6, 2 },
};


static void layer_init (cover_layer_t *layer, float brightness) {
    layer->row = 0;
    layer->scale = brightness / ((float)(layer->src_w) * (float)(layer->src_h));
}

bool cover_image_begin (cover_image_t *image, int src_w, int src_h, int dst_w, int dst_h) {
    memset(image, 0, sizeof(*image));

    if (src_w <= 0 || src_h <= 0 || src_w > COVER_SOURCE_MAX || src_h > COVER_SOURCE_MAX
            || dst_w <= 0 || dst_h <= 0) {
        return false;
    }

    image->src_w = src_w;
    image->src_h = src_h;
    image->dst_w = dst_w;
    image->dst_h = dst_h;

    cover_layer_t *whole = &image->layers[0];
    *whole = (cover_layer_t) { .src_w = src_w, .src_h = src_h, .dst_w = dst_w, .dst_h = dst_h };
    image->layer_count = 1;

    float shape = ((float)(src_w) * dst_h) / ((float)(src_h) * dst_w);
    if (shape < 1.0f - SHAPE_TOLERANCE || shape > 1.0f + SHAPE_TOLERANCE) {
        cover_layer_t *backdrop = &image->layers[1];
        *backdrop = (cover_layer_t) { .src_w = src_w, .src_h = src_h, .dst_w = dst_w, .dst_h = dst_h };
        image->layer_count = 2;

        if (shape < 1.0f) {
            whole->dst_w = (src_w * dst_h) / src_h;
            backdrop->src_h = (src_w * dst_h) / dst_w;
        } else {
            whole->dst_h = (src_h * dst_w) / src_w;
            backdrop->src_w = (src_h * dst_w) / dst_h;
        }
        whole->dst_w = whole->dst_w > 0 ? whole->dst_w : 1;
        whole->dst_h = whole->dst_h > 0 ? whole->dst_h : 1;
        backdrop->src_w = backdrop->src_w > 0 ? backdrop->src_w : 1;
        backdrop->src_h = backdrop->src_h > 0 ? backdrop->src_h : 1;

        whole->dst_x = (dst_w - whole->dst_w) / 2;
        whole->dst_y = (dst_h - whole->dst_h) / 2;
        backdrop->src_x = (src_w - backdrop->src_w) / 2;
        backdrop->src_y = (src_h - backdrop->src_h) / 2;
        layer_init(backdrop, BACKDROP_BRIGHTNESS);
    }
    layer_init(whole, 1.0f);

    image->memory = calloc(image->layer_count * dst_w * 3, sizeof(uint32_t));
    if (!image->memory) {
        return false;
    }
    for (int i = 0; i < image->layer_count; i++) {
        image->layers[i].sums = &image->memory[i * dst_w * 3];
    }
    return true;
}

/**
 * @brief Add one source row to the sums, weighted by how much of it is in the current result row.
 *
 * In units of 1/dst_w of a source pixel, a source pixel is dst_w wide and a result pixel is src_w
 * wide. That makes all weights whole numbers, and the weights of every result pixel add up to
 * exactly src_w * src_h.
 */
static void layer_add (cover_layer_t *layer, const uint8_t *rgba, uint32_t row_weight) {
    const uint8_t *source = &rgba[layer->src_x * 4];
    uint32_t *sum = layer->sums;
    int source_left = layer->dst_w;

    for (int x = 0; x < layer->dst_w; x++) {
        uint32_t r = 0, g = 0, b = 0;
        int needed = layer->src_w;

        while (needed > 0) {
            uint32_t weight = (source_left < needed) ? source_left : needed;
            uint32_t alpha = source[3];
            if (alpha == 0xFF) {
                r += source[0] * weight;
                g += source[1] * weight;
                b += source[2] * weight;
            } else {
                uint32_t empty = EMPTY_LEVEL * (0xFF - alpha);
                r += ((source[0] * alpha + empty) / 0xFF) * weight;
                g += ((source[1] * alpha + empty) / 0xFF) * weight;
                b += ((source[2] * alpha + empty) / 0xFF) * weight;
            }
            needed -= weight;
            source_left -= weight;
            if (source_left == 0) {
                source += 4;
                source_left = layer->dst_w;
            }
        }

        sum[0] += r * row_weight;
        sum[1] += g * row_weight;
        sum[2] += b * row_weight;
        sum += 3;
    }
}

static inline uint32_t to_level (uint32_t sum, float scale, uint32_t noise) {
    // The largest sum is 255 * 2048 * 2048, so it fits in a signed integer (faster to convert)
    uint32_t value = (uint32_t)((int32_t)((float)((int32_t)(sum)) * scale + 0.5f)) + noise;
    return (value > 0xFF ? 0xFF : value) >> 3;
}

static void layer_store (const cover_image_t *image, cover_layer_t *layer, uint16_t *const *parts, int part_height,
                         int stride) {
    const cover_layer_t *whole = &image->layers[0];
    int y = layer->dst_y + layer->row;
    uint16_t *row = &parts[y / part_height][(y % part_height) * stride];
    const uint32_t *sum = layer->sums;
    bool is_backdrop = layer != whole;
    bool behind_whole = is_backdrop && y >= whole->dst_y && y < whole->dst_y + whole->dst_h;

    for (int x = layer->dst_x; x < layer->dst_x + layer->dst_w; x++, sum += 3) {
        if (behind_whole && x >= whole->dst_x && x < whole->dst_x + whole->dst_w) {
            continue;
        }
        uint32_t noise = dither[y & 3][x & 3];
        row[x] = (to_level(sum[0], layer->scale, noise) << 11)
               | (to_level(sum[1], layer->scale, noise) << 6)
               | (to_level(sum[2], layer->scale, noise) << 1)
               | 1;
    }

    memset(layer->sums, 0, layer->dst_w * 3 * sizeof(uint32_t));
}

void cover_image_add_row (cover_image_t *image, const uint8_t *rgba, uint16_t *const *parts, int part_height, int stride) {
    if (cover_image_is_done(image)) {
        return;
    }

    for (int i = 0; i < image->layer_count; i++) {
        cover_layer_t *layer = &image->layers[i];
        int y = image->src_row - layer->src_y;
        if (y < 0 || y >= layer->src_h) {
            continue;
        }

        // Same idea as in layer_add: this source row covers [start, end), result rows are src_h high
        int start = y * layer->dst_h;
        int end = start + layer->dst_h;
        while (start < end) {
            int row_end = (layer->row + 1) * layer->src_h;
            int part_end = (row_end < end) ? row_end : end;
            layer_add(layer, rgba, part_end - start);
            if (part_end == row_end) {
                layer_store(image, layer, parts, part_height, stride);
                layer->row++;
            }
            start = part_end;
        }
    }

    image->src_row++;
}

bool cover_image_is_done (const cover_image_t *image) {
    return image->src_row >= image->src_h;
}

void cover_image_end (cover_image_t *image) {
    free(image->memory);
    memset(image, 0, sizeof(*image));
}
