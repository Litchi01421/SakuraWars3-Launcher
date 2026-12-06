/* up4.c - deterministic high quality upscaler (Lanczos-3) for 2D remaster tiles.
 * usage: up4 <in.bmp> <out.bmp> [scale]   (scale default 4)
 * BMP 24/32bpp in, 32bpp out. No external deps.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef struct { int w, h; unsigned char* px; } Img; /* RGBA8 */

static unsigned int rd32(const unsigned char* p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}
static unsigned int rd16(const unsigned char* p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }

static Img* LoadBmp(const char* path) {
    FILE* f = fopen(path, "rb");
    Img* im;
    unsigned char hdr[54];
    unsigned int off, hdrsz;
    int w, h, bpp, y;
    if (!f) { printf("open fail %s\n", path); return NULL; }
    if (fread(hdr, 1, 54, f) != 54) { fclose(f); return NULL; }
    if (hdr[0] != 'B' || hdr[1] != 'M') { printf("not bmp\n"); fclose(f); return NULL; }
    off = rd32(hdr + 10);
    hdrsz = rd32(hdr + 14);
    w = (int)rd32(hdr + 18);
    h = (int)rd32(hdr + 22);
    bpp = (int)rd16(hdr + 28);
    if (w <= 0 || h <= 0 || (bpp != 24 && bpp != 32)) { printf("unsupported bmp %dx%d %dbpp\n", w, h, bpp); fclose(f); return NULL; }
    im = (Img*)malloc(sizeof(Img));
    im->w = w; im->h = h;
    im->px = (unsigned char*)malloc((size_t)w * h * 4);
    fseek(f, (long)off, SEEK_SET);
    {
        int rowsz = ((w * bpp / 8) + 3) & ~3;
        unsigned char* row = (unsigned char*)malloc(rowsz);
        for (y = h - 1; y >= 0; y--) {
            int x;
            if (fread(row, 1, rowsz, f) != (size_t)rowsz) break;
            for (x = 0; x < w; x++) {
                unsigned char* d = im->px + ((size_t)y * w + x) * 4;
                if (bpp == 24) { d[0] = row[x * 3 + 2]; d[1] = row[x * 3 + 1]; d[2] = row[x * 3 + 0]; d[3] = 255; }
                else { d[0] = row[x * 4 + 2]; d[1] = row[x * 4 + 1]; d[2] = row[x * 4 + 0]; d[3] = row[x * 4 + 3]; }
            }
        }
        free(row);
    }
    fclose(f);
    (void)hdrsz;
    return im;
}

static void SaveBmp32(const char* path, Img* im) {
    FILE* f = fopen(path, "wb");
    unsigned char hdr[54];
    int y;
    if (!f) { printf("write fail %s\n", path); return; }
    memset(hdr, 0, 54);
    hdr[0] = 'B'; hdr[1] = 'M';
    {
        unsigned int datasz = (unsigned int)((size_t)im->w * im->h * 4);
        unsigned int filesz = 54 + datasz;
        hdr[2] = filesz & 0xff; hdr[3] = (filesz >> 8) & 0xff; hdr[4] = (filesz >> 16) & 0xff; hdr[5] = (filesz >> 24) & 0xff;
        hdr[10] = 54;
        hdr[14] = 40;
        hdr[18] = im->w & 0xff; hdr[19] = (im->w >> 8) & 0xff; hdr[20] = (im->w >> 16) & 0xff;
        hdr[22] = im->h & 0xff; hdr[23] = (im->h >> 8) & 0xff; hdr[24] = (im->h >> 16) & 0xff;
        hdr[26] = 1;
        hdr[28] = 32;
        hdr[34] = datasz & 0xff; hdr[35] = (datasz >> 8) & 0xff; hdr[36] = (datasz >> 16) & 0xff; hdr[37] = (datasz >> 24) & 0xff;
    }
    fwrite(hdr, 1, 54, f);
    for (y = im->h - 1; y >= 0; y--) {
        int x;
        for (x = 0; x < im->w; x++) {
            unsigned char* s = im->px + ((size_t)y * im->w + x) * 4;
            unsigned char bgra[4];
            bgra[0] = s[2]; bgra[1] = s[1]; bgra[2] = s[0]; bgra[3] = s[3];
            fwrite(bgra, 1, 4, f);
        }
    }
    fclose(f);
}

static double Sinc(double x) {
    if (x == 0.0) return 1.0;
    x *= 3.14159265358979323846;
    return sin(x) / x;
}
static double Lanczos3(double x) {
    if (x < 0) x = -x;
    if (x >= 3.0) return 0.0;
    return Sinc(x) * Sinc(x / 3.0);
}

