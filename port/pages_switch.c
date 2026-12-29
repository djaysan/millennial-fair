/*
 * pages_switch.c: the pages a Switch program shows before its game starts, in RetroModLab's look (www.retromodlab.com): a
 * black bar with the name, squared cream paper, hard shadows, the small DS. It knows nothing of the game; its name,
 * version and credit are in app.h. The console draws them by its processor, so they need nothing of the game's renderer.
 *
 * In a title, *these words* are marked. In a text, a line that begins with "+ " or "- " has a green tick or a red cross.
 * The buttons are "A:Update|B:Not now", the main one first.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include <switch.h>

#include "app.h"

#define PAGE_LEAVE BIT(63)              /* of the keys: the system ends the program */
#define COLOUR(rgb) (0xFF000000u | ((rgb) >> 16 & 0xFF) | ((rgb) & 0xFF00) | ((rgb) & 0xFFu) << 16)
#define INK COLOUR(0x17130E)
#define CREAM COLOUR(0xFDF6E9)
#define GRID COLOUR(0xF2EBDF)
#define MUTED COLOUR(0x6D6357)
#define GHOST COLOUR(0xD9CFBF)
#define WHITE COLOUR(0xFFFFFF)
#define RED COLOUR(0xFF5B5B)
#define YELLOW COLOUR(0xFFC93C)
#define GREEN COLOUR(0x58C274)
#define BLUE COLOUR(0x57A4FF)
enum { W = 1280, H = 720, TOP = 72, FOOT = 668, LEFT = 72, RIGHT = 850, MASCOT = 952, SKY = 566 };

