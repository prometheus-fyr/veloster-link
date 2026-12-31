/* ui.c - see ui.h. Laid out for 800x480, the only screen there is. */
#define UI_TEXT_TABLE
#include "ui.h"
#ifndef UI_ROOT                     /* tools/uiview draws the same pages on a PC */
#define UI_ROOT   L"\\Storage Card\\"
#define UI_CHOICE L"\\Storage Card2\\DATA\\info\\skin_type_db.dat"      /* one byte, as kronos reads it: 1 = B, 2 = C, else A */
#define UI_LANG   L"\\Storage Card2\\DATA\\KRONOS\\LanguageID.cfg"        /* a DWORD: 0 = Korean */
#endif

#define W 800
#define H 480
#define TITLE_H 62
#define BAR_Y   440                 /* where statusbar.dll draws */
#define BTN_Y   378
#define BTN_END BAR_Y
#define ICON    164
#define ICON_X  56
#define ICON_Y  138
#define TEXT_X  256
#define KEY     RGB(0, 255, 255)    /* see-through in the stock pictures */

enum { P_BG, P_B1, P_B1P, P_B2, P_B2P, P_I0, P_I1, P_I2, P_I3, P_LINE, PICS };
static const WCHAR *const g_file[PICS] = {
    L"common\\bg\\bg_av.bmp", L"common\\btn\\soft_btn_two_01_n.bmp", L"common\\btn\\soft_btn_two_01_p.bmp",
    L"common\\btn\\soft_btn_two_02_n.bmp", L"common\\btn\\soft_btn_two_02_p.bmp", L"bt\\others\\ico_bluet_00.bmp",
    L"bt\\others\\ico_bluet_01.bmp", L"bt\\others\\ico_bluet_02.bmp", L"bt\\others\\ico_bluet_03.bmp", L"common\\btn\\list_line_496.bmp" };
/* the stock apps' text colours differ by skin: title, main, sub, value, button, button pressed */
static const COLORREF g_col[3][6] = {
    { RGB(255, 255, 255), RGB(255, 255, 255), RGB(170, 190, 210), RGB(90, 200, 255), RGB(255, 255, 255), RGB(120, 210, 255) },
    { RGB(255, 255, 255), RGB(255, 255, 255), RGB(200, 215, 235), RGB(255, 225, 120), RGB(25, 35, 55), RGB(255, 255, 255) },
    { RGB(60, 35, 10), RGB(45, 25, 5), RGB(90, 60, 25), RGB(150, 60, 0), RGB(255, 255, 255), RGB(45, 25, 5) } };

static HBITMAP g_pic[PICS];
static SIZE  g_size[PICS];
static HFONT g_big, g_mid, g_small;
typedef int (*barDraw_t)(HDC); typedef const BYTE *(*barState_t)(void);
static barDraw_t g_barDraw;
static barState_t g_barState;
static BYTE  g_barWas[44];          /* its state when it was drawn */
static int   g_ox, g_oy;           /* the part of the page being drawn starts here */
static int   g_skin = -1, g_lang = -1, g_loaded, g_fontIn;      /* -1 = not read yet */

static HFONT font(int h)
{
    LOGFONT f;
    memset(&f, 0, sizeof(f));
    f.lfHeight = -h; f.lfCharSet = DEFAULT_CHARSET; f.lfQuality = ANTIALIASED_QUALITY;
    lstrcpy(f.lfFaceName, L"HDBa1");                 /* the stock apps' font; without it the system takes its own */
    return CreateFontIndirect(&f);
}

/* the first n bytes of a settings file of the unit, or dflt */
static int setting(const WCHAR *path, DWORD n, int dflt)
{
    DWORD v = 0, got = 0; HANDLE f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return dflt;
    if (!ReadFile(f, &v, n, &got, NULL) || got != n) v = (DWORD)dflt;
    CloseHandle(f);
    return (int)v;
}

