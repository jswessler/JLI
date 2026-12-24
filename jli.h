#ifndef JLI_H
#define JLI_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t width;
    uint32_t height;
    uint8_t *rgba;
} JliImage;

typedef struct {
    uint8_t reverse;
    uint8_t ycbcr;
    uint8_t huffman;
    uint8_t quality;
} JliOptions;

int jli_encode(const uint8_t *rgba, uint32_t width, uint32_t height,
               const JliOptions *options, uint8_t **encoded,
               size_t *encoded_size, char *error, size_t error_capacity);
int jli_decode(const uint8_t *data, size_t data_size, JliImage *image,
               char *error, size_t error_capacity);
void jli_image_free(JliImage *image);

#endif