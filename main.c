/* ========================================================================
 * WORDPRO 64 - a distraction-free word processor for the Nintendo 64
 * ------------------------------------------------------------------------
 * Built on libdragon (https://libdragon.dev / https://n64.dev).
 * Runs on real N64 hardware, N64-compatible consoles such as the
 * ModRetro M64, and accurate emulators (ares recommended).
 *
 * Design goals:
 *   - Nothing on screen but your words and the tools to make them.
 *   - Text entry with a stock controller via an on-screen keyboard.
 *   - Documents persist in cartridge EEPROM: no OS, no file dialogs,
 *     no notifications. Power on and write.
 *
 * Controls (editor):
 *   D-Pad / Stick   move the key selector
 *   A               type the selected key
 *   B               rub out (backspace, hold to repeat)
 *   Z               space (hold to repeat)
 *   L               shift  (abc <-> ABC)
 *   R               cycle key pages (abc / ABC / 123)
 *   C buttons       move the text cursor
 *   Start           menu (save, load, themes, word count, help)
 *
 * MIT licensed. Write something good.
 * ===================================================================== */

#include <libdragon.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---------- screen grid ------------------------------------------------
 * The built-in libdragon font is 8x8. With CRT-safe margins the visible
 * page is a 36 x 28 character grid at 320x240.                           */

#define CELL        8
#define MARGIN_X    16
#define MARGIN_Y    8
#define GRID_COLS   36                      /* (320 - 2*16) / 8 */
#define GRID_ROWS   28                      /* (240 - 2*8)  / 8 */

#define STATUS_ROW      0
#define EDIT_TOP_ROW    2
#define HINT_ROW        (GRID_ROWS - 1)     /* 27          */
#define OSK_HEADER_ROW  (GRID_ROWS - 6)     /* 22          */
#define OSK_KEYS_ROW    (GRID_ROWS - 5)     /* 23..26      */

#define TEXT_COLS   GRID_COLS

/* ---------- UI state ---------------------------------------------------- */

typedef enum { MODE_EDIT, MODE_MENU, MODE_HELP } ui_mode_t;

static ui_mode_t mode = MODE_EDIT;

static bool osk_visible = true;
static int  osk_page = 0;                   /* 0 abc, 1 ABC, 2 123 */
static int  osk_row  = 0;                   /* 0..3 (3 = special row) */
static int  osk_col  = 0;                   /* 0..9 */

enum {
    MI_SAVE, MI_LOAD, MI_NEW, MI_COUNT,
    MI_THEME, MI_OSK, MI_HELP, MI_CLOSE, MI_MAX
};
static int  menu_sel    = 0;
static bool confirm_new = false;

static int edit_rows(void)
{
    return osk_visible ? (OSK_HEADER_ROW - EDIT_TOP_ROW)   /* 20 rows */
                       : (HINT_ROW - EDIT_TOP_ROW);        /* 25 rows */
}

/* ---------- frame clock & status line ----------------------------------- */

static int  frame           = 0;
static int  last_edit_frame = -1000;

static char status_msg[64];
static int  status_frames = 0;

static void status(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(status_msg, sizeof status_msg, fmt, ap);
    va_end(ap);
    status_frames = 150;
}

/* ---------- palette ------------------------------------------------------
 * Two quiet themes. "Paper": warm off-white page with ink text, easy on a
 * CRT. "Ink": the same page after dark.                                   */

typedef struct {
    uint32_t bg, ink, dim, bar_bg, bar_fg, panel, sel_bg, sel_fg;
} palette_t;

static palette_t pal;
static int theme_id = 0;                    /* 0 = Paper, 1 = Ink */