void ui_language(int id) { g_lang = id; }
void ui_skin(int id) { if (id != g_skin) { ui_free(); g_skin = id >= 0 && id < 3 ? id : 0; } }

const WCHAR *ui_s(int id)
{
    if (g_lang < 0) g_lang = setting(UI_LANG, 4, 0);
    return g_text[id][g_lang != 0];
}

/* a stock .bmp: 1, 4, 8 or 24 bits, not packed. NULL if it is anything else */
static HBITMAP loadBmp(const WCHAR *path, SIZE *z)
{
    struct { BITMAPINFOHEADER h; RGBQUAD pal[256]; } bi; BYTE fh[14]; DWORD n, off, size; void *bits = NULL; HBITMAP b = NULL; int c;
    HANDLE f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    memset(&bi, 0, sizeof(bi));
    if (ReadFile(f, fh, 14, &n, NULL) && n == 14 && fh[0] == 'B' && fh[1] == 'M' && ReadFile(f, &bi.h, sizeof(bi.h), &n, NULL) && n == sizeof(bi.h)
        && bi.h.biSize == sizeof(bi.h) && bi.h.biCompression == BI_RGB && bi.h.biWidth > 0 && bi.h.biWidth <= W && bi.h.biHeight > 0 && bi.h.biHeight <= H
        && (bi.h.biBitCount == 1 || bi.h.biBitCount == 4 || bi.h.biBitCount == 8 || bi.h.biBitCount == 24)) {
        c = bi.h.biBitCount == 24 ? 0 : bi.h.biClrUsed && bi.h.biClrUsed < 1u << bi.h.biBitCount ? (int)bi.h.biClrUsed : 1 << bi.h.biBitCount;
        off = fh[10] | fh[11] << 8 | fh[12] << 16 | (DWORD)fh[13] << 24;
        size = (DWORD)((bi.h.biWidth * bi.h.biBitCount + 31) / 32 * 4 * bi.h.biHeight);
        bi.h.biSizeImage = size; bi.h.biClrImportant = 0;
        if ((!c || (ReadFile(f, bi.pal, c * sizeof(RGBQUAD), &n, NULL) && n == c * sizeof(RGBQUAD)))
            && SetFilePointer(f, (LONG)off, NULL, FILE_BEGIN) == off && (b = CreateDIBSection(NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0)) != NULL
            && (!bits || !ReadFile(f, bits, size, &n, NULL) || n != size)) { DeleteObject(b); b = NULL; }
    }
    CloseHandle(f);
    z->cx = bi.h.biWidth; z->cy = bi.h.biHeight;
    return b;
}

/* the library stays in once it is there; without it the bar is just dark */
static void bar(HDC dc)
{
    static int tried = 0; HINSTANCE m;
    if (!tried) {
        tried = 1;
        m = LoadLibrary(UI_ROOT L"System\\statusbar.dll");
        if (m) { g_barDraw = (barDraw_t)GetProcAddress(m, L"STATUSBAR_Draw"); g_barState = (barState_t)GetProcAddress(m, L"STATUSBAR_GetState"); }
    }
    if (g_barState) memcpy(g_barWas, g_barState(), sizeof(g_barWas));
    if (g_barDraw) g_barDraw(dc);
}

static void load(HDC dc)
{
    WCHAR path[128]; HDC from, to; SIZE z; HBITMAP src; HGDIOBJ o1, o2; int i;
    if (g_loaded) return;
    g_loaded = 1;
    if (g_skin < 0) { g_skin = setting(UI_CHOICE, 1, 0); if (g_skin < 0 || g_skin > 2) g_skin = 0; }
    if (!g_fontIn) { g_fontIn = 1; AddFontResource(UI_ROOT L"font\\HDBa1.ttf"); }
    if (!g_big) { g_big = font(32); g_mid = font(23); g_small = font(19); }
    from = CreateCompatibleDC(dc); to = CreateCompatibleDC(dc);
    for (i = 0; i < PICS && from && to; i++) {
        lstrcpy(path, UI_ROOT L"skin\\type_a\\"); path[lstrlen(path) - 2] = (WCHAR)(L'a' + g_skin);
        lstrcat(path, g_file[i]);
        if ((src = loadBmp(path, &z)) == NULL) continue;
        /* in the screen's own format: quicker to draw, and the see-through colour stays exact */
        if ((g_pic[i] = CreateCompatibleBitmap(dc, z.cx, z.cy)) != NULL) {
            g_size[i] = z;
            o1 = SelectObject(from, src); o2 = SelectObject(to, g_pic[i]);
            BitBlt(to, 0, 0, z.cx, z.cy, from, 0, 0, SRCCOPY);
            SelectObject(from, o1); SelectObject(to, o2);
        }
        DeleteObject(src);
    }
    if (from) DeleteDC(from);
    if (to) DeleteDC(to);
}

