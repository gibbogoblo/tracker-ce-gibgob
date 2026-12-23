#pragma once
#include <stdint.h>
#include <string.h>

// Audio Class 1, fixed 44.1 kHz stereo. The MIDI streaming interface
// immediately follows the audio stream and belongs to the same collection.
static inline unsigned phoneDescriptor(uint8_t* dest, unsigned first, unsigned midi,
                                       unsigned interval, unsigned endpoint)
{
    const uint8_t stream = first+1;
    const uint8_t count = midi ? 2 : 1;
    const uint8_t head[] = {
        8,11,first,1+count,1,1,0,0,
        9,4,first,0,0,1,1,0,0,
        8+count,36,1,0,1,29+count,0,count,stream,stream+1
    };
    const uint8_t body[] = {
        12,36,2,1,1,2,0,2,3,0,0,0, // microphone, left + right
        9,36,3,2,1,1,0,1,0,         // USB streaming terminal
        9,4,stream,0,0,1,2,0,0,
        9,4,stream,1,1,1,2,0,0,
        7,36,1,2,1,1,0,
        11,36,2,1,2,2,16,1,0x44,0xac,0,
        9,5,0x80|endpoint,5,192,0,interval,0,0,
        7,37,1,0,0,0,0
    };
    unsigned len = sizeof(head) - (2-count);
    memcpy(dest,head,len);
    memcpy(dest+len,body,sizeof(body));
    return len+sizeof(body);
}

// One millisecond per transfer. Correct for device/host clock drift
// only near the edges of the three-block ring.
static inline unsigned phoneFrames(unsigned* phase, unsigned queued)
{
    *phase = (*phase+1)%10;
    unsigned frames = 44 + (*phase==0);
    if (queued > 320) ++frames;
    if (queued < 96) --frames;
    return frames;
}
