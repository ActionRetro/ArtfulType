#include "mdparse.h"

/* See mdparse.h. Nothing in here may call the Toolbox. */

#define MAX_DELIMS 48
#define MAX_COLS 16
#define MAX_LIST 8

typedef struct {
    const char *src;
    char *out;
    long outLen;
    MdRun *runs;
    long maxRuns;
    long nRuns;
    short overflow;
    MdTables *tab;
    long outCap;
    long len;
    short options;
} Parser;

typedef struct {
    short inFence;
    char fenceCh;
    short fenceLen;
    short inTable;
    /* The table being read: whether it is shown with its columns lined
       up, and how wide each one is then. */
    short pad;
    short width[MAX_COLS];
    /* Whether it gets a line above and below, made from its first row. */
    short border;
    long hdrStart;
    short hasHeader;    /* the first row is followed by "|---|---|" */
    short ncols;
    char align[MAX_COLS];   /* 0 left, 1 centered, 2 right */
    /* The list being read: how far in the items of each level are. */
    short listDepth;
    short listIndent[MAX_LIST];
    /* The code block being read whose fence lines are left out. */
    unsigned char hideId;
    long closeStart;
    short closeHasCR;
} BlockState;

/* One run of "*" or "_" in a line, and what came of it. */
typedef struct {
    long pos;
    short len;
    short rem;
    char ch;
    char canOpen, canClose, active;
    unsigned char closeB, closeI, openB, openI;
} Delim;

static short IsPunct(char c)
{
    unsigned char u = (unsigned char) c;

    return (u >= '!' && u <= '/') || (u >= ':' && u <= '@') ||
           (u >= '[' && u <= '`') || (u >= '{' && u <= '~');
}

static short IsSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

char MdBulletForLevel(short level)
{
    return (level <= 0) ? MD_BULLET : (level == 1) ? MD_BULLET_2 : MD_BULLET_3;
}

short MdIsBullet(char c)
{
    return c == MD_BULLET || c == MD_BULLET_2 || c == MD_BULLET_3;
}

/* Characters that can make a line more than plain text, and the ones
   IsPunct is true of: looked up here in the loops that go over every
   character of a document. */
static char gSpecial[256];
static char gPunct[256];

static void InitTables(void)
{
    static const char kChars[] = "*_`[\\|#~";
    short k;

    if (gSpecial['*'])
        return;
    for (k = 0; kChars[k] != 0; k++)
        gSpecial[(unsigned char) kChars[k]] = 1;
    for (k = 0; k < 256; k++)
        gPunct[k] = (char) IsPunct((char) k);
}

/* n characters of plain text, all at once. */
static void PutPlain(Parser *p, const char *s, long n)
{
    long i;

    if (n <= 0)
        return;
    if (p->nRuns == 0 || p->runs[p->nRuns - 1].attr != 0 || p->runs[p->nRuns - 1].link != 0) {
        if (p->nRuns >= p->maxRuns)
            p->overflow = 1;
        else {
            MdRun *r = &p->runs[p->nRuns++];

            r->start = p->outLen;
            r->attr = 0;
            r->link = 0;
        }
    }
    for (i = 0; i < n; i++)
        p->out[p->outLen + i] = s[i];
    p->outLen += n;
}

static void Put(Parser *p, char c, unsigned short attr, unsigned short link)
{
    if (p->nRuns == 0 || p->runs[p->nRuns - 1].attr != attr ||
        p->runs[p->nRuns - 1].link != link) {
        if (p->nRuns >= p->maxRuns)
            p->overflow = 1;
        else {
            MdRun *r = &p->runs[p->nRuns++];

            r->start = p->outLen;
            r->attr = attr;
            r->link = link;
        }
    }
    p->out[p->outLen++] = c;
}

/* ---- Lines ---- */

static short FenceOpen(const char *s, long t, long e, char *ch, short *n)
{
    char c;
    long i;

    if (t >= e)
        return 0;
    c = s[t];
    if (c != '`' && c != '~')
        return 0;
    i = t;
    while (i < e && s[i] == c)
        i++;
    if (i - t < 3)
        return 0;
    *n = (short) (i - t);
    *ch = c;
    if (c == '`')
        for (; i < e; i++)
            if (s[i] == '`')
                return 0;
    return 1;
}

static short FenceClose(const char *s, long t, long e, char ch, short n)
{
    long i = t;

    while (i < e && s[i] == ch)
        i++;
    if (i - t < n)
        return 0;
    for (; i < e; i++)
        if (s[i] != ' ')
            return 0;
    return 1;
}

/* True if the line is part of a fenced code block, fences included. */
static short FenceLine(BlockState *st, const char *s, long ls, long le)
{
    long t = ls;

    while (t < le && s[t] == ' ')
        t++;
    if (st->inFence) {
        if (t - ls <= 3 && FenceClose(s, t, le, st->fenceCh, st->fenceLen))
            st->inFence = 0;
        return 1;
    }
    if (t - ls <= 3 && FenceOpen(s, t, le, &st->fenceCh, &st->fenceLen)) {
        st->inFence = 1;
        return 1;
    }
    return 0;
}

short MdIsFenceLine(const char *txt, long len)
{
    char ch;
    short n;
    long t = 0;

    while (t < len && txt[t] == ' ')
        t++;
    return t <= 3 && FenceOpen(txt, t, len, &ch, &n);
}

short MdFenceOpenAt(const char *txt, long len)
{
    BlockState st;
    long ls = 0;

    st.inFence = 0;
    while (ls < len) {
        long le = ls;

        while (le < len && txt[le] != '\r')
            le++;
        FenceLine(&st, txt, ls, le);
        ls = le + 1;
    }
    return st.inFence;
}

static short HasPipe(const char *s, long ls, long le)
{
    long i;

    for (i = ls; i < le; i++)
        if (s[i] == '|')
            return 1;
    return 0;
}

/* The "|---|:-:|" row under a table's header. */
static short IsDelimRow(const char *s, long ls, long le)
{
    short sawPipe = 0, sawDash = 0;
    long i;

    for (i = ls; i < le; i++) {
        if (s[i] == '|')
            sawPipe = 1;
        else if (s[i] == '-')
            sawDash = 1;
        else if (s[i] != ' ' && s[i] != ':')
            return 0;
    }
    return sawPipe && sawDash;
}

/* "---", "* * *" and the like. */
static short IsRule(const char *s, long t, long le)
{
    char c = s[t];
    short n = 0;
    long i;

    if (c != '*' && c != '-' && c != '_')
        return 0;
    for (i = t; i < le; i++) {
        if (s[i] == c)
            n++;
        else if (s[i] != ' ')
            return 0;
    }
    return n >= 3;
}

static void RawLine(Parser *p, long ls, long le, unsigned short attr, unsigned short link)
{
    long i;

    for (i = ls; i < le; i++)
        Put(p, p->src[i], attr, link);
}