static void apply_theme(void)
{
    if (theme_id == 0) {
        pal.bg     = graphics_make_color(0xEA, 0xE6, 0xDA, 0xFF);
        pal.ink    = graphics_make_color(0x26, 0x24, 0x20, 0xFF);
        pal.dim    = graphics_make_color(0x8A, 0x84, 0x76, 0xFF);
        pal.bar_bg = graphics_make_color(0x26, 0x24, 0x20, 0xFF);
        pal.bar_fg = graphics_make_color(0xEA, 0xE6, 0xDA, 0xFF);
        pal.panel  = graphics_make_color(0xDC, 0xD6, 0xC5, 0xFF);
        pal.sel_bg = graphics_make_color(0x26, 0x24, 0x20, 0xFF);
        pal.sel_fg = graphics_make_color(0xEA, 0xE6, 0xDA, 0xFF);
    } else {
        pal.bg     = graphics_make_color(0x14, 0x16, 0x1B, 0xFF);
        pal.ink    = graphics_make_color(0xD6, 0xD2, 0xC6, 0xFF);
        pal.dim    = graphics_make_color(0x70, 0x72, 0x78, 0xFF);
        pal.bar_bg = graphics_make_color(0x2E, 0x33, 0x3D, 0xFF);
        pal.bar_fg = graphics_make_color(0xD6, 0xD2, 0xC6, 0xFF);
        pal.panel  = graphics_make_color(0x1D, 0x20, 0x27, 0xFF);
        pal.sel_bg = graphics_make_color(0xD6, 0xD2, 0xC6, 0xFF);
        pal.sel_fg = graphics_make_color(0x14, 0x16, 0x1B, 0xFF);
    }
}

/* ---------- document -----------------------------------------------------
 * One document, held in a flat buffer with '\n' line breaks. Capacity is
 * dictated by the cartridge: a 16 kbit EEPROM is 2048 bytes, eepfs keeps
 * one 8-byte block for its signature, and our save header uses 8 bytes -
 * leaving 2032 characters of pure text.                                   */

#define DOC_CAP     2032
#define SAVE_MAGIC  0x57503634u             /* "WP64" */

typedef struct {
    uint32_t magic;
    uint16_t length;
    uint8_t  theme;
    uint8_t  reserved;
    char     text[DOC_CAP];
} doc_save_t;

_Static_assert(sizeof(doc_save_t) == 2040,
               "save record must fill a 16kbit EEPROM minus one block");

static char doc[DOC_CAP];
static int  doc_len  = 0;
static int  cursor   = 0;                   /* insertion point, 0..doc_len */
static bool dirty    = false;
static int  top_line = 0;                   /* first visible visual line   */

static void insert_char(char ch)
{
    if (doc_len >= DOC_CAP) {
        status("Page is full - %d characters", DOC_CAP);
        return;
    }
    memmove(doc + cursor + 1, doc + cursor, doc_len - cursor);
    doc[cursor++] = ch;
    doc_len++;
    dirty = true;
    last_edit_frame = frame;
}

static void backspace(void)
{
    if (cursor == 0)
        return;
    memmove(doc + cursor - 1, doc + cursor, doc_len - cursor);
    cursor--;
    doc_len--;
    dirty = true;
    last_edit_frame = frame;
}

static int word_count(void)
{
    int words = 0;
    bool in_word = false;
    for (int i = 0; i < doc_len; i++) {
        if (doc[i] == ' ' || doc[i] == '\n') {
            in_word = false;
        } else if (!in_word) {
            in_word = true;
            words++;
        }
    }
    return words;
}

/* ---------- layout: word wrap into visual lines --------------------------
 * The document is reflowed into "visual lines" every frame (a 2 KB scan
 * is nothing to the VR4300). Each visual line records where it starts,
 * how many characters it shows, and how many it consumes - the consumed
 * count includes the '\n' or the space swallowed by a soft wrap.          */

typedef struct {
    uint16_t start;
    uint8_t  vis;
    uint8_t  cons;
} vline_t;

static vline_t vlines[DOC_CAP + 2];
static int     vline_count = 1;

