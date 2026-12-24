#include "file_io.h"
#include "image_io.h"
#include "jli.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *program) {
    fprintf(stderr,
        "Usage: %s <input.png|jpg|bmp> <output.jli> [--quality 0..13] "
        "[--reverse 0..3] [--rgb] [--huffman]\n", program);
}

static int parse_integer(const char *text, long *value) {
    char *end = NULL;
    long parsed = strtol(text, &end, 10);
    if (text[0] == '\0' || end == text || *end != '\0') return 0;
    *value = parsed;
    return 1;
}

int main(int argc, char **argv) {
    JliOptions options = {0, 1, 0, 6};
    uint8_t *rgba = NULL;
    uint8_t *encoded = NULL;
    uint32_t width = 0;
    uint32_t height = 0;
    size_t encoded_size = 0;
    char error[512] = {0};
    int i;

    if (argc < 3) {
        usage(argv[0]);
        return 2;
    }
    for (i = 3; i < argc; ++i) {
        long value;
        if (strcmp(argv[i], "--rgb") == 0) {
            options.ycbcr = 0;
        } else if (strcmp(argv[i], "--huffman") == 0) {
            options.huffman = 1;
        } else if ((strcmp(argv[i], "--quality") == 0 ||
                    strcmp(argv[i], "--reverse") == 0) && i + 1 < argc) {
            int is_quality = strcmp(argv[i], "--quality") == 0;
            if (!parse_integer(argv[++i], &value)) {
                fprintf(stderr, "Invalid numeric option value: %s\n", argv[i]);
                return 2;
            }
            if (is_quality) {
                options.quality = (uint8_t)(value < 0 ? 0 : (value > 13 ? 13 : value));
            } else {
                options.reverse = (uint8_t)(value < 0 ? 0 : (value > 3 ? 3 : value));
            }
        } else {
            usage(argv[0]);
            return 2;
        }
    }

    if (!image_load_rgba(argv[1], &rgba, &width, &height, error, sizeof(error))) {
        fprintf(stderr, "Error: %s\n", error);
        return 1;
    }
    if (!jli_encode(rgba, width, height, &options, &encoded, &encoded_size,
                    error, sizeof(error))) {
        image_free_rgba(rgba);
        fprintf(stderr, "Error: %s\n", error);
        return 1;
    }
    image_free_rgba(rgba);
    if (!file_write_all(argv[2], encoded, encoded_size, error, sizeof(error))) {
        free(encoded);
        fprintf(stderr, "Error: %s\n", error);
        return 1;
    }
    printf("Encoded %s (%ux%u) to %s: %llu bytes\n", argv[1], width, height,
           argv[2], (unsigned long long)encoded_size);
    free(encoded);
    return 0;
}