/*
    A code block whose fences can be left out of the text: it is closed,
    has at least one line, and its two fence lines fit in the table. The
    line after the last one must be told apart from a last line that is
    empty, which takes a line ending after the closing fence.
*/
static short HideFenceAt(Parser *p, BlockState *st, long ls, long le)
{
    const char *s = p->src;
    MdTables *tab = p->tab;
    unsigned char *entry;
    char ch;
    short n;
    long t = ls;
    long cs, ce, i;
    long lastStart = -1, lastEnd = -1;

    if (tab == 0 || tab->fences == 0 || tab->fenceCount >= tab->maxFences ||
        (p->options & MD_OPT_PLAIN) || le - ls > MD_FENCE_MAX)
        return 0;
    while (t < le && s[t] == ' ')
        t++;
    if (t - ls > 3 || !FenceOpen(s, t, le, &ch, &n))
        return 0;

    cs = le + 1;
    for (;;) {
        if (cs > p->len)
            return 0;
        ce = cs;
        while (ce < p->len && s[ce] != '\r')
            ce++;
        t = cs;
        while (t < ce && s[t] == ' ')
            t++;
        if (t - cs <= 3 && FenceClose(s, t, ce, ch, n))
            break;
        lastStart = cs;
        lastEnd = ce;
        cs = ce + 1;
    }
    if (lastStart < 0 || ce - cs > MD_FENCE_MAX)
        return 0;
    if (lastEnd == lastStart && ce >= p->len)
        return 0;

    tab->fenceCount++;
    entry = tab->fences + 128L * tab->fenceCount;
    entry[0] = (unsigned char) (le - ls);
    for (i = ls; i < le; i++)
        entry[1 + i - ls] = (unsigned char) s[i];
    entry[64] = (unsigned char) (ce - cs);
    for (i = cs; i < ce; i++)
        entry[65 + i - cs] = (unsigned char) s[i];

    st->hideId = (unsigned char) tab->fenceCount;
    st->closeStart = cs;
    st->closeHasCR = (ce < p->len);
    return 1;
}

/* Whether the line at ns is one more row of the table before it. */
static short TableContinues(Parser *p, long ns)
{
    const char *s = p->src;
    long ne = ns, t = ns;
    char ch;
    short n;

    while (ne < p->len && s[ne] != '\r')
        ne++;
    if (!HasPipe(s, ns, ne))
        return 0;
    while (t < ne && s[t] == ' ')
        t++;
    return !(t - ns <= 3 && FenceOpen(s, t, ne, &ch, &n));
}

/*
    The cells of a table row, one after the other. *pos starts at the
    start of the line. Gives where the cell's text starts and ends, and
    whether a "|" closes it: the last cell of a row may do without.
    Returns 0 when there are no more.
*/
static short NextCell(const char *s, long ls, long le, long *pos, long *cs, long *ce,
                      short *closed)
{
    long j;

    if (*pos == ls) {
        long t = ls;

        while (t < le && s[t] == ' ')
            t++;
        if (t < le && s[t] == '|')
            *pos = t + 1;
    }
    for (j = *pos; j < le; j++) {
        if (s[j] == '\\' && j + 1 < le)
            j++;
        else if (s[j] == '|') {
            *cs = *pos;
            *ce = j;
            *pos = j + 1;
            *closed = 1;
            return 1;
        }
    }
    for (j = *pos; j < le; j++)
        if (s[j] != ' ') {
            *cs = *pos;
            *ce = le;
            *pos = le;
            *closed = 0;
            return 1;
        }
    return 0;
}

/* The line above or below a table: "+----+---+", as wide as its rows. */
static void Border(Parser *p, BlockState *st)
{
    unsigned short attr = (MD_KIND_TABLE << MD_KIND_SHIFT) | MD_PAD;
    short c, k;

    Put(p, '+', attr, 0);
    for (c = 0; c < st->ncols; c++) {
        for (k = 0; k < st->width[c] + 2; k++)
            Put(p, '-', attr, 0);
        Put(p, '+', attr, 0);
    }
}

/*
    What a cell has inside the spaces around it. Those spaces are not
    shown: how many there were is kept with the "|" on either side of
    the cell (see MD_KIND_TABLE). A cell of nothing but spaces has half
    of them on each side.
*/
static void Strip(const char *s, long cs, long ce, long *a, long *b)
{
    *a = cs;
    *b = ce;
    while (*a < *b && s[*a] == ' ')
        (*a)++;
    while (*b > *a && s[*b - 1] == ' ')
        (*b)--;
    if (*a == *b)
        *a = *b = cs + (ce - cs + 1) / 2;
}

/*
    A cell of the row under the header, as it should be: "---", ":--",
    ":-:" or "--:", with as many "-" as you like. Gives where its "-"
    start and end. Only one of them is shown, which stands for all of
    them (its run's link says how many more there are), so that a long
    rule does not make the column wide.
*/
static short RuleDashes(const char *s, long a, long b, long *d0, long *d1)
{
    long x = a;

    if (x < b && s[x] == ':')
        x++;
    *d0 = x;
    while (x < b && s[x] == '-')
        x++;
    *d1 = x;
    if (x < b && s[x] == ':')
        x++;
    return x == b && *d1 > *d0;
}

/*
    A table starts at ls. Every line of it is a row, whatever it has of
    "|": finds how many columns there are and how wide each has to be
    for every row to be shown with all of them, if there is room in out
    for that. The row under the header says which way each column is
    lined up.
*/
static void TableBegin(Parser *p, BlockState *st, long ls, long le)
{
    const char *s = p->src;
    long rs = ls;
    long rows = 0;
    long border = 1;
    short c;
    short closed;

    st->pad = !(p->options & MD_OPT_PLAIN);
    st->ncols = 0;
    for (c = 0; c < MAX_COLS; c++) {
        st->width[c] = 0;
        st->align[c] = 0;
    }

    st->hasHeader = 0;
    if (le < p->len) {
        long ne = le + 1, pos = le + 1, cs, ce, a, b;

        while (ne < p->len && s[ne] != '\r')
            ne++;
        st->hasHeader = IsDelimRow(s, le + 1, ne);
        c = 0;
        while (st->hasHeader && c < MAX_COLS &&
               NextCell(s, le + 1, ne, &pos, &cs, &ce, &closed)) {
            Strip(s, cs, ce, &a, &b);
            if (b > a && s[b - 1] == ':')
                st->align[c] = (s[a] == ':') ? 1 : 2;
            c++;
        }
    }

    while (rs <= p->len && st->pad) {
        long re = rs, pos = rs, cs, ce, a, b, d0, d1;
        short rule;

        while (re < p->len && s[re] != '\r')
            re++;
        if (rs > ls && !TableContinues(p, rs))
            break;
        rule = IsDelimRow(s, rs, re);
        if (re - rs > 255)
            st->pad = 0;
        c = 0;
        while (st->pad && NextCell(s, rs, re, &pos, &cs, &ce, &closed)) {
            if (c >= MAX_COLS) {
                st->pad = 0;
                break;
            }
            Strip(s, cs, ce, &a, &b);
            if (rule && RuleDashes(s, a, b, &d0, &d1))
                b -= d1 - d0 - 1;
            if (b - a > st->width[c])
                st->width[c] = (short) (b - a);
            c++;
        }
        if (c > st->ncols)
            st->ncols = c;
        rows++;
        rs = re + 1;
    }
    for (c = 0; c < st->ncols; c++)
        border += st->width[c] + 3;
    /* a row is as long as the line above it, after at most 3 spaces */
    if (st->ncols == 0 ||
        p->outLen + (rows + 2) * (border + 4) + (p->len + 1 - rs) > p->outCap)
        st->pad = 0;

    st->border = st->pad;
    st->hdrStart = ls;
    if (st->border) {
        Border(p, st);
        Put(p, '\r', (MD_KIND_TABLE << MD_KIND_SHIFT) | MD_PAD, 0);
    }
}

