#ifndef JLI_IMAGE_IO_H
#define JLI_IMAGE_IO_H

#include <stdint.h>

int image_load_rgba(const char *path, uint8_t **rgba, uint32_t *width,
                    uint32_t *height, char *error, unsigned long error_capacity);
void image_free_rgba(uint8_t *rgba);
int image_write_png(const char *path, const uint8_t *rgba, uint32_t width,
                    uint32_t height, char *error, unsigned long error_capacity);

#endif