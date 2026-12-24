#include "file_io.h"
#include "image_io.h"
#include "jli.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    uint8_t *data = NULL;
    size_t data_size = 0;
    JliImage image = {0, 0, NULL};
    char error[512] = {0};

    if (argc != 3) {
        fprintf(stderr, "Usage: %s <input.jli> <output.png>\n", argv[0]);
        return 2;
    }
    if (!file_read_all(argv[1], &data, &data_size, error, sizeof(error))) {
        fprintf(stderr, "Error: %s\n", error);
        return 1;
    }
    if (!jli_decode(data, data_size, &image, error, sizeof(error))) {
        free(data);
        fprintf(stderr, "Error: %s\n", error);
        return 1;
    }
    free(data);
    if (!image_write_png(argv[2], image.rgba, image.width, image.height,
                         error, sizeof(error))) {
        jli_image_free(&image);
        fprintf(stderr, "Error: %s\n", error);
        return 1;
    }
    printf("Decoded %s (%ux%u) to %s\n", argv[1], image.width, image.height, argv[2]);
    jli_image_free(&image);
    return 0;
}