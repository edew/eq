/*
md4.h -- the MD4 block checksum used for map and model checksums.
*/

#ifndef MD4_H
#define MD4_H

#include <stdint.h>

[[nodiscard]] uint32_t block_checksum(void *buffer, int32_t length);

#endif
