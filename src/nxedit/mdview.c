/*
 * mdview.c: the Text Editor's Markdown preview (SX-Linux only). nxedit.c
 * includes it, so it uses the editor's window and lines directly.
 *
 * Edit > Markdown Preview lays the whole document out once (md_layout):
 * every line of the file is read, blocks are found (headings, paragraphs,
 * lists, quotes, code blocks, rules, table rows) and their text is
 * wrapped into rows of styled pieces kept in three growing arrays. Only
 * the rows in the window are drawn (md_draw), so scrolling a long file
 * costs no more than a short one. The text can't be changed while the
 * preview shows; Esc or the menu item again goes back to editing.
 *
 * What it shows: # to ###### headings (bold, the first two navy with a
 * line under them), **bold**, *italic* (dark red, as there is no italic
 * font), `code` and fenced ``` code blocks in the fixed font on grey,
 * [links](url) blue and underlined (the address isn't shown), - * + and
 * 1. list items with their indent, > quotes with a grey bar, --- rules,
 * and | table | rows as they are, in the fixed font. Text is drawn in
 * Latin-1: UTF-8 is decoded, common punctuation beyond Latin-1 becomes
 * its plain form and anything else a '?'.
 */

#define MD_LM       8       /* left margin */
#define MD_RH       13      /* a row: both fonts are 13 pixels high */
#define MD_BASE     11      /* their ascent */
#define MD_INDENT   18      /* a list level, a quote */

enum { MK_TEXT, MK_RULE, MK_CODE };

/* character styles inside a paragraph */
#define S_BOLD      1
#define S_ITAL      2
#define S_CODE      4
#define S_LINK      8
#define S_HEAD      16      /* a heading's text: bold */
#define S_NAVY      32      /* a level 1 or 2 heading */
#define S_FIXED     64      /* code block or table row */

struct mdseg {
    short x, len;
    int off;                /* in md_pool */
    unsigned char sty;      /* S_*, or 255 for a list bullet (a square) */
};

struct mdrow {
    int y;
    short h, seg0, nseg, bar;   /* bar: x of a quote's bar, or -1 */
    unsigned char kind;
};

static struct mdrow *md_rows;
static struct mdseg *md_segs;
static char *md_pool;
static int md_nrows, md_nsegs, md_npool, md_arows, md_asegs, md_apool;
/* md_on and md_first (the top row in the window) are in nxedit.c */
static unsigned char md_w[2][256];
static GR_GC_ID md_gc;
static int md_y, md_x, md_x0, md_right, md_bar, md_kind, md_gap;

/* the bottom of the preview: the bottom scroll bar starts there */
static int md_bot(void)
{
    return WIN_H - LINE_HEIGHT - 4 - SB_W;
}

static int md_vis(void)
{
    int n = (md_bot() - 2) / MD_RH;

    return n < 1 ? 1 : n;
}

/* make room for one more of n items of size sz; 0 if there is none */
static int md_room(void **p, int *alloc, int n, int more, int sz)
{
    void *q;
    int a;

    if (n + more <= *alloc)
        return 1;
    a = (*alloc ? *alloc * 2 : 256) + more;
    q = realloc(*p, (size_t)a * sz);
    if (!q)
        return 0;
    *p = q;
    *alloc = a;
    return 1;
}

static int md_width(const char *s, int n, int sty)
{
    const unsigned char *w = md_w[(sty & (S_CODE | S_FIXED)) ? 1 : 0];
    int x = 0;

    while (n-- > 0)
        x += w[(unsigned char)*s++];
    return x;
}

static void md_row(void)
{
    struct mdrow *r;

    if (!md_room((void **)&md_rows, &md_arows, md_nrows, 1, sizeof(*r)))
        return;
    r = &md_rows[md_nrows++];
    r->y = md_y;
    r->h = MD_RH;
    r->seg0 = md_nsegs;
    r->nseg = 0;
    r->bar = md_bar;
    r->kind = md_kind;
    md_y += MD_RH;
    md_x = md_x0;
}

