#pragma once
#include <stdint.h>

// USB MIDI 1.0, cable zero. Accept only complete private, noncommercial
// SysEx requests. Real-time bytes can be interleaved between packets.
typedef struct { uint8_t stage, op, index, value; } LinkParser;
static inline uint32_t linkParse(LinkParser* p, uint32_t frame)
{
    uint8_t cin = frame, x = frame >> 8, y = frame >> 16, z = frame >> 24;
    if (cin == 15 && x >= 248) return 0;
    uint8_t stage = p->stage;
    p->stage = 0;
    if (cin == 4 && x == 240 && y == 125 && z == 'G') p->stage = 1;
    else if (stage == 1 && cin == 4 && x == 'G' && y == 1 && z <= 8)
    {
        p->op = z;
        p->stage = 2;
    }
    else if (stage == 2 && cin == 4 && x < 128 && y < 128 && z == 0)
    {
        p->index = x;
        p->value = y;
        p->stage = 3;
    }
    else if (stage == 3 && cin == 7 && x < 128 && y < 128 && z == 247)
        return (uint32_t)(1+p->op) | (p->index << 4) | (p->value << 11) |
               ((uint32_t)x << 18) | ((uint32_t)y << 25);
    return 0;
}