void ui_free(void)
{
    int i;
    if (!g_loaded) return;
    for (i = 0; i < PICS; i++) if (g_pic[i]) { DeleteObject(g_pic[i]); g_pic[i] = NULL; }
    g_loaded = 0;
}

static void area(HDC dc, int x, int y, int w, int h, COLORREF c)
{
    RECT r; HBRUSH b = CreateSolidBrush(c);
    x -= g_ox; y -= g_oy;
    r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    FillRect(dc, &r, b); DeleteObject(b);
}

static int pic(HDC dc, int i, int x, int y)
{
    HDC m; HGDIOBJ o;
    if (!g_pic[i] || (m = CreateCompatibleDC(dc)) == NULL) return 0;
    o = SelectObject(m, g_pic[i]); x -= g_ox; y -= g_oy;
    if (i == P_BG) BitBlt(dc, x, y, g_size[i].cx, g_size[i].cy, m, 0, 0, SRCCOPY);
    else TransparentImage(dc, x, y, g_size[i].cx, g_size[i].cy, m, 0, 0, g_size[i].cx, g_size[i].cy, KEY);
    SelectObject(m, o); DeleteDC(m);
    return 1;
}

/* the two halves as one button: the gap between them is covered with a piece of the left one */
static void seam(HDC dc, int i)
{
    HDC m; HGDIOBJ o;
    if (!g_pic[i] || (m = CreateCompatibleDC(dc)) == NULL) return;
    o = SelectObject(m, g_pic[i]);
    TransparentImage(dc, 386 - g_ox, BTN_Y - g_oy, 30, g_size[i].cy, m, 350, 0, 30, g_size[i].cy, KEY);
    SelectObject(m, o); DeleteDC(m);
}

