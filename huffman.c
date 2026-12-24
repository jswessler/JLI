#include "huffman.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HUFFMAN_SYMBOLS 256u
#define HUFFMAN_MAX_NODES (HUFFMAN_SYMBOLS * 2u - 1u)
#define HUFFMAN_MAX_CODE_BITS 255u
#define HUFFMAN_TABLE_SIZE HUFFMAN_SYMBOLS

typedef struct {
    uint8_t *data;
    size_t length;
    size_t capacity;
} HBuffer;

typedef struct {
    uint64_t frequency;
    int left;
    int right;
    int parent;
    int symbol;
    int min_symbol;
    int active;
} HuffmanNode;

typedef struct {
    int child[2];
    int symbol;
} DecodeNode;

static int reserve(HBuffer *buffer, size_t extra) {
    size_t required;
    size_t capacity;
    uint8_t *replacement;
    if (extra > SIZE_MAX - buffer->length) return 0;
    required = buffer->length + extra;
    if (required <= buffer->capacity) return 1;
    capacity = buffer->capacity == 0 ? 256 : buffer->capacity;
    while (capacity < required) {
        if (capacity > SIZE_MAX / 2) {
            capacity = required;
            break;
        }
        capacity *= 2;
    }
    replacement = (uint8_t *)realloc(buffer->data, capacity);
    if (replacement == NULL) return 0;
    buffer->data = replacement;
    buffer->capacity = capacity;
    return 1;
}

static int append_byte(HBuffer *buffer, uint8_t value) {
    if (!reserve(buffer, 1)) return 0;
    buffer->data[buffer->length++] = value;
    return 1;
}

static int append_bytes(HBuffer *buffer, const uint8_t *data, size_t size) {
    if (!reserve(buffer, size)) return 0;
    if (size != 0) {
        memcpy(buffer->data + buffer->length, data, size);
        buffer->length += size;
    }
    return 1;
}

static int append_be32(HBuffer *buffer, uint32_t value) {
    return append_byte(buffer, (uint8_t)(value >> 24)) &&
           append_byte(buffer, (uint8_t)(value >> 16)) &&
           append_byte(buffer, (uint8_t)(value >> 8)) &&
           append_byte(buffer, (uint8_t)value);
}