static void layout_reflow(void)
{
    vline_count = 0;
    int s = 0;
    while (s <= doc_len) {
        int i = s;
        int last_space = -1;
        vline_t ln = { (uint16_t)s, 0, 0 };
        bool emitted = false;

        while (i < doc_len) {
            char ch = doc[i];
            if (ch == '\n') {
                ln.vis  = (uint8_t)(i - s);
                ln.cons = (uint8_t)(i - s + 1);
                emitted = true;
                break;
            }
            if (i - s == TEXT_COLS) {
                if (last_space >= 0) {              /* wrap at the space  */
                    ln.vis  = (uint8_t)(last_space - s);
                    ln.cons = (uint8_t)(last_space - s + 1);
                } else {                            /* one long word      */
                    ln.vis  = TEXT_COLS;
                    ln.cons = TEXT_COLS;
                }
                emitted = true;
                break;
            }
            if (ch == ' ')
                last_space = i;
            i++;
        }

        if (!emitted) {                             /* ran off the end    */
            ln.vis  = (uint8_t)(doc_len - s);
            ln.cons = ln.vis;
            vlines[vline_count++] = ln;
            break;
        }

        vlines[vline_count++] = ln;
        s += ln.cons;
    }

    if (vline_count == 0) {
        vlines[0] = (vline_t){ 0, 0, 0 };
        vline_count = 1;
    }
}

static void cursor_rowcol(int c, int *row, int *col)
{
    for (int i = 0; i < vline_count; i++) {
        int end = vlines[i].start + vlines[i].cons;
        if (c < end || i == vline_count - 1) {
            int cc = c - vlines[i].start;
            if (cc < 0) cc = 0;
            if (cc > vlines[i].vis) cc = vlines[i].vis;
            *row = i;
            *col = cc;
            return;
        }
    }
    *row = 0;
    *col = 0;
}

static void cursor_vertical(int dir)
{
    int r, c;
    cursor_rowcol(cursor, &r, &c);
    int t = r + dir;
    if (t < 0 || t >= vline_count)
        return;
    int maxc = vlines[t].vis;
    /* On a soft-wrapped line, the column just past the last character
       already belongs to the next visual line. */
    if (t < vline_count - 1 && vlines[t].cons == vlines[t].vis && maxc > 0)
        maxc--;
    if (c > maxc)
        c = maxc;
    cursor = vlines[t].start + c;
}

static void ensure_cursor_visible(void)
{
    int r, c;
    cursor_rowcol(cursor, &r, &c);
    int rows = edit_rows();
    if (r < top_line)
        top_line = r;
    if (r >= top_line + rows)
        top_line = r - rows + 1;
    int max_top = vline_count - rows;
    if (max_top < 0) max_top = 0;
    if (top_line > max_top) top_line = max_top;
    if (top_line < 0) top_line = 0;
}

/* ---------- storage: cartridge EEPROM ------------------------------------ */

static bool       eeprom_ok = false;
static doc_save_t save_rec;

static void save_doc(void)
{
    if (!eeprom_ok) {
        status("No EEPROM - saving unavailable");
        return;
    }
    memset(&save_rec, 0, sizeof save_rec);
    save_rec.magic  = SAVE_MAGIC;
    save_rec.length = (uint16_t)doc_len;
    save_rec.theme  = (uint8_t)theme_id;
    memcpy(save_rec.text, doc, doc_len);
    if (eepfs_write("/doc.bin", &save_rec, sizeof save_rec) == EEPFS_ESUCCESS) {
        dirty = false;
        status("Saved - %d characters", doc_len);
    } else {
        status("Save failed");
    }
}

static bool load_doc(bool announce)
{
    if (!eeprom_ok) {
        if (announce) status("No EEPROM - nothing to load");
        return false;
    }
    if (eepfs_read("/doc.bin", &save_rec, sizeof save_rec) != EEPFS_ESUCCESS) {
        if (announce) status("Load failed");
        return false;
    }
    if (save_rec.magic != SAVE_MAGIC || save_rec.length > DOC_CAP) {
        if (announce) status("No saved document yet");
        return false;
    }
    doc_len = save_rec.length;
    memcpy(doc, save_rec.text, doc_len);
    if (cursor > doc_len)
        cursor = doc_len;
    theme_id = save_rec.theme ? 1 : 0;
    apply_theme();
    dirty = false;
    if (announce) status("Loaded - %d characters", doc_len);
    return true;
}

