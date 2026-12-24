#ifndef JLI_FILE_IO_H
#define JLI_FILE_IO_H

#include <stddef.h>
#include <stdint.h>

int file_read_all(const char *path, uint8_t **data, size_t *size,
                  char *error, size_t error_capacity);
int file_write_all(const char *path, const uint8_t *data, size_t size,
                   char *error, size_t error_capacity);

#endif