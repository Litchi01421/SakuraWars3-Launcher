#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* raw -> 24bpp BMP; fmt: 21=A8R8G8B8 22=X8R8G8B8 23=R5G6B5 25=A1R5G5B5 26=A4R4G4B4 */
int main(int argc, char** argv)
{
    FILE* f; FILE* o;
    int w, h, pitch, fmt, x, y, rowsz;
    unsigned char* buf; unsigned char* row;
    if (argc < 6) { fprintf(stderr, "usage: raw2bmp in.raw out.bmp w h pitch [fmt]\n"); return 2; }
    w = atoi(argv[3]); h = atoi(argv[4]); pitch = atoi(argv[5]);
    fmt = (argc > 6) ? atoi(argv[6]) : 23;
    f = fopen(argv[1], "rb"); if (!f) { perror("in"); return 1; }
    buf = (unsigned char*)malloc((size_t)pitch * h);
    if (!buf || fread(buf, 1, (size_t)pitch * h, f) != (size_t)pitch * h) { fprintf(stderr, "short read\n"); return 1; }
    fclose(f);
    rowsz = (w * 3 + 3) & ~3;
    o = fopen(argv[2], "wb"); if (!o) { perror("out"); return 1; }
    {
        unsigned char hdr[54];
        int filesize = 54 + rowsz * h;
        memset(hdr, 0, 54);
        hdr[0] = 'B'; hdr[1] = 'M';
        memcpy(hdr + 2, &filesize, 4);
        hdr[10] = 54;
        hdr[14] = 40;
        memcpy(hdr + 18, &w, 4);
        memcpy(hdr + 22, &h, 4);
        hdr[26] = 1;
        hdr[28] = 24;
        memcpy(hdr + 34, &rowsz, 4);
        fwrite(hdr, 1, 54, o);
    }
    row = (unsigned char*)malloc(rowsz);
    for (y = h - 1; y >= 0; y--) {
        unsigned char* src = buf + (size_t)pitch * y;
        memset(row, 0, rowsz);
        for (x = 0; x < w; x++) {
            unsigned r, g, b;
            if (fmt == 23) {
                unsigned short p = *(unsigned short*)(src + x * 2);
                r = (p >> 11) & 0x1F; g = (p >> 5) & 0x3F; b = p & 0x1F;
                r = r * 255 / 31; g = g * 255 / 63; b = b * 255 / 31;
            } else if (fmt == 21 || fmt == 22) {
                unsigned p = *(unsigned*)(src + x * 4);
                b = p & 0xFF; g = (p >> 8) & 0xFF; r = (p >> 16) & 0xFF;
            } else if (fmt == 25) {
                unsigned short p = *(unsigned short*)(src + x * 2);
                r = ((p >> 10) & 0x1F) * 255 / 31; g = ((p >> 5) & 0x1F) * 255 / 31; b = (p & 0x1F) * 255 / 31;
            } else {
                unsigned short p = *(unsigned short*)(src + x * 2);
                r = ((p >> 8) & 0xF) * 17; g = ((p >> 4) & 0xF) * 17; b = (p & 0xF) * 17;
            }
            row[x * 3 + 0] = (unsigned char)b;
            row[x * 3 + 1] = (unsigned char)g;
            row[x * 3 + 2] = (unsigned char)r;
        }
        fwrite(row, 1, rowsz, o);
    }
    fclose(o);
    return 0;
}