/*
    One row, shown with every column of the table, a "|" after each and
    a space on either side of what is in a cell, whatever the row itself
    has: all of that is MD_PAD, and the spaces the row does have around
    its cells are not shown. The row under the header is shown as a rule
    of "=", its ":" too.
*/
static void TableRow(Parser *p, BlockState *st, long ls, long le)
{
    const char *s = p->src;
    unsigned short attr = MD_KIND_TABLE << MD_KIND_SHIFT;
    short delim = IsDelimRow(s, ls, le);
    long pos = ls, cs, ce, a, b, i;
    long nextCs = 0, nextCe = 0;
    short c = 0, k, closed = 1, nextClosed = 1;
    short more;
    char bar = '|';
    char fill = delim ? '=' : ' ';
    unsigned short lead, trail = 0;

    if (!st->pad) {
        RawLine(p, ls, le, attr, 0);
        return;
    }

#define PUT_SRC(i) \
    do { \
        if (delim && s[i] == '-') Put(p, '=', attr | MD_JOIN, 0); \
        else if (delim && s[i] == ':') Put(p, '=', attr | MD_JOIN | MD_PAD, 0); \
        else Put(p, s[i], attr, 0); \
    } while (0)

    more = NextCell(s, ls, le, &pos, &nextCs, &nextCe, &nextClosed);

    /* The "|" the row starts with, or one put in for it. */
    i = ls;
    while (i < le && s[i] == ' ')
        i++;
    if (more)
        Strip(s, nextCs, nextCe, &a, &b);
    if (i < le && s[i] == '|') {
        RawLine(p, ls, i, attr, 0);
        lead = (unsigned short) (more ? a - nextCs : le - (i + 1));
        Put(p, bar, attr, lead);
    } else
        Put(p, bar, attr | MD_PAD, (unsigned short) (a - nextCs));

    while (more) {
        short room, before = 0;
        long split, rest, d0 = 0, d1 = 0;
        long hide = 0;

        cs = nextCs;
        ce = nextCe;
        closed = nextClosed;
        Strip(s, cs, ce, &a, &b);
        trail = (unsigned short) (ce - b);
        split = rest = b;
        if (delim && RuleDashes(s, a, b, &d0, &d1)) {
            hide = d1 - d0 - 1;
            split = d0 + 1;
            rest = d1;
        } else if (delim) {
            /* the rule grows in the middle, so that a ":" stays at its end */
            for (split = a; split < b && s[split] != '-'; split++)
                ;
            if (split < b)
                split++;
            rest = split;
        }
        room = st->width[c] - (short) (b - a - hide);
        if (delim)
            ;
        else if (st->align[c] == 2)
            before = room;
        else if (st->align[c] == 1)
            before = room / 2;

        Put(p, fill, attr | MD_PAD, 0);
        for (k = 0; k < before; k++)
            Put(p, ' ', attr | MD_PAD, 0);
        for (i = a; i < split; i++) {
            if (hide > 0 && i == d0)
                Put(p, '=', attr | MD_JOIN, (unsigned short) hide);
            else
                PUT_SRC(i);
        }
        for (k = before; k < room; k++)
            Put(p, (delim && split > a && s[split - 1] == '-') ? '=' : ' ', attr | MD_PAD, 0);
        for (i = rest; i < b; i++)
            PUT_SRC(i);
        Put(p, fill, attr | MD_PAD, 0);
        c++;

        /* The "|" after it, with the spaces on both sides of it. */
        more = NextCell(s, ls, le, &pos, &nextCs, &nextCe, &nextClosed);
        if (more) {
            Strip(s, nextCs, nextCe, &a, &b);
            lead = (unsigned short) (a - nextCs);
        } else
            lead = (unsigned short) (closed ? le - (ce + 1) : 0);
        if (closed)
            Put(p, bar, attr, (unsigned short) ((trail << 8) | lead));
        else
            Put(p, bar, attr | MD_PAD, (unsigned short) (trail << 8));
    }
    for (; c < st->ncols; c++) {
        for (k = 0; k < st->width[c] + 2; k++)
            Put(p, fill, attr | MD_PAD, 0);
        Put(p, bar, attr | MD_PAD, 0);
    }
#undef PUT_SRC
}

short MdIsDelimRow(const char *txt, long len)
{
    return IsDelimRow(txt, 0, len);
}

/* How deep the list item that is indent spaces in is: 0 for the outer
   list. An item further in than the one before it is one level deeper. */
static short ListLevel(BlockState *st, short indent)
{
    while (st->listDepth > 0 && st->listIndent[st->listDepth - 1] > indent)
        st->listDepth--;
    if (st->listDepth > 0 && st->listIndent[st->listDepth - 1] == indent)
        return st->listDepth - 1;
    if (st->listDepth < MAX_LIST)
        st->listIndent[st->listDepth++] = indent;
    return st->listDepth - 1;
}

/* ---- Within a line ---- */

/*
    Only a single backtick opens a code span, and only another single
    one closes it. Longer runs are left as they are.
*/
static long CodeClose(const char *s, long i, long e)
{
    long j = i + 1;

    if (j < e && s[j] == '`')
        return -1;
    while (j < e) {
        if (s[j] == '`') {
            long m = 1;

            while (j + m < e && s[j + m] == '`')
                m++;
            if (m == 1)
                return j;
            j += m;
        } else
            j++;
    }
    return -1;
}

/* "[text](url)" starting at i: where the "]" and the ")" are. */
static short LinkAt(Parser *p, long i, long e, long *cb, long *cp)
{
    const char *s = p->src;
    long b = i + 1;
    long c;

    while (b < e && s[b] != ']') {
        if (s[b] == '[')
            return 0;
        b++;
    }
    if (b >= e || b == i + 1 || b + 1 >= e || s[b + 1] != '(')
        return 0;
    c = b + 2;
    while (c < e && s[c] != ')')
        c++;
    if (c >= e || c - (b + 2) > 255)
        return 0;
    if (p->tab != 0 && p->tab->linkCount >= p->tab->maxLinks)
        return 0;
    *cb = b;
    *cp = c;
    return 1;
}

