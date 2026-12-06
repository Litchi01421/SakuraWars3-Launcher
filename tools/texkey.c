/* texkey.c - compute the runtime hdpack key for a texdump raw file.
 *
 * usage: texkey <raw> <pitch> <height> [u0 v0 u1 v1]
 *
 * key = FNV1a(raw bytes, pitch*height) combined with the quantised UV rect,
 * exactly as hook.c HdLookup() / hdpack.exe do:
 *     h = Fnv1a(raw, pitch*h)
 *     q[4] = round(u,v * 4096)
 *     key = Fnv1a(q, 16) ^ (h * 16777619),  key &= 0x7fffffff
 */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

static unsigned int Fnv1a(const void* p, size_t n)
{
    const unsigned char* b = (const unsigned char*)p;
    unsigned int h = 2166136261u;
    size_t i;
    for (i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}

int main(int argc, char** argv)
{
    FILE* f;
    int pitch, height;
    size_t sz;
    unsigned char* raw;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    int q[4];
    unsigned int h;
    if (argc < 4) { fprintf(stderr, "usage: texkey <raw> <pitch> <height> [u0 v0 u1 v1]\n"); return 2; }
    pitch = atoi(argv[2]);
    height = atoi(argv[3]);
    if (argc >= 8) { u0 = (float)atof(argv[4]); v0 = (float)atof(argv[5]); u1 = (float)atof(argv[6]); v1 = (float)atof(argv[7]); }
    if (pitch <= 0 || height <= 0) return 2;
    sz = (size_t)pitch * (size_t)height;
    raw = (unsigned char*)malloc(sz);
    if (!raw) return 1;
    f = fopen(argv[1], "rb");
    if (!f) { perror("raw"); free(raw); return 1; }
    if (fread(raw, 1, sz, f) != sz) { fprintf(stderr, "short read\n"); fclose(f); free(raw); return 1; }
    fclose(f);
    h = Fnv1a(raw, sz);
    free(raw);
    q[0] = (int)floor(u0 * 4096.0f + 0.5f);
    q[1] = (int)floor(v0 * 4096.0f + 0.5f);
    q[2] = (int)floor(u1 * 4096.0f + 0.5f);
    q[3] = (int)floor(v1 * 4096.0f + 0.5f);
    h = Fnv1a(q, sizeof(q)) ^ (h * 16777619u);
    printf("%08x\n", (unsigned int)(h & 0x7fffffff));
    return 0;
}
