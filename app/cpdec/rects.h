/* rects.h - collects changed 16x16 blocks, given line by line, into a few rectangles that are cheap to copy.
 * One rectangle around everything copied 75% of the screen when 32% had changed. Units: blocks. */
#define RMAX   24               /* CPDEC_RECTS */
#define RWASTE 4                /* unchanged blocks worth copying along to save one more call */

/* the run x0..x1 (x1 not included) of line y joins a rectangle that reaches down to it, if little is wasted, or starts one */
static int rects_add(int *r, int n, int x0, int x1, int y)
{
    int i, best = -1, least = 0x7fffffff;
    for (i = 0; i < n; i++) {
        int *q = r + 4 * i, a = q[0] < x0 ? q[0] : x0, b = q[2] > x1 ? q[2] : x1, w;
        /* what the joined one covers beyond the two pieces */
        w = (b - a) * (y + 1 - q[1]) - (q[2] - q[0]) * (q[3] - q[1]) - (x1 - x0);
        if (w < least) { least = w; best = i; }
    }
    if (best < 0 || (least > RWASTE && n < RMAX)) {
        r[4 * n] = x0; r[4 * n + 1] = y; r[4 * n + 2] = x1; r[4 * n + 3] = y + 1;
        return n + 1;
    }
    r += 4 * best;
    if (x0 < r[0]) r[0] = x0;
    if (x1 > r[2]) r[2] = x1;
    r[3] = y + 1;
    return n;
}
