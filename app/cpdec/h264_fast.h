/* h264_fast.h - quicker versions of two functions of third_party's h264sw.c, bit for bit the same result. build.sh puts them
 * in front of the originals in a copy of that file; third_party itself stays as it is.
 * i8: 8x8 intra prediction. Each diagonal direction has only 13 to 22 different values: work them out once and copy lines.
 * plane: gradients, four pixels at a time as long as a line stays within 0..255. */
#define E3(a, b, c) (((a) + 2 * (b) + (c) + 2) >> 2)
#define E2(a, b) (((a) + (b) + 1) >> 1)
#define ROW8(y, s) do { const u8 *s_ = (s); u32 a_ = ld32(s_), b_ = ld32(s_ + 4); *(u32 *)(d + (y) * st) = a_; *(u32 *)(d + (y) * st + 4) = b_; } while (0)

NI void i8(u8 *d, int st, const u8 *T0, const u8 *L0, int mode, int av, int tr) {      /* av: 1 left 2 top 4 corner, tr: top right there */
    u8 e[8 + 1 + 16 + 2]; u8 *q = e + 8, *T = q + 1, L[8 + 2], s[24], z[16]; int i, y; u32 v;   /* q[0] corner, q[1..16] top, q[-1..-8] left */
    if (av & 2) {
        T[0] = av & 4 ? E3(T0[-1], T0[0], T0[1]) : (3 * T0[0] + T0[1] + 2) >> 2;
        for (i = 1; i < 7; i++) T[i] = E3(T0[i - 1], T0[i], T0[i + 1]);
        T[7] = E3(T0[6], T0[7], tr ? T0[8] : T0[7]);
        if (mode == 3 || mode == 7) {                                                   /* only these look to the right */
            if (tr) { for (i = 8; i < 15; i++) T[i] = E3(T0[i - 1], T0[i], T0[i + 1]); T[15] = (T0[14] + 3 * T0[15] + 2) >> 2; }
            else for (i = 8; i < 16; i++) T[i] = T0[7];
        }
    }
    if (av & 1) {
        L[0] = av & 4 ? E3(T0[-1], L0[0], L0[1]) : (3 * L0[0] + L0[1] + 2) >> 2;
        for (i = 1; i < 7; i++) L[i] = E3(L0[i - 1], L0[i], L0[i + 1]);
        L[7] = (L0[6] + 3 * L0[7] + 2) >> 2;
        if (mode >= 4 && mode <= 6) for (i = 0; i < 8; i++) q[-1 - i] = L[i];
    }
    if (av & 4) q[0] = (av & 3) == 3 ? E3(L0[0], T0[-1], T0[0]) : av & 2 ? (3 * T0[-1] + T0[0] + 2) >> 2 : av & 1 ? (3 * T0[-1] + L0[0] + 2) >> 2 : T0[-1];
    switch (mode) {
    case 0: for (y = 0; y < 8; y++) ROW8(y, T); break;
    case 1: for (y = 0; y < 8; y++) *(u32 *)(d + y * st) = *(u32 *)(d + y * st + 4) = L[y] * 0x01010101u; break;
    case 2: { int n = 0; if (av & 2) for (i = 0; i < 8; i++) n += T[i]; if (av & 1) for (i = 0; i < 8; i++) n += L[i];
        n = (av & 3) == 3 ? (n + 8) >> 4 : av & 3 ? (n + 4) >> 3 : 128; v = n * 0x01010101u;
        for (y = 0; y < 8; y++) *(u32 *)(d + y * st) = *(u32 *)(d + y * st + 4) = v; break; }
    case 3: for (i = 0; i < 14; i++) s[i] = E3(T[i], T[i + 1], T[i + 2]); s[14] = (T[14] + 3 * T[15] + 2) >> 2;
        for (y = 0; y < 8; y++) ROW8(y, s + y); break;
    case 4: for (i = -7; i < 8; i++) s[7 + i] = E3(q[i - 1], q[i], q[i + 1]);
        for (y = 0; y < 8; y++) ROW8(y, s + 7 - y); break;
    case 5: for (i = 0; i < 8; i++) { s[3 + i] = E2(q[i], q[i + 1]); z[3 + i] = E3(q[i - 1], q[i], q[i + 1]); }         /* s: even lines, z: odd ones */
        for (i = 1; i < 4; i++) { s[3 - i] = E3(q[-2 * i], q[1 - 2 * i], q[2 - 2 * i]); z[3 - i] = E3(q[-2 * i - 1], q[-2 * i], q[1 - 2 * i]); }
        for (y = 0; y < 4; y++) { ROW8(2 * y, s + 3 - y); ROW8(2 * y + 1, z + 3 - y); } break;
    case 6: for (i = 0; i < 8; i++) { s[14 - 2 * i] = E2(q[-i], q[-i - 1]); s[15 - 2 * i] = E3(q[1 - i], q[-i], q[-i - 1]); }
        for (i = 2; i < 8; i++) s[14 + i] = E3(q[i], q[i - 1], q[i - 2]);
        for (y = 0; y < 8; y++) ROW8(y, s + 14 - 2 * y); break;
    case 7: for (i = 0; i < 11; i++) { s[i] = E2(T[i], T[i + 1]); z[i] = E3(T[i], T[i + 1], T[i + 2]); }
        for (y = 0; y < 4; y++) { ROW8(2 * y, s + y); ROW8(2 * y + 1, z + y); } break;
    default: L[8] = L[7]; for (i = 0; i < 7; i++) { s[2 * i] = E2(L[i], L[i + 1]); s[2 * i + 1] = E3(L[i], L[i + 1], L[i + 2]); }
        for (i = 14; i < 22; i++) s[i] = L[7];
        for (y = 0; y < 8; y++) ROW8(y, s + 2 * y);
    }
}

NI void plane(u8 *d, int st, const u8 *T, int n) {                  /* n = 16 or 8, left column read from the picture */
    int i, x, y, h = 0, v = 0, a, b, c, m = n / 2, lf[16];
    KEEP(mff, 0x00ff00ff);
    for (i = 0; i < n; i++) lf[i] = d[i * st - 1];
    for (i = 1; i <= m; i++) { h += i * (T[m - 1 + i] - T[m - 1 - i]); v += i * (lf[m - 1 + i] - (m - 1 - i < 0 ? T[-1] : lf[m - 1 - i])); }
    if (n == 16) { b = (5 * h + 32) >> 6; c = (5 * v + 32) >> 6; } else { b = (34 * h + 32) >> 6; c = (34 * v + 32) >> 6; }
    a = 16 * (lf[n - 1] + T[n - 1]) + 16 - (m - 1) * (b + c);
    for (y = 0; y < n; y++, d += st, a += c) {
        int s = a, z = a + (n - 1) * b;                             /* a straight line: both ends inside = all inside */
        if (!((s | z) & ~8191)) {
            u32 p = (u32)s + ((u32)(s + 2 * b) << 16), o = p + (u32)b * 0x10001u, k = (u32)b * 0x40004u;
            for (x = 0; x < n; x += 4, p += k, o += k) *(u32 *)(d + x) = (p >> 5 & mff) | (o >> 5 & mff) << 8;
        } else for (x = 0; x < n; x++, s += b) d[x] = clp(s >> 5);
    }
}
#undef ROW8