static unsigned char AddLink(Parser *p, const char *url, long urlLen)
{
    unsigned char *entry;
    long i;

    if (p->tab == 0)
        return 1;
    p->tab->linkCount++;
    entry = p->tab->urls + 256L * p->tab->linkCount;
    entry[0] = (unsigned char) urlLen;
    for (i = 0; i < urlLen; i++)
        entry[i + 1] = (unsigned char) url[i];
    return (unsigned char) p->tab->linkCount;
}

/*
    Pairs up the emphasis markers of one line the way CommonMark does:
    each run that can close looks back for the nearest run of the same
    character that can open, two characters making bold and one italic.
    What is left unpaired stays in the text as typed.
*/
static void ResolveDelims(Delim *d, short n)
{
    short ci, oi, k, use;

    for (ci = 0; ci < n; ci++) {
        Delim *c = &d[ci];

        if (!c->canClose)
            continue;
        while (c->rem > 0) {
            for (oi = ci - 1; oi >= 0; oi--) {
                Delim *o = &d[oi];

                if (!o->active || o->ch != c->ch || !o->canOpen || o->rem == 0)
                    continue;
                if ((o->canClose || c->canOpen) && (o->len + c->len) % 3 == 0 &&
                    !(o->len % 3 == 0 && c->len % 3 == 0))
                    continue;
                break;
            }
            if (oi < 0)
                break;
            use = (d[oi].rem >= 2 && c->rem >= 2) ? 2 : 1;
            d[oi].rem -= use;
            c->rem -= use;
            if (use == 2) {
                d[oi].openB++;
                c->closeB++;
            } else {
                d[oi].openI++;
                c->closeI++;
            }
            for (k = oi + 1; k < ci; k++)
                d[k].active = 0;
        }
        if (!c->canOpen)
            c->active = 0;
    }
}

static unsigned short EmphAttr(unsigned short base, const short *depthB, const short *depthI)
{
    if (depthB[0] + depthB[1] > 0)
        base |= MD_BOLD;
    if (depthB[1] > 0)
        base |= MD_US_BOLD;
    if (depthI[0] + depthI[1] > 0)
        base |= MD_ITALIC;
    if (depthI[1] > 0)
        base |= MD_US_ITALIC;
    return base;
}

static void Inline(Parser *p, long s, long e, unsigned short base, unsigned short link)
{
    const char *src = p->src;
    Delim d[MAX_DELIMS];
    short n = 0, di = 0;
    short depthB[2], depthI[2];
    short plain = p->options & MD_OPT_PLAIN;
    unsigned short cur;
    long i, j, k, cb, cp;

    /* First find the emphasis markers and pair them up... */
    i = s;
    while (i < e) {
        char c = src[i];

        if (!gSpecial[(unsigned char) c]) {
            i++;
        } else if (c == '\\' && i + 1 < e && IsPunct(src[i + 1])) {
            i += 2;
        } else if (c == '`') {
            j = CodeClose(src, i, e);
            if (j >= 0)
                i = j + 1;
            else
                while (i < e && src[i] == '`')
                    i++;
        } else if (c == '[' && !(base & MD_LINK) && LinkAt(p, i, e, &cb, &cp)) {
            i = cp + 1;
        } else if (c == '*' || c == '_') {
            long r = i;

            while (r < e && src[r] == c)
                r++;
            if (n < MAX_DELIMS) {
                char prev = (i > s) ? src[i - 1] : ' ';
                char next = (r < e) ? src[r] : ' ';
                short left = !IsSpace(next) &&
                             (!IsPunct(next) || IsSpace(prev) || IsPunct(prev));
                short right = !IsSpace(prev) &&
                              (!IsPunct(prev) || IsSpace(next) || IsPunct(next));
                Delim *dl = &d[n++];

                dl->pos = i;
                dl->len = dl->rem = (short) (r - i);
                dl->ch = c;
                dl->active = 1;
                dl->closeB = dl->closeI = dl->openB = dl->openI = 0;
                if (c == '*') {
                    dl->canOpen = (char) left;
                    dl->canClose = (char) right;
                } else {
                    /* "_" does nothing inside a word */
                    dl->canOpen = (char) (left && (!right || IsPunct(prev)));
                    dl->canClose = (char) (right && (!left || IsPunct(next)));
                }
            }
            i = r;
        } else
            i++;
    }
    ResolveDelims(d, n);

    /* ...then write the text out without them. */
    depthB[0] = depthB[1] = depthI[0] = depthI[1] = 0;
    cur = base;
    i = s;
    while (i < e) {
        char c = src[i];

        /* most characters are just text, in whatever is open */
        if (!gSpecial[(unsigned char) c]) {
            Put(p, c, cur, link);
            i++;
            continue;
        }
        cur = EmphAttr(base, depthB, depthI);

        if (c == '\\' && i + 1 < e && IsPunct(src[i + 1])) {
            if (plain) {
                Put(p, c, cur, link);
                Put(p, src[i + 1], cur, link);
            } else
                Put(p, src[i + 1], cur | MD_ESC, link);
            i += 2;
        } else if (c == '`') {
            j = CodeClose(src, i, e);
            if (j >= 0) {
                for (k = i + 1; k < j; k++)
                    Put(p, src[k], cur | MD_CODE, link);
                i = j + 1;
            } else
                while (i < e && src[i] == '`') {
                    Put(p, '`', cur | MD_LIT, link);
                    i++;
                }
        } else if (c == '[' && !(base & MD_LINK) && LinkAt(p, i, e, &cb, &cp)) {
            unsigned char id = AddLink(p, src + cb + 2, cp - (cb + 2));

            Inline(p, i + 1, cb, cur | MD_LINK, id);
            i = cp + 1;
        } else if (c == '*' || c == '_') {
            long r = i;

            while (r < e && src[r] == c)
                r++;
            if (di < n && d[di].pos == i) {
                short f = (c == '_');

                depthB[f] -= d[di].closeB;
                depthI[f] -= d[di].closeI;
                cur = EmphAttr(base, depthB, depthI);
                for (k = 0; k < d[di].rem; k++)
                    Put(p, c, cur | MD_LIT, link);
                depthB[f] += d[di].openB;
                depthI[f] += d[di].openI;
                di++;
            } else
                for (k = i; k < r; k++)
                    Put(p, c, cur | MD_LIT, link);
            cur = EmphAttr(base, depthB, depthI);
            i = r;
        } else {
            Put(p, c, (c == '[') ? (cur | MD_LIT) : cur, link);
            i++;
        }
    }
}