static int text(HDC dc, HFONT f, COLORREF c, int x, int y, int w, int h, UINT how, const WCHAR *s)
{
    RECT r; SIZE z; HGDIOBJ o;
    if (!s || !*s) return 0;
    x -= g_ox; y -= g_oy;
    r.left = x; r.top = y; r.right = x + w; r.bottom = y + h;
    o = SelectObject(dc, f); SetTextColor(dc, c);
    DrawText(dc, s, -1, &r, how | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    z.cx = 0; GetTextExtentPoint32(dc, s, lstrlen(s), &z);
    SelectObject(dc, o);
    return z.cx;
}

void ui_iconRect(RECT *r) { r->left = ICON_X; r->top = ICON_Y; r->right = ICON_X + ICON; r->bottom = ICON_Y + ICON; }
void ui_buttonRect(int i, RECT *r) { r->left = i ? 401 : 0; r->right = i ? W : 401; r->top = BTN_Y; r->bottom = BTN_END; }
void ui_barRect(RECT *r) { r->left = 0; r->right = W; r->top = BAR_Y; r->bottom = H; }
int  ui_barChanged(void) { return g_barState && memcmp(g_barWas, g_barState(), sizeof(g_barWas)) != 0; }

int ui_hit(int x, int y)
{
    if (y < BTN_Y || y >= BTN_END || x < 0 || x >= W) return -1;
    return x >= 401;
}

static void draw(HDC dc, const ui_page_t *p)
{
    const COLORREF *c = g_col[g_skin]; RECT r; int i, w;
    if (!pic(dc, P_BG, 0, 0)) { area(dc, 0, 0, W, H, RGB(8, 12, 24)); area(dc, 0, TITLE_H - 2, W, 1, RGB(60, 90, 130)); c = g_col[0]; }
    text(dc, g_mid, c[0], 24, 0, 310, TITLE_H - 2, DT_LEFT, L"CarPlay / Android Auto");
    pic(dc, p->busy ? P_I0 + (int)(GetTickCount() / UI_STEP_MS % 4) : P_I0, ICON_X, ICON_Y);
    text(dc, g_big, c[1], TEXT_X, 130, W - TEXT_X - 10, 46, DT_LEFT, p->main);
    text(dc, g_mid, c[2], TEXT_X, 178, W - TEXT_X - 10, 34, DT_LEFT, p->sub);
    if (p->value && *p->value) {
        if (!pic(dc, P_LINE, TEXT_X, 226)) area(dc, TEXT_X, 226, 496, 1, c[2]);
        w = text(dc, g_mid, c[2], TEXT_X, 238, 300, 34, DT_LEFT, p->label);
        text(dc, g_mid, c[3], TEXT_X + w + 20, 238, W - TEXT_X - w - 30, 34, DT_LEFT, p->value);
    }
    if (p->pin && *p->pin) {
        w = text(dc, g_mid, c[2], TEXT_X, 274, 300, 44, DT_LEFT, ui_s(L_PIN));
        text(dc, g_big, c[3], TEXT_X + w + 20, 274, W - TEXT_X - w - 30, 44, DT_LEFT, p->pin);
    }
    text(dc, g_small, c[0], 340, 0, W - 340 - 20, TITLE_H - 2, DT_RIGHT, p->note);
    area(dc, 0, BAR_Y, W, H - BAR_Y, RGB(0, 0, 0));
    for (i = 0; p->buttons && i < 2; i++) {
        int down = p->buttons == 2 ? p->pressed >= 0 : p->pressed == i;
        ui_buttonRect(i, &r);
        if (!pic(dc, (i ? P_B2 : P_B1) + down, r.left, r.top))
            area(dc, r.left + 1, r.top, r.right - r.left - 2, r.bottom - r.top, down ? RGB(20, 70, 130) : RGB(50, 50, 55));
        if (p->buttons == 2) { if (!i) continue; seam(dc, P_B1 + down); r.left = 0; }
        text(dc, g_mid, g_pic[(i ? P_B2 : P_B1) + down] ? c[4 + down] : RGB(255, 255, 255), r.left, r.top, r.right - r.left, r.bottom - r.top, DT_CENTER,
             p->buttons == 2 ? p->wide : ui_s(i ? B_PAIR : B_CONNECT));
    }
}

/* put together out of sight first, so nothing flickers */
void ui_paint(HDC dc, const RECT *d, const ui_page_t *p)
{
    int w = d->right - d->left, h = d->bottom - d->top; HDC m; HBITMAP b; HGDIOBJ o;
    if (w <= 0 || h <= 0) return;
    load(dc);
    m = CreateCompatibleDC(dc); b = m ? CreateCompatibleBitmap(dc, w, h) : NULL;
    if (b) {
        o = SelectObject(m, b);
        g_ox = d->left; g_oy = d->top;
        SetBkMode(m, TRANSPARENT);
        draw(m, p);
        if (!d->left && !d->top && d->bottom > BAR_Y) bar(m);      /* it draws in the page's own coordinates */
        g_ox = g_oy = 0;
        BitBlt(dc, d->left, d->top, w, h, m, 0, 0, SRCCOPY);
        SelectObject(m, o); DeleteObject(b);
        if ((d->left || d->top) && d->bottom > BAR_Y) bar(dc);
    } else { SetBkMode(dc, TRANSPARENT); draw(dc, p); bar(dc); }
    if (m) DeleteDC(m);
}
