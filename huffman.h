#ifndef JLI_HUFFMAN_H
#define JLI_HUFFMAN_H

#include <stddef.h>
#include <stdint.h>

int huffman_encode(const uint8_t *input, size_t input_size,
                   uint8_t **output, size_t *output_size);
int huffman_decode(const uint8_t *input, size_t input_size,
                   uint8_t **output, size_t *output_size);

#endif