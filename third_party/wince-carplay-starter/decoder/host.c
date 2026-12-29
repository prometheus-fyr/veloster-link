/* host: the decoder on your computer. host FILE.h264 [OUT.yuv]
 * Prints how many pictures came out and their checksum (the play264 sample writes the same one into its report), and writes them if you like. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "h264sw.h"
#include "picsum.h"
int main(int argc, char **argv) {
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : 0, *o = argc > 2 ? fopen(argv[2], "wb") : 0; long n, i, s = -1; unsigned char *d; void *mem = 0; H264 *h; int pics = 0, errs = 0, r, y; unsigned sum = 2166136261u;
    if (!f) { fprintf(stderr, "host FILE.h264 [OUT.yuv]\n"); return 2; }
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f);
    d = calloc(1, n + 4096); if (!d || fread(d, 1, n, f) != (size_t)n) return 2;
    if (posix_memalign(&mem, 64, h264_need(800, 480))) return 2;
    h = h264_open(mem, 800, 480); h264_single(h);
    for (i = 0; i <= n; i++) {
        if (i < n && !(i + 3 <= n && !d[i] && !d[i + 1] && d[i + 2] == 1)) continue;              /* between two start codes is one NAL unit */
        if (s >= 0) {
            long e = i; while (e > s && !d[e - 1]) e--;
            r = h264_nal(h, d + s, (int)(e - s));
            if (r < 0) errs++;
            if (r == 1) {
                const H264Pic *p = h264_pic(h); pics++; sum = picsum(sum, p);
                if (o) { for (y = 0; y < p->h; y++) fwrite(p->y + y * p->stride, 1, p->w, o); for (y = 0; y < p->h / 2; y++) fwrite(p->u + y * p->cstride, 1, p->w / 2, o); for (y = 0; y < p->h / 2; y++) fwrite(p->v + y * p->cstride, 1, p->w / 2, o); }
            }
        }
        if (i == n) break;
        s = i + 3; i += 2;
    }
    if (o) fclose(o);
    printf("%d pictures, %d errors, checksum 0x%08x\n", pics, errs, sum);
    return errs != 0 || !pics;
}
