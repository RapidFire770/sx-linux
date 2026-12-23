/*
 * undo.c - Undo and Redo for the Text Editor; nxedit.c includes it.
 *
 * The text of a line is never written over: the swap file only grows, and
 * line_table says where the newest text of each line is. So a step to undo
 * needs no copy of the text, only the line table's entries as they were
 * for the lines that the change touched. Undo puts them back and keeps the
 * ones it took out, so the same step then redoes the change.
 *
 * nxedit.c calls undo_begin() before a change and undo_end() after it.
 * Every change is to the selection, or to the cursor's line (and the one
 * before or after it, when two lines become one).
 *
 * Letters typed one after the other are one step for each word, and a run
 * of Backspace or Delete within a line is one.
 */

#define UNDO_STEPS  1000        /* the oldest go when there are more, or */
#define UNDO_LINES  40000L      /* when they keep more lines (12 bytes each) */

/* what kind of change; the next one of the same kind, at the place where
 * the last one ended, goes into the same step. U_ONE is always its own. */
enum { U_ONE, U_TYPE, U_BACK, U_DEL };

struct undo {
    LineRef *ref;               /* the lines that are not in the text now */
    unsigned short at;          /* the first line that changed */
    unsigned short n;           /* how many are in ref, */
    unsigned short now;         /* and how many are in the text instead */
    unsigned char kind;
    unsigned char sel;          /* text was selected, from here: */
    unsigned short sel_line, sel_col;
    unsigned short cy0, cx0;    /* the cursor before the change */
    unsigned short cy1, cx1;    /* and after it */
};

static struct undo ustep[UNDO_STEPS];
static int ucount;              /* steps in ustep, the redo ones too */
static int upos;                /* steps that are done, not undone */
static int usaved;              /* upos when the file was saved, or -1 */
static long ulines;             /* lines that all steps keep */
static int uopen;               /* the last step may go on */

/* the change between undo_begin() and undo_end() */
static struct undo unew;
static int unew_on;             /* 1 a new step, 2 more of the last one */
static unsigned short unew_count;

static int sel_range(unsigned short *l1, unsigned short *c1,
                     unsigned short *l2, unsigned short *c2);
static void message_box(const char *msg);
static void draw_status(void);
static void keep_cursor_visible(void);

static void undo_free(int from, int to)
{
    for (; from < to; from++) {
        ulines -= ustep[from].n;
        free(ustep[from].ref);
    }
}

/* a new change: what was undone can't be redone any more */
static void undo_drop_redo(void)
{
    undo_free(upos, ucount);
    ucount = upos;
    if (usaved > upos) {
        usaved = -1;
    }
}

/* the oldest n steps go (there are none to redo) */
static void undo_drop_old(int n)
{
    undo_free(0, n);
    ucount -= n;
    upos -= n;
    memmove(ustep, ustep + n, ucount * sizeof(ustep[0]));
    usaved = usaved >= n ? usaved - n : -1;
}

/* forget everything: another document (saved 0), or the steps no longer
 * fit the text and it isn't the saved one (-1) */
static void undo_clear(int saved)
{
    undo_free(0, ucount);
    ucount = upos = 0;
    usaved = saved;
    uopen = 0;
    unew_on = 0;
}

/* the text is what the file has now */
static void undo_mark_saved(void)
{
    usaved = upos;
    uopen = 0;
}

/* the cursor went somewhere else: what comes is a new step */
static void undo_close(void)
{
    uopen = 0;
}

static int undo_can(int redo)
{
    return redo ? upos < ucount : upos > 0;
}

/* before a change; ch is the letter for U_TYPE */
static void undo_begin(int kind, int ch)
{
    unsigned short l1, c1, l2, c2;
    struct undo *u;

    ensure_edit_current();
    memset(&unew, 0, sizeof(unew));
    unew.sel = sel_range(&l1, &c1, &l2, &c2);
    if (!unew.sel) {
        l1 = l2 = cy;
        if (kind == U_BACK && cx == 0) {
            l1 -= cy > 0;
            kind = U_ONE;
        } else if (kind == U_DEL && cx >= edit_len) {
            l2 += cy + 1 < line_count;
            kind = U_ONE;
        }
        /* uopen: the last step is the one before upos, none to redo */
        u = uopen ? &ustep[upos - 1] : NULL;
        if (u && kind != U_ONE && u->kind == kind && u->cy1 == cy && u->cx1 == cx &&
            !(kind == U_TYPE && ch != ' ' && cx > 0 && editbuf[cx - 1] == ' ')) {
            unew_on = 2;
            return;
        }
    }
    unew_on = 1;
    unew.kind = unew.sel && kind != U_TYPE ? U_ONE : kind;
    unew.sel_line = sel_line;
    unew.sel_col = sel_col;
    unew.cy0 = cy;
    unew.cx0 = cx;
    unew.at = l1;
    unew.n = l2 - l1 + 1;
    unew_count = line_count;
    if (flush_edit_line() == 0) {
        unew.ref = malloc(unew.n * sizeof(LineRef));
    }
    if (unew.ref) {
        memcpy(unew.ref, &line_table[l1], unew.n * sizeof(LineRef));
    }
}