static void ParseLine(Parser *p, BlockState *st, long ls, long le, long len)
{
    const char *s = p->src;
    long t = ls;
    long i;
    short n;
    short numbered, bullet;

    while (t < le && s[t] == ' ')
        t++;

    /* Anything but an item, a blank line or an indented one ends a list. */
    i = t;
    while (i < le && i - t < 9 && s[i] >= '0' && s[i] <= '9')
        i++;
    numbered = (i > t && i + 1 < le && s[i] == '.' && s[i + 1] == ' ');
    bullet = (t + 1 < le && (s[t] == '-' || s[t] == '*' || s[t] == '+') && s[t + 1] == ' ');
    if (!numbered && !bullet && le > ls && t == ls)
        st->listDepth = 0;

    if (FenceLine(st, s, ls, le)) {
        st->inTable = 0;
        RawLine(p, ls, le, MD_KIND_CODE << MD_KIND_SHIFT, 0);
        return;
    }

    if (st->inTable) {
        if (HasPipe(s, ls, le)) {
            TableRow(p, st, ls, le);
            return;
        }
        st->inTable = 0;
    } else if (t < le && HasPipe(s, ls, le)) {
        long ne = le + 1;

        while (ne < len && s[ne] != '\r')
            ne++;
        if (s[t] == '|' || (le < len && IsDelimRow(s, le + 1, ne))) {
            st->inTable = 1;
            TableBegin(p, st, ls, le);
            TableRow(p, st, ls, le);
            return;
        }
    }

    n = 0;
    while (n < 6 && ls + n < le && s[ls + n] == '#')
        n++;
    if (n > 0 && ls + n + 1 < le && s[ls + n] == ' ') {
        RawLine(p, ls + n + 1, le, (unsigned short) (n << MD_KIND_SHIFT), 0);
        return;
    }

    if (t < le && IsRule(s, t, le)) {
        RawLine(p, ls, le, MD_LIT, 0);
        return;
    }

    if (bullet) {
        short level = ListLevel(st, (short) (t - ls));

        for (i = ls; i < t; i++)
            Put(p, ' ', 0, 0);
        if (p->options & MD_OPT_PLAIN)
            Put(p, s[t], 0, 0);
        else {
            short mark = (s[t] == '-') ? 1 : (s[t] == '*') ? 2 : 3;

            Put(p, MdBulletForLevel(level), (unsigned short) (mark << MD_MARK_SHIFT), 0);
        }
        Inline(p, t + 1, le, 0, 0);
        return;
    }

    if (numbered)
        ListLevel(st, (short) (t - ls));
    Inline(p, ls, le, 0, 0);
}

/* ---- The other way ---- */

typedef struct {
    const char *txt;
    const MdRun *runs;
    long nRuns;
    long ri;
    char *out;
    long n;
    const MdTables *tab;
    long cap;           /* how much room out has */
    const char *cmp;    /* if set, compare with this instead of writing */
    long cmpLen;
    short bad;
    char last;          /* last character written, and whether it was */
    char lastMarker;    /*   a marker */
    char pend;          /* bare "*", "_", "`" or "\" not yet written */
} Emitter;

enum { kLink, kBold, kItalic, kCode, kLevels };
enum { kText, kMarker, kBare };

static inline void Raw(Emitter *e, char c)
{
    if (e->cmp != 0) {
        if (e->n >= e->cmpLen || e->cmp[e->n] != c)
            e->bad = 1;
    } else if (e->out != 0 && e->n < e->cap)
        e->out[e->n] = c;
    e->n++;
}

/*
    A bare special character is held back until it is known what follows
    it: if that would change what it means (a marker of the same
    character right after a "*", any punctuation after a "\"), it gets a
    backslash after all.
*/
static void Out(Emitter *e, char c, short how)
{
    if (e->pend != 0) {
        if (e->pend == '\\' ? IsPunct(c) : (how == kMarker && c == e->pend))
            Raw(e, '\\');
        Raw(e, e->pend);
        e->pend = 0;
    }
    if (how == kBare)
        e->pend = c;
    else
        Raw(e, c);
    e->last = c;
    e->lastMarker = (how == kMarker);
}

static void Flush(Emitter *e)
{
    if (e->pend != 0) {
        Raw(e, e->pend);
        e->pend = 0;
    }
    e->last = 0;
    e->lastMarker = 0;
}

static unsigned short AttrAt(Emitter *e, long i, unsigned short *link)
{
    unsigned short attr;

    *link = 0;
    if (e->nRuns == 0)
        return 0;
    while (e->ri + 1 < e->nRuns && e->runs[e->ri + 1].start <= i)
        e->ri++;
    while (e->ri > 0 && e->runs[e->ri].start > i)
        e->ri--;
    if (e->runs[e->ri].start > i)
        return 0;
    attr = e->runs[e->ri].attr;
    if ((attr & MD_LINK) || MD_KIND(attr) == MD_KIND_CODE ||
        MD_KIND(attr) == MD_KIND_TABLE)
        *link = e->runs[e->ri].link;
    return attr;
}

/*
    Whether character i is to be written inside bold (or italic) markers.
    A marker next to a space is not a marker to anything else that reads
    markdown, so a space at either end of a bold stretch is left outside.
*/
static short Eff(Emitter *e, long i, long ls, long le, unsigned short flag)
{
    unsigned short link, l2;
    unsigned short a = AttrAt(e, i, &link);
    unsigned short a2;
    long j;

    if (!(a & flag))
        return 0;
    if (!IsSpace(e->txt[i]))
        return 1;
    for (j = i - 1; ; j--) {
        if (j < ls)
            return 0;
        a2 = AttrAt(e, j, &l2);
        if (!(a2 & flag) || l2 != link || ((a2 ^ a) & MD_LINK))
            return 0;
        if (!IsSpace(e->txt[j]))
            break;
    }
    for (j = i + 1; ; j++) {
        if (j >= le)
            return 0;
        a2 = AttrAt(e, j, &l2);
        if (!(a2 & flag) || l2 != link || ((a2 ^ a) & MD_LINK))
            return 0;
        if (!IsSpace(e->txt[j]))
            break;
    }
    return 1;
}

/* Where the link, bold or italic that character i is in comes to an end. */
static long LevelEnd(Emitter *e, long i, long ls, long le, short level)
{
    unsigned short link, l2;
    unsigned short a2;
    long j;

    AttrAt(e, i, &link);
    for (j = i + 1; j < le; j++) {
        if (level == kLink) {
            a2 = AttrAt(e, j, &l2);
            if (!(a2 & MD_LINK) || l2 != link)
                break;
        } else if (!Eff(e, j, ls, le, level == kBold ? MD_BOLD : MD_ITALIC))
            break;
    }
    return j;
}

/*
    Whether the emphasis that starts at i can be written with "_", as it
    was read. Only where that is sure to read back the same: the whole
    stretch is of one kind, and "_" would not end up inside a word.
*/
static short UnderscoreOK(Emitter *e, long i, long ls, long le, short level,
                          short markerBefore, short wantOther)
{
    unsigned short flag = (level == kBold) ? MD_BOLD : MD_ITALIC;
    unsigned short other = (level == kBold) ? MD_ITALIC : MD_BOLD;
    unsigned short tag = (level == kBold) ? MD_US_BOLD : MD_US_ITALIC;
    unsigned short link, l2;
    unsigned short a = AttrAt(e, i, &link);
    unsigned short a2, aPrev;
    long j;
    char c;

    if (!(a & tag))
        return 0;
    if (!markerBefore && i > ls && !IsSpace(e->txt[i - 1]) && !IsPunct(e->txt[i - 1]))
        return 0;
    for (j = i + 1; j < le; j++) {
        if (!Eff(e, j, ls, le, flag))
            break;
        a2 = AttrAt(e, j, &l2);
        if (((a2 ^ a) & MD_LINK) || l2 != link)
            return 0;
        if (Eff(e, j, ls, le, other) != wantOther)
            return 0;
    }
    if (j >= le)
        return 1;
    c = e->txt[j];
    if (IsSpace(c) || IsPunct(c))
        return 1;
    /* Otherwise some other marker has to come between it and the next
       character. */
    if (wantOther && !Eff(e, j, ls, le, other))
        return 1;
    a2 = AttrAt(e, j, &l2);
    aPrev = AttrAt(e, j - 1, &link);
    if (((a2 ^ aPrev) & MD_LINK) || l2 != link)
        return 1;
    if ((a2 & MD_CODE) && !(aPrev & MD_CODE))
        return 1;
    return 0;
}

