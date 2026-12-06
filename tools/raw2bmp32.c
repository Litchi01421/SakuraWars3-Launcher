/* raw2bmp32.c - texdump raw -> 32bpp BMP keeping the alpha channel.
 *
 * usage: raw2bmp32 <in.raw> <out.bmp> <w> <h> <pitch> <fmt>
 *   fmt: 21=A8R8G8B8 22=X8R8G8B8 23=R5G6B5 25=A1R5G5B5 26=A4R4G4B4
 *
 * The HD-tile pipeline needs alpha (glyph edges, sprite masks), so unlike
 * raw2bmp.c this keeps a real alpha plane instead of forcing 24bpp.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char** argv)
{
    FILE* f;
    FILE* o;
    int w, h, pitch, fmt, x, y, rowsz;
    unsigned char* buf;
    unsigned char* row;
    if (argc < 7) { fprintf(stderr, "usage: raw2bmp32 in.raw out.bmp w h pitch fmt\n"); return 2; }
    w = atoi(argv[3]); h = atoi(argv[4]); pitch = atoi(argv[5]); fmt = atoi(argv[6]);
    if (w <= 0 || h <= 0 || pitch <= 0) return 2;
    f = fopen(argv[1], "rb");
    if (!f) { perror("in"); return 1; }
    buf = (unsigned char*)malloc((size_t)pitch * h);
    if (!buf || fread(buf, 1, (size_t)pitch * h, f) != (size_t)pitch * h) { fprintf(stderr, "short read\n"); fclose(f); return 1; }
    fclose(f);
    rowsz = w * 4;
    o = fopen(argv[2], "wb");
    if (!o) { perror("out"); fclose(f); free(buf); return 1; }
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
        hdr[28] = 32;
        memcpy(hdr + 34, &rowsz, 4);
        fwrite(hdr, 1, 54, o);
    }
    row = (unsigned char*)malloc(rowsz);
    for (y = h - 1; y >= 0; y--) {
        unsigned char* src = buf + (size_t)pitch * y;
        for (x = 0; x < w; x++) {
            unsigned r, g, b, a = 255;
            if (fmt == 23) {
                unsigned short p = *(unsigned short*)(src + x * 2);
                r = (p >> 11) & 0x1F; g = (p >> 5) & 0x3F; b = p & 0x1F;
                r = r * 255 / 31; g = g * 255 / 63; b = b * 255 / 31;
            } else if (fmt == 21 || fmt == 22) {
                unsigned p = *(unsigned*)(src + x * 4);
                b = p & 0xFF; g = (p >> 8) & 0xFF; r = (p >> 16) & 0xFF;
                a = (p >> 24) & 0xFF;
                if (fmt == 22) a = 255;
            } else if (fmt == 25) {
                unsigned short p = *(unsigned short*)(src + x * 2);
                r = ((p >> 10) & 0x1F) * 255 / 31;
                g = ((p >> 5) & 0x1F) * 255 / 31;
                b = (p & 0x1F) * 255 / 31;
                a = (p & 0x8000) ? 255 : 0;
            } else { /* 26 = A4R4G4B4 */
                unsigned short p = *(unsigned short*)(src + x * 2);
                a = ((p >> 12) & 0x0F) * 17;
                r = ((p >> 8) & 0x0F) * 17;
                g = ((p >> 4) & 0x0F) * 17;
                b = (p & 0x0F) * 17;
            }
            row[x * 4 + 0] = (unsigned char)b;
            row[x * 4 + 1] = (unsigned char)g;
            row[x * 4 + 2] = (unsigned char)r;
            row[x * 4 + 3] = (unsigned char)a;
        }
        fwrite(row, 1, rowsz, o);
    }
    fclose(o);
    free(row);
    free(buf);
    return 0;
}