static void init_storage(void)
{
    if (eeprom_present() != EEPROM_16K)
        return;
    static const eepfs_entry_t files[] = {
        { "/doc.bin", sizeof(doc_save_t) },
    };
    if (eepfs_init(files, 1) != EEPFS_ESUCCESS)
        return;
    if (!eepfs_verify_signature())
        eepfs_wipe();                       /* first boot: claim the chip */
    eeprom_ok = true;
}

/* ---------- on-screen keyboard ------------------------------------------- */

static const char osk_chars[3][3][11] = {
    { "abcdefghij", "klmnopqrst", "uvwxyz,.'-" },
    { "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ!?\"-" },
    { "1234567890", "@#$%&()+=*", "/\\:;<>_~^|" },
};

static const char *osk_special[3]        = { "SPACE", "ENTER", "DELETE" };
static const int   osk_special_anchor[3] = { 1, 5, 8 };

static int osk_special_index(void)
{
    return (osk_col * 3) / 10;              /* 0-3 -> 0, 4-6 -> 1, 7-9 -> 2 */
}

static void osk_activate(void)
{
    if (osk_row < 3) {
        insert_char(osk_chars[osk_page][osk_row][osk_col]);
        return;
    }
    switch (osk_special_index()) {
        case 0: insert_char(' ');  break;
        case 1: insert_char('\n'); break;
        case 2: backspace();       break;
    }
}

/* ---------- input: press-and-hold key repeat ----------------------------- */

typedef struct { int frames; } repeat_t;

static bool repeat_fire(repeat_t *r, bool held_now)
{
    if (!held_now) {
        r->frames = 0;
        return false;
    }
    r->frames++;
    if (r->frames == 1) return true;        /* fire on the initial press  */
    if (r->frames < 18) return false;       /* then wait...               */
    return ((r->frames - 18) % 4) == 0;     /* ...and repeat briskly      */
}

static repeat_t rep_up, rep_down, rep_left, rep_right;
static repeat_t rep_b, rep_z, rep_cu, rep_cd, rep_cl, rep_cr;

typedef struct {
    joypad_buttons_t down;
    joypad_buttons_t held;
    bool up, dn, lf, rt;                    /* d-pad or analog stick      */
} pad_t;

/* ---------- update: one handler per mode --------------------------------- */

static void update_edit(const pad_t *p)
{
    if (p->down.start) {
        mode = MODE_MENU;
        menu_sel = 0;
        confirm_new = false;
        return;
    }

    if (repeat_fire(&rep_b, p->held.b)) backspace();
    if (repeat_fire(&rep_z, p->held.z)) insert_char(' ');

    if (repeat_fire(&rep_cl, p->held.c_left)  && cursor > 0)       cursor--;
    if (repeat_fire(&rep_cr, p->held.c_right) && cursor < doc_len) cursor++;
    if (repeat_fire(&rep_cu, p->held.c_up))   cursor_vertical(-1);
    if (repeat_fire(&rep_cd, p->held.c_down)) cursor_vertical(+1);

    if (osk_visible) {
        if (p->down.l) osk_page = (osk_page == 1) ? 0 : 1;
        if (p->down.r) osk_page = (osk_page + 1) % 3;

        if (repeat_fire(&rep_up,   p->up)) osk_row = (osk_row + 3) % 4;
        if (repeat_fire(&rep_down, p->dn)) osk_row = (osk_row + 1) % 4;
        if (repeat_fire(&rep_left, p->lf)) {
            if (osk_row < 3)
                osk_col = (osk_col + 9) % 10;
            else
                osk_col = osk_special_anchor[(osk_special_index() + 2) % 3];
        }
        if (repeat_fire(&rep_right, p->rt)) {
            if (osk_row < 3)
                osk_col = (osk_col + 1) % 10;
            else
                osk_col = osk_special_anchor[(osk_special_index() + 1) % 3];
        }
        if (p->down.a) osk_activate();
    } else {
        /* Reading mode: the whole pad moves the cursor. */
        if (repeat_fire(&rep_left,  p->lf) && cursor > 0)       cursor--;
        if (repeat_fire(&rep_right, p->rt) && cursor < doc_len) cursor++;
        if (repeat_fire(&rep_up,    p->up)) cursor_vertical(-1);
        if (repeat_fire(&rep_down,  p->dn)) cursor_vertical(+1);
    }
}