static void CloseLevel(Emitter *e, short level, char mch, unsigned short link)
{
    const unsigned char *url;
    short k;

    switch (level) {
        case kCode:
            Out(e, '`', kMarker);
            break;
        case kItalic:
            Out(e, mch, kMarker);
            break;
        case kBold:
            Out(e, mch, kMarker);
            Out(e, mch, kMarker);
            break;
        case kLink:
            Out(e, ']', kMarker);
            Out(e, '(', kMarker);
            if (e->tab != 0 && link >= 1 && link <= e->tab->linkCount) {
                url = e->tab->urls + 256L * link;
                for (k = 1; k <= url[0]; k++)
                    Out(e, (char) url[k], kText);
            }
            Out(e, ')', kMarker);
            break;
    }
}

/* One character of the text itself, with a backslash if it needs one. */
static void OutChar(Emitter *e, long i, long le, unsigned short a)
{
    char c = e->txt[i];
    short lit = (a & MD_LIT) != 0;

    if (MD_MARK(a) != 0 && MdIsBullet(c)) {
        Out(e, "-*+"[MD_MARK(a) - 1], kText);
        return;
    }
    if ((a & MD_CODE) || !IsPunct(c)) {
        Out(e, c, kText);
        return;
    }
    if (a & MD_ESC) {
        Out(e, '\\', kText);
        Out(e, c, kText);
        return;
    }
    if (c == '\\') {
        Out(e, c, kBare);
        return;
    }
    if (c == '[') {
        long j;

        /* only means something if a "](" comes after it */
        for (j = i + 1; !lit && j + 1 < le; j++)
            if (e->txt[j] == ']' && e->txt[j + 1] == '(')
                break;
        if (!lit && j + 1 < le)
            Out(e, '\\', kText);
        Out(e, c, kText);
        return;
    }
    if (c == '*' || c == '_' || c == '`') {
        if (c == '_' && !lit && i + 1 < le && e->pend == 0 && !e->lastMarker &&
            e->last != 0 && !IsSpace(e->last) && !IsPunct(e->last) &&
            !IsSpace(e->txt[i + 1]) && !IsPunct(e->txt[i + 1])) {
            unsigned short l1, l2;
            unsigned short a2 = AttrAt(e, i + 1, &l2);

            AttrAt(e, i, &l1);
            /* inside a word "_" means nothing anyway */
            if (((a2 ^ a) & MD_INLINE_MASK) == 0 && l1 == l2)
                lit = 1;
        }
        if (lit && !(e->lastMarker && e->last == c))
            Out(e, c, kBare);
        else {
            Out(e, '\\', kText);
            Out(e, c, kText);
        }
        return;
    }
    Out(e, c, kText);
}

static void EmitInline(Emitter *e, long ls, long le)
{
    char type[kLevels], mch[kLevels];
    unsigned short openLink = 0;
    short sp = 0;
    long i;

    for (i = ls; i <= le; i++) {
        unsigned short a = 0;
        unsigned short link = 0;
        short want[kLevels];
        short ord[kLevels];
        long end[kLevels];
        short nOrd = 0;
        short marker = 0;
        short k, t, m;
        char c = 0;

        /* Plain text with nothing open: no marker starts or ends here.
           Most of a document is this. */
        if (i < le && sp == 0) {
            a = AttrAt(e, i, &link);
            if (!(a & MD_INLINE_MASK)) {
                /* ...and the rest of its run is the same */
                long runEnd = le;
                short simple = (MD_MARK(a) == 0 && !(a & (MD_ESC | MD_LIT)));

                if (e->nRuns > 0) {
                    if (e->runs[e->ri].start > i)
                        runEnd = e->runs[e->ri].start;
                    else if (e->ri + 1 < e->nRuns)
                        runEnd = e->runs[e->ri + 1].start;
                    if (runEnd > le)
                        runEnd = le;
                }
                do {
                    char ch = e->txt[i];

                    if (simple && e->pend == 0 && !gPunct[(unsigned char) ch]) {
                        Raw(e, ch);
                        e->last = ch;
                        e->lastMarker = 0;
                    } else
                        OutChar(e, i, le, a);
                } while (++i < runEnd);
                i--;
                continue;
            }
        }

        want[kLink] = want[kBold] = want[kItalic] = want[kCode] = 0;
        if (i < le) {
            c = e->txt[i];
            want[kBold] = Eff(e, i, ls, le, MD_BOLD);
            want[kItalic] = Eff(e, i, ls, le, MD_ITALIC);
            a = AttrAt(e, i, &link);
            want[kLink] = (a & MD_LINK) != 0;
            want[kCode] = (a & MD_CODE) != 0;
        }

        /* Close what ends here, and with it whatever was opened later. */
        for (k = 0; k < sp; k++) {
            t = type[k];
            if (!want[t] || (t == kLink && openLink != link))
                break;
        }
        while (sp > k) {
            sp--;
            CloseLevel(e, type[sp], mch[sp], openLink);
            marker = 1;
        }

        /* Open what starts here: whatever goes on longest first, so that
           it is the outer one, and code always innermost. */
        for (t = 0; t < kLevels; t++) {
            short open = 0;

            if (!want[t])
                continue;
            for (k = 0; k < sp; k++)
                if (type[k] == t)
                    open = 1;
            if (open || ((t == kBold || t == kItalic) && IsSpace(c)))
                continue;
            end[nOrd] = (t == kCode) ? -1 : LevelEnd(e, i, ls, le, t);
            for (m = nOrd; m > 0 && end[m - 1] < end[nOrd]; m--)
                ;
            for (k = nOrd; k > m; k--) {
                long tmpEnd = end[k];

                ord[k] = ord[k - 1];
                end[k] = end[k - 1];
                end[k - 1] = tmpEnd;
            }
            ord[m] = t;
            nOrd++;
        }
        for (m = 0; m < nOrd; m++) {
            t = ord[m];
            mch[sp] = '*';
            switch (t) {
                case kLink:
                    Out(e, '[', kMarker);
                    openLink = link;
                    break;
                case kBold:
                case kItalic:
                    if (UnderscoreOK(e, i, ls, le, t, marker,
                                     want[t == kBold ? kItalic : kBold]))
                        mch[sp] = '_';
                    Out(e, mch[sp], kMarker);
                    if (t == kBold)
                        Out(e, mch[sp], kMarker);
                    break;
                case kCode:
                    Out(e, '`', kMarker);
                    break;
            }
            type[sp++] = (char) t;
            marker = 1;
        }

        if (i < le)
            OutChar(e, i, le, a);
    }
    Flush(e);
}

