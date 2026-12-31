/*
 * ui - the app's own pages, drawn with the pictures and the font of the unit's stock apps.
 *
 * They are read from the unit at run time (\Storage Card\skin, \Storage Card\font); nothing of them is in this repo. The skin is the one
 * chosen in the unit's settings, and so is the language: Korean when the unit is set to it, English otherwise. A picture that is missing is replaced by a plain area, so the page always works.
 * At the bottom is the stock status bar (time, Bluetooth, mute): statusbar.dll of the unit draws it, all stock apps share its state.
 * Window thread only.
 */
#ifndef UI_H
#define UI_H
#include <windows.h>
#include "ui_text.h"

typedef struct {
    const WCHAR *main, *sub;        /* what is going on, and what to do about it */
    const WCHAR *label, *value;     /* a line below, e.g. the dongle's name; value NULL or "" = none */
    const WCHAR *pin;               /* NULL or "" = none */
    const WCHAR *note;              /* in the title line, NULL = none */
    int busy;                       /* the Bluetooth sign moves */
    int buttons, pressed;           /* 1 = the two buttons, 2 = one wide button; the one under the finger, -1 = none */
    const WCHAR *wide;              /* text of the wide one */
} ui_page_t;

void ui_paint(HDC dc, const RECT *dirty, const ui_page_t *p);
int  ui_hit(int x, int y);          /* button at this place, -1 = none */
void ui_iconRect(RECT *r);          /* what changes while busy, every UI_STEP_MS */
void ui_buttonRect(int i, RECT *r);
int  ui_barChanged(void);           /* the time or a sign in the status bar is not as drawn. Ask now and then */
void ui_barRect(RECT *r);
void ui_free(void);                 /* the page is not needed for now */
const WCHAR *ui_s(int id);          /* a text in the unit's language */
void ui_language(int id);           /* changed in the settings just now, numbers as kronos has them: 0 = Korean, 1 = English */
void ui_skin(int id);               /* likewise: 0 = A, 1 = B, 2 = C */
#define UI_STEP_MS 400

#endif