static void update_menu(const pad_t *p)
{
    if (p->down.b || p->down.start) {
        mode = MODE_EDIT;
        confirm_new = false;
        return;
    }
    if (repeat_fire(&rep_up, p->up)) {
        menu_sel = (menu_sel + MI_MAX - 1) % MI_MAX;
        confirm_new = false;
    }
    if (repeat_fire(&rep_down, p->dn)) {
        menu_sel = (menu_sel + 1) % MI_MAX;
        confirm_new = false;
    }
    if (!p->down.a)
        return;

    switch (menu_sel) {
        case MI_SAVE:
            save_doc();
            mode = MODE_EDIT;
            break;
        case MI_LOAD:
            load_doc(true);
            mode = MODE_EDIT;
            break;
        case MI_NEW:
            if (!confirm_new) {
                confirm_new = true;
            } else {
                doc_len = 0;
                cursor = 0;
                top_line = 0;
                dirty = false;
                confirm_new = false;
                status("A fresh page");
                mode = MODE_EDIT;
            }
            break;
        case MI_COUNT:
            status("%d words - %d/%d characters",
                   word_count(), doc_len, DOC_CAP);
            mode = MODE_EDIT;
            break;
        case MI_THEME:
            theme_id ^= 1;
            apply_theme();
            break;
        case MI_OSK:
            osk_visible = !osk_visible;
            break;
        case MI_HELP:
            mode = MODE_HELP;
            break;
        case MI_CLOSE:
            mode = MODE_EDIT;
            break;
    }
}

static void update_help(const pad_t *p)
{
    if (p->down.a || p->down.b || p->down.start)
        mode = MODE_EDIT;
}

/* ---------- drawing ------------------------------------------------------ */

static surface_t *disp;

static int px(int col) { return MARGIN_X + col * CELL; }
static int py(int row) { return MARGIN_Y + row * CELL; }

static void cells_fill(int col, int row, int w, int h, uint32_t color)
{
    graphics_draw_box(disp, px(col), py(row), w * CELL, h * CELL, color);
}

static void cells_text(int col, int row, const char *s, uint32_t color)
{
    graphics_set_color(color, 0);
    graphics_draw_text(disp, px(col), py(row), s);
}

static void cells_char(int col, int row, char ch, uint32_t color)
{
    graphics_set_color(color, 0);
    graphics_draw_character(disp, px(col), py(row), ch);
}

static void cells_text_center(int row, const char *s, uint32_t color)
{
    int col = (GRID_COLS - (int)strlen(s)) / 2;
    if (col < 0) col = 0;
    cells_text(col, row, s, color);
}

static void render_status(void)
{
    graphics_draw_box(disp, 0, 0, 320, MARGIN_Y + CELL + 2, pal.bar_bg);
    if (status_frames > 0) {
        cells_text_center(STATUS_ROW, status_msg, pal.bar_fg);
        return;
    }
    char left[24];
    snprintf(left, sizeof left, "WORDPRO 64%s", dirty ? "*" : "");
    cells_text(0, STATUS_ROW, left, pal.bar_fg);

    char right[16];
    snprintf(right, sizeof right, "%4d/%d", doc_len, DOC_CAP);
    cells_text(GRID_COLS - (int)strlen(right), STATUS_ROW, right, pal.bar_fg);
}

