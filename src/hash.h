#ifndef FALLOUT_HASH_H
#define FALLOUT_HASH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint32_t fission_hash_string_ci(const char* str);

#ifdef __cplusplus
}
#endif

#endif