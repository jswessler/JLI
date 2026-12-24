#include "jli.h"
#include "huffman.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JLI_HEADER_SIZE 19u
#define JLI_VERSION 3u
#define JLI_INDEX_SIZE 48u
#define JLI_RUN_SHORT_MAX 63u
#define JLI_OP_INDEX 0x40u
#define JLI_OP_DIFF_SMALL 0x80u
#define JLI_OP_RUN_LONG 0xffu
#define JLI_OP_RGB 0x7eu
#define JLI_OP_RGBA 0x7fu
#define JLI_COMMAND_CACHE_SIZE 14u
#define JLI_OP_COMMAND_CACHE (JLI_OP_INDEX + JLI_INDEX_SIZE)

static const uint8_t multDivideList[] = {8,7,7,7,6,6,6,5,5,4,4,3,3,3};
static const uint8_t smallDiffList[] = {7,7,6,6,6,5,5,5,4,4,3,3,2,2};

typedef struct {
    uint8_t c[4];
} Pixel;

typedef struct {
    uint8_t *data;
    size_t length;
    size_t capacity;
} ByteBuffer;

typedef struct {
    uint8_t first;
    uint8_t second;
    uint8_t valid;
} CachedCommand;

static void rgb_to_ycbcr(Pixel *pixel);

static void set_error(char *error, size_t capacity, const char *message) {
    if (error != NULL && capacity > 0) {
        snprintf(error, capacity, "%s", message);
    }
}

static int buffer_reserve(ByteBuffer *buffer, size_t additional) {
    size_t needed;
    size_t next_capacity;
    uint8_t *next;

    if (additional > SIZE_MAX - buffer->length) {
        return 0;
    }
    needed = buffer->length + additional;
    if (needed <= buffer->capacity) {
        return 1;
    }
    next_capacity = buffer->capacity == 0 ? 256 : buffer->capacity;
    while (next_capacity < needed) {
        if (next_capacity > SIZE_MAX / 2) {
            next_capacity = needed;
            break;
        }
        next_capacity *= 2;
    }
    next = (uint8_t *)realloc(buffer->data, next_capacity);
    if (next == NULL) {
        return 0;
    }
    buffer->data = next;
    buffer->capacity = next_capacity;
    return 1;
}

static int buffer_append(ByteBuffer *buffer, uint8_t value) {
    if (!buffer_reserve(buffer, 1)) {
        return 0;
    }
    buffer->data[buffer->length++] = value;
    return 1;
}

static int buffer_append_bytes(ByteBuffer *buffer, const uint8_t *data, size_t length) {
    if (!buffer_reserve(buffer, length)) {
        return 0;
    }
    if (length > 0) {
        memcpy(buffer->data + buffer->length, data, length);
        buffer->length += length;
    }
    return 1;
}