/* after it */
static void undo_end(void)
{
    int i, old, on = unew_on;
    long keep;

    unew_on = 0;
    if (on == 2) {
        ustep[upos - 1].cy1 = cy;
        ustep[upos - 1].cx1 = cx;
    }
    if (on != 1) {
        return;
    }
    if (!unew.ref) {            /* no memory: the older steps no longer fit */
        undo_clear(-1);
        return;
    }
    unew.now = unew.n + line_count - unew_count;
    if (unew.now == unew.n && !edit_dirty) {
        for (i = 0; i < unew.n && unew.ref[i].off == line_table[unew.at + i].off; i++)
            ;
        if (i == unew.n) {      /* it changed nothing */
            free(unew.ref);
            return;
        }
    }
    unew.cy1 = cy;
    unew.cx1 = cx;
    undo_drop_redo();
    ulines += unew.n;
    old = ucount == UNDO_STEPS ? UNDO_STEPS / 10 : 0;
    for (i = 0, keep = ulines; i < ucount && keep > UNDO_LINES; i++) {
        keep -= ustep[i].n;
    }
    undo_drop_old(i > old ? i : old);
    ustep[ucount++] = unew;
    upos = ucount;
    uopen = unew.kind != U_ONE;
}

/* Undo or Redo one step: change its lines for the ones in the text. The
 * caller repaints. Returns 0 if there is nothing to do or no room. */
static int undo_step(int redo)
{
    struct undo *u;
    LineRef *out;
    unsigned short n;

    if (!undo_can(redo)) {
        return 0;
    }
    u = &ustep[redo ? upos : upos - 1];
    if (flush_edit_line() < 0 || !(out = malloc(u->now * sizeof(LineRef)))) {
        message_box("There isn't enough room to do that.");
        return 0;
    }
    memcpy(out, &line_table[u->at], u->now * sizeof(LineRef));
    memmove(&line_table[u->at + u->n], &line_table[u->at + u->now],
            (line_count - u->at - u->now) * sizeof(LineRef));
    memcpy(&line_table[u->at], u->ref, u->n * sizeof(LineRef));
    free(u->ref);
    u->ref = out;
    line_count += u->n - u->now;
    ulines += u->now - u->n;
    n = u->n;
    u->n = u->now;
    u->now = n;

    cache_invalidate_all();
    cy = redo ? u->cy1 : u->cy0;
    load_edit_line(cy);
    cx = redo ? u->cx1 : u->cx0;
    sel_on = !redo && u->sel;   /* what was deleted is selected again */
    if (sel_on) {
        sel_line = u->sel_line;
        sel_col = u->sel_col;
    }
    upos += redo ? 1 : -1;
    uopen = 0;
    doc_dirty = upos != usaved;
    return 1;
}

/* Ctrl+Z or Ctrl+Y: step, and say what has to be drawn again */
static void undo_key(int redo)
{
    unsigned short l1, c1, l2, c2, old_cy = cy;
    int had = sel_range(&l1, &c1, &l2, &c2), dirty = doc_dirty;
    struct undo *u;

    if (!undo_step(redo)) {
        return;
    }
    u = &ustep[redo ? upos - 1 : upos];
    if (had) {
        paint_set(PAINT_FULL, cy, cx);
    } else if (u->n == 1 && u->now == 1 && u->at == old_cy && !sel_on) {
        paint_set(PAINT_LINE_TAIL, old_cy, 0);
    } else {
        paint_set(PAINT_FROM_LINE, u->at < old_cy ? u->at : old_cy, 0);
    }
    if (doc_dirty != dirty) {
        draw_status();
    }
    keep_cursor_visible();
}