/* both under the SIL Open Font License, port/fonts */
#define FONT(name, file) \
    __asm__(".section .rodata\n.balign 16\n.global " #name "\n" #name ": .incbin \"" file "\"\n.global " #name "_end\n" \
            #name "_end:\n.previous\n"); \
    extern const u8 name[], name##_end[];
FONT(font_manrope, "port/fonts/Manrope.ttf")
FONT(font_pixels, "port/fonts/PressStart2P.ttf")

/* ---- the pixels, as in the site's main.js ---- */
static const char *const ds[] = {
    "..kkkkkkkkkkkkkkkkkkkkkkkk..",
    ".kwwwwwwwwwwwwwwwwwwwwwwwwk.",
    "kwwwwwwwwwwwwwwwwwwwwwwwwwwk",
    "kwwwwkkkkkkkkkkkkkkkkkkwwwwk",
    "kwgwwksssssssssssssssskwwgwk",
    "kwwwwksssssrrsrrsssssskwwwwk",
    "kwgwwkssssrrrrrrrssssskwwgwk",
    "kwwwwkssssrrrrrrrssssskwwwwk",
    "kwgwwksssssrrrrrsssssskwwgwk",
    "kwwwwkssssssrrrssssssskwwwwk",
    "kwgwwksssssssrsssssssskwwgwk",
    "kwwwwksssssssssssssssskwwwwk",
    "kwwwwkkkkkkkkkkkkkkkkkkwwwwk",
    "kwwwwwwwwwwwwwwwwwwwwwwwwwwk",
    ".kwwwwwwwwwwwwwwwwwwwwwwwwk.",
    "..kkkkkkkkkkkkkkkkkkkkkkkk..",
    "...kggggggggggggggggggggk...",
    "..kkkkkkkkkkkkkkkkkkkkkkkk..",
    ".kwwwwwwwwwwwwwwwwwwwwwwwwk.",
    "kwwwwwwwwkkkkkkkkkkwwwwwwwwk",
    "kwwwkwwwwksssssssskwwwwbwwwk",
    "kwwkkkwwwksssssssskwwwGwrwwk",
    "kwwwkwwwwksssssssskwwwwywwwk",
    "kwwwwwwwwksssssssskwwwwwwwwk",
    "kwwwwwwwwkkkkkkkkkkwwwwwwwwk",
    "kwwwwwwwwwwwwwwwwwwwgwgwwwwk",
    ".kwwwwwwwwwwwwwwwwwwwwwwwwk.",
    "..kkkkkkkkkkkkkkkkkkkkkkkk..",
    NULL
};
static const char *const cloud[] = {
    "........kkkk..............",
    "......kkwwwwkk...kkkk.....",
    ".....kwwwwwwwwk.kwwwwkk...",
    "...kkwwwwwwwwwwkwwwwwwwk..",
    "..kwwwwwwwwwwwwwwwwwwwwwk.",
    ".kwwwwwwwwwwwwwwwwwwwwwwwk",
    "kwwwwwwwwwwwwwwwwwwwwwwwwk",
    "kkkkkkkkkkkkkkkkkkkkkkkkkk",
    NULL
};
static const char *const hill[] = {
    "........kkkkkkkk........",
    "....kkkk........kkkk....",
    "kkkk................kkkk",
    NULL
};
static const char *const heart[] = {
    ".rr.rr.",
    "rrrrrrr",
    "rrrrrrr",
    ".rrrrr.",
    "..rrr..",
    "...r...",
    NULL
};
static const char *const dsicon[] = {
    ".kkkkkkkkk.",
    ".kwwwwwwwk.",
    ".kwssssswk.",
    ".kwssssswk.",
    ".kwssssswk.",
    ".kwwwwwwwk.",
    "..kkkkkkk..",
    ".kkkkkkkkk.",
    ".kwwwwwwwk.",
    ".kkwssswrk.",
    ".kwwssswbk.",
    ".kwwwwwwwk.",
    ".kkkkkkkkk.",
    NULL
};

static u32 colour_of(char c)
{
    switch (c) {
    case 'k': return INK;
    case 'w': return WHITE;
    case 'g': return COLOUR(0xB8B0A3);
    case 's': case 'b': return BLUE;
    case 'r': return RED;
    case 'y': return YELLOW;
    case 'G': return GREEN;
    default: return 0;
    }
}

/* ---- drawing: `to` is the page that is kept, or the picture that is shown ---- */
static u32 *to, wide;

static void dot(int x, int y, u32 colour, u32 a)
{
    u32 *p, out = 0xFF000000;
    int k;

    if (x < 0 || x >= W || y < 0 || y >= H || a == 0)
        return;
    p = &to[(u32)y * wide + (u32)x];
    if (a >= 255) {
        *p = colour;
        return;
    }
    for (k = 0; k < 24; k += 8)
        out |= (((colour >> k & 255) * a + (*p >> k & 255) * (255 - a)) / 255) << k;
    *p = out;
}

static void block(int x, int y, int w, int h, u32 colour)
{
    int i, j;

    w = x + w > W ? W - x : w;
    if (x < 0)
        w += x, x = 0;
    for (j = y < 0 ? 0 : y; j < y + h && j < H; j++)
        for (i = 0; i < w; i++)
            to[(u32)j * wide + (u32)(x + i)] = colour;
}

/* with round corners */
static void panel(int x, int y, int w, int h, int r, u32 colour)
{
    int i, j;

    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            float dx = i < r ? (float)(r - i) - .5f : i >= w - r ? (float)(i - w + r) + .5f : 0;
            float dy = j < r ? (float)(r - j) - .5f : j >= h - r ? (float)(j - h + r) + .5f : 0;
            float over = dx > 0 && dy > 0 ? sqrtf(dx * dx + dy * dy) - (float)r + .5f : 0;

            dot(x + i, y + j, colour, over <= 0 ? 255 : over >= 1 ? 0 : (u32)((1 - over) * 255));
        }
}

/* a line of ink around it and a hard shadow */
static void card(int x, int y, int w, int h, int r, u32 colour)
{
    panel(x + 5, y + 5, w, h, r, INK);
    panel(x, y, w, h, r, INK);
    panel(x + 3, y + 3, w - 6, h - 6, r - 3, colour);
}

