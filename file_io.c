#include "file_io.h"

#include <stdio.h>
#include <stdlib.h>

#if defined(_WIN32)
#include <io.h>
typedef __int64 JliFileOffset;
#define jli_file_seek _fseeki64
#define jli_file_tell _ftelli64
#else
typedef long JliFileOffset;
#define jli_file_seek fseek
#define jli_file_tell ftell
#endif

int file_read_all(const char *path, uint8_t **data, size_t *size,
                  char *error, size_t error_capacity) {
    FILE *file;
    JliFileOffset file_size;
    uint8_t *buffer;

    if (path == NULL || data == NULL || size == NULL) {
        snprintf(error, error_capacity, "invalid file-read arguments");
        return 0;
    }
    file = fopen(path, "rb");
    if (file == NULL) {
        snprintf(error, error_capacity, "cannot open '%s' for reading", path);
        return 0;
    }
    if (jli_file_seek(file, 0, SEEK_END) != 0 ||
        (file_size = jli_file_tell(file)) < 0 ||
        jli_file_seek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        snprintf(error, error_capacity, "cannot determine size of '%s'", path);
        return 0;
    }
    if ((uint64_t)file_size > (uint64_t)SIZE_MAX) {
        fclose(file);
        snprintf(error, error_capacity, "file is too large to read");
        return 0;
    }
    buffer = (uint8_t *)malloc(file_size == 0 ? 1 : (size_t)file_size);
    if (buffer == NULL) {
        fclose(file);
        snprintf(error, error_capacity, "out of memory reading '%s'", path);
        return 0;
    }
    if (file_size > 0 && fread(buffer, 1, (size_t)file_size, file) != (size_t)file_size) {
        free(buffer);
        fclose(file);
        snprintf(error, error_capacity, "error reading '%s'", path);
        return 0;
    }
    if (fclose(file) != 0) {
        free(buffer);
        snprintf(error, error_capacity, "error closing '%s'", path);
        return 0;
    }

    *data = buffer;
    *size = (size_t)file_size;
    return 1;
}

int file_write_all(const char *path, const uint8_t *data, size_t size,
                   char *error, size_t error_capacity) {
    FILE *file;
    if (path == NULL || (data == NULL && size != 0)) {
        snprintf(error, error_capacity, "invalid file-write arguments");
        return 0;
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        snprintf(error, error_capacity, "cannot open '%s' for writing", path);
        return 0;
    }
    if (size > 0 && fwrite(data, 1, size, file) != size) {
        fclose(file);
        snprintf(error, error_capacity, "error writing '%s'", path);
        return 0;
    }
    if (fclose(file) != 0) {
        snprintf(error, error_capacity, "error closing '%s'", path);
        return 0;
    }
    return 1;
}