static uint32_t read_be32(const uint8_t *data) {
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

static int append_be32(ByteBuffer *buffer, uint32_t value) {
    return buffer_append(buffer, (uint8_t)(value >> 24)) &&
           buffer_append(buffer, (uint8_t)(value >> 16)) &&
           buffer_append(buffer, (uint8_t)(value >> 8)) &&
           buffer_append(buffer, (uint8_t)value);
}

static uint8_t clamp_channel(int value) {
    if (value < 0) {
        return 0;
    }
    if (value > 255) {
        return 255;
    }
    return (uint8_t)value;
}

static int color_hash(const Pixel *pixel) {
    return (pixel->c[0] * 3 + pixel->c[1] * 5 + pixel->c[2] * 7 + pixel->c[3] * 13) %
           (int)JLI_INDEX_SIZE;
}

static void update_index(Pixel index[JLI_INDEX_SIZE], const Pixel *pixel) {
    index[color_hash(pixel)] = *pixel;
}

static void cache_insert(CachedCommand cache[JLI_COMMAND_CACHE_SIZE],
                         uint8_t first, uint8_t second) {
    memmove(cache + 1, cache, (JLI_COMMAND_CACHE_SIZE - 1u) * sizeof(*cache));
    cache[0].first = first;
    cache[0].second = second;
    cache[0].valid = 1;
}

static void apply_large_diff(Pixel *pixel, uint8_t first, uint8_t second) {
    int multiplier;
    int dr;
    int dg;
    int db;

    if (first >= 32) {
        multiplier = first >= 48 ?
            (2 * ((first - 32) >> 1)) - 8 :
            (2 * ((first - 32) >> 1)) - 24;
    } else {
        multiplier = (first >> 1) - 8;
    }
    dr = (first % 2) * 4;
    dr += second >> 6;
    dr -= 1;
    dg = ((second >> 3) % 8) - 1;
    db = (second % 8) - 1;
    pixel->c[0] = clamp_channel((int)pixel->c[0] + multiplier * dr);
    pixel->c[1] = clamp_channel((int)pixel->c[1] + multiplier * dg);
    pixel->c[2] = clamp_channel((int)pixel->c[2] + multiplier * db);
}

static int round_ties_even(double value) {
    double lower = floor(value);
    double fraction = value - lower;
    int integer_lower = (int)lower;

    if (fraction < 0.5) {
        return integer_lower;
    }
    if (fraction > 0.5) {
        return integer_lower + 1;
    }
    return (integer_lower % 2 == 0) ? integer_lower : integer_lower + 1;
}

static int abs_int(int value) {
    return value < 0 ? -value : value;
}

static int flush_run(ByteBuffer *output, uint32_t run) {
    if (run == 0) {
        return 1;
    }
    if (run <= JLI_RUN_SHORT_MAX) {
        return buffer_append(output, (uint8_t)(0xc0u | (run - 1u)));
    }
    run -= JLI_RUN_SHORT_MAX;
    return buffer_append(output, JLI_OP_RUN_LONG) &&
           buffer_append(output, (uint8_t)(run >> 8)) &&
           buffer_append(output, (uint8_t)run);
}

static int reorder_pixels(const uint8_t *source, uint32_t width, uint32_t height,
                          uint8_t reverse, uint8_t **reordered, size_t pixel_bytes) {
    uint8_t *output;
    size_t out_index = 0;

    *reordered = NULL;
    if (reverse != 1 && reverse != 2) {
        return 1;
    }
    output = (uint8_t *)malloc(pixel_bytes);
    if (output == NULL) {
        return 0;
    }
    if (reverse == 1) {
        uint32_t y;
        for (y = 0; y < height; ++y) {
            uint32_t x;
            for (x = 0; x < width; ++x) {
                uint32_t source_x = (y & 1u) != 0 ? width - 1u - x : x;
                size_t source_offset = ((size_t)y * width + source_x) * 4u;
                memcpy(output + out_index, source + source_offset, 4);
                out_index += 4;
            }
        }
    } else {
        int64_t signed_left = 0;
        int64_t signed_right = (int64_t)width - 1;
        int64_t signed_top = 0;
        int64_t signed_bottom = (int64_t)height - 1;
        while (signed_left <= signed_right && signed_top <= signed_bottom) {
            int64_t x;
            int64_t y;
            for (x = signed_left; x <= signed_right; ++x) {
                memcpy(output + out_index,
                       source + ((size_t)signed_top * width + (size_t)x) * 4u, 4);
                out_index += 4;
            }
            ++signed_top;
            for (y = signed_top; y <= signed_bottom; ++y) {
                memcpy(output + out_index,
                       source + ((size_t)y * width + (size_t)signed_right) * 4u, 4);
                out_index += 4;
            }
            --signed_right;
            if (signed_top <= signed_bottom) {
                for (x = signed_right; x >= signed_left; --x) {
                    memcpy(output + out_index,
                           source + ((size_t)signed_bottom * width + (size_t)x) * 4u, 4);
                    out_index += 4;
                }
                --signed_bottom;
            }
            if (signed_left <= signed_right) {
                for (y = signed_bottom; y >= signed_top; --y) {
                    memcpy(output + out_index,
                           source + ((size_t)y * width + (size_t)signed_left) * 4u, 4);
                    out_index += 4;
                }
                ++signed_left;
            }
        }
    }
    *reordered = output;
    return out_index == pixel_bytes;
}

static int encode_commands(const uint8_t *pixels, size_t pixel_count,
                           const JliOptions *options, ByteBuffer *output) {
    Pixel index[JLI_INDEX_SIZE];
    CachedCommand command_cache[JLI_COMMAND_CACHE_SIZE] = {{0}};
    Pixel previous;
    uint32_t run = 0;
    const int quality = options->quality;
    const int mult_divide = multDivideList[quality];
    const int small_diff_max = smallDiffList[quality];
    size_t i;

    memset(index, 0, sizeof(index));
    for (i = 0; i < JLI_INDEX_SIZE; ++i) {
        index[i].c[3] = 255;
    }
    memcpy(previous.c, pixels, 4);

    for (i = 1; i < pixel_count; ++i) {
        Pixel target;
        int dr;
        int dg;
        int db;
        int da;
        int slot;

        memcpy(target.c, pixels + i * 4, 4);
        if (memcmp(target.c, previous.c, 4) == 0) {
            ++run;
            if (run >= 65534u) {
                if (!flush_run(output, run)) {
                    return 0;
                }
                run = 0;
            }
            continue;
        }
        if (!flush_run(output, run)) {
            return 0;
        }
        run = 0;

        for (slot = 0; slot < (int)JLI_INDEX_SIZE; ++slot) {
            if (memcmp(index[slot].c, target.c, 4) == 0) {
                if (!buffer_append(output, (uint8_t)(JLI_OP_INDEX | slot))) {
                    return 0;
                }
                previous = target;
                break;
            }
        }
        if (slot < (int)JLI_INDEX_SIZE) {
            continue;
        }

        dr = (int)target.c[0] - previous.c[0];
        dg = (int)target.c[1] - previous.c[1];
        db = (int)target.c[2] - previous.c[2];
        da = (int)target.c[3] - previous.c[3];

        if (da != 0) {
            unsigned int packed;
            int r = target.c[0] >> 3;
            int g = target.c[1] >> 2;
            int b = target.c[2] >> 3;
            packed = ((unsigned int)r << 11) | ((unsigned int)g << 5) | (unsigned int)b;
            if (!buffer_append(output, JLI_OP_RGBA) ||
                !buffer_append(output, (uint8_t)(packed >> 8)) ||
                !buffer_append(output, (uint8_t)packed) ||
                !buffer_append(output, target.c[3])) {
                return 0;
            }
            target.c[0] = (uint8_t)(r << 3);
            target.c[1] = (uint8_t)(g << 2);
            target.c[2] = (uint8_t)(b << 3);
            update_index(index, &target);
            previous = target;
            continue;
        }

        if (dr >= -small_diff_max && dr < small_diff_max &&
            dg >= -small_diff_max && dg < small_diff_max &&
            db >= -small_diff_max && db < small_diff_max) {
            dr = dr < -2 ? -2 : (dr > 1 ? 1 : dr);
            dg = dg < -2 ? -2 : (dg > 1 ? 1 : dg);
            db = db < -2 ? -2 : (db > 1 ? 1 : db);
            if (!buffer_append(output, (uint8_t)(JLI_OP_DIFF_SMALL |
                    ((dr + 2) << 4) | ((dg + 2) << 2) | (db + 2)))) {
                return 0;
            }
            target.c[0] = clamp_channel((int)previous.c[0] + dr);
            target.c[1] = clamp_channel((int)previous.c[1] + dg);
            target.c[2] = clamp_channel((int)previous.c[2] + db);
            target.c[3] = previous.c[3];
            update_index(index, &target);
            previous = target;
            continue;
        }

        for (slot = 0; slot < (int)JLI_INDEX_SIZE; ++slot) {
            int channel;
            int close = 1;
            for (channel = 0; channel < 4; ++channel) {
                if ((quality == 13) || (abs_int((int)index[slot].c[channel] - target.c[channel]) > small_diff_max - 1)) {
                    close = 0;
                    break;
                }
            }
            if (close) {
                if (!buffer_append(output, (uint8_t)(JLI_OP_INDEX | slot))) {
                    return 0;
                }
                previous = index[slot];
                break;
            }
        }
        if (slot < (int)JLI_INDEX_SIZE) {
            continue;
        }

        {
            int max_diff = dr;
            double normalized;
            if (abs_int(dg) > abs_int(max_diff)) {
                max_diff = dg;
            }
            if (abs_int(db) > abs_int(max_diff)) {
                max_diff = db;
            }
            normalized = (double)max_diff / mult_divide;

            if ((quality == 13) || (!(normalized > -24.0 && normalized < 23.0))) {
                if (!buffer_append(output, JLI_OP_RGB)) {
                    return 0;
                }
                if (quality > 5) {
                    if (!buffer_append_bytes(output, target.c, 3)) {
                        return 0;
                    }
                } else if (quality > 2) {
                    unsigned int packed;
                    int r = target.c[0] >> 3;
                    int g = target.c[1] >> 2;
                    int b = target.c[2] >> 3;
                    packed = ((unsigned int)r << 11) | ((unsigned int)g << 5) |
                             (unsigned int)b;
                    if (!buffer_append(output, (uint8_t)(packed >> 8)) ||
                        !buffer_append(output, (uint8_t)packed)) {
                        return 0;
                    }
                    target.c[0] = (uint8_t)(r << 3);
                    target.c[1] = (uint8_t)(g << 2);
                    target.c[2] = (uint8_t)(b << 3);
                } else {
                    int r = target.c[0] >> 5;
                    int g = target.c[1] >> 6;
                    int b = target.c[2] >> 5;
                    uint8_t packed = (uint8_t)((r << 5) | (g << 3) | b);
                    if (!buffer_append(output, packed)) {
                        return 0;
                    }
                    target.c[0] = (uint8_t)(r << 5);
                    target.c[1] = (uint8_t)(g << 6);
                    target.c[2] = (uint8_t)(b << 5);
                }
                update_index(index, &target);
                previous = target;
                continue;
            }
        }

        {
            int average_diff = round_ties_even((double)(
                abs_int(dr) >= abs_int(dg) && abs_int(dr) >= abs_int(db) ? dr :
                (abs_int(dg) >= abs_int(db) ? dg : db)) / mult_divide);
            int diff_r;
            int diff_g;
            int diff_b;
            uint8_t command1 = 0;
            uint8_t command2;
            int encoded_diff = average_diff;

            if (encoded_diff < -24) encoded_diff = -24;
            if (encoded_diff > 23) encoded_diff = 23;
            if (encoded_diff == 0) encoded_diff = 1;
            if (encoded_diff > 7 || encoded_diff < -8) {
                command1 = 0x20;
                if (encoded_diff > 0) {
                    encoded_diff = (encoded_diff / 2) * 2;
                    command1 = (uint8_t)(command1 + ((encoded_diff + 8) / 2) * 2);
                } else {
                    encoded_diff -= 1;
                    encoded_diff = (encoded_diff / 2) * 2;
                    command1 = (uint8_t)(command1 + ((encoded_diff + 24) / 2) * 2);
                }
            } else {
                command1 = (uint8_t)((encoded_diff + 8) << 1);
            }

            diff_r = round_ties_even((double)dr / encoded_diff);
            diff_g = round_ties_even((double)dg / encoded_diff);
            diff_b = round_ties_even((double)db / encoded_diff);
            if (diff_r < -1) diff_r = -1;
            if (diff_r > 6) diff_r = 6;
            if (diff_g < -1) diff_g = -1;
            if (diff_g > 6) diff_g = 6;
            if (diff_b < -1) diff_b = -1;
            if (diff_b > 6) diff_b = 6;
            command1 = (uint8_t)(command1 + ((diff_r + 1) >> 2));
            command2 = (uint8_t)((((diff_r + 1) & 3) << 6) |
                                 ((diff_g + 1) << 3) | (diff_b + 1));

            int cache_position = -1;
            int cache_index;
            for (cache_index = 0; cache_index < (int)JLI_COMMAND_CACHE_SIZE; ++cache_index) {
                if (command_cache[cache_index].valid &&
                    command_cache[cache_index].first == command1 &&
                    command_cache[cache_index].second == command2) {
                    cache_position = cache_index;
                    break;
                }
            }
            if (cache_position >= 0) {
                if (!buffer_append(output, (uint8_t)(JLI_OP_COMMAND_CACHE + cache_position))) {
                    return 0;
                }
            } else {
                if (!buffer_append(output, command1) || !buffer_append(output, command2)) {
                    return 0;
                }
                cache_insert(command_cache, command1, command2);
            }
            target.c[0] = clamp_channel((int)previous.c[0] + encoded_diff * diff_r);
            target.c[1] = clamp_channel((int)previous.c[1] + encoded_diff * diff_g);
            target.c[2] = clamp_channel((int)previous.c[2] + encoded_diff * diff_b);
            target.c[3] = previous.c[3];
            update_index(index, &target);
            previous = target;
        }
    }

    return flush_run(output, run) && buffer_append(output, 0) &&
           buffer_append(output, 0) && buffer_append(output, 0) &&
           buffer_append(output, 0);
}

static int encode_raw(const uint8_t *rgba, uint32_t width, uint32_t height,
                      const JliOptions *options, ByteBuffer *result) {
    size_t pixel_count = (size_t)width * height;
    size_t pixel_bytes = pixel_count * 4u;
    uint8_t *ordered = NULL;
    uint8_t *compressed = NULL;
    size_t compressed_size = 0;
    const uint8_t *body;
    size_t body_size;
    const uint8_t *pixels = rgba;
    ByteBuffer payload = {0};
    uint8_t settings;
    int ok = 0;

    if (!reorder_pixels(rgba, width, height, options->reverse, &ordered, pixel_bytes)) {
        free(ordered);
        return 0;
    }
    if (ordered != NULL) {
        pixels = ordered;
    }

    if (!encode_commands(pixels, pixel_count, options, &payload)) {
        goto done;
    }
    body = payload.data;
    body_size = payload.length;
    if (options->huffman) {
        if (!huffman_encode(payload.data, payload.length, &compressed, &compressed_size)) {
            goto done;
        }
        body = compressed;
        body_size = compressed_size;
    }
    if (!buffer_append_bytes(result, (const uint8_t *)"JLIf", 4) ||
        !append_be32(result, width) || !append_be32(result, height) ||
        !buffer_append(result, JLI_VERSION)) {
        goto done;
    }
    settings = (uint8_t)((options->reverse << 6) | ((options->ycbcr != 0) << 5) |
                         ((options->huffman != 0) << 4) |
                         (options->quality & 0x0f));
    if (!buffer_append(result, settings) || !buffer_append(result, 0) ||
        !buffer_append_bytes(result, pixels, 4) ||
        !buffer_append_bytes(result, body, body_size)) {
        goto done;
    }
    ok = 1;

done:
    free(payload.data);
    free(compressed);
    free(ordered);
    return ok;
}

int jli_encode(const uint8_t *rgba, uint32_t width, uint32_t height,
               const JliOptions *options, uint8_t **encoded,
               size_t *encoded_size, char *error, size_t error_capacity) {
    ByteBuffer result = {0};
    JliOptions normalized;
    size_t pixel_count;
    size_t pixel_bytes;
    size_t i;
    uint8_t *converted_pixels = NULL;
    const uint8_t *input_pixels = rgba;

    if (rgba == NULL || options == NULL || encoded == NULL || encoded_size == NULL ||
        width == 0 || height == 0 || (size_t)width > SIZE_MAX / height ||
        (pixel_count = (size_t)width * height) > SIZE_MAX / 4u) {
        set_error(error, error_capacity, "invalid image dimensions or encoder arguments");
        return 0;
    }
    normalized = *options;
    if (normalized.reverse > 3) normalized.reverse = 3;
    normalized.ycbcr = normalized.ycbcr != 0;
    normalized.huffman = normalized.huffman != 0;
    if (normalized.quality > 13) normalized.quality = 13;

    pixel_bytes = pixel_count * 4u;
    if (normalized.ycbcr) {
        converted_pixels = (uint8_t *)malloc(pixel_bytes);
        if (converted_pixels == NULL) {
            set_error(error, error_capacity, "out of memory converting image to YCbCr");
            return 0;
        }
        memcpy(converted_pixels, rgba, pixel_bytes);
        for (i = 0; i < pixel_count; ++i) {
            Pixel pixel;
            memcpy(pixel.c, converted_pixels + i * 4u, 4);
            rgb_to_ycbcr(&pixel);
            memcpy(converted_pixels + i * 4u, pixel.c, 4);
        }
        input_pixels = converted_pixels;
    }

    if (!encode_raw(input_pixels, width, height, &normalized, &result)) {
        free(converted_pixels);
        free(result.data);
        set_error(error, error_capacity, "encoding failed (possibly out of memory)");
        return 0;
    }
    free(converted_pixels);
    *encoded = result.data;
    *encoded_size = result.length;
    (void)pixel_count;
    return 1;
}

static uint8_t clamp_rgb(int value)
{
    if (value < 0)
        return 0;
    if (value > 255)
        return 255;
    return (uint8_t)value;
}

static int round_to_int(double x)
{
    return (int)lround(x);
}

static void rgb_to_ycbcr(Pixel *pixel)
{
    int r = pixel->c[0];
    int g = pixel->c[1];
    int b = pixel->c[2];

    int y = round_to_int(
        0.29900 * r +
        0.58700 * g +
        0.11400 * b
    );

    int cb = round_to_int(
        -0.16874 * r -
        0.33126 * g +
        0.50000 * b +
        128.0
    );

    int cr = round_to_int(
         0.50000 * r -
         0.41869 * g -
         0.08131 * b +
        128.0
    );

    pixel->c[0] = clamp_rgb(y);
    pixel->c[1] = clamp_rgb(cb);
    pixel->c[2] = clamp_rgb(cr);
}

static void ycbcr_to_rgb(Pixel *pixel)
{
    int y  = pixel->c[0];
    int cb = (int)pixel->c[1] - 128;
    int cr = (int)pixel->c[2] - 128;

    int r = round_to_int(
        y + 1.40200 * cr
    );

    int g = round_to_int(
        y - 0.34414 * cb -
            0.71414 * cr
    );

    int b = round_to_int(
        y + 1.77200 * cb
    );

    pixel->c[0] = clamp_rgb(r);
    pixel->c[1] = clamp_rgb(g);
    pixel->c[2] = clamp_rgb(b);
}


static int append_decoded_pixel(uint8_t *output, size_t *count, size_t pixel_count,
                                const Pixel *pixel, char *error, size_t error_capacity) {
    if (*count >= pixel_count) {
        set_error(error, error_capacity, "JLI pixel data exceeds declared dimensions");
        return 0;
    }
    memcpy(output + (*count) * 4u, pixel->c, 4);
    ++*count;
    return 1;
}

static int decode_commands(const uint8_t *header, const uint8_t *data,
                           size_t data_size, size_t offset,
                           size_t pixel_count, uint8_t *pixels,
                           char *error, size_t error_capacity) {
    Pixel index[JLI_INDEX_SIZE];
    CachedCommand command_cache[JLI_COMMAND_CACHE_SIZE] = {{0}};
    Pixel current;
    size_t decoded = 0;
    size_t i;

    memset(index, 0, sizeof(index));
    for (i = 0; i < JLI_INDEX_SIZE; ++i) {
        index[i].c[3] = 255;
    }
    memcpy(current.c, header + 15, 4);
    if (!append_decoded_pixel(pixels, &decoded, pixel_count, &current, error, error_capacity)) {
        return 0;
    }

    while (offset < data_size) {
        uint8_t command = data[offset];
        if (command == 0 && offset + 2 < data_size && data[offset + 1] == 0 &&
            data[offset + 2] == 0) {
            if (decoded != pixel_count) {
                set_error(error, error_capacity, "JLI stream ended before declared pixel count");
                return 0;
            }
            return 1;
        }
        if (decoded >= pixel_count) {
            set_error(error, error_capacity, "JLI stream contains data after declared image pixels");
            return 0;
        }

        if (command < 64) {
            uint8_t second;
            if (offset + 1 >= data_size) {
                set_error(error, error_capacity, "truncated large-difference command");
                return 0;
            }
            second = data[offset + 1];
            apply_large_diff(&current, command, second);
            update_index(index, &current);
            cache_insert(command_cache, command, second);
            offset += 2;
            if (!append_decoded_pixel(pixels, &decoded, pixel_count, &current,
                                      error, error_capacity)) return 0;
            continue;
        }

        if (command < JLI_OP_INDEX + JLI_INDEX_SIZE) {
            current = index[command & 0x3fu];
            ++offset;
            if (!append_decoded_pixel(pixels, &decoded, pixel_count, &current,
                                      error, error_capacity)) return 0;
            continue;
        }

        if (command < JLI_OP_RGB) {
            size_t cache_position = (size_t)(command - JLI_OP_COMMAND_CACHE);
            if (!command_cache[cache_position].valid) {
                set_error(error, error_capacity, "reference to an unused difference command");
                return 0;
            }
            apply_large_diff(&current, command_cache[cache_position].first,
                             command_cache[cache_position].second);
            update_index(index, &current);
            ++offset;
            if (!append_decoded_pixel(pixels, &decoded, pixel_count, &current,
                                      error, error_capacity)) return 0;
            continue;
        }

        if (command == JLI_OP_RGB) {
            uint8_t quality = (uint8_t)(header[13] & 0x0fu);
            if (quality > 5) {
                if (offset + 3 >= data_size) {
                    set_error(error, error_capacity, "truncated RGB command");
                    return 0;
                }
                memcpy(current.c, data + offset + 1, 3);
                offset += 4;
            } else if (quality > 2) {
                unsigned int packed;
                if (offset + 2 >= data_size) {
                    set_error(error, error_capacity, "truncated packed RGB command");
                    return 0;
                }
                packed = ((unsigned int)data[offset + 1] << 8) | data[offset + 2];
                current.c[0] = (uint8_t)(((packed >> 11) & 0x1f) << 3);
                current.c[1] = (uint8_t)(((packed >> 5) & 0x3f) << 2);
                current.c[2] = (uint8_t)((packed & 0x1f) << 3);
                offset += 3;
            } else {
                uint8_t packed;
                if (offset + 1 >= data_size) {
                    set_error(error, error_capacity, "truncated low-quality RGB command");
                    return 0;
                }
                packed = data[offset + 1];
                current.c[0] = (uint8_t)(((packed >> 5) & 7) << 5);
                current.c[1] = (uint8_t)(((packed >> 3) & 3) << 6);
                current.c[2] = (uint8_t)((packed & 7) << 5);
                offset += 2;
            }
            update_index(index, &current);
            if (!append_decoded_pixel(pixels, &decoded, pixel_count, &current,
                                      error, error_capacity)) return 0;
            continue;
        }

        if (command == JLI_OP_RGBA) {
            unsigned int packed;
            if (offset + 3 >= data_size) {
                set_error(error, error_capacity, "truncated RGBA command");
                return 0;
            }
            packed = ((unsigned int)data[offset + 1] << 8) | data[offset + 2];
            current.c[0] = (uint8_t)(((packed >> 11) & 0x1f) << 3);
            current.c[1] = (uint8_t)(((packed >> 5) & 0x3f) << 2);
            current.c[2] = (uint8_t)((packed & 0x1f) << 3);
            current.c[3] = data[offset + 3];
            update_index(index, &current);
            offset += 4;
            if (!append_decoded_pixel(pixels, &decoded, pixel_count, &current,
                                      error, error_capacity)) return 0;
            continue;
        }

        if (command < 192) {
            int dr = ((command >> 4) & 3) - 2;
            int dg = ((command >> 2) & 3) - 2;
            int db = (command & 3) - 2;
            current.c[0] = clamp_channel((int)current.c[0] + dr);
            current.c[1] = clamp_channel((int)current.c[1] + dg);
            current.c[2] = clamp_channel((int)current.c[2] + db);
            update_index(index, &current);
            ++offset;
            if (!append_decoded_pixel(pixels, &decoded, pixel_count, &current,
                                      error, error_capacity)) return 0;
            continue;
        }

        if (command < JLI_OP_RUN_LONG) {
            size_t run = (size_t)(command & 0x3fu) + 1u;
            size_t n;
            ++offset;
            if (run > pixel_count - decoded) {
                set_error(error, error_capacity, "short run exceeds declared image dimensions");
                return 0;
            }
            for (n = 0; n < run; ++n) {
                if (!append_decoded_pixel(pixels, &decoded, pixel_count, &current,
                                          error, error_capacity)) return 0;
            }
            continue;
        }

        if (command == JLI_OP_RUN_LONG) {
            size_t run;
            size_t n;
            if (offset + 2 >= data_size) {
                set_error(error, error_capacity, "truncated long run");
                return 0;
            }
            run = (((size_t)data[offset + 1] << 8) | data[offset + 2]) + 63u;
            offset += 3;
            if (run > pixel_count - decoded) {
                set_error(error, error_capacity, "long run exceeds declared image dimensions");
                return 0;
            }
            for (n = 0; n < run; ++n) {
                if (!append_decoded_pixel(pixels, &decoded, pixel_count, &current,
                                          error, error_capacity)) return 0;
            }
            continue;
        }
    }

    set_error(error, error_capacity, "JLI stream has no end marker");
    return 0;
}

static int unshuffle_spiral(uint8_t *pixels, uint32_t width, uint32_t height,
                            size_t pixel_bytes) {
    uint8_t *output = (uint8_t *)malloc(pixel_bytes);
    int64_t left = 0;
    int64_t right = (int64_t)width - 1;
    int64_t top = 0;
    int64_t bottom = (int64_t)height - 1;
    size_t i = 0;

    if (output == NULL) return 0;
    while (left <= right && top <= bottom) {
        int64_t x;
        int64_t y;
        for (x = left; x <= right; ++x) {
            memcpy(output + ((size_t)top * width + (size_t)x) * 4u, pixels + i * 4u, 4);
            ++i;
        }
        ++top;
        for (y = top; y <= bottom; ++y) {
            memcpy(output + ((size_t)y * width + (size_t)right) * 4u, pixels + i * 4u, 4);
            ++i;
        }
        --right;
        if (top <= bottom) {
            for (x = right; x >= left; --x) {
                memcpy(output + ((size_t)bottom * width + (size_t)x) * 4u, pixels + i * 4u, 4);
                ++i;
            }
            --bottom;
        }
        if (left <= right) {
            for (y = bottom; y >= top; --y) {
                memcpy(output + ((size_t)y * width + (size_t)left) * 4u, pixels + i * 4u, 4);
                ++i;
            }
            ++left;
        }
    }
    if (i != pixel_bytes / 4u) {
        free(output);
        return 0;
    }
    memcpy(pixels, output, pixel_bytes);
    free(output);
    return 1;
}

int jli_decode(const uint8_t *data, size_t data_size, JliImage *image,
               char *error, size_t error_capacity) {
    uint32_t width;
    uint32_t height;
    size_t pixel_count;
    size_t pixel_bytes;
    uint8_t *pixels;
    uint8_t reverse;
    uint8_t ycbcr;
    uint8_t huffman;
    uint32_t raw_command_size;
    uint8_t *commands = NULL;
    size_t commands_size = 0;
    size_t i;

    if (data == NULL || image == NULL || data_size < JLI_HEADER_SIZE) {
        set_error(error, error_capacity, "truncated or invalid JLI header");
        return 0;
    }
    if (memcmp(data, "JLIf", 4) != 0) {
        set_error(error, error_capacity, "invalid JLI magic");
        return 0;
    }
    if (data[12] != JLI_VERSION) {
        set_error(error, error_capacity, "unsupported JLI version");
        return 0;
    }
    width = read_be32(data + 4);
    height = read_be32(data + 8);
    if (width == 0 || height == 0 || (size_t)width > SIZE_MAX / height) {
        set_error(error, error_capacity, "invalid JLI dimensions");
        return 0;
    }
    pixel_count = (size_t)width * height;
    if (pixel_count > SIZE_MAX / 4u) {
        set_error(error, error_capacity, "JLI image is too large");
        return 0;
    }
    pixel_bytes = pixel_count * 4u;
    reverse = (uint8_t)(data[13] >> 6);
    ycbcr = (uint8_t)((data[13] >> 5) & 1u);
    huffman = (uint8_t)((data[13] >> 4) & 1u);
    if (huffman) {
        if (data_size < JLI_HEADER_SIZE + 4u) {
            set_error(error, error_capacity, "truncated C Huffman length field");
            return 0;
        }
        raw_command_size = read_be32(data + JLI_HEADER_SIZE);
        if (raw_command_size == 0 || (size_t)raw_command_size > pixel_bytes) {
            set_error(error, error_capacity, "impossible C Huffman command-stream size");
            return 0;
        }
    }
    pixels = (uint8_t *)malloc(pixel_bytes);
    if (pixels == NULL) {
        set_error(error, error_capacity, "out of memory allocating decoded image");
        return 0;
    }

    if (huffman) {
        if (!huffman_decode(data + JLI_HEADER_SIZE, data_size - JLI_HEADER_SIZE,
                            &commands, &commands_size)) {
            free(pixels);
            set_error(error, error_capacity, "invalid or truncated C Huffman payload");
            return 0;
        }
        if (!decode_commands(data, commands, commands_size, 0, pixel_count, pixels,
                             error, error_capacity)) {
            free(commands);
            free(pixels);
            return 0;
        }
        free(commands);
    } else if (!decode_commands(data, data, data_size, JLI_HEADER_SIZE,
                                pixel_count, pixels, error, error_capacity)) {
        free(pixels);
        return 0;
    }

    if (reverse == 1) {
        uint32_t y;
        for (y = 1; y < height; y += 2) {
            uint32_t x;
            for (x = 0; x < width / 2u; ++x) {
                uint8_t temp[4];
                size_t left = ((size_t)y * width + x) * 4u;
                size_t right = ((size_t)y * width + (width - 1u - x)) * 4u;
                memcpy(temp, pixels + left, 4);
                memcpy(pixels + left, pixels + right, 4);
                memcpy(pixels + right, temp, 4);
            }
        }
    } else if (reverse == 2 && !unshuffle_spiral(pixels, width, height, pixel_bytes)) {
        free(pixels);
        set_error(error, error_capacity, "out of memory restoring spiral pixel order");
        return 0;
    }

    if (ycbcr) {
        for (i = 0; i < pixel_count; ++i) {
            Pixel pixel;
            memcpy(pixel.c, pixels + i * 4u, 4);
            ycbcr_to_rgb(&pixel);
            memcpy(pixels + i * 4u, pixel.c, 4);
        }
    }
    image->width = width;
    image->height = height;
    image->rgba = pixels;
    return 1;
}

void jli_image_free(JliImage *image) {
    if (image != NULL) {
        free(image->rgba);
        image->rgba = NULL;
        image->width = 0;
        image->height = 0;
    }
}