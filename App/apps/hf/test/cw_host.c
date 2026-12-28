/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 * cw_core.h on a file: 16-bit samples (8 units per ADC step, 4 kHz) on stdin, text on stdout. */
#include <stdio.h>
#include <stdlib.h>
#include "../cw_core.h"
int main(int argc, char **argv)
{
    static cw_t c; int16_t s; cw_init(&c); if (argc > 1) c.f = CW_HZ((unsigned)atoi(argv[1]));
    while (fread(&s, 2, 1, stdin) == 1) {
        int32_t x = 32768 + 2 * s; if (x < 0) x = 0; if (x > 65535) x = 65535;
        if (cw_sample(&c, (uint16_t)x)) { char ch = cw_hop(&c); if (ch) putchar(ch); }
    }
    printf("|%u Hz %u wpm\n", c.f * 1000u / 16384u, 3840u / c.dot);
}