/* `one`: 0, or a colour for all of it */
static void sprite(const char *const *rows, int x, int y, int scale, u32 one)
{
    int i, j;

    for (j = 0; rows[j]; j++)
        for (i = 0; rows[j][i]; i++)
            if (rows[j][i] != '.')
                block(x + i * scale, y + j * scale, scale, scale, one ? one : colour_of(rows[j][i]));
}

/* ---- letters ---- */
enum { TEXT, BOLD, PIXELS, SYSTEM, FACES };
static FT_Library ft;
static FT_Face face[FACES];

static FT_Face glyph(int style, int size, u32 c)
{
    FT_Face f = face[style];

    if (!f || FT_Get_Char_Index(f, c) == 0)
        f = face[SYSTEM];               /* a file's name can be in Japanese */
    return f && FT_Set_Pixel_Sizes(f, 0, (FT_UInt)size) == 0 && FT_Load_Char(f, c, FT_LOAD_RENDER) == 0 ? f : NULL;
}

/* one character of UTF-8, and on to the next */
static u32 letter(const char **s)
{
    const u8 *p = (const u8 *)*s;
    int more = *p >= 0xF0 ? 3 : *p >= 0xE0 ? 2 : *p >= 0xC0 ? 1 : 0;
    u32 c = more ? *p & (0x3F >> more) : *p;

    for (p++; more-- && (*p & 0xC0) == 0x80; p++)
        c = c << 6 | (*p & 0x3F);
    *s = (const char *)p;
    return c;
}

static int close_up(int style, int size) { return style == BOLD ? size / 24 : 0; }      /* as the site sets its titles */

/* up to one of `ends`, or all of it */
static int width_of(int style, int size, const char *s, const char *ends)
{
    int w = 0;

    while (*s && !strchr(ends, *s)) {
        FT_Face f = glyph(style, size, letter(&s));
        w += f ? (int)(f->glyph->advance.x >> 6) - close_up(style, size) : 0;
    }
    return w;
}

/* up to one of `ends`; what is behind it is returned in *s, and the place behind the last letter */
static int write_at(int x, int y, int style, int size, u32 colour, const char **s, const char *ends)
{
    while (**s && !strchr(ends, **s)) {
        FT_Face f = glyph(style, size, letter(s));
        u32 i, j;

        if (!f)
            continue;
        for (j = 0; j < f->glyph->bitmap.rows; j++)
            for (i = 0; i < f->glyph->bitmap.width; i++)
                dot(x + f->glyph->bitmap_left + (int)i, y - f->glyph->bitmap_top + (int)j, colour,
                    f->glyph->bitmap.buffer[j * (u32)f->glyph->bitmap.pitch + i]);
        x += (int)(f->glyph->advance.x >> 6) - close_up(style, size);
    }
    return x;
}

static int label(int x, int y, int style, int size, u32 colour, const char *s) { return write_at(x, y, style, size, colour, &s, ""); }

/* ---- a page: all that stands still is drawn once ---- */
static struct { char title[128], text[2048], keys[128], says[48]; double done; } page;
static u32 *still;
static int text_foot;
static struct { int x, w; } buttons[3];

static void draw_title(void)
{
    const char *s = page.title;
    int size = 50, x = LEFT, w;

    while (size > 30 && width_of(BOLD, size, page.title, "") > RIGHT - LEFT)
        size--;
    while (*s) {
        x = write_at(x, 164, BOLD, size, INK, &s, "*");
        if (*s == '*' && *++s) {
            w = width_of(BOLD, size, s, "*");
            card(x - 2, 164 - size, w + 28, size * 4 / 3 + 4, 12, page.done >= 0 ? BLUE : YELLOW);
            write_at(x + 12, 164, BOLD, size, INK, &s, "*");
            x += w + 28;
            s += *s == '*';
        }
    }
}

