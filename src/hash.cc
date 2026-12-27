#include "hash.h"

#include <ctype.h>

uint32_t fission_hash_string_ci(const char* str)
{
    uint32_t hash = 5381;
    int c;

    while ((c = (unsigned char)*str++)) {
        c = tolower(c);
        hash = ((hash << 5) + hash) + c;
    }

    return hash;
}