static void render_editor(void)
{
    int rows = edit_rows();
    int crow, ccol;
    cursor_rowcol(cursor, &crow, &ccol);

    char line[TEXT_COLS + 1];
    for (int r = 0; r < rows; r++) {
        int li = top_line + r;
        if (li >= vline_count)
            break;
        int n = vlines[li].vis;
        if (n > 0) {
            memcpy(line, doc + vlines[li].start, n);
            line[n] = '\0';
            cells_text(0, EDIT_TOP_ROW + r, line, pal.ink);
        }
    }

    /* Block cursor: steady while typing, blinking when you pause. */
    bool show = ((frame - last_edit_frame) < 30) || (((frame / 20) % 2) == 0);
    if (mode == MODE_EDIT && show
        && crow >= top_line && crow < top_line + rows) {
        int cy = EDIT_TOP_ROW + (crow - top_line);
        cells_fill(ccol, cy, 1, 1, pal.sel_bg);
        if (ccol < vlines[crow].vis)
            cells_char(ccol, cy, doc[vlines[crow].start + ccol], pal.sel_fg);
    }
}

static void render_osk(void)
{
    int panel_y = py(OSK_HEADER_ROW) - 3;
    graphics_draw_box(disp, 0, panel_y, 320, 240 - panel_y, pal.panel);
    graphics_draw_box(disp, 0, panel_y, 320, 1, pal.dim);

    /* Page tabs and shift hints */
    static const char *tabs[3] = { "abc", "ABC", "123" };
    for (int t = 0; t < 3; t++) {
        int col = 1 + t * 5;
        if (t == osk_page) {
            cells_fill(col - 1, OSK_HEADER_ROW, 5, 1, pal.sel_bg);
            cells_text(col, OSK_HEADER_ROW, tabs[t], pal.sel_fg);
        } else {
            cells_text(col, OSK_HEADER_ROW, tabs[t], pal.dim);
        }
    }
    cells_text(GRID_COLS - 12, OSK_HEADER_ROW, "L=Aa  R=More", pal.dim);

    /* Character keys */
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 10; c++) {
            int col = 3 + c * 3;
            int row = OSK_KEYS_ROW + r;
            if (osk_row == r && osk_col == c) {
                cells_fill(col, row, 3, 1, pal.sel_bg);
                cells_char(col + 1, row, osk_chars[osk_page][r][c], pal.sel_fg);
            } else {
                cells_char(col + 1, row, osk_chars[osk_page][r][c], pal.ink);
            }
        }
    }

    /* Special keys */
    for (int i = 0; i < 3; i++) {
        int col  = 3 + i * 10;
        int row  = OSK_KEYS_ROW + 3;
        int tcol = col + (10 - (int)strlen(osk_special[i])) / 2;
        if (osk_row == 3 && osk_special_index() == i) {
            cells_fill(col, row, 10, 1, pal.sel_bg);
            cells_text(tcol, row, osk_special[i], pal.sel_fg);
        } else {
            cells_text(tcol, row, osk_special[i], pal.dim);
        }
    }
}