/* put text in style sty at md_x on the last row */
static void md_put(const char *s, int n, int sty)
{
    struct mdrow *r;
    struct mdseg *g;

    if (!md_nrows || n <= 0)
        return;
    r = &md_rows[md_nrows - 1];
    g = r->nseg ? &md_segs[md_nsegs - 1] : NULL;
    if (!md_room((void **)&md_pool, &md_apool, md_npool, n, 1))
        return;
    memcpy(md_pool + md_npool, s, n);
    /* the same style right after the last piece: make that one longer */
    if (g && g->sty == sty && g->off + g->len == md_npool &&
        g->x + md_width(md_pool + g->off, g->len, sty) == md_x) {
        g->len += n;
    } else {
        if (!md_room((void **)&md_segs, &md_asegs, md_nsegs, 1, sizeof(*g)))
            return;
        g = &md_segs[md_nsegs++];
        g->x = md_x;
        g->len = n;
        g->off = md_npool;
        g->sty = sty;
        r->nseg++;
    }
    md_npool += n;
    md_x += md_width(s, n, sty);
}

/* a list bullet: a small square left of the item's text */
static void md_bullet(int x)
{
    struct mdseg *g;

    if (!md_room((void **)&md_segs, &md_asegs, md_nsegs, 1, sizeof(*g)))
        return;
    g = &md_segs[md_nsegs++];
    g->x = x;
    g->len = 0;
    g->off = 0;
    g->sty = 255;
    md_rows[md_nrows - 1].nseg++;
}

