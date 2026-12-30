/* cpdec_load.c - see cpdec_load.h. */
#include "cpdec_load.h"
#include "../cplink/cplog.h"

static HMODULE tryLoad(const WCHAR *path)
{
    HMODULE m;
    if (GetFileAttributes(path) == 0xFFFFFFFF) return NULL;
    m = LoadLibrary(path);
    if (!m) cplog("cpdec: %ls is there but does not load, err=%u", path, (unsigned)GetLastError());
    else cplog("cpdec: loaded %ls", path);
    return m;
}

int cpdec_load(cpdec_api_t *a)
{
    WCHAR p[MAX_PATH + 16]; int i, cut = -1; HMODULE m = NULL;
    memset(a, 0, sizeof(*a));
    if (GetModuleFileName(NULL, p, MAX_PATH) > 0) {
        for (i = 0; p[i]; i++) if (p[i] == L'\\') cut = i;
        /* Windows CE goes by the file name alone: while cpview has its cpdec.dll open, loading "cpdec.dll" from anywhere
         * gives that one again. A test brings its own under another name. */
        lstrcpy(p + cut + 1, L"cpdec_t.dll");
        m = tryLoad(p);
        lstrcpy(p + cut + 1, L"cpdec.dll");
        if (!m) m = tryLoad(p);
    }
    if (!m) m = tryLoad(L"\\Storage Card\\cpdec.dll");
    if (!m) m = tryLoad(L"\\MD\\cpdec.dll");
    if (!m) { cplog("cpdec: no cpdec.dll"); return 0; }
#define GET(f) (*(FARPROC *)&a->f = GetProcAddress(m, TEXT("cpdec_") TEXT(#f))) != NULL
    if (GET(abi) && GET(need) && GET(open) && GET(decode) && GET(size) && GET(update) && GET(forget) && GET(pic) && GET(sum) && GET(mended)
        && a->abi() == CPDEC_ABI) return 1;
#undef GET
    cplog("cpdec: wrong version of the DLL");
    FreeLibrary(m);
    return 0;
}

void *cpdec_create(const cpdec_api_t *a, int w, int h)
{
    unsigned n = a->need(w, h);
    void *mem = VirtualAlloc(NULL, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);   /* page aligned, zeroed */
    void *d = mem ? a->open(mem, w, h) : NULL;
    cplog("cpdec: decoder %dx%d, %u KB %s", w, h, n / 1024, d ? "ok" : "FAILED");
    return d;
}
