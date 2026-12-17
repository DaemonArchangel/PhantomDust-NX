#include "pushbuf.h"
#include <string.h>
static uint32_t word(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
bool pb_scan(const uint8_t *ram, size_t ram_size, uint32_t get, uint32_t put, PbStats *s) {
    memset(s, 0, sizeof *s);
    s->hash = 2166136261u;
    if ((get & 3) || (put & 3) || get > put || put > ram_size || put - get > 2 * 1024 * 1024)
        return false;
    for (uint32_t at = get; at < put;) {
        s->failure_offset = at - get;
        uint32_t h = word(ram + at);
        at += 4;
        if (!h) {
            s->nops++;
            continue;
        }
        unsigned type = h & 0xe0030003;
        unsigned n = (h >> 18) & 2047, sub = (h >> 13) & 7, method = h & 0x1ffc;
        if ((type != 0 && type != 0x40000000) || !n || n > (put - at) / 4 ||
            (!type && method + 4 * (n - 1) > 0x1ffc))
            return false;
        s->packets++;
        s->noninc += type != 0;
        s->channel_mask |= 1u << sub;
        for (unsigned i = 0; i < n; i++, at += 4) {
            unsigned m = method + (type ? 0 : 4 * i);
            uint32_t v = word(ram + at);
            s->methods++;
            s->hash = (s->hash ^ (sub << 13 | m)) * 16777619u;
            if (m == 0x17fc && v)
                s->draws++;
        }
    }
    s->failure_offset = put - get;
    return true;
}
