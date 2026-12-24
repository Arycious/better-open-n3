/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The status line's blends, kept from one picture to the next. Part of n3_ui_draw.h.
 *
 * The line is on every picture but rarely changes, and reading its letters from the font each
 * time cost about half a millisecond of the final scale (docs/ANALOG_LCD_TIMING.md). What a run
 * of items does to a pixel is a short chain of ui_mix() that does not depend on the picture, so
 * the drawing code itself records it once and later pictures only apply it.
 *
 * The line is cut into parts (the dB text, the battery...), found again by all that their items
 * say, position included. A change can therefore only miss: that part is drawn from its items in
 * the same picture and recorded after the picture went out. Old parts stay until their place is
 * needed, so a value that moves between neighbours is found again.
 *
 * ui_cache_find() and ui_cache_build() are for the thread that draws the list, while no other
 * thread composes it. In between any thread may read. */
#ifndef N3_UI_CACHE_H
#define N3_UI_CACHE_H
#ifdef __aarch64__
#include <arm_neon.h>
#endif

#define UI_ROW_PX ((int)CANVAS_W * UI_SCALE)
#define UI_SLOTS 32          /* more than UI_PARTS */
#define UI_PARTS 16          /* on one picture; items after them are drawn as they are */
#define UI_PART_ITEMS 12
#define UI_PART_ROWS 48      /* display rows of a part, from an even one */
#define UI_PART_BLOCKS 1024
#define UI_PART_BUILDS 2     /* recorded after one picture */

/* One colour on 16 neighbouring bytes of a row, from a multiple of 16: the weights of
 * ui_mix(), 255 for a solid pixel. No letter or box blends with 255 itself. */
typedef struct {
    uint16_t x;
    uint8_t color[2], w[16];     /* color: of the even and the odd bytes, Cb and Cr in a colour row */
} ui_block;

typedef struct {
    unsigned count;                         /* items; 0: free */
    int state, top;                         /* 1: recorded, 0: not yet, -1: does not fit; the first row */
    uint32_t seen;                          /* the last picture it was on */
    ui_item item[UI_PART_ITEMS];
    uint16_t first[UI_PART_ROWS / 2 * 3 + 1]; /* blocks of rows y, y + 1 and the colour row they share, y even */
    ui_block block[UI_PART_BLOCKS];
} ui_part;

struct ui_cache {
    ui_part slot[UI_SLOTS];
    uint32_t picture;
    unsigned parts;
    struct {
        unsigned first, end;     /* its items in the list */
        int ready, top;          /* copies for ui_compose(), which passes here on every row */
        ui_part *part;
    } on[UI_PARTS];              /* the parts of this picture, in order */
};

/* What an item puts on a row, until it is a run of blocks. w is all 0 in between. */
struct ui_rec {
    ui_part *part;
    int n, full, lo, hi;         /* blocks so far; something did not fit; the pixels in w */
    uint8_t color[2], w[UI_ROW_PX];
};

static void ui_rec_flush(struct ui_rec *r)
{
    for (int x = r->lo & ~15; x < r->hi; x += 16) {
        ui_block b = { .x = (uint16_t)x, .color = { r->color[0], r->color[1] } };
        static const uint8_t none[16];
        memcpy(b.w, r->w + x, sizeof b.w);
        if (!memcmp(b.w, none, sizeof none)) continue;
        memset(r->w + x, 0, sizeof b.w);
        if (r->n < UI_PART_BLOCKS) r->part->block[r->n++] = b;
        else r->full = 1;
    }
    r->lo = UI_ROW_PX;
    r->hi = 0;
}

static void ui_rec_put(struct ui_rec *r, int x, int w)
{
    if (!w) return;
    if (x < 0 || x >= UI_ROW_PX || w == 255) {
        r->full = 1;
        return;
    }
    if (r->w[x]) ui_rec_flush(r); /* two letters of a text touch: one blend after the other */
    r->w[x] = (uint8_t)(w == 256 ? 255 : w);
    if (x < r->lo) r->lo = x;
    if (x >= r->hi) r->hi = x + 1;
}

/* dy: from the part's first row, 0..UI_PART_ROWS - 1; even for colour. */
static void ui_part_row(uint8_t *out, const ui_part *p, unsigned dy, int chroma)
{
    const unsigned at = dy / 2 * 3 + (chroma ? 2 : dy & 1);
    for (const ui_block *b = p->block + p->first[at], *end = p->block + p->first[at + 1]; b < end; b++) {
        uint8_t *px = out + b->x;
#ifdef __aarch64__
        const uint8x16_t was = vld1q_u8(px), w = vld1q_u8(b->w);
        const uint8x16_t color = vreinterpretq_u8_u16(vdupq_n_u16((uint16_t)(b->color[0] | b->color[1] << 8)));
        uint16x8_t lo = vshll_n_u8(vget_low_u8(was), 8), hi = vshll_high_n_u8(was, 8);
        lo = vmlal_u8(lo, vget_low_u8(color), vget_low_u8(w));
        hi = vmlal_high_u8(hi, color, w);
        lo = vmlsl_u8(lo, vget_low_u8(was), vget_low_u8(w));
        hi = vmlsl_high_u8(hi, was, w);
        vst1q_u8(px, vbslq_u8(vceqq_u8(w, vdupq_n_u8(255)), color, vrshrn_high_n_u16(vrshrn_n_u16(lo, 8), hi, 8)));
#else
        for (int i = 0; i < 16; i++) px[i] = b->w[i] == 255 ? b->color[i & 1] : ui_mix(px[i], b->color[i & 1], b->w[i]);
#endif
    }
}

