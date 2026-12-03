#pragma once

#include <stddef.h>
#include <stdint.h>

#define COMPRESS_ICON_HEADER_SIZE 4U

size_t compress_icon_get_encoded_size(const uint8_t* icon_data, size_t bitmap_size);
