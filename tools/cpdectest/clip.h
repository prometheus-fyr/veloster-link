/* clip.h - reading the test clips (make_clips.py) from the folder of the program. Used by cpdectest, itetest and reartest. */
#ifndef CLIP_H
#define CLIP_H
static unsigned char *load(const WCHAR *name, const WCHAR *ext, int *len)
{
    WCHAR p[MAX_PATH + 40]; int i, cut = -1; HANDLE f; DWORD n, got = 0; unsigned char *b = NULL;
    GetModuleFileName(NULL, p, MAX_PATH);
    for (i = 0; p[i]; i++) if (p[i] == L'\\') cut = i;
    lstrcpy(p + cut + 1, name); lstrcat(p, ext);
    f = CreateFile(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    n = GetFileSize(f, NULL);
    if (n && n < 16 * 1024 * 1024) b = (unsigned char *)VirtualAlloc(NULL, n + CPDEC_PAD, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (b && (!ReadFile(f, b, n, &got, NULL) || got != n)) { VirtualFree(b, 0, MEM_RELEASE); b = NULL; }
    CloseHandle(f);
    *len = (int)n;
    return b;
}

/* length of the first picture in p: up to the start code after its slice (one slice per picture) */
static int picture(const unsigned char *p, int n)
{
    int i, seen = 0;
    for (i = 0; i + 3 < n; i++)
        if (!p[i] && !p[i + 1] && p[i + 2] == 1) {
            if (seen) return i > 0 && !p[i - 1] ? i - 1 : i;
            if ((p[i + 3] & 31) == 5 || (p[i + 3] & 31) == 1) seen = 1;
            i += 3;
        }
    return n;
}
#endif
