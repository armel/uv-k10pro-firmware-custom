/* Copyright 2026 Johan Denoyer (F4WAT) - https://github.com/jdenoy
 * Licensed under the Apache License, Version 2.0 (Apache-2.0).
 * rtty_core.h on a file: 16-bit samples (8 units per ADC step, 4 kHz) on stdin, text on
 * stdout, then the pitch and the polarity. Arguments: baud, shift. */
#include <stdio.h>
#include <stdlib.h>
#include "../rtty_core.h"
int main(int argc, char **argv)
{
    static rtty_t r; int16_t v; bool figs = false; const int baud = argc > 1 ? atoi(argv[1]) : 50;
    rt_set(&r, (uint8_t)baud, (uint16_t)(argc > 2 ? atoi(argv[2]) : 450));
    while (fread(&v, 2, 1, stdin) == 1) {
        int32_t x = 32768 + 2 * v; if (x < 0) x = 0; if (x > 65535) x = 65535;
        if (!rt_sample(&r, (uint16_t)x)) continue;
        rt_hop(&r);
        if (r.wait >= RT_WAIT) rt_find(&r);
        for (uint8_t c; (c = rt_code(&r)) != 0xff;) { char h = rt_char(c, &figs, baud == 45); if (h) putchar(h); }
    }
    printf("|%u Hz %s\n", r.mid * 1000u / 16384u, r.open ? r.open > 1 ? "R" : "N" : "-");
}