static void render_menu(void)
{
    const int w = 22, h = MI_MAX + 3;
    const int col0 = (GRID_COLS - w) / 2;
    const int row0 = 5;

    graphics_draw_box(disp, px(col0) - 4, py(row0) - 4,
                      w * CELL + 8, h * CELL + 8, pal.ink);
    graphics_draw_box(disp, px(col0) - 2, py(row0) - 2,
                      w * CELL + 4, h * CELL + 4, pal.panel);

    cells_text_center(row0, "- MENU -", pal.ink);

    char label[32];
    for (int i = 0; i < MI_MAX; i++) {
        switch (i) {
            case MI_SAVE:  snprintf(label, sizeof label, "Save document"); break;
            case MI_LOAD:  snprintf(label, sizeof label, "Load document"); break;
            case MI_NEW:
                snprintf(label, sizeof label, "%s",
                         confirm_new ? "Erase all? Press A" : "New document");
                break;
            case MI_COUNT: snprintf(label, sizeof label, "Word count"); break;
            case MI_THEME:
                snprintf(label, sizeof label, "Theme: %s",
                         theme_id ? "Ink" : "Paper");
                break;
            case MI_OSK:
                snprintf(label, sizeof label, "Keyboard: %s",
                         osk_visible ? "Shown" : "Hidden");
                break;
            case MI_HELP:  snprintf(label, sizeof label, "Help"); break;
            case MI_CLOSE: snprintf(label, sizeof label, "Close menu"); break;
        }
        int row = row0 + 2 + i;
        if (i == menu_sel) {
            cells_fill(col0, row, w, 1, pal.sel_bg);
            cells_text(col0 + 1, row, label, pal.sel_fg);
        } else {
            cells_text(col0 + 1, row, label, pal.ink);
        }
    }
}

static void render_help(void)
{
    static const char *lines[] = {
        "WRITING",
        " DPad or Stick  pick a key",
        " A              type it",
        " B              rub out",
        " Z              space",
        " L              Aa shift",
        " R              more symbols",
        "",
        "MOVING",
        " C buttons      move the cursor",
        "",
        "MENU  (Start)",
        " Save, load, themes, word count",
        "",
        "Your words live in cartridge",
        "EEPROM. Save before power off.",
    };
    cells_text_center(EDIT_TOP_ROW, "HOW TO USE WORDPRO 64", pal.ink);
    for (int i = 0; i < (int)(sizeof lines / sizeof lines[0]); i++)
        cells_text(1, EDIT_TOP_ROW + 2 + i, lines[i], pal.ink);
}

static void render_hint(void)
{
    const char *msg;
    switch (mode) {
        case MODE_MENU: msg = "DPad Choose   A Select   B Close";   break;
        case MODE_HELP: msg = "B Back";                             break;
        default:
            msg = osk_visible
                ? "A Type B Del Z Spc C Move St Menu"
                : "DPad/C Move  B Del  Z Spc  St Menu";
            break;
    }
    cells_text_center(HINT_ROW, msg, pal.dim);
}

/* ---------- main --------------------------------------------------------- */

int main(void)
{
    display_init(RESOLUTION_320x240, DEPTH_16_BPP, 2, GAMMA_NONE,
                 FILTERS_RESAMPLE);
    joypad_init();
    debug_init_isviewer();

    apply_theme();
    init_storage();

    if (!eeprom_ok)
        status("No 16k EEPROM - saving disabled");
    else if (load_doc(false))
        status("Welcome back - document loaded");
    else
        status("A blank page. Start opens the menu");
    cursor = doc_len;

    while (1) {
        frame++;
        if (status_frames > 0)
            status_frames--;

        joypad_poll();
        pad_t p;
        p.down = joypad_get_buttons_pressed(JOYPAD_PORT_1);
        p.held = joypad_get_buttons_held(JOYPAD_PORT_1);
        joypad_inputs_t in = joypad_get_inputs(JOYPAD_PORT_1);
        p.up = p.held.d_up    || in.stick_y >  35;
        p.dn = p.held.d_down  || in.stick_y < -35;
        p.lf = p.held.d_left  || in.stick_x < -35;
        p.rt = p.held.d_right || in.stick_x >  35;

        layout_reflow();
        switch (mode) {
            case MODE_EDIT: update_edit(&p); break;
            case MODE_MENU: update_menu(&p); break;
            case MODE_HELP: update_help(&p); break;
        }
        layout_reflow();                    /* the doc may have changed   */
        ensure_cursor_visible();

        disp = display_get();
        graphics_fill_screen(disp, pal.bg);
        render_status();
        if (mode == MODE_HELP) {
            render_help();
        } else {
            render_editor();
            if (osk_visible)
                render_osk();
            if (mode == MODE_MENU)
                render_menu();
        }
        render_hint();
        display_show(disp);
    }
}