/* One character of a row of a table. */
static void EmitTableChar(Emitter *e, long i)
{
    unsigned short link;
    unsigned short a = AttrAt(e, i, &link);
    long k;

    if (a & MD_JOIN) {
        /* of the rule: a "-" may stand for more (see RuleDashes) */
        Raw(e, (a & MD_PAD) ? ':' : '-');
        for (k = (a & MD_PAD) ? 0 : link; k > 0; k--)
            Raw(e, '-');
        return;
    }
    /* with the spaces that were around its cells (see Strip) */
    for (k = link >> 8; k > 0; k--)
        Raw(e, ' ');
    if (!(a & MD_PAD))
        Raw(e, e->txt[i]);
    for (k = link & 0xFF; k > 0; k--)
        Raw(e, ' ');
}

static void EmitLine(Emitter *e, long ls, long le, short blocks)
{
    short kind = 0;
    unsigned short link;
    long i;

    /* What was put in to line up a table is not written: not the line
       above it, which may come before its first row here. */
    while (ls < le && (AttrAt(e, ls, &link) & (MD_PAD | MD_JOIN)) == MD_PAD)
        ls++;
    if (le > ls)
        kind = MD_KIND(AttrAt(e, ls, &link));

    if (kind == MD_KIND_TABLE) {
        i = ls;
        while (i < le) {
            long j, k;
            long firstJoin = -1, lastJoin = -1, firstColon = -1, lastColon = -1;

            if (e->txt[i] == '|') {
                EmitTableChar(e, i);
                i++;
                continue;
            }
            /* One cell. In the rule under the header, a ":" typed at
               the left or right end of a cell says how the column is
               to be lined up from now on, instead of what the rule
               said (which is not shown: see TableRow). */
            for (j = i; j < le && e->txt[j] != '|'; j++) {
                unsigned short a = AttrAt(e, j, &link);

                if (a & MD_JOIN) {
                    if (firstJoin < 0)
                        firstJoin = j;
                    lastJoin = j;
                } else if (e->txt[j] == ':' && !(a & MD_PAD)) {
                    if (firstColon < 0)
                        firstColon = j;
                    lastColon = j;
                }
            }
            if (firstJoin >= 0 && firstColon >= 0) {
                short left = (firstColon < firstJoin);
                short right = (lastColon > lastJoin);

                if (left || right) {
                    Raw(e, left ? ':' : '-');
                    Raw(e, '-');
                    Raw(e, right ? ':' : '-');
                } else {
                    /* one in the middle means nothing: as it was */
                    for (k = i; k < j; k++)
                        if (AttrAt(e, k, &link) & MD_JOIN)
                            EmitTableChar(e, k);
                }
            } else
                for (k = i; k < j; k++)
                    EmitTableChar(e, k);
            i = j;
        }
    } else if (kind == MD_KIND_CODE || kind == MD_KIND_VERBATIM) {
        for (i = ls; i < le; i++)
            Raw(e, e->txt[i]);
    } else if (blocks && kind >= 1 && kind <= 6) {
        for (i = 0; i < kind; i++)
            Raw(e, '#');
        Raw(e, ' ');
        for (i = ls; i < le; i++)
            Raw(e, e->txt[i]);
    } else
        EmitInline(e, ls, le);
}

static void InitEmitter(Emitter *e, const char *txt, const MdRun *runs, long nRuns,
                        const MdTables *tab)
{
    e->txt = txt;
    e->runs = runs;
    e->nRuns = nRuns;
    e->ri = 0;
    e->out = 0;
    e->cap = 0x7FFFFFFFL;
    e->n = 0;
    e->tab = tab;
    e->cmp = 0;
    e->cmpLen = 0;
    e->bad = 0;
    e->last = 0;
    e->lastMarker = 0;
    e->pend = 0;
}

/* One of the two fence lines of code block id: "```" if it is not known. */
static void EmitFence(Emitter *e, unsigned char id, short closing)
{
    const unsigned char *line;
    short k;

    if (e->tab == 0 || e->tab->fences == 0 || id > e->tab->fenceCount) {
        for (k = 0; k < 3; k++)
            Raw(e, '`');
        return;
    }
    line = e->tab->fences + 128L * id + (closing ? 64 : 0);
    for (k = 1; k <= line[0]; k++)
        Raw(e, (char) line[k]);
}

long MdEmit(const char *txt, long len, const MdRun *runs, long nRuns,
            short blocks, char *out, const MdTables *tables)
{
    return MdEmitCap(txt, len, runs, nRuns, blocks, out, 0x7FFFFFFFL, tables);
}

long MdEmitCap(const char *txt, long len, const MdRun *runs, long nRuns,
               short blocks, char *out, long cap, const MdTables *tables)
{
    Emitter e;
    long ls = 0;
    unsigned char block = 0;

    InitTables();
    InitEmitter(&e, txt, runs, nRuns, tables);
    e.out = out;
    e.cap = cap;

    while (ls <= len) {
        long le = ls;
        unsigned char id = 0;
        unsigned short link;

        while (le < len && txt[le] != '\r')
            le++;

        /* A line of a code block whose fences are not in the text: put
           them back around it. An empty one is known by its line ending. */
        if (le > ls || le < len)
            if (MD_KIND(AttrAt(&e, ls, &link)) == MD_KIND_CODE)
                id = link;
        if (block != 0 && id != block) {
            EmitFence(&e, block, 1);
            Raw(&e, '\r');
            block = 0;
        }
        if (id != 0 && block == 0) {
            EmitFence(&e, id, 0);
            Raw(&e, '\r');
            block = id;
        }

        EmitLine(&e, ls, le, blocks);
        if (le < len && !(AttrAt(&e, le, &link) & MD_PAD))
            Raw(&e, '\r');
        ls = le + 1;
    }
    if (block != 0) {
        Raw(&e, '\r');
        EmitFence(&e, block, 1);
    }
    return e.n;
}

