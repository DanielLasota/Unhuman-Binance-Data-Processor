#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>


#define LWIP_DONT_PROVIDE_BYTEORDER_FUNCTIONS
static inline uint32_t tcpRandom(void) {
    uint32_t value;
    if (getentropy(&value, sizeof(value)))
        abort();
    return value;
}

#define LWIP_RAND() tcpRandom()
#define LWIP_PLATFORM_ASSERT(message) abort()