/* separable resample; dst has dW x dH */
static void Resample(Img* src, Img* dst) {
    int x, y, c, k;
    double* tmp = (double*)malloc((size_t)dst->w * src->h * 4 * sizeof(double));
    double support = 3.0;
    double sx = (double)src->w / dst->w;
    double sy = (double)src->h / dst->h;

    /* horizontal */
    for (y = 0; y < src->h; y++) {
        for (x = 0; x < dst->w; x++) {
            double center = (x + 0.5) * sx - 0.5;
            int left = (int)floor(center - support) ;
            int right = (int)ceil(center + support);
            double sum[4] = { 0, 0, 0, 0 };
            double wsum = 0.0;
            for (k = left; k <= right; k++) {
                double wgt;
                int xx = k < 0 ? 0 : (k >= src->w ? src->w - 1 : k);
                wgt = Lanczos3((double)k - center);
                if (wgt == 0.0) continue;
                {
                    unsigned char* p = src->px + ((size_t)y * src->w + xx) * 4;
                    for (c = 0; c < 4; c++) sum[c] += wgt * p[c];
                }
                wsum += wgt;
            }
            if (wsum != 0.0) for (c = 0; c < 4; c++) sum[c] /= wsum;
            for (c = 0; c < 4; c++) tmp[(((size_t)y * dst->w + x) * 4) + c] = sum[c];
        }
    }
    /* vertical */
    for (y = 0; y < dst->h; y++) {
        double center = (y + 0.5) * sy - 0.5;
        int top = (int)floor(center - support);
        int bot = (int)ceil(center + support);
        for (x = 0; x < dst->w; x++) {
            double sum[4] = { 0, 0, 0, 0 };
            double wsum = 0.0;
            for (k = top; k <= bot; k++) {
                double wgt;
                int yy = k < 0 ? 0 : (k >= src->h ? src->h - 1 : k);
                wgt = Lanczos3((double)k - center);
                if (wgt == 0.0) continue;
                for (c = 0; c < 4; c++) sum[c] += wgt * tmp[(((size_t)yy * dst->w + x) * 4) + c];
                wsum += wgt;
            }
            if (wsum != 0.0) for (c = 0; c < 4; c++) sum[c] /= wsum;
            for (c = 0; c < 4; c++) {
                double v = sum[c];
                if (v < 0) v = 0;
                if (v > 255) v = 255;
                dst->px[(((size_t)y * dst->w + x) * 4) + c] = (unsigned char)(v + 0.5);
            }
        }
    }
    free(tmp);
}

/* 3x3 unsharp mask; restores edge crispness lost by resampling */
static void Unsharp(Img* im, double amount) {
    int x, y, c;
    unsigned char* tmp = (unsigned char*)malloc((size_t)im->w * im->h * 4);
    if (!tmp) return;
    memcpy(tmp, im->px, (size_t)im->w * im->h * 4);
    for (y = 0; y < im->h; y++) {
        for (x = 0; x < im->w; x++) {
            double blur[4] = { 0, 0, 0, 0 };
            int dx, dy, wsum = 0;
            for (dy = -1; dy <= 1; dy++) {
                int yy = y + dy;
                if (yy < 0) yy = 0;
                if (yy >= im->h) yy = im->h - 1;
                for (dx = -1; dx <= 1; dx++) {
                    int xx = x + dx, wgt;
                    if (xx < 0) xx = 0;
                    if (xx >= im->w) xx = im->w - 1;
                    wgt = (dx == 0 ? 2 : 1) * (dy == 0 ? 2 : 1);
                    for (c = 0; c < 3; c++) blur[c] += wgt * tmp[((size_t)yy * im->w + xx) * 4 + c];
                    wsum += wgt;
                }
            }
            for (c = 0; c < 3; c++) {
                double v = tmp[((size_t)y * im->w + x) * 4 + c];
                double b = blur[c] / wsum;
                double o = v + amount * (v - b);
                if (o < 0) o = 0;
                if (o > 255) o = 255;
                im->px[((size_t)y * im->w + x) * 4 + c] = (unsigned char)(o + 0.5);
            }
        }
    }
    free(tmp);
}

int main(int argc, char** argv) {
    Img *src, *dst;
    int scale = 4;
    double sharp = 0.55;
    if (argc < 3) { printf("usage: up4 <in.bmp> <out.bmp> [scale] [sharpen]\n"); return 1; }
    if (argc >= 4) scale = atoi(argv[3]);
    if (argc >= 5) sharp = atof(argv[4]);
    if (scale < 1 || scale > 8) scale = 4;
    src = LoadBmp(argv[1]);
    if (!src) return 1;
    dst = (Img*)malloc(sizeof(Img));
    dst->w = src->w * scale;
    dst->h = src->h * scale;
    dst->px = (unsigned char*)malloc((size_t)dst->w * dst->h * 4);
    printf("up4: %dx%d -> %dx%d (x%d, sharpen %.2f)\n", src->w, src->h, dst->w, dst->h, scale, sharp);
    Resample(src, dst);
    if (sharp > 0.0) Unsharp(dst, sharp);
    SaveBmp32(argv[2], dst);
    printf("wrote %s\n", argv[2]);
    free(src->px); free(src); free(dst->px); free(dst);
    return 0;
}
