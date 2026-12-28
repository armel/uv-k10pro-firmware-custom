/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 * cw_core.h on a file: 16-bit samples (8 units per ADC step, 4 kHz) on stdin, text on stdout. */
#include <stdio.h>
#include <stdlib.h>
#include "../cw_core.h"
int main(int argc, char **argv)
{
    static cw_t c; int16_t v; cw_init(&c); if (argc > 1) c.m[0].f = CW_HZ((unsigned)atoi(argv[1]));
    while (fread(&v, 2, 1, stdin) == 1) {
        int32_t x = 32768 + 2 * v; if (x < 0) x = 0; if (x > 65535) x = 65535;
        if (cw_sample(&c, (uint16_t)x)) { uint8_t s = cw_hop(&c); if (s) putchar(cw_char(s)); if (c.idle >= CW_STAY) cw_find(&c); }
    }
    printf("|%u Hz %u wpm\n", c.m[0].f * 1000u / 16384u, 3840u / c.dot);
}
