#include "image_io.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

int image_load_rgba(const char *path, uint8_t **rgba, uint32_t *width,
                    uint32_t *height, char *error, unsigned long error_capacity) {
    int source_width = 0;
    int source_height = 0;
    int source_channels = 0;
    stbi_uc *pixels;

    if (path == NULL || rgba == NULL || width == NULL || height == NULL) {
        snprintf(error, error_capacity, "invalid image-load arguments");
        return 0;
    }

    pixels = stbi_load(path, &source_width, &source_height, &source_channels, 4);
    if (pixels == NULL) {
        snprintf(error, error_capacity, "cannot load '%s': %s", path,
                 stbi_failure_reason() != NULL ? stbi_failure_reason() : "unknown image error");
        return 0;
    }
    if (source_width <= 0 || source_height <= 0) {
        stbi_image_free(pixels);
        snprintf(error, error_capacity, "image dimensions must be positive");
        return 0;
    }

    *rgba = pixels;
    *width = (uint32_t)source_width;
    *height = (uint32_t)source_height;
    (void)source_channels;
    return 1;
}

void image_free_rgba(uint8_t *rgba) {
    stbi_image_free(rgba);
}

int image_write_png(const char *path, const uint8_t *rgba, uint32_t width,
                    uint32_t height, char *error, unsigned long error_capacity) {
    size_t stride;

    if (path == NULL || rgba == NULL || width == 0 || height == 0 ||
        width > (uint32_t)(INT_MAX / 4) || height > (uint32_t)INT_MAX) {
        snprintf(error, error_capacity, "invalid PNG output dimensions or arguments");
        return 0;
    }
    stride = (size_t)width * 4;
    if (stride > INT_MAX || !stbi_write_png(path, (int)width, (int)height, 4,
                                            rgba, (int)stride)) {
        snprintf(error, error_capacity, "cannot write PNG '%s'", path);
        return 0;
    }
    return 1;
}