long MdParse(const char *src, long len, short options, char *out, long outCap,
             MdRun *runs, long maxRuns, long *nRuns, MdTables *tables)
{
    Parser p;
    BlockState st;
    long ls = 0;

    p.src = src;
    p.out = out;
    p.outLen = 0;
    p.runs = runs;
    p.maxRuns = maxRuns;
    p.nRuns = 0;
    p.overflow = 0;
    p.tab = tables;
    p.outCap = outCap;
    p.len = len;
    p.options = options;
    st.inFence = 0;
    st.inTable = 0;
    st.hideId = 0;
    st.listDepth = 0;
    InitTables();

    while (ls <= len) {
        long le = ls;
        long lineOut = p.outLen;
        long lineRuns = p.nRuns;
        short lineLinks = (tables != 0) ? tables->linkCount : 0;
        short blocks = (ls > 0 || (options & MD_OPT_LINE_START));
        char special = 0;

        while (le < len && src[le] != '\r') {
            special |= gSpecial[(unsigned char) src[le]];
            le++;
        }

        /* A code block without its fence lines: the lines between them,
           each with its line ending, and nothing of the fences. */
        if (st.hideId != 0) {
            if (ls == st.closeStart)
                st.hideId = 0;
            else {
                unsigned short attr = MD_KIND_CODE << MD_KIND_SHIFT;

                RawLine(&p, ls, le, attr, st.hideId);
                if (le + 1 != st.closeStart || st.closeHasCR)
                    Put(&p, '\r', attr, st.hideId);
            }
            ls = le + 1;
            continue;
        }
        if (blocks && !st.inFence && HideFenceAt(&p, &st, ls, le)) {
            st.inTable = 0;
            ls = le + 1;
            continue;
        }

        /* A line of nothing but plain text, which is most of them, is
           what it is: no need to take it apart and check that it goes
           back together. Only a list item ("- ", "+ ", "1. ") can start
           without one of the special characters. */
        if (!special && !st.inFence) {
            long t = ls;

            while (t < le && src[t] == ' ')
                t++;
            if (!blocks || t >= le ||
                (src[t] != '-' && src[t] != '+' && !(src[t] >= '0' && src[t] <= '9'))) {
                if (blocks && le > ls && t == ls)
                    st.listDepth = 0;
                PutPlain(&p, src + ls, le - ls);
                if (le < len)
                    Put(&p, '\r', 0, 0);
                ls = le + 1;
                continue;
            }
        }

        if (blocks)
            ParseLine(&p, &st, ls, le, len);
        else
            Inline(&p, ls, le, 0, 0);

        /* Would this line be written back the way it was? If not, leave
           it alone. */
        if (!(options & MD_OPT_PLAIN) && tables != 0 && !p.overflow) {
            Emitter e;
            /* from the run before, which the line may have carried on */
            long first = (lineRuns > 0) ? lineRuns - 1 : 0;

            InitEmitter(&e, out, runs + first, p.nRuns - first, tables);
            e.cmp = src + ls;
            e.cmpLen = le - ls;
            EmitLine(&e, lineOut, p.outLen, blocks);
            if (e.bad || e.n != le - ls) {
                p.outLen = lineOut;
                p.nRuns = lineRuns;
                tables->linkCount = lineLinks;
                RawLine(&p, ls, le, MD_KIND_VERBATIM << MD_KIND_SHIFT, 0);
            }
        }

        if (blocks && st.inTable) {
            /* The end of a table row is in the row's style too, or the
               line would be as tall as ordinary text. After the last row
               comes the line below the table. */
            unsigned short attr = MD_KIND_TABLE << MD_KIND_SHIFT;

            if (le < len && TableContinues(&p, le + 1))
                Put(&p, '\r', attr, 0);
            else {
                st.inTable = 0;
                if (le < len)
                    Put(&p, '\r', attr, 0);
                if (st.border) {
                    if (le >= len)
                        Put(&p, '\r', attr | MD_PAD, 0);
                    Border(&p, &st);
                    if (le < len)
                        Put(&p, '\r', attr | MD_PAD, 0);
                }
            }
        } else if (le < len)
            Put(&p, '\r', 0, 0);
        ls = le + 1;
    }

    *nRuns = p.overflow ? -1 : p.nRuns;
    return p.outLen;
}

/* ---- Following a link ---- */

short MdSlug(const char *txt, long len, char *out, short max)
{
    short n = 0;
    long i;

    for (i = 0; i < len && n < max; i++) {
        unsigned char c = (unsigned char) txt[i];

        if (c >= 'A' && c <= 'Z')
            out[n++] = (char) (c + ('a' - 'A'));
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                 c == '-' || c == '_' || c >= 0x80)
            out[n++] = (char) c;
        else if (c == ' ')
            out[n++] = '-';
    }
    return n;
}

static short HexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static short StartsWith(const char *s, long len, const char *word)
{
    long i;

    for (i = 0; word[i] != 0; i++) {
        char c;

        if (i >= len)
            return 0;
        c = s[i];
        if (c >= 'A' && c <= 'Z')
            c = (char) (c + ('a' - 'A'));
        if (c != word[i])
            return 0;
    }
    return 1;
}

short MdLinkToMacPath(const char *url, long len, unsigned char *out)
{
    char buf[256];
    short n = 0, o = 0;
    short slash = 0;
    long i, start;

    if (StartsWith(url, len, "file:")) {
        url += 5;
        len -= 5;
        if (StartsWith(url, len, "//")) {
            /* "file://host/path": the path starts at the next "/" */
            url += 2;
            len -= 2;
            while (len > 0 && url[0] != '/') {
                url++;
                len--;
            }
        }
    } else {
        /* any other "scheme://" or "mailto:" is not a file */
        for (i = 0; i < len && ((url[i] >= 'a' && url[i] <= 'z') ||
                                (url[i] >= 'A' && url[i] <= 'Z')); i++)
            ;
        if (i > 0 && i + 2 < len && url[i] == ':' && url[i + 1] == '/' && url[i + 2] == '/')
            return 0;
        if (StartsWith(url, len, "mailto:"))
            return 0;
    }

    /* without "#section" and "?query", and with "%20" as a space */
    for (i = 0; i < len && url[i] != '#' && url[i] != '?'; i++) {
        char c = url[i];

        if (c == '%' && i + 2 < len && HexVal(url[i + 1]) >= 0 && HexVal(url[i + 2]) >= 0) {
            c = (char) (HexVal(url[i + 1]) * 16 + HexVal(url[i + 2]));
            i += 2;
        }
        if (n >= 255)
            return 0;
        if (c == '/')
            slash = 1;
        buf[n++] = c;
    }
    if (n == 0)
        return 0;

    if (!slash) {
        /* a name on its own, or a Macintosh path already */
        for (i = 0; i < n; i++)
            out[1 + i] = (unsigned char) buf[i];
        out[0] = (unsigned char) n;
        return 1;
    }

    /* "/Disk/folder/file" is "Disk:folder:file"; "folder/file" is
       ":folder:file", and every ".." in it one more ":". */
    i = 0;
    if (buf[0] == '/') {
        while (i < n && buf[i] == '/')
            i++;
    } else
        out[++o] = ':';
    while (i < n) {
        start = i;
        while (i < n && buf[i] != '/')
            i++;
        if (i - start == 2 && buf[start] == '.' && buf[start + 1] == '.') {
            if (o >= 255)
                return 0;
            out[++o] = ':';
        } else if (!(i - start == 1 && buf[start] == '.') && i > start) {
            if (o + (i - start) + 1 > 255)
                return 0;
            for (; start < i; start++)
                out[++o] = (unsigned char) ((buf[start] == ':') ? '/' : buf[start]);
            if (i < n)
                out[++o] = ':';
        }
        while (i < n && buf[i] == '/')
            i++;
    }
    out[0] = (unsigned char) o;
    return o > 0;
}
