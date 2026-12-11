/* HUD at the screen edges: the layout rules (see vkr_backend.c, hud_shift,
 * for how the renderer uses them). */
#include "vkr_hud.h"

int hud_near(const HudBox *a, const HudBox *b, float dx)
{
    return a->x0 <= b->x1 + dx && a->x1 >= b->x0 - dx
        && a->y0 <= b->y1 + HUD_TOUCH_PX && a->y1 >= b->y0 - HUD_TOUCH_PX;
}

/* One element: touching, or on the same text line with no more than a word
 * space between them (gap <= HUD_LINE_GAP x the line's height, vertical
 * overlap >= 60% of the lower box) -- a label and its value drawn apart,
 * like the "$" and the amount of Conquer the Mountain's money counter, which
 * sit on both sides of the two-thirds line and were placed apart. */
#define HUD_LINE_GAP 1.5f
int hud_touch(const HudBox *a, const HudBox *b)
{
    float ha = a->y1 - a->y0, hb = b->y1 - b->y0, h = ha < hb ? ha : hb;
    float ov = (a->y1 < b->y1 ? a->y1 : b->y1) - (a->y0 > b->y0 ? a->y0 : b->y0);
    float gap = a->x0 > b->x1 ? a->x0 - b->x1 : b->x0 > a->x1 ? b->x0 - a->x1 : 0.0f;
    float hmax = ha > hb ? ha : hb;
    if (hud_near(a, b, HUD_TOUCH_PX))
        return 1;
    /* Text only: both pieces at most a line high (24 px) and of similar
     * height. Without that, two tall pieces -- the progress meter on the
     * left, the boost meter on the right, ~300 px each -- got a 450 px
     * allowance and chained the whole HUD into one element, which then sat
     * in the middle. */
    if (hmax > 24.0f || hmax > 1.5f * h)
        return 0;
    return h > 2.0f && ov >= 0.6f * h && gap <= HUD_LINE_GAP * h;
}

/* The NDC x offset for a box of the guest screen, by its centre. */
float hud_place(const HudBox *b, float gw, float sq, float margin)
{
    float cx = (b->x0 + b->x1) * 0.5f;
    /* A box that starts at an edge (within 15%) and does not reach the
     * other belongs to that edge, whatever its width: the radio box with a
     * long song title (53-380) has its centre in the middle third. */
    if (b->x0 < gw * 0.15f && b->x1 <= gw * 0.85f)
        cx = 0.0f;
    else if (b->x1 > gw * 0.85f && b->x0 >= gw * 0.15f)
        cx = gw;
    if (cx < gw / 3.0f)
        return (sq - 1.0f) * (1.0f - margin);
    if (cx > gw * 2.0f / 3.0f)
        return (1.0f - sq) * (1.0f - margin);
    return 0.0f;
}

/* hud_place for an element already at an edge: its centre must pass the
 * third's line by HUD_BAND of the width before it leaves that edge. A text
 * box whose centre sits near the line (the freestyle tip panel, 53-349 px,
 * plus a prompt reaching to 388 for ~0.7 s) otherwise crossed it whenever a
 * piece came or went. Only the edges hold: held in the middle, the radio
 * box that slides in from the left stayed there. */
#define HUD_BAND 0.05f
float hud_place_kept(const HudBox *b, float cur, float gw, float sq, float margin)
{
    float band = gw * HUD_BAND;
    float cx = (b->x0 + b->x1) * 0.5f;
    if ((cur < 0.0f && (cx < gw / 3.0f + band || b->x0 < gw * 0.15f))
        || (cur > 0.0f && (cx > gw * 2.0f / 3.0f - band || b->x1 > gw * 0.85f)))
        return cur;
    return hud_place(b, gw, sq, margin);
}

/* One character of text: about as wide as it is high, a line high at most. */
static int hud_glyph(const HudBox *b)
{
    float w = b->x1 - b->x0, h = b->y1 - b->y0;
    return h > 2.0f && h <= 24.0f && w <= 1.5f * h;
}

static int hud_inside(const HudBox *in, const HudBox *out)
{
    return in->x0 >= out->x0 && in->x1 <= out->x1 && in->y0 >= out->y0 && in->y1 <= out->y1;
}

/* A line of text next to a piece that crosses the screen's centre line; a
 * long one may reach a little over its end. */
static int hud_beside(const HudBox *text, const HudBox *piece, float gw)
{
    float cx = (text->x0 + text->x1) * 0.5f;
    return piece->x0 < gw * 0.5f && piece->x1 > gw * 0.5f && (cx > piece->x1 || cx < piece->x0);
}

static int hud_root(int *parent, int a)
{
    while (parent[a] != a)
        a = parent[a] = parent[parent[a]];
    return a;
}