static void draw_text(void)
{
    static const char *const tick[] = { "......w", ".....ww", "w...ww.", "ww.ww..", ".www...", "..w....", NULL };
    static const char *const cross[] = { "ww..ww", ".wwww.", "..ww..", ".wwww.", "ww..ww", NULL };
    enum { SIZE = 25, LINE = 35 };
    const char *s = page.text;
    int y = 226, x = LEFT, from = LEFT;

    while (*s) {
        if ((s == page.text || s[-1] == '\n') && (*s == '+' || *s == '-') && s[1] == ' ') {
            card(LEFT, y - 23, 28, 28, 7, *s == '+' ? GREEN : RED);
            sprite(*s == '+' ? tick : cross, LEFT + (*s == '+' ? 7 : 8), y - (*s == '+' ? 15 : 14), 2, 0);
            x = from = LEFT + 46;
            s += 2;
        }
        if (*s == '\n') {
            s++;
            x = from = LEFT;
            y += LINE;
        } else if (*s == ' ') {
            s++;
            x += SIZE * 5 / 18;
        } else {
            if (x != from && x + width_of(TEXT, SIZE, s, " \n") > RIGHT) {
                x = from;
                y += LINE;
            }
            x = write_at(x, y, TEXT, SIZE, INK, &s, " \n");
        }
    }
    text_foot = y;
}

static void draw_buttons(void)
{
    const char *s;
    int x = W - LEFT, k, n = 1;

    memset(buttons, 0, sizeof buttons);
    for (s = page.keys; *s; s++)
        n += *s == '|';
    for (k = n > 3 ? 3 : n; page.keys[0] && k-- > 0;) {
        char sign[2] = "";
        int w, i;

        for (s = page.keys, i = 0; i < k; s++)
            i += *s == '|';
        sign[0] = *s;
        s += 2;
        w = width_of(PIXELS, 14, s, "|") + 78;
        x -= w;
        buttons[k].x = x;
        buttons[k].w = w + 5;
        card(x, 588, w, 48, 14, k == 0 ? RED : WHITE);
        panel(x + 14, 598, 28, 28, 14, INK);
        label(x + 21, 619, PIXELS, 14, WHITE, sign);
        write_at(x + 54, 620, PIXELS, 14, INK, &s, "|");
        x -= 22;
    }
}

static void outlined(const char *const *rows, int x, int y, int scale, int line)
{
    int i, j;

    for (j = -line; j <= line; j += line)
        for (i = -line; i <= line; i += line)
            if (i || j)
                sprite(rows, x + i, y + j, scale, WHITE);
    sprite(rows, x, y, scale, 0);
}

static void draw_still(void)
{
    int i, j, x, w;

    to = still;
    wide = W;
    block(0, 0, W, H, INK);
    panel(0, TOP, W, H - TOP + 40, 28, CREAM);
    for (j = TOP + 20; j < FOOT; j += 28)
        for (i = 0; i < W; i++)
            if (still[j * W + i] == CREAM)
                still[j * W + i] = GRID;
    for (i = 20; i < W; i += 28)
        for (j = TOP; j < FOOT; j++)
            if (still[j * W + i] == CREAM)
                still[j * W + i] = GRID;

    x = label(28, 47, BOLD, 32, WHITE, "RETRO");
    outlined(ds, x + 14, 8, 2, 2);
    label(x + 84, 47, BOLD, 32, WHITE, "MODLAB");
    w = width_of(PIXELS, 12, "V" APP_VERSION, "");
    label(W - 28 - w, 43, PIXELS, 12, GHOST, "V" APP_VERSION);

    /* the ground */
    for (x = 0; x < W; x += 24 * 4)
        sprite(hill, x, FOOT - 12, 4, 0);
    block(0, FOOT, W, H - FOOT, INK);
    label(28, 701, PIXELS, 12, WHITE, APP_CREDIT);
    w = width_of(PIXELS, 12, "RETROMODLAB.COM", "");
    label(W - 28 - w, 701, PIXELS, 12, YELLOW, "RETROMODLAB.COM");

    draw_title();
    draw_text();
    draw_buttons();

    /* what the small DS says */
    if (page.says[0]) {
        w = width_of(BOLD, 26, page.says, "") + 44;
        x = MASCOT + 112 - w / 2;
        block(x - 4, 128, w + 8, 52, INK);
        block(x, 124, w, 60, INK);
        block(x, 128, w, 52, WHITE);
        for (i = 0; i < 4; i++)
            block(MASCOT + 104 + i * 2, 184 + i * 4, 18 - i * 4, 4, INK);
        label(x + 22, 163, BOLD, 26, INK, page.says);
    }
}