static void ui_record_row(const ui_item *it, int y, int chroma, struct ui_rec *rec); /* n3_ui_draw.h */

static void ui_part_build(ui_part *p)
{
    static struct ui_rec rec;
    int at = 0;
    rec.part = p;
    rec.n = rec.full = rec.hi = 0;
    rec.lo = UI_ROW_PX;
    p->top = p->item[0].y;
    for (unsigned i = 1; i < p->count; i++) if (p->item[i].y < p->top) p->top = p->item[i].y;
    p->top &= ~1;
    for (unsigned i = 0; i < p->count; i++) rec.full |= p->item[i].y + p->item[i].h > p->top + UI_PART_ROWS;
    for (int k = 0; k < UI_PART_ROWS / 2 * 3; k++) {
        const int chroma = k % 3 == 2, y = p->top + k / 3 * 2 + (k % 3 == 1);
        p->first[at++] = (uint16_t)rec.n;
        for (unsigned i = 0; i < p->count; i++) {
            const overlay_px color = p->item[i].color;
            rec.color[0] = chroma ? color.cb : color.y;
            rec.color[1] = chroma ? color.cr : color.y;
            ui_record_row(&p->item[i], y, chroma, &rec);
            ui_rec_flush(&rec);
        }
    }
    p->first[at] = (uint16_t)rec.n;
    p->state = rec.full ? -1 : 1;
}

/* Not the whole struct: it ends in a byte nobody writes. */
static int ui_same_item(const ui_item *a, const ui_item *b)
{
    return !memcmp(a, b, offsetof(ui_item, s)) && !strcmp(a->s, b->s);
}

static int ui_part_is(const ui_part *p, const ui_item *it, unsigned count)
{
    unsigned i = 0;
    if (p->count == count) while (i < count && ui_same_item(&p->item[i], &it[i])) i++;
    return i == count;
}

/* likely: the part in the same place of the last picture; nearly always it. */
static ui_part *ui_part_find(struct ui_cache *c, ui_part *likely, const ui_item *it, unsigned count)
{
    ui_part *p = likely ? likely : c->slot, *old = c->slot;
    if (!ui_part_is(p, it, count)) {
        for (p = c->slot; p < c->slot + UI_SLOTS && !ui_part_is(p, it, count); p++)
            if (c->picture - p->seen > c->picture - old->seen) old = p;
        if (p == c->slot + UI_SLOTS) {
            /* There are more slots than parts, so the oldest is not on this picture. */
            p = old;
            memcpy(p->item, it, count * sizeof *it);
            p->count = count;
            p->state = 0;
        }
    }
    p->seen = c->picture;
    return p;
}

/* After ui_draw(): ui_compose() uses what is recorded of this list's status line. */
static void ui_cache_find(struct ui_cache *c, ui_list *l)
{
    unsigned i = l->status;
    c->parts = 0;
    c->picture++;
    l->cache = c;
    while (i < l->count && c->parts < UI_PARTS) {
        const unsigned first = i;
        int x0 = l->item[i].x, x1 = x0 + l->item[i].w, y0 = l->item[i].y, y1 = y0 + l->item[i].h;
        /* A part goes on until an item is clear of it. Any cut gives the same picture. */
        while (++i < l->count && i - first < UI_PART_ITEMS) {
            const ui_item *it = &l->item[i];
            const int right = it->x + it->w, end = it->y + it->h;
            if (it->x >= x1 + 4 || right + 4 <= x0 || it->y >= y1 || end <= y0) break;
            if (it->x < x0) x0 = it->x;
            if (right > x1) x1 = right;
            if (it->y < y0) y0 = it->y;
            if (end > y1) y1 = end;
        }
        c->on[c->parts].first = first;
        c->on[c->parts].end = i;
        ui_part *const part = ui_part_find(c, c->on[c->parts].part, &l->item[first], i - first);
        c->on[c->parts].part = part;
        c->on[c->parts].ready = part->state == 1;
        c->on[c->parts++].top = part->top;
    }
}

/* After the picture went out: records what it had to draw from items. */
static void ui_cache_build(struct ui_cache *c)
{
    for (unsigned k = 0, left = UI_PART_BUILDS; k < c->parts && left; k++)
        if (!c->on[k].part->state) {
            ui_part_build(c->on[k].part);
            left--;
        }
}
#endif