static void hud_join(int *parent, int a, int b)
{
    a = hud_root(parent, a);
    b = hud_root(parent, b);
    if (a != b)
        parent[b] = a;
}

/* At the flip: the frame's pieces joined into elements (union-find over
 * touching boxes), each with its union box.
 *
 * Text across the screen's centre line (Collection Agency's clock, drawn a
 * glyph at a time) is a centred element of its own: it joins only a piece
 * that holds it whole, like the panel it is written on. The game draws the
 * progress bar a word space from the clock and the song notification over
 * its last digit; joined, the three were one element as wide as the screen,
 * left in the middle, and without the notification the clock went to the
 * left edge with the bar. So glyphs are joined into lines of text first.
 *
 * The other way round, a line of text beside a piece that crosses the centre
 * line is not part of it: Trick-Off's score grows a digit at a time towards
 * the boost meter, and from six digits on took it to the right edge. */
int hud_group(const HudBox *box, int n, float gw, HudBox *group)
{
    static int parent[HUD_MAX_BOXES], run[HUD_MAX_BOXES];
    static HudBox runbox[HUD_MAX_BOXES];
    static unsigned char glyph[HUD_MAX_BOXES], centred[HUD_MAX_BOXES];
    int i, j, ng = 0;
    for (i = 0; i < n; i++) {
        run[i] = i;
        glyph[i] = (unsigned char)hud_glyph(&box[i]);
    }
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++)
            if (glyph[i] && glyph[j] && hud_touch(&box[i], &box[j]))
                hud_join(run, i, j);
    for (i = 0; i < n; i++)
        runbox[i] = box[i];
    for (i = 0; i < n; i++) {
        HudBox *r = &runbox[hud_root(run, i)];
        if (box[i].x0 < r->x0) r->x0 = box[i].x0;
        if (box[i].x1 > r->x1) r->x1 = box[i].x1;
        if (box[i].y0 < r->y0) r->y0 = box[i].y0;
        if (box[i].y1 > r->y1) r->y1 = box[i].y1;
    }
    for (i = 0; i < n; i++) {
        const HudBox *r = &runbox[hud_root(run, i)];
        centred[i] = (unsigned char)(glyph[i] && r->x0 < gw * 0.5f && r->x1 > gw * 0.5f);
    }

    for (i = 0; i < n; i++)
        parent[i] = i;
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++) {
            if (!hud_touch(&box[i], &box[j]))
                continue;
            if ((centred[i] || centred[j]) && hud_root(run, i) != hud_root(run, j)
                && !(centred[i] && !centred[j] && hud_inside(&runbox[hud_root(run, i)], &box[j]))
                && !(centred[j] && !centred[i] && hud_inside(&runbox[hud_root(run, j)], &box[i])))
                continue;
            if ((glyph[i] && !glyph[j] && hud_beside(&runbox[hud_root(run, i)], &box[j], gw))
                || (glyph[j] && !glyph[i] && hud_beside(&runbox[hud_root(run, j)], &box[i], gw)))
                continue;
            hud_join(parent, i, j);
        }
    /* Roots point to themselves; each becomes a group, its entry relabelled
     * -1 - group so the walk below stops there. */
    for (i = 0; i < n; i++) {
        if (parent[i] == i) {
            int g = ng++;
            group[g] = box[i];
            parent[i] = -1 - g;
        }
    }
    for (i = 0; i < n; i++) {
        int r = i, g;
        if (parent[i] < 0)
            continue;
        while (parent[r] >= 0) r = parent[r];
        g = -1 - parent[r];
        if (box[i].x0 < group[g].x0) group[g].x0 = box[i].x0;
        if (box[i].x1 > group[g].x1) group[g].x1 = box[i].x1;
        if (box[i].y0 < group[g].y0) group[g].y0 = box[i].y0;
        if (box[i].y1 > group[g].y1) group[g].y1 = box[i].y1;
    }
    return ng;
}

/* The smallest element that holds the draw whole, else the nearest: the
 * clock's last digit lies inside the notification's box too. */
int hud_find(const HudBox *b, const HudGroup *group, int n)
{
    int g, best = -1, inside = -1;
    float best_gap = 1e9f, inside_area = 1e18f;
    for (g = 0; g < n; g++) {
        const HudBox *e = &group[g].b;
        float gap = b->x0 > e->x1 ? b->x0 - e->x1 : e->x0 > b->x1 ? e->x0 - b->x1 : 0.0f;
        float area = (e->x1 - e->x0) * (e->y1 - e->y0);
        if (hud_inside(b, e) && area < inside_area) {
            inside_area = area;
            inside = g;
        }
        if (gap < best_gap && hud_near(b, e, HUD_MOTION_PX)) {
            best_gap = gap;
            best = g;
        }
    }
    return inside >= 0 ? inside : best;
}