/* ---- the picture that is shown: the page, and over it what moves ---- */
static bool page_open;
static Framebuffer fb;
static PadState keys_pad;
static u64 opened, last;
static double bar;                      /* goes after page.done */

static u64 now_ms(void) { return armTicksToNs(armGetSystemTick()) / 1000000; }

static void draw_bar(u64 t)
{
    static const u32 colours[4] = { 0xFF5B5B, 0xFFC93C, 0x58C274, 0x57A4FF };
    enum { BLOCKS = 32, STEP = 24, X = LEFT, HIGH = 40 };
    int y = text_foot + 134, full = (int)(bar * BLOCKS), k, x, hop;
    char say[8];

    card(X, y, BLOCKS * STEP + 14, HIGH, 10, WHITE);
    for (k = 0; k < BLOCKS; k++) {
        bool next = k == full && t / 300 % 2;

        if (k < full || next) {
            u32 c = COLOUR(colours[k * 4 / BLOCKS]), behind = (u32)(t / 40 % (BLOCKS + 24)) - (u32)k;

            if (behind < 3)             /* a light runs along what is done */
                c = 0xFF000000 | ((c >> 1 & 0x7F7F7F) + 0x7F7F7F);
            block(X + 9 + k * STEP, y + 9, STEP - 4, HIGH - 18, c);
        }
    }
    /* a small DS hops along with it */
    x = X + 7 + (int)(bar * (BLOCKS * STEP - 10));
    hop = (int)(fabs(sin((double)t / 190)) * 7) * 3;
    outlined(dsicon, x - 22, y - 56 - hop, 4, 4);
    snprintf(say, sizeof say, "%d%%", (int)(bar * 100 + .5));
    label(X, y + 78, PIXELS, 20, INK, say);
}

static void draw_moving(u64 t)
{
    static const struct { int y, scale, speed, from; } clouds[] = { { SKY - 44, 4, 26, 700 }, { SKY + 12, 3, 17, 180 }, { SKY - 14, 2, 38, 1060 } };
    int bob = t / 600 % 2 ? 8 : 0, k, y;
    bool beats = t % 1200 < 220 || (t % 1200 > 360 && t % 1200 < 520);

    for (k = 0; k < 3 && text_foot < SKY - 60; k++)     /* not over a long text */
        sprite(cloud, (int)((t * (u64)clouds[k].speed / 1000 + (u64)clouds[k].from) % (W + 240)) - 120, clouds[k].y, clouds[k].scale, 0);
    /* the buttons stand before the clouds */
    for (k = 0; k < 3; k++)
        for (y = 588; y < 641; y++)
            memcpy(to + (u32)y * wide + buttons[k].x, still + y * W + buttons[k].x, (size_t)buttons[k].w * 4);
    outlined(ds, MASCOT, 212 + bob, 8, 4);
    if (beats) {                        /* the heart on its screen */
        block(MASCOT + 6 * 8, 212 + bob + 4 * 8, 16 * 8, 8 * 8, BLUE);
        sprite(heart, MASCOT + 9 * 8 + 4, 212 + bob + 4 * 8 + 1, 10, 0);
    }
    if (page.done >= 0)
        draw_bar(t);
}

