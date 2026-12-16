/* RASTER - SNAPSHOT (see snap.h). An uncompressed PNG ("stored" zlib blocks): about
 * 900 KB for 640x480, opens everywhere, and needs nothing beyond this file. */
#include <stdio.h>
#include <stdlib.h>
#include "snap.h"

static uint32_t crc_table[256];

static void crc_init(void)
{
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}

static uint32_t crc_add(uint32_t c, const uint8_t *p, size_t n)
{
    while (n--) c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
    return c;
}

static void be32(uint8_t *o, uint32_t v) { o[0] = v >> 24; o[1] = v >> 16; o[2] = v >> 8; o[3] = v; }

/* one PNG chunk: length, type, data, CRC of type + data */
static int chunk(FILE *f, const char *type, const uint8_t *data, uint32_t n)
{
    uint8_t h[8];
    be32(h, n);
    for (int i = 0; i < 4; i++) h[4 + i] = (uint8_t)type[i];
    uint32_t c = crc_add(0xffffffffu, h + 4, 4);
    c = crc_add(c, data, n) ^ 0xffffffffu;
    uint8_t t[4];
    be32(t, c);
    return fwrite(h, 1, 8, f) == 8 && (n == 0 || fwrite(data, 1, n, f) == n) && fwrite(t, 1, 4, f) == 4;
}

int snap_png(const char *path, const uint8_t *rgba, int w, int h)
{
    static int ready;
    if (!ready) { crc_init(); ready = 1; }
    size_t row = 1 + (size_t)w * 3, raw_n = row * h;
    size_t blocks = (raw_n + 65534) / 65535;
    size_t z_n = 2 + raw_n + blocks * 5 + 4;
    uint8_t *z = malloc(z_n);
    if (!z) return 0;

    /* zlib: header, then the rows (filter byte 0 + RGB) in stored blocks, then Adler-32 */
    uint8_t *o = z;
    *o++ = 0x78; *o++ = 0x01;
    uint32_t a = 1, b = 0;
    size_t left = raw_n, x = 0;
    int y = 0;
    while (left) {
        uint16_t n = left > 65535 ? 65535 : (uint16_t)left;
        left -= n;
        *o++ = left ? 0 : 1;
        *o++ = n & 0xff; *o++ = n >> 8;
        *o++ = ~n & 0xff; *o++ = (uint16_t)~n >> 8;
        for (uint16_t i = 0; i < n; i++) {
            uint8_t v;
            if (x == 0) v = 0;                                     /* each row: no filter */
            else v = rgba[((size_t)y * w + (x - 1) / 3) * 4 + (x - 1) % 3];
            if (++x == row) { x = 0; y++; }
            *o++ = v;
            a = (a + v) % 65521; b = (b + a) % 65521;
        }
    }
    be32(o, (b << 16) | a); o += 4;

    FILE *f = fopen(path, "wb");
    if (!f) { free(z); return 0; }
    static const uint8_t sig[8] = { 137, 'P', 'N', 'G', 13, 10, 26, 10 };
    uint8_t ihdr[13];
    be32(ihdr, (uint32_t)w); be32(ihdr + 4, (uint32_t)h);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;   /* 8 bits, RGB */
    int ok = fwrite(sig, 1, 8, f) == 8
          && chunk(f, "IHDR", ihdr, 13)
          && chunk(f, "IDAT", z, (uint32_t)(o - z))
          && chunk(f, "IEND", NULL, 0);
    free(z);
    if (fclose(f) != 0) ok = 0;
    if (!ok) remove(path);
    return ok;
}