static uint32_t read_be32(const uint8_t *data) {
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

static int bit_get(const uint8_t bits[32], unsigned int position) {
    return (bits[position / 8u] >> (7u - position % 8u)) & 1u;
}

static void bit_set(uint8_t bits[32], unsigned int position, int value) {
    uint8_t mask = (uint8_t)(1u << (7u - position % 8u));
    if (value) bits[position / 8u] |= mask;
    else bits[position / 8u] &= (uint8_t)~mask;
}

static int node_less(const HuffmanNode *left, const HuffmanNode *right) {
    if (left->frequency != right->frequency) return left->frequency < right->frequency;
    if (left->min_symbol != right->min_symbol) return left->min_symbol < right->min_symbol;
    return left < right;
}

static void build_lengths(const uint8_t *input, size_t input_size,
                          uint8_t lengths[HUFFMAN_SYMBOLS]) {
    HuffmanNode nodes[HUFFMAN_MAX_NODES];
    size_t node_count = HUFFMAN_SYMBOLS;
    size_t active_count = 0;
    size_t i;
    int root = -1;

    memset(nodes, 0, sizeof(nodes));
    memset(lengths, 0, HUFFMAN_SYMBOLS);
    for (i = 0; i < HUFFMAN_SYMBOLS; ++i) {
        nodes[i].left = -1;
        nodes[i].right = -1;
        nodes[i].parent = -1;
        nodes[i].symbol = (int)i;
        nodes[i].min_symbol = (int)i;
    }
    for (i = 0; i < input_size; ++i) {
        ++nodes[input[i]].frequency;
    }
    for (i = 0; i < HUFFMAN_SYMBOLS; ++i) {
        if (nodes[i].frequency != 0) {
            nodes[i].active = 1;
            ++active_count;
        }
    }
    if (active_count == 1) {
        for (i = 0; i < HUFFMAN_SYMBOLS; ++i) {
            if (nodes[i].active) lengths[i] = 1;
        }
        return;
    }

    while (active_count > 1) {
        int first = -1;
        int second = -1;
        size_t candidate;
        for (candidate = 0; candidate < node_count; ++candidate) {
            if (!nodes[candidate].active) continue;
            if (first < 0 || node_less(&nodes[candidate], &nodes[first])) {
                second = first;
                first = (int)candidate;
            } else if (second < 0 || node_less(&nodes[candidate], &nodes[second])) {
                second = (int)candidate;
            }
        }
        nodes[first].active = 0;
        nodes[second].active = 0;
        nodes[node_count].frequency = nodes[first].frequency + nodes[second].frequency;
        nodes[node_count].left = first;
        nodes[node_count].right = second;
        nodes[node_count].parent = -1;
        nodes[node_count].symbol = -1;
        nodes[node_count].min_symbol = nodes[first].min_symbol < nodes[second].min_symbol ?
                                       nodes[first].min_symbol : nodes[second].min_symbol;
        nodes[node_count].active = 1;
        nodes[first].parent = (int)node_count;
        nodes[second].parent = (int)node_count;
        ++node_count;
        --active_count;
    }
    for (i = 0; i < node_count; ++i) {
        if (nodes[i].active) {
            root = (int)i;
            break;
        }
    }
    for (i = 0; i < HUFFMAN_SYMBOLS; ++i) {
        if (nodes[i].frequency != 0) {
            unsigned int depth = 0;
            int parent = nodes[i].parent;
            (void)root;
            while (parent >= 0) {
                ++depth;
                parent = nodes[parent].parent;
            }
            lengths[i] = (uint8_t)(depth == 0 ? 1 : depth);
        }
    }
}

static int canonical_codes(const uint8_t lengths[HUFFMAN_SYMBOLS],
                           uint8_t codes[HUFFMAN_SYMBOLS][32],
                           uint16_t order[HUFFMAN_SYMBOLS], size_t *symbol_count) {
    size_t count = 0;
    size_t i;
    uint8_t current[32] = {0};
    unsigned int current_length = 0;

    memset(codes, 0, HUFFMAN_SYMBOLS * 32u);
    for (i = 0; i < HUFFMAN_SYMBOLS; ++i) {
        size_t position;
        if (lengths[i] == 0) continue;
        position = count;
        while (position > 0 &&
               (lengths[order[position - 1]] > lengths[i] ||
                (lengths[order[position - 1]] == lengths[i] && order[position - 1] > i))) {
            order[position] = order[position - 1];
            --position;
        }
        order[position] = (uint16_t)i;
        ++count;
    }
    if (count == 0) return 0;

    for (i = 0; i < count; ++i) {
        unsigned int length = lengths[order[i]];
        int bit;
        if (length == 0 || length > HUFFMAN_MAX_CODE_BITS) return 0;
        if (current_length == 0) {
            current_length = length;
        } else {
            bit = (int)current_length - 1;
            while (bit >= 0 && bit_get(current, (unsigned int)bit) != 0) {
                bit_set(current, (unsigned int)bit, 0);
                --bit;
            }
            if (bit < 0) return 0;
            bit_set(current, (unsigned int)bit, 1);
            while (current_length < length) {
                bit_set(current, current_length, 0);
                ++current_length;
            }
            if (current_length > length) return 0;
        }
        memcpy(codes[order[i]], current, sizeof(current));
        current_length = length;
    }
    *symbol_count = count;
    return 1;
}

static int append_code_bits(HBuffer *output, uint8_t *current_byte,
                            unsigned int *used_bits, const uint8_t code[32],
                            unsigned int length) {
    unsigned int i;
    for (i = 0; i < length; ++i) {
        *current_byte = (uint8_t)((*current_byte << 1) | bit_get(code, i));
        ++*used_bits;
        if (*used_bits == 8) {
            if (!append_byte(output, *current_byte)) return 0;
            *current_byte = 0;
            *used_bits = 0;
        }
    }
    return 1;
}

int huffman_encode(const uint8_t *input, size_t input_size,
                   uint8_t **output, size_t *output_size) {
    uint8_t lengths[HUFFMAN_SYMBOLS];
    uint8_t codes[HUFFMAN_SYMBOLS][32];
    uint16_t order[HUFFMAN_SYMBOLS];
    size_t symbol_count = 0;
    HBuffer result = {0};
    uint8_t current_byte = 0;
    unsigned int used_bits = 0;
    size_t i;

    if (input == NULL || output == NULL || output_size == NULL ||
        input_size == 0 || input_size > UINT32_MAX) return 0;
    build_lengths(input, input_size, lengths);
    if (!canonical_codes(lengths, codes, order, &symbol_count)) return 0;
    if (!append_be32(&result, (uint32_t)input_size) ||
        !append_bytes(&result, lengths, sizeof(lengths))) {
        free(result.data);
        return 0;
    }
    for (i = 0; i < input_size; ++i) {
        if (!append_code_bits(&result, &current_byte, &used_bits,
                              codes[input[i]], lengths[input[i]])) {
            free(result.data);
            return 0;
        }
    }
    if (used_bits != 0) {
        current_byte = (uint8_t)(current_byte << (8u - used_bits));
        if (!append_byte(&result, current_byte)) {
            free(result.data);
            return 0;
        }
    }
    *output = result.data;
    *output_size = result.length;
    (void)symbol_count;
    return 1;
}

int huffman_decode(const uint8_t *input, size_t input_size,
                   uint8_t **output, size_t *output_size) {
    uint8_t lengths[HUFFMAN_SYMBOLS];
    uint8_t codes[HUFFMAN_SYMBOLS][32];
    uint16_t order[HUFFMAN_SYMBOLS];
    size_t symbol_count = 0;
    size_t raw_size;
    const uint8_t *bitstream;
    size_t bitstream_size;
    size_t bit_position = 0;
    size_t node_capacity = 1;
    size_t node_count = 1;
    DecodeNode *nodes = NULL;
    uint8_t *decoded = NULL;
    size_t i;

    if (input == NULL || output == NULL || output_size == NULL || input_size < 4u + HUFFMAN_TABLE_SIZE) {
        return 0;
    }
    raw_size = read_be32(input);
    if (raw_size == 0) return 0;
    bitstream_size = input_size - 4u - HUFFMAN_TABLE_SIZE;
    if (bitstream_size > SIZE_MAX / 8u || raw_size > bitstream_size * 8u) return 0;
    memcpy(lengths, input + 4, sizeof(lengths));
    if (!canonical_codes(lengths, codes, order, &symbol_count)) return 0;
    for (i = 0; i < HUFFMAN_SYMBOLS; ++i) {
        if (lengths[i] > HUFFMAN_MAX_CODE_BITS || node_capacity > SIZE_MAX - lengths[i]) return 0;
        node_capacity += lengths[i];
    }
    nodes = (DecodeNode *)malloc(node_capacity * sizeof(*nodes));
    decoded = (uint8_t *)malloc(raw_size);
    if (nodes == NULL || decoded == NULL) goto fail;
    for (i = 0; i < node_capacity; ++i) {
        nodes[i].child[0] = -1;
        nodes[i].child[1] = -1;
        nodes[i].symbol = -1;
    }

    for (i = 0; i < symbol_count; ++i) {
        unsigned int length = lengths[order[i]];
        size_t node = 0;
        unsigned int bit_index;
        for (bit_index = 0; bit_index < length; ++bit_index) {
            int bit;
            int next;
            if (nodes[node].symbol >= 0) goto fail;
            bit = bit_get(codes[order[i]], bit_index);
            next = nodes[node].child[bit];
            if (next < 0) {
                if (node_count >= node_capacity) goto fail;
                next = (int)node_count++;
                nodes[node].child[bit] = next;
            }
            node = (size_t)next;
        }
        if (nodes[node].symbol >= 0 || nodes[node].child[0] >= 0 || nodes[node].child[1] >= 0) {
            goto fail;
        }
        nodes[node].symbol = order[i];
    }

    bitstream = input + 4u + HUFFMAN_TABLE_SIZE;
    for (i = 0; i < raw_size; ++i) {
        size_t node = 0;
        while (nodes[node].symbol < 0) {
            int bit;
            int next;
            if (bit_position >= bitstream_size * 8u) goto fail;
            bit = (bitstream[bit_position / 8u] >> (7u - bit_position % 8u)) & 1u;
            ++bit_position;
            next = nodes[node].child[bit];
            if (next < 0) goto fail;
            node = (size_t)next;
        }
        decoded[i] = (uint8_t)nodes[node].symbol;
    }
    if ((bit_position + 7u) / 8u != bitstream_size) goto fail;
    if (bit_position % 8u != 0) {
        unsigned int padding = 8u - (unsigned int)(bit_position % 8u);
        uint8_t mask = (uint8_t)((1u << padding) - 1u);
        if ((bitstream[bitstream_size - 1u] & mask) != 0) goto fail;
    }

    free(nodes);
    *output = decoded;
    *output_size = raw_size;
    return 1;

fail:
    free(nodes);
    free(decoded);
    return 0;
}