static void draw(void)
{
    u32 stride = 0;
    u64 t;
    double left;
    int from, y;

    if (!page_open)
        return;
    t = now_ms() - opened;
    to = framebufferBegin(&fb, &stride);
    wide = stride / 4;
    if (page.done >= 0)
        bar += (page.done - bar) * .12;
    /* at first the paper slides up over the black, as on the site */
    left = t < 450 ? 1 - (double)t / 450 : 0;
    from = (int)(left * left * left * (H - TOP));
    for (y = 0; y < H; y++)
        memcpy(to + (u32)y * wide, still + W * (y < TOP ? y : y - from >= TOP ? y - from : 0), W * 4);
    if (!from)
        draw_moving(t);
    framebufferEnd(&fb);
    last = now_ms();
}

static bool open_pages(void)
{
    PlFontData font;
    FT_Fixed weight;

    if (page_open)
        return true;
    if ((still = malloc(W * H * 4)) == NULL)
        return false;
    if (R_FAILED(framebufferCreate(&fb, nwindowGetDefault(), W, H, PIXEL_FORMAT_RGBA_8888, 2))) {
        free(still);
        return false;
    }
    framebufferMakeLinear(&fb);
    FT_Init_FreeType(&ft);
    memset(face, 0, sizeof face);
    FT_New_Memory_Face(ft, font_manrope, (FT_Long)(font_manrope_end - font_manrope), 0, &face[TEXT]);
    FT_New_Memory_Face(ft, font_manrope, (FT_Long)(font_manrope_end - font_manrope), 0, &face[BOLD]);
    FT_New_Memory_Face(ft, font_pixels, (FT_Long)(font_pixels_end - font_pixels), 0, &face[PIXELS]);
    weight = 600 << 16;
    FT_Set_Var_Design_Coordinates(face[TEXT], 1, &weight);
    weight = 800 << 16;
    FT_Set_Var_Design_Coordinates(face[BOLD], 1, &weight);
    plInitialize(PlServiceType_User);
    if (R_FAILED(plGetSharedFontByType(&font, PlSharedFontType_Standard))
        || FT_New_Memory_Face(ft, font.address, (FT_Long)font.size, 0, &face[SYSTEM]))
        face[SYSTEM] = NULL;
    padInitializeDefault(&keys_pad);
    padUpdate(&keys_pad);               /* what is still held from the menu is no answer */
    opened = now_ms();
    return page_open = true;
}

void page_show(const char *title, const char *text, const char *keys, const char *says, double done)
{
    if (!open_pages())
        return;
    if (page.done < 0 || done < 0)
        bar = done;
    if (strcmp(title, page.title) || strcmp(text, page.text) || strcmp(keys, page.keys) || strcmp(says, page.says)
        || (page.done < 0) != (done < 0)) {
        snprintf(page.title, sizeof page.title, "%s", title);
        snprintf(page.text, sizeof page.text, "%s", text);
        snprintf(page.keys, sizeof page.keys, "%s", keys);
        snprintf(page.says, sizeof page.says, "%s", says);
        page.done = done;
        draw_still();
        draw();
    }
    page.done = done;
}

/* Called again and again: it keeps the page moving. A download is held up by each picture, so it gets fewer. */
u64 page_pressed(void)
{
    if (!appletMainLoop())
        return PAGE_LEAVE;
    if (now_ms() - last >= (page.done >= 0 ? 33 : 16))
        draw();
    padUpdate(&keys_pad);
    return padGetButtonsDown(&keys_pad);
}

u64 page_wait(u64 keys)
{
    u64 k;

    while (!(k = page_pressed() & (keys | PAGE_LEAVE)))
        svcSleepThread(4000000);
    return k;
}

void page_close(void)
{
    int k;

    if (!page_open)
        return;
    for (k = 0; k < FACES; k++)
        if (face[k])
            FT_Done_Face(face[k]);
    FT_Done_FreeType(ft);
    plExit();
    framebufferClose(&fb);
    free(still);
    page_open = false;
}
