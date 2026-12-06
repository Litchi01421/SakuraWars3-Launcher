/* bmp2hd.c - convert a BMP into the HD tile format used by hook.c LoadHdRaw:
 *   uint32 width, uint32 height, then BGRA rows top-down.
 *
 * usage: bmp2hd <in.bmp> <out.raw>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned int rd32(const unsigned char* p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

int main(int argc, char** argv)
{
    FILE* f;
    FILE* o;
    unsigned char hdr[54];
    unsigned int off;
    int w, h, bpp, rowsz, y, x;
    unsigned char* row;
    unsigned int dims[2];
    if (argc < 3) { fprintf(stderr, "usage: bmp2hd <in.bmp> <out.raw>\n"); return 2; }
    f = fopen(argv[1], "rb");
    if (!f) { perror("in"); return 1; }
    if (fread(hdr, 1, 54, f) != 54) { fclose(f); return 1; }
    off = rd32(hdr + 10);
    w = (int)rd32(hdr + 18);
    h = (int)rd32(hdr + 22);
    bpp = (int)(hdr[28] | (hdr[29] << 8));
    if (w <= 0 || h <= 0 || (bpp != 24 && bpp != 32)) { fprintf(stderr, "bad bmp %dx%d bpp=%d\n", w, h, bpp); fclose(f); return 1; }
    rowsz = ((w * bpp / 8) + 3) & ~3;
    row = (unsigned char*)malloc(rowsz);
    if (!row) { fclose(f); return 1; }
    fseek(f, (long)off, SEEK_SET);
    o = fopen(argv[2], "wb");
    if (!o) { perror("out"); fclose(f); free(row); return 1; }
    dims[0] = (unsigned int)w;
    dims[1] = (unsigned int)h;
    fwrite(dims, 8, 1, o);
    /* BMP rows are bottom-up: walk the file backwards, emit top-down */
    {
        long base = (long)off;
        for (y = h - 1; y >= 0; y--) {
            fseek(f, base + (long)y * rowsz, SEEK_SET);
            if (fread(row, 1, rowsz, f) != (size_t)rowsz) break;
            for (x = 0; x < w; x++) {
                unsigned char b, g, r, a;
                if (bpp == 24) { b = row[x * 3 + 0]; g = row[x * 3 + 1]; r = row[x * 3 + 2]; a = 255; }
                else { b = row[x * 4 + 0]; g = row[x * 4 + 1]; r = row[x * 4 + 2]; a = row[x * 4 + 3]; }
                fputc(b, o); fputc(g, o); fputc(r, o); fputc(a, o);
            }
        }
    }
    fclose(o);
    fclose(f);
    free(row);
    printf("%s %dx%d -> %s\n", argv[1], w, h, argv[2]);
    return 0;
}