/* UTF-8 to Latin-1, in place */
static void md_latin1(char *s)
{
    unsigned char *i = (unsigned char *)s, *o = i;
    unsigned c;

    while (*i) {
        c = *i;
        if (c < 0x80) {
            *o++ = *i++;
            continue;
        }
        if ((c & 0xE0) == 0xC0 && (i[1] & 0xC0) == 0x80) {
            c = (c & 0x1F) << 6 | (i[1] & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && (i[1] & 0xC0) == 0x80 &&
                   (i[2] & 0xC0) == 0x80) {
            c = (c & 0x0F) << 12 | (i[1] & 0x3F) << 6 | (i[2] & 0x3F);
            i += 3;
        } else {
            i++;
            while ((*i & 0xC0) == 0x80)
                i++;
            c = '?';
        }
        if (c == 0x2018 || c == 0x2019)
            c = '\'';
        else if (c == 0x201C || c == 0x201D)
            c = '"';
        else if (c == 0x2013 || c == 0x2014 || c == 0x2212)
            c = '-';
        else if (c == 0x2022)
            c = 0xB7;
        else if (c == 0x2026) {
            *o++ = '.';
            *o++ = '.';
            c = '.';
        } else if (c > 0xFF)
            c = '?';
        *o++ = (unsigned char)c;
    }
    *o = '\0';
}

/*
 * Wrap the text of one block into rows from md_x0 to md_right. The
 * inline marks are taken out first, leaving each character with its
 * style; then words go on a row while they fit.
 */
static void md_flow(const char *t, int base)
{
    int n = strlen(t), i, k = 0, sty = 0, link_end = -1, url_end = -1;
    char *c = malloc(n + 1);
    unsigned char *st = malloc(n + 1);

    if (!c || !st) {
        free(c);
        free(st);
        return;
    }
    for (i = 0; i < n; ) {
        char ch = t[i];

        if (i == link_end) {            /* the end of a link's text */
            sty &= ~S_LINK;
            i = url_end + 1;
            link_end = -1;
            continue;
        }
        if (sty & S_CODE) {
            if (ch == '`')
                sty &= ~S_CODE;
            else {
                c[k] = ch;
                st[k++] = sty | base;
            }
            i++;
            continue;
        }
        if (ch == '\\' && i + 1 < n && ispunct((unsigned char)t[i + 1])) {
            c[k] = t[i + 1];
            st[k++] = sty | base;
            i += 2;
            continue;
        }
        if (ch == '`') {
            sty |= S_CODE;
            i++;
            continue;
        }
        if ((ch == '*' || ch == '_') && t[i + 1] == ch) {
            sty ^= S_BOLD;
            i += 2;
            continue;
        }
        if (ch == '*' || ch == '_') {
            int open = i + 1 < n && t[i + 1] != ' ' && !(sty & S_ITAL);
            int close = i > 0 && t[i - 1] != ' ' && (sty & S_ITAL);
            /* snake_case words keep their underscores */
            int inword = ch == '_' && i > 0 && isalnum((unsigned char)t[i - 1]) &&
                         isalnum((unsigned char)t[i + 1]);

            if ((open || close) && !inword) {
                sty ^= S_ITAL;
                i++;
                continue;
            }
        }
        if ((ch == '[' || (ch == '!' && t[i + 1] == '[')) && !(sty & S_LINK)) {
            const char *a = t + i + (ch == '!' ? 1 : 0);
            const char *e = strchr(a, ']');

            if (e && e[1] == '(' && strchr(e, ')')) {
                link_end = e - t;
                url_end = strchr(e, ')') - t;
                sty |= S_LINK;
                i = a - t + 1;
                continue;
            }
        }
        c[k] = ch;
        st[k++] = sty | base;
        i++;
    }
    /* words onto rows */
    for (i = 0; i < k; ) {
        int j, w = 0, a;

        if (c[i] == ' ') {
            if (md_x > md_x0)
                md_put(" ", 1, st[i]);
            i++;
            continue;
        }
        for (j = i; j < k && c[j] != ' '; j++)
            w += md_width(c + j, 1, st[j]);
        if (md_x + w > md_right && md_x > md_x0)
            md_row();
        for (a = i; a < j; ) {      /* one piece for each style */
            int b = a + 1;

            while (b < j && st[b] == st[a])
                b++;
            md_put(c + a, b - a, st[a]);
            a = b;
        }
        i = j;
    }
    free(c);
    free(st);
}

/* start a block: a gap after blank lines, then its first row */
static void md_block(int kind, int x0, int bar)
{
    if (md_gap && md_nrows)
        md_y += 5;
    md_gap = 0;
    md_kind = kind;
    md_x0 = x0;
    md_bar = bar;
    md_row();
}

static void md_rule(void)
{
    md_block(MK_RULE, MD_LM, -1);
    md_rows[md_nrows - 1].h = 6;
    md_y -= MD_RH - 6;
}

/* the paragraph being collected */
static char *md_para;
static int md_plen, md_palloc, md_pbase, md_px0, md_pbar, md_pmark;
static char md_pnum[8];

static void md_flush(void)
{
    if (md_plen) {
        md_block(MK_TEXT, md_px0, md_pbar);
        if (md_pmark == 1)
            md_bullet(md_px0 - 10);
        else if (md_pmark == 2) {
            md_x = md_px0 - md_width(md_pnum, strlen(md_pnum), 0) - 4;
            md_put(md_pnum, strlen(md_pnum), 0);
            md_x = md_px0;
        }
        md_para[md_plen] = '\0';
        md_flow(md_para, md_pbase);
        md_gap = !md_pmark;     /* list items follow each other closely */
    }
    md_plen = 0;
    md_pmark = 0;
}

static void md_add(const char *s, int x0, int bar)
{
    int n = strlen(s);

    if (!md_plen) {
        md_px0 = x0;
        md_pbar = bar;
        md_pbase = 0;
    }
    if (!md_room((void **)&md_para, &md_palloc, md_plen, n + 2, 1))
        return;
    if (md_plen)
        md_para[md_plen++] = ' ';
    memcpy(md_para + md_plen, s, n);
    md_plen += n;
}

/* lay the document out for the window's width */
static void md_layout(void)
{
    char buf[MAX_LINE_LEN + 1];
    int i, fence = 0, quote = 0;

    if (!md_w[0]['x']) {
        GR_FONT_INFO fi;
        int k;

        GrGetFontInfo(1, &fi);              /* System */
        for (k = 0; k < 256; k++)
            md_w[0][k] = fi.widths[k];
        GrGetFontInfo(2, &fi);              /* SystemFixed */
        for (k = 0; k < 256; k++)
            md_w[1][k] = fi.widths[k];
    }
    md_nrows = md_nsegs = md_npool = 0;
    md_y = 4;
    md_gap = 0;
    md_plen = 0;
    md_pmark = 0;
    md_right = WIN_W - MD_LM;
    ensure_edit_current();
    flush_edit_line();
    for (i = 0; i < (int)line_count; i++) {
        char *s, *p;
        int ind, lvl, k;

        strncpy(buf, cache_get_line((unsigned short)i), MAX_LINE_LEN);
        buf[MAX_LINE_LEN] = '\0';
        md_latin1(buf);
        for (ind = 0; buf[ind] == ' '; ind++)
            ;
        s = buf + ind;
        if (fence) {
            if (ind < 4 && !strncmp(s, "```", 3)) {
                fence = 0;
                md_gap = 1;
                continue;
            }
            md_block(MK_CODE, MD_LM + 4, -1);
            md_put(buf, strlen(buf), S_FIXED);
            continue;
        }
        if (ind < 4 && (!strncmp(s, "```", 3) || !strncmp(s, "~~~", 3))) {
            md_flush();
            fence = 1;
            md_gap = 1;
            continue;
        }
        if (!*s) {                      /* a blank line ends a block */
            md_flush();
            md_gap = 1;
            quote = 0;
            continue;
        }
        if (*s == '#') {
            for (lvl = 0; s[lvl] == '#'; lvl++)
                ;
            if (lvl <= 6 && (s[lvl] == ' ' || !s[lvl])) {
                md_flush();
                p = s + lvl;
                while (*p == ' ')
                    p++;
                for (k = strlen(p); k > 0 && (p[k - 1] == '#' || p[k - 1] == ' '); k--)
                    ;
                p[k] = '\0';
                md_gap = 1;
                if (md_nrows)
                    md_y += lvl <= 2 ? 6 : 3;
                md_block(MK_TEXT, MD_LM, -1);
                md_flow(p, S_HEAD | (lvl <= 2 ? S_NAVY : 0));
                if (lvl <= 2) {
                    md_gap = 0;
                    md_rule();
                }
                md_gap = 1;
                continue;
            }
        }
        /* --- *** ___: a rule */
        for (p = s, k = 0; *p == '-' || *p == '*' || *p == '_' || *p == ' '; p++)
            if (*p != ' ')
                k++;
        if (!*p && k >= 3 && (*s == '-' || *s == '*' || *s == '_') &&
            !strchr(s, *s == '-' ? '*' : '-')) {
            md_flush();
            md_rule();
            md_gap = 1;
            continue;
        }
        if (*s == '|') {                /* a table row, as it is */
            md_flush();
            md_block(MK_TEXT, MD_LM, -1);
            md_put(s, strlen(s), S_FIXED);
            continue;
        }
        if (*s == '>') {
            s++;
            if (*s == ' ')
                s++;
            if (!quote)
                md_flush();
            quote = 1;
            md_add(s, MD_LM + MD_INDENT, MD_LM);
            continue;
        }
        if (quote) {
            md_flush();
            quote = 0;
        }
        lvl = ind / 2;
        if (lvl > 4)
            lvl = 4;
        if ((*s == '-' || *s == '*' || *s == '+') && s[1] == ' ') {
            md_flush();
            md_add(s + 2, MD_LM + MD_INDENT * (lvl + 1), -1);
            md_pmark = 1;
            continue;
        }
        for (k = 0; isdigit((unsigned char)s[k]) && k < 4; k++)
            ;
        if (k && (s[k] == '.' || s[k] == ')') && s[k + 1] == ' ') {
            md_flush();
            md_add(s + k + 2, MD_LM + MD_INDENT * (lvl + 1), -1);
            memcpy(md_pnum, s, k + 1);
            md_pnum[k + 1] = '\0';
            md_pmark = 2;
            continue;
        }
        md_add(s, md_plen ? md_px0 : MD_LM, md_plen ? md_pbar : -1);
    }
    md_flush();
    if (md_first >= md_nrows)
        md_first = md_nrows ? md_nrows - 1 : 0;
}

/* the first row that still shows the last one */
static int md_max(void)
{
    int i = md_nrows - 1;

    if (i < 0)
        return 0;
    while (i > 0 && md_rows[md_nrows - 1].y + md_rows[md_nrows - 1].h -
           md_rows[i - 1].y <= md_bot() - 4)
        i--;
    return i;
}

static void md_draw(void)
{
    int bot = md_bot(), r, k, top, y = 0;

    if (!md_gc) {
        md_gc = GrNewGC();
        GrSetGCUseBackground(md_gc, GR_FALSE);
    }
    top = md_nrows ? md_rows[md_first].y - 4 : 0;
    for (r = md_first; r < md_nrows; r++) {
        struct mdrow *w = &md_rows[r];
        int ry = w->y - top, h = w->h;

        if (ry + h > bot)
            break;
        /* the gap above the row, then the row's own background */
        GrSetGCForeground(md_gc, GR_RGB(255, 255, 255));
        if (ry > y)
            GrFillRect(win, md_gc, 0, y, WIN_W, ry - y);
        if (w->kind == MK_CODE) {
            GrFillRect(win, md_gc, 0, ry, MD_LM, h);
            GrFillRect(win, md_gc, WIN_W - MD_LM, ry, MD_LM, h);
            GrSetGCForeground(md_gc, GR_RGB(192, 192, 192));
            GrFillRect(win, md_gc, MD_LM, ry, WIN_W - 2 * MD_LM, h);
        } else {
            GrFillRect(win, md_gc, 0, ry, WIN_W, h);
        }
        if (w->kind == MK_RULE) {
            GrSetGCForeground(md_gc, GR_RGB(128, 128, 128));
            GrFillRect(win, md_gc, MD_LM, ry + h / 2 - 1, WIN_W - 2 * MD_LM, 1);
        }
        if (w->bar >= 0) {
            GrSetGCForeground(md_gc, GR_RGB(128, 128, 128));
            GrFillRect(win, md_gc, w->bar, ry, 3, h);
        }
        for (k = 0; k < w->nseg; k++) {
            struct mdseg *g = &md_segs[w->seg0 + k];
            int sty = g->sty, tw;
            GR_COLOR fg = GR_RGB(0, 0, 0);

            if (sty == 255) {
                GrSetGCForeground(md_gc, fg);
                GrFillRect(win, md_gc, g->x, ry + 5, 4, 4);
                continue;
            }
            if (sty & S_NAVY)
                fg = GR_RGB(0, 0, 128);
            else if (sty & S_LINK)
                fg = GR_RGB(0, 0, 255);
            else if (sty & S_ITAL)
                fg = GR_RGB(128, 0, 0);
            GrSetGCFont(md_gc, (sty & (S_CODE | S_FIXED)) ? 2 : 1);
            tw = md_width(md_pool + g->off, g->len, sty);
            if ((sty & S_CODE) && w->kind != MK_CODE) {
                GrSetGCForeground(md_gc, GR_RGB(192, 192, 192));
                GrFillRect(win, md_gc, g->x, ry, tw, h);
            }
            GrSetGCForeground(md_gc, fg);
            GrText(win, md_gc, g->x, ry + MD_BASE, md_pool + g->off, g->len,
                   GR_TFASCII | ((sty & (S_BOLD | S_HEAD)) ? GR_TFBOLD : 0));
            if (sty & S_LINK)
                GrFillRect(win, md_gc, g->x, ry + MD_BASE + 1, tw, 1);
        }
        y = ry + h;
    }
    GrSetGCForeground(md_gc, GR_RGB(255, 255, 255));
    if (bot > y)
        GrFillRect(win, md_gc, 0, y, WIN_W, bot - y);
}

static void md_scroll_to(int first)
{
    int max = md_max();

    if (first > max)
        first = max;
    if (first < 0)
        first = 0;
    if (first == md_first)
        return;
    md_first = first;
    md_draw();
    sb_draw(0);
    GrFlush();
}

/* keys while the preview shows; Esc goes back to editing */
static void md_key(int ch)
{
    switch (ch) {
    case MWKEY_UP:
        md_scroll_to(md_first - 1);
        break;
    case MWKEY_DOWN:
        md_scroll_to(md_first + 1);
        break;
    case MWKEY_PAGEUP:
        md_scroll_to(md_first - (md_vis() - 1));
        break;
    case MWKEY_PAGEDOWN:
        md_scroll_to(md_first + md_vis() - 1);
        break;
    case MWKEY_HOME:
        md_scroll_to(0);
        break;
    case MWKEY_END:
        md_scroll_to(md_nrows);
        break;
    case MWKEY_ESCAPE:
        md_set(0);
        break;
    }
}

static void md_set(int on)
{
    if (on == md_on)
        return;
    md_on = on;
    if (on) {
        md_first = 0;
        md_layout();
    }
    redraw();
}
