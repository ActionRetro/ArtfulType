#include "app.h"

short AddLinkURL(const unsigned char *url)
{
    if (gLinkCount >= MAX_LINKS)
        return 0;
    gLinkCount++;
    BlockMove((Ptr) url, (Ptr) gLinkURLs[gLinkCount], url[0] + 1);
    return gLinkCount;
}

/*
    Markdown mode shows raw syntax with no visual styling at all -- just
    plain uniform text at the current zoom size. Selection is preserved
    since this gets called after Style-menu edits that already placed
    the caret somewhere meaningful.
*/
void ClearStyles(void)
{
    TextStyle ts;
    short fontNum;
    short savedStart = (**gTE).selStart;
    short savedEnd = (**gTE).selEnd;

    GetFNum("\pTimes", &fontNum);
    ts.tsFont = fontNum;
    ts.tsFace = normal;
    ts.tsSize = CurrentFontSize();
    ts.tsColor.red = ts.tsColor.green = ts.tsColor.blue = 0;

    TESetSelect(0, 32767, gTE);
    TESetStyle(doFont + doFace + doSize + doColor, &ts, true, gTE);

    TESetSelect(savedStart, savedEnd, gTE);
}


/*
    Writer mode: gHiddenTE holds the text of gTE's canonical markdown
    with the markers taken out, and shows what they meant as TextEdit
    styles. mdparse.c does the taking apart and putting back; the
    functions here turn its runs into styles and styles into runs.

    What a style cannot show (see the MD_ bits above MD_INLINE_MASK in
    mdparse.h) is kept in tsColor.green, next to the link ID that is
    already kept in tsColor.red; tsColor.blue says which code block a
    line belongs to, when its fence lines are not in the text (they are
    in gFenceText). TextEdit carries all three along with the text
    through every insert and delete. They are small numbers, so the
    text is still drawn black.
*/
/*
    gTE and gHiddenTE are both bound to gWindow (a TE record draws into
    whatever GrafPort was current at TEStyleNew time, for its whole
    lifetime, regardless of which one is "active" later) -- so editing
    the *inactive* record still paints onto the window. Moving its
    viewRect off-screen for the duration of a rebuild makes those calls
    draw nothing, since drawing is clipped to viewRect every time.
*/
#define OFFSCREEN_COORD (-32000)

void SuppressDrawing(TEHandle te, Rect *saved)
{
    *saved = (**te).viewRect;
    SetRect(&(**te).viewRect, OFFSCREEN_COORD, OFFSCREEN_COORD,
            OFFSCREEN_COORD + 100, OFFSCREEN_COORD + 100);
}

void RestoreDrawing(TEHandle te, Rect *saved)
{
    (**te).viewRect = *saved;
}

#define kTagMask 0x0FFF
#define HCH(i) ((*(**gHiddenTE).hText)[i])

/* The two fonts' numbers: looked up by name once, not for every run. */
static short gTimesFont, gMonacoFont;

static void FindFonts(void)
{
    if (gMonacoFont == 0) {
        GetFNum("\pTimes", &gTimesFont);
        GetFNum("\pMonaco", &gMonacoFont);
    }
}

static void StyleForAttr(unsigned short attr, unsigned short link, TextStyle *ts)
{
    short kind = MD_KIND(attr);
    short base = CurrentFontSize();

    FindFonts();
    if ((attr & MD_CODE) || kind == MD_KIND_CODE || kind == MD_KIND_TABLE)
        ts->tsFont = gMonacoFont;
    else
        ts->tsFont = gTimesFont;

    ts->tsFace = normal;
    if ((attr & MD_BOLD) || (kind >= 1 && kind <= 6))
        ts->tsFace |= bold;
    if (attr & MD_ITALIC)
        ts->tsFace |= italic;
    if (attr & MD_LINK)
        ts->tsFace |= underline;
    /* Nothing in a table: bold would make every character a pixel
       wider and push the row out of line with the others. */
    if (kind == MD_KIND_TABLE)
        ts->tsFace = normal;

    /* Headings 4 to 6 are bold at the size of the text around them. */
    ts->tsSize = base;
    if (kind >= 1 && kind <= 3)
        ts->tsSize = base + (4 - kind) * 4;
    else if (kind == MD_KIND_TABLE)
        ts->tsSize = TableFontSize(base);
    else if ((attr & MD_CODE) || kind == MD_KIND_CODE)
        ts->tsSize = CodeFontSize(base);

    ts->tsColor.red = (attr & MD_LINK) ? link : 0;
    ts->tsColor.green = attr >> MD_TAG_SHIFT;
    ts->tsColor.blue = (kind == MD_KIND_CODE) ? link : 0;
    if (kind == MD_KIND_TABLE) {
        /* In a table: how many spaces the markdown has after and before
           a "|", which are not shown (or how many more "-" the one
           shown in the rule under the header stands for). */
        ts->tsColor.red = link & 0xFF;
        ts->tsColor.blue = link >> 8;
    }
}

static unsigned short AttrForStyle(const TextStyle *st, short monacoFont,
                                   unsigned short *link)
{
    unsigned short attr = (unsigned short) ((st->tsColor.green & kTagMask) << MD_TAG_SHIFT);
    short kind = MD_KIND(attr);

    *link = 0;
    if (kind == MD_KIND_CODE && st->tsColor.blue <= MAX_FENCES)
        *link = (unsigned char) st->tsColor.blue;
    if (kind == MD_KIND_TABLE) {
        *link = (unsigned short) (((st->tsColor.blue & 0xFF) << 8) | (st->tsColor.red & 0xFF));
        return attr;
    }
    if (st->tsFace & italic)
        attr |= MD_ITALIC;
    if (st->tsFace & underline) {
        attr |= MD_LINK;
        if (st->tsColor.red <= MAX_LINKS)
            *link = (unsigned char) st->tsColor.red;
    }
    if (st->tsFont == monacoFont && kind != MD_KIND_CODE && kind != MD_KIND_TABLE)
        attr |= MD_CODE;
    if (st->tsFace & bold) {
        attr |= MD_BOLD;
        /* A heading made with the Style menu before it had a tag. Only
           counts where it is at the start of a line (see MdEmit). */
        if (kind == 0) {
            short lvl;

            for (lvl = 1; lvl <= 3; lvl++)
                if (st->tsSize == CurrentFontSize() + (4 - lvl) * 4)
                    attr |= lvl << MD_KIND_SHIFT;
        }
    }
    return attr;
}

/* What kind of line (MD_KIND_...) a character in this style is part of. */
short StyleLineKind(const TextStyle *st)
{
    return MD_KIND((st->tsColor.green & kTagMask) << MD_TAG_SHIFT);
}

/* The invisible part (see mdparse.h) of what the character at pos is. */
static unsigned short TagAt(long pos)
{
    TextStyle st;
    short lh, fa;

    if (pos < 0 || pos >= (**gHiddenTE).teLength)
        return 0;
    TEGetStyle((short) pos, &st, &lh, &fa, gHiddenTE);
    return (unsigned short) ((st.tsColor.green & kTagMask) << MD_TAG_SHIFT);
}

/* What kind of line (MD_KIND_...) starts at lineStart in gHiddenTE. */
static short LineKindAt(TEHandle te, long lineStart)
{
    TextStyle st;
    short lh, fa;

    if (lineStart >= (**te).teLength || (*(**te).hText)[lineStart] == '\r')
        return 0;
    TEGetStyle((short) lineStart, &st, &lh, &fa, te);
    return MD_KIND((st.tsColor.green & kTagMask) << MD_TAG_SHIFT);
}

/* Which code block (see gFenceText) the character at pos is in, if any. */
static unsigned char CodeIdAt(long pos)
{
    TextStyle st;
    short lh, fa;

    if (pos >= (**gHiddenTE).teLength)
        return 0;
    TEGetStyle((short) pos, &st, &lh, &fa, gHiddenTE);
    if (MD_KIND((st.tsColor.green & kTagMask) << MD_TAG_SHIFT) != MD_KIND_CODE ||
        st.tsColor.blue > MAX_FENCES)
        return 0;
    return (unsigned char) st.tsColor.blue;
}

static void GetTables(MdTables *tab)
{
    tab->urls = (unsigned char *) gLinkURLs;
    tab->linkCount = gLinkCount;
    tab->maxLinks = MAX_LINKS;
    tab->fences = (unsigned char *) gFenceText;
    tab->fenceCount = gFenceCount;
    tab->maxFences = MAX_FENCES;
}

static Boolean IsVerbatimKind(short kind)
{
    return kind == MD_KIND_CODE || kind == MD_KIND_TABLE || kind == MD_KIND_VERBATIM;
}

/*
    The styles of te's text from start to end, as runs counted from
    start. Read straight from TextEdit's own table of style runs (Inside
    Macintosh V, TEStyleRec): asking TEGetStyle about every character
    takes a Mac Plus several seconds for a few pages of text, and this is
    done every time a typing run starts.
*/
static Handle CollectRuns(TEHandle te, long start, long end, long *nRuns)
{
    TEStyleHandle styleH = TEGetStyleHandle(te);
    long count = (**styleH).nRuns;
    Handle h = NewHandle((count + 1) * sizeof(MdRun));
    long n = 0;
    long k;
    short monacoFont;
    unsigned short lastAttr = 0;
    unsigned short lastLink = 0;

    GetFNum("\pMonaco", &monacoFont);

    for (k = 0; k < count; k++) {
        long runStart = (**styleH).runs[k].startChar;
        long runEnd = (**styleH).runs[k + 1].startChar;
        STElement *el;
        TextStyle st;
        unsigned short attr;
        unsigned short link;
        MdRun *r;

        if (runStart < start)
            runStart = start;
        if (runEnd > end)
            runEnd = end;
        if (runStart >= runEnd)
            continue;

        el = &(*(**styleH).styleTab)[(**styleH).runs[k].styleIndex];
        st.tsFont = el->stFont;
        st.tsFace = el->stFace;
        st.tsSize = el->stSize;
        st.tsColor = el->stColor;
        attr = AttrForStyle(&st, monacoFont, &link);
        if (n > 0 && attr == lastAttr && link == lastLink)
            continue;

        r = &((MdRun *) *h)[n++];
        r->start = runStart - start;
        r->attr = attr;
        r->link = link;
        lastAttr = attr;
        lastLink = link;
    }

    *nRuns = n;
    return h;
}

/* Gives the text at offset in te, textLen long, the styles of the runs. */
static void ApplyRuns(TEHandle te, long offset, Handle runsH, long nRuns, long textLen)
{
    long k;

    for (k = 0; k < nRuns; k++) {
        MdRun r = ((MdRun *) *runsH)[k];
        long end = (k + 1 < nRuns) ? ((MdRun *) *runsH)[k + 1].start : textLen;
        TextStyle ts;

        if (r.attr == 0)
            continue;
        StyleForAttr(r.attr, r.link, &ts);
        TESetSelect((short) (offset + r.start), (short) (offset + end), te);
        TESetStyle(doFont + doFace + doSize + doColor, &ts, true, te);
    }
}

static void SetBaseStyle(TEHandle te);

/* How tall a line of text in this font is, and how far above its
   baseline it reaches: what TextEdit wants to be told with a style. */
static void LineMetrics(short font, short size, Style face, short *height, short *ascent)
{
    static struct {
        short font, size, height, ascent;
        Style face;
    } cache[16];
    static short used = 0, next = 0;
    GrafPtr savePort;
    short saveFont, saveSize;
    Style saveFace;
    FontInfo info;
    short k;

    for (k = 0; k < used; k++)
        if (cache[k].font == font && cache[k].size == size && cache[k].face == face) {
            *height = cache[k].height;
            *ascent = cache[k].ascent;
            return;
        }

    GetPort(&savePort);
    SetPort(gWindow);
    saveFont = gWindow->txFont;
    saveSize = gWindow->txSize;
    saveFace = gWindow->txFace;
    TextFont(font);
    TextSize(size);
    TextFace(face);
    GetFontInfo(&info);
    TextFont(saveFont);
    TextSize(saveSize);
    TextFace(saveFace);
    SetPort(savePort);

    *height = info.ascent + info.descent + info.leading;
    *ascent = info.ascent;
    cache[next].font = font;
    cache[next].size = size;
    cache[next].face = face;
    cache[next].height = *height;
    cache[next].ascent = *ascent;
    next = (next + 1) % 16;
    if (used < 16)
        used++;
}

/*
    Puts text in at te's selection with the styles of the runs, all in
    one call to TextEdit. Setting the style of one run after another
    (ApplyRuns) has TextEdit work out the lines of the text again for
    every run, which for a few pages takes a Mac Plus many seconds.
*/
static void InsertStyled(TEHandle te, Handle textH, long textLen, Handle runsH, long nRuns)
{
    long count = nRuns + 1;
    StScrpHandle scrap;
    short n = 0;
    long k;

    scrap = (StScrpHandle) NewHandle(sizeof(short) + count * sizeof(ScrpSTElement));
    if (scrap == NULL) {
        long start = (**te).selStart;

        HLock(textH);
        TEInsert(*textH, textLen, te);
        HUnlock(textH);
        TESetSelect((short) start, (short) (start + textLen), te);
        SetBaseStyle(te);
        ApplyRuns(te, start, runsH, nRuns, textLen);
        TESetSelect((short) (start + textLen), (short) (start + textLen), te);
        return;
    }

    for (k = -1; k < nRuns; k++) {
        MdRun r;
        TextStyle ts;
        ScrpSTElement *el;

        if (k < 0) {
            /* what comes before the first run is plain text */
            if (nRuns > 0 && ((MdRun *) *runsH)[0].start == 0)
                continue;
            r.start = 0;
            r.attr = 0;
            r.link = 0;
        } else
            r = ((MdRun *) *runsH)[k];
        StyleForAttr(r.attr, r.link, &ts);
        el = &(**scrap).scrpStyleTab[n++];
        el->scrpStartChar = r.start;
        el->scrpFont = ts.tsFont;
        el->scrpFace = ts.tsFace;
        el->filler = 0;
        el->scrpSize = ts.tsSize;
        el->scrpColor = ts.tsColor;
        {
            short height, ascent;

            LineMetrics(ts.tsFont, ts.tsSize, ts.tsFace, &height, &ascent);
            el = &(**scrap).scrpStyleTab[n - 1];
            el->scrpHeight = height;
            el->scrpAscent = ascent;
        }
    }
    (**scrap).scrpNStyles = n;

    HLock(textH);
    TEStyleInsert(*textH, textLen, scrap, te);
    HUnlock(textH);
    DisposeHandle((Handle) scrap);
}

/*
    Runs MdParse over srcH, with as many runs as it turns out to need,
    and gives back the text in a new handle. Links and code blocks found
    are numbered after firstLink and firstFence. room is how much text
    there may be at most: tables come out longer than they went in, and
    TextEdit holds 32K. If there is no memory for the runs the text is
    passed through as written, which loses nothing.
*/
#define kTextMax 32000

static Handle ParseMarkdown(Handle srcH, long len, short options,
                            short firstLink, short firstFence, long room,
                            Handle *outH, long *outLen, long *nRuns)
{
    long maxRuns = 256;
    long outCap = 2 * len + 2048;
    Handle runsH;
    MdTables tab;

    if (outCap > room)
        outCap = room;
    if (outCap < len)
        outCap = len;
    *outH = NewHandle(outCap + 1);

    for (;;) {
        runsH = NewHandle(maxRuns * sizeof(MdRun));
        if (runsH == NULL)
            break;
        gLinkCount = firstLink;
        gFenceCount = firstFence;
        GetTables(&tab);
        HLock(srcH);
        HLock(*outH);
        HLock(runsH);
        *outLen = MdParse(*srcH, len, options, **outH, outCap,
                          (MdRun *) *runsH, maxRuns, nRuns, &tab);
        HUnlock(srcH);
        HUnlock(*outH);
        HUnlock(runsH);
        gLinkCount = tab.linkCount;
        gFenceCount = tab.fenceCount;
        if (*nRuns >= 0)
            return runsH;
        DisposeHandle(runsH);
        maxRuns *= 2;
    }

    gLinkCount = firstLink;
    gFenceCount = firstFence;
    BlockMove(*srcH, **outH, len);
    *outLen = len;
    *nRuns = 0;
    return NewHandle(0);
}

static void SetBaseStyle(TEHandle te)
{
    TextStyle ts;

    GetFNum("\pTimes", &ts.tsFont);
    ts.tsFace = normal;
    ts.tsSize = CurrentFontSize();
    ts.tsColor.red = ts.tsColor.green = ts.tsColor.blue = 0;
    TESetStyle(doFont + doFace + doSize + doColor, &ts, true, te);
}

/*
    Builds gHiddenTE from gTE's canonical markdown text. gTE's text is
    not touched, and stays what is saved until something is changed in
    Writer mode (gHiddenDirty).
*/
void BuildHiddenView(void)
{
    Handle outH;
    Handle runsH;
    long len;
    long outLen;
    long nRuns;
    Rect savedViewRect;

    /* Parsing the whole document and applying one TESetStyle call per
       styled span is, on real 68000 hardware, slow enough on a long,
       heavily-styled document to look like the app has hung. A watch
       cursor doesn't make it faster, but it stops it from looking
       broken -- the actual fix for the underlying slowness (lazy/
       incremental styling) is a much bigger, riskier change. */
    SetCursor(*GetCursor(watchCursor));

    len = (**gTE).teLength;
    runsH = ParseMarkdown((**gTE).hText, len, MD_OPT_LINE_START, 0, 0, kTextMax,
                          &outH, &outLen, &nRuns);

    SuppressDrawing(gHiddenTE, &savedViewRect);

    TESetSelect(0, 32767, gHiddenTE);
    TEDelete(gHiddenTE);
    InsertStyled(gHiddenTE, outH, outLen, runsH, nRuns);
    DisposeHandle(outH);
    DisposeHandle(runsH);

    TESetSelect(0, 0, gHiddenTE);

    RestoreDrawing(gHiddenTE, &savedViewRect);

    gHiddenDirty = false;
    InitCursor();
}

/*
    Reverse direction: reads gHiddenTE's text and style runs and writes
    gTE's canonical text again from them. Only when something was
    changed in Writer mode: until then gTE still holds the text as it
    was opened, and looking at a document never rewrites it.
*/
void SyncHiddenToCanonical(void)
{
    Handle srcH;
    Handle runsH;
    Handle outH;
    long len;
    long nRuns;
    long outLen;
    long cap;
    Rect savedViewRect;
    MdTables tab;

    if (!gHiddenDirty)
        return;

    /* Same reasoning as the watch cursor in BuildHiddenView -- this is
       the reverse direction, called on save, mode switch, and (more
       frequently) at the start of every typing run via PushUndoSnapshot/
       PushRedoSnapshot, so a long, heavily-styled document can make it
       pause noticeably mid-typing too. */
    SetCursor(*GetCursor(watchCursor));

    len = (**gHiddenTE).teLength;
    runsH = CollectRuns(gHiddenTE, 0, len, &nRuns);
    srcH = (**gHiddenTE).hText;

    GetTables(&tab);
    HLock(srcH);
    HLock(runsH);
    /* Written once, into more room than it is likely to need; only if
       that was not enough, a second time into what it does need. */
    cap = len + len / 4 + 2048;
    outH = NewHandle(cap);
    if (outH == NULL) {
        cap = 0;
        outH = NewHandle(0);
    }
    HLock(outH);
    outLen = MdEmitCap(*srcH, len, (MdRun *) *runsH, nRuns, true, *outH, cap, &tab);
    HUnlock(outH);
    if (outLen > cap) {
        SetHandleSize(outH, outLen);
        HLock(outH);
        MdEmit(*srcH, len, (MdRun *) *runsH, nRuns, true, *outH, &tab);
        HUnlock(outH);
    }
    HUnlock(srcH);
    DisposeHandle(runsH);

    SuppressDrawing(gTE, &savedViewRect);

    /* In with its one plain style, rather than styled afterwards. */
    TESetSelect(0, 32767, gTE);
    TEDelete(gTE);
    runsH = NewHandle(0);
    InsertStyled(gTE, outH, outLen, runsH, 0);
    DisposeHandle(runsH);
    DisposeHandle(outH);
    TESetSelect(0, 0, gTE);

    RestoreDrawing(gTE, &savedViewRect);

    gHiddenDirty = false;
    InitCursor();
}

/*
    Cut/Copy/Paste go through the Scrap Manager directly (ZeroScrap/
    PutScrap/GetScrap) rather than the usual TECut/TECopy/TEPaste +
    TEToScrap/TEFromScrap pattern -- TEToScrap/TEFromScrap are declared
    in this toolchain's headers but have no actual implementation
    linked anywhere (confirmed: linker error, not a typo), so they're
    unusable here.

    Styling still survives a copy within Writer mode, just not via the
    clipboard's own (unavailable) style support: copying a Writer-mode
    selection writes it as markdown text (what SyncHiddenToCanonical
    writes for the whole document, except that a heading is not written
    as one, since a selection need not be whole lines), and pasting
    back into Writer mode reads that text as markdown and applies the
    styles. Plain text round-trips unchanged either way, including
    to/from other apps -- a paste that happens to contain a "*" or "`"
    pair from some other source will be read as markdown, an accepted
    trade-off for getting styled copy/paste working at all. Markdown
    mode's copy/paste is untouched -- the selection is already raw
    markdown text, no encoding/decoding needed.
*/
Handle EncodeSelectionAsMarkdown(short start, short end, TEHandle te)
{
    Handle srcH;
    Handle runsH;
    Handle outH;
    long nRuns;
    long outLen;
    MdTables tab;

    runsH = CollectRuns(te, start, end, &nRuns);
    srcH = (**te).hText;

    GetTables(&tab);
    HLock(srcH);
    HLock(runsH);
    outLen = MdEmit(*srcH + start, end - start, (MdRun *) *runsH, nRuns, false, NULL, &tab);
    outH = NewHandle(outLen);
    HLock(outH);
    MdEmit(*srcH + start, end - start, (MdRun *) *runsH, nRuns, false, *outH, &tab);
    HUnlock(outH);
    HUnlock(srcH);
    DisposeHandle(runsH);

    return outH;
}

void InsertMarkdownAsStyled(Handle srcH, long srcLen, TEHandle te)
{
    Handle outH;
    Handle runsH;
    long outLen;
    long nRuns;
    short insertStart;
    long lineStart;
    short kind;

    insertStart = (**te).selStart;
    lineStart = insertStart;
    while (lineStart > 0 && (*(**te).hText)[lineStart - 1] != '\r')
        lineStart--;
    kind = LineKindAt(te, lineStart);

    if (IsVerbatimKind(kind)) {
        /* Into a code block or a table: as it is, in that line's style. */
        MdRun r;

        r.start = 0;
        r.attr = (unsigned short) (kind << MD_KIND_SHIFT);
        r.link = CodeIdAt(lineStart);
        outH = NewHandle(srcLen + 1);
        BlockMove(*srcH, *outH, srcLen);
        outLen = srcLen;
        PtrToHand((Ptr) &r, &runsH, sizeof(MdRun));
        nRuns = 1;
    } else
        runsH = ParseMarkdown(srcH, srcLen, (lineStart == insertStart) ? MD_OPT_LINE_START : 0,
                              gLinkCount, gFenceCount, kTextMax - (**te).teLength,
                              &outH, &outLen, &nRuns);

    InsertStyled(te, outH, outLen, runsH, nRuns);
    DisposeHandle(outH);
    DisposeHandle(runsH);

    TESetSelect((short) (insertStart + outLen), (short) (insertStart + outLen), te);
}

void WrapSelection(char *prefix, char *suffix)
{
    short selStart, selEnd;
    long selLen, totalLen, textLen;
    short prefixLen, suffixLen;
    Handle textH;
    Handle newH;
    Boolean outerWrapped, innerWrapped;

    selStart = (**gTE).selStart;
    selEnd = (**gTE).selEnd;
    selLen = selEnd - selStart;
    textH = (**gTE).hText;
    textLen = (**gTE).teLength;

    gDirty = true;

    prefixLen = strlen(prefix);
    suffixLen = strlen(suffix);

    HLock(textH);
    outerWrapped =
        (selStart >= prefixLen) &&
        (selEnd + suffixLen <= textLen) &&
        (memcmp(*textH + selStart - prefixLen, prefix, prefixLen) == 0) &&
        (memcmp(*textH + selEnd, suffix, suffixLen) == 0);
    innerWrapped = !outerWrapped &&
        (selLen >= prefixLen + suffixLen) &&
        (memcmp(*textH + selStart, prefix, prefixLen) == 0) &&
        (memcmp(*textH + selEnd - suffixLen, suffix, suffixLen) == 0);
    HUnlock(textH);

    if (outerWrapped) {
        /* markers sit just outside the selection -- strip them (toggle off) */
        newH = NewHandle(selLen);
        HLock(newH);
        HLock(textH);
        BlockMove(*textH + selStart, *newH, selLen);
        HUnlock(textH);

        TESetSelect(selStart - prefixLen, selEnd + suffixLen, gTE);
        TEDelete(gTE);
        TEInsert(*newH, selLen, gTE);
        HUnlock(newH);
        DisposeHandle(newH);

        TESetSelect(selStart - prefixLen, selStart - prefixLen + selLen, gTE);
        return;
    }

    if (innerWrapped) {
        /* markers are part of the selection itself -- strip them (toggle off) */
        long innerLen = selLen - prefixLen - suffixLen;

        newH = NewHandle(innerLen);
        HLock(newH);
        HLock(textH);
        BlockMove(*textH + selStart + prefixLen, *newH, innerLen);
        HUnlock(textH);

        TEDelete(gTE);
        TEInsert(*newH, innerLen, gTE);
        HUnlock(newH);
        DisposeHandle(newH);

        TESetSelect(selStart, selStart + innerLen, gTE);
        return;
    }

    totalLen = prefixLen + selLen + suffixLen;
    newH = NewHandle(totalLen);
    HLock(newH);
    HLock(textH);
    BlockMove(prefix, *newH, prefixLen);
    BlockMove(*textH + selStart, *newH + prefixLen, selLen);
    BlockMove(suffix, *newH + prefixLen + selLen, suffixLen);
    HUnlock(textH);

    TEDelete(gTE);
    TEInsert(*newH, totalLen, gTE);
    HUnlock(newH);
    DisposeHandle(newH);

    TESetSelect(selStart + prefixLen, selStart + prefixLen + selLen, gTE);
}

void ApplyHeading(short level)
{
    short selStart;
    short lineStart;
    long textLen;
    Handle textH;
    char prefix[8];
    short i;
    Boolean alreadyHeading;

    gDirty = true;

    selStart = (**gTE).selStart;
    textH = (**gTE).hText;
    textLen = (**gTE).teLength;

    lineStart = selStart;
    HLock(textH);
    while (lineStart > 0 && (*textH)[lineStart - 1] != '\r')
        lineStart--;
    HUnlock(textH);

    for (i = 0; i < level; i++)
        prefix[i] = '#';
    prefix[level] = ' ';

    HLock(textH);
    alreadyHeading =
        (lineStart + level + 1 <= textLen) &&
        (memcmp(*textH + lineStart, prefix, level + 1) == 0);
    HUnlock(textH);

    if (alreadyHeading) {
        TESetSelect(lineStart, lineStart + level + 1, gTE);
        TEDelete(gTE);
        return;
    }

    TESetSelect(lineStart, lineStart, gTE);
    TEInsert(prefix, level + 1, gTE);
}

void DoLink(void)
{
    short selStart, selEnd;
    long selLen, totalLen;
    Handle textH;
    Handle newH;
    static char mid[] = "]()";
    short midLen = 3;
    short cursorPos;

    gDirty = true;

    selStart = (**gTE).selStart;
    selEnd = (**gTE).selEnd;
    selLen = selEnd - selStart;
    textH = (**gTE).hText;

    totalLen = 1 + selLen + midLen;
    newH = NewHandle(totalLen);
    HLock(newH);
    HLock(textH);
    (*newH)[0] = '[';
    BlockMove(*textH + selStart, *newH + 1, selLen);
    BlockMove(mid, *newH + 1 + selLen, midLen);
    HUnlock(textH);

    TEDelete(gTE);
    TEInsert(*newH, totalLen, gTE);
    HUnlock(newH);
    DisposeHandle(newH);

    cursorPos = selStart + selLen + 3;
    TESetSelect(cursorPos, cursorPos, gTE);
}

/*
    Style commands while in Hide Markdown mode apply real TextStyle
    directly to gHiddenTE instead of inserting delimiter text -- there's
    no visible syntax to insert. Toggle state is read back from the
    style at the selection start.
*/
static Boolean SelectionHasFace(Style face)
{
    TextStyle ts;
    short lh, fa;

    TEGetStyle((**gHiddenTE).selStart, &ts, &lh, &fa, gHiddenTE);
    return (ts.tsFace & face) != 0;
}

void ToggleFace(Style face)
{
    TextStyle ts;

    ts.tsFace = SelectionHasFace(face) ? normal : face;
    TESetStyle(doFace, &ts, true, gHiddenTE);
}

/* Prompts for a URL; returns true and fills in `url` if OK was clicked. */
static Boolean ShowLinkURLDialog(unsigned char *url)
{
    DialogPtr dlg;
    short item;
    DialogItemType type;
    Handle itemH;
    Rect box;
    Boolean result;

    dlg = GetNewDialog(kLinkDialog, NULL, (WindowPtr) -1L);
    if (dlg == NULL)
        return false;

    SelectDialogItemText(dlg, iLinkField, 0, 32767);

    do {
        ModalDialog(NULL, &item);
    } while (item != iLinkOK && item != iLinkCancel);

    result = (item == iLinkOK);
    if (result) {
        GetDialogItem(dlg, iLinkField, &type, &itemH, &box);
        GetDialogItemText(itemH, url);
    }

    DisposeDialog(dlg);
    SetPort(gWindow);
    UpdateMenuBarLook();
    return result;
}

/*
    "Link" in Writer mode: prompts for a URL, then applies underline +
    a link ID (see AddLinkURL) to the current selection.
*/
void DoLinkHidden(void)
{
    Str255 url;

    if ((**gHiddenTE).selStart == (**gHiddenTE).selEnd)
        return;

    if (ShowLinkURLDialog(url)) {
        TextStyle ts;

        ts.tsFace = underline;
        ts.tsColor.red = AddLinkURL(url);
        ts.tsColor.green = 0;
        ts.tsColor.blue = 0;
        TESetStyle(doFace + doColor, &ts, true, gHiddenTE);
    }
}

void ToggleCode(void)
{
    TextStyle ts;
    short lh, fa;
    short monacoFont, timesFont;

    GetFNum("\pMonaco", &monacoFont);
    GetFNum("\pTimes", &timesFont);

    TEGetStyle((**gHiddenTE).selStart, &ts, &lh, &fa, gHiddenTE);
    if (IsVerbatimKind(StyleLineKind(&ts)))
        return;
    if (ts.tsFont == monacoFont) {
        ts.tsFont = timesFont;
        ts.tsSize = CurrentFontSize();
    } else {
        ts.tsFont = monacoFont;
        ts.tsSize = CodeFontSize(CurrentFontSize());
    }
    TESetStyle(doFont + doSize, &ts, true, gHiddenTE);
}

void ToggleHeadingHidden(short level)
{
    short selStart;
    long lineStart, lineEnd;
    Handle textH;
    long len;
    TextStyle ts;
    short lh, fa;
    Boolean isThisLevel;

    selStart = (**gHiddenTE).selStart;
    textH = (**gHiddenTE).hText;
    len = (**gHiddenTE).teLength;

    HLock(textH);
    lineStart = selStart;
    while (lineStart > 0 && (*textH)[lineStart - 1] != '\r')
        lineStart--;
    lineEnd = lineStart;
    while (lineEnd < len && (*textH)[lineEnd] != '\r')
        lineEnd++;
    HUnlock(textH);

    TEGetStyle((short) lineStart, &ts, &lh, &fa, gHiddenTE);
    isThisLevel = (ts.tsFace & bold) && (ts.tsSize == CurrentFontSize() + (4 - level) * 4);

    TESetSelect((short) lineStart, (short) lineEnd, gHiddenTE);
    if (isThisLevel) {
        ts.tsFace = normal;
        ts.tsSize = CurrentFontSize();
        ts.tsColor.green = 0;
    } else {
        ts.tsFace = bold;
        ts.tsSize = CurrentFontSize() + (4 - level) * 4;
        ts.tsColor.green = (level << MD_KIND_SHIFT) >> MD_TAG_SHIFT;
    }
    ts.tsColor.red = ts.tsColor.blue = 0;
    TESetStyle(doFace + doSize + doColor, &ts, true, gHiddenTE);
}

/*
    Sets the style at a zero-length selection (the insertion point) --
    Style TextEdit uses this as the style for whatever gets typed next,
    which is exactly what's needed after closing a live-converted span
    so typing doesn't keep inheriting bold/italic/code indefinitely.
*/
static void SetTypingStyleNormal(short pos)
{
    TextStyle ts;
    short fontNum;

    GetFNum("\pTimes", &fontNum);
    ts.tsFont = fontNum;
    ts.tsFace = normal;
    ts.tsSize = CurrentFontSize();
    ts.tsColor.red = ts.tsColor.green = ts.tsColor.blue = 0;
    TESetSelect(pos, pos, gHiddenTE);
    TESetStyle(doFont + doFace + doSize + doColor, &ts, true, gHiddenTE);
}

/* Gives start..end (or, if they are the same, what is typed next) the
   style that goes with attr. */
static void SetAttrStyle(long start, long end, unsigned short attr, unsigned short link)
{
    TextStyle ts;

    StyleForAttr(attr, link, &ts);
    TESetSelect((short) start, (short) end, gHiddenTE);
    TESetStyle(doFont + doFace + doSize + doColor, &ts, true, gHiddenTE);
}

/* How many characters of markdown one character of a run stands for:
   none if it is MD_PAD, and the spaces not shown next to a "|" count. */
static long RunWeight(const MdRun *r)
{
    if (r->attr & MD_JOIN)  /* of the rule under a table's header */
        return (r->attr & MD_PAD) ? 1 : 1 + r->link;
    if (MD_KIND(r->attr) == MD_KIND_TABLE)
        return ((r->attr & MD_PAD) ? 0 : 1) + (r->link & 0xFF) + (r->link >> 8);
    return (r->attr & MD_PAD) ? 0 : 1;
}

/* How many characters of markdown the text before upto stands for. */
static long RealCount(Handle runsH, long nRuns, long upto)
{
    long n = 0;
    long k;

    for (k = 0; k < nRuns; k++) {
        MdRun r = ((MdRun *) *runsH)[k];
        long end = (k + 1 < nRuns) ? ((MdRun *) *runsH)[k + 1].start : upto;

        if (r.start >= upto)
            break;
        if (end > upto)
            end = upto;
        n += (end - r.start) * RunWeight(&r);
    }
    return n;
}

/*
    The other way: where in text (len long, with these runs) count
    characters of the markdown have gone by. Of the places that is true
    of, the first one, but not on the line above or below a table, and
    in a cell of a table after the space at its start.
*/
static long RealToPos(Handle textH, long offset, long len, Handle runsH, long nRuns, long count)
{
    long k = 0;
    long n = 0;
    long i, j;
    Boolean sawCR = false;

    for (i = 0; i < len; i++) {
        while (k + 1 < nRuns && ((MdRun *) *runsH)[k + 1].start <= i)
            k++;
        if (n >= count)
            break;
        if (nRuns == 0)
            n++;
        else {
            MdRun r = ((MdRun *) *runsH)[k];

            n += RunWeight(&r);
        }
    }
    if (i >= len || nRuns == 0)
        return i;

    for (j = i; j < len; j++) {
        while (k + 1 < nRuns && ((MdRun *) *runsH)[k + 1].start <= j)
            k++;
        if (!(((MdRun *) *runsH)[k].attr & MD_PAD))
            break;
        if ((*textH)[offset + j] == '\r') {
            if (j == i)
                return i;
            sawCR = true;
        }
    }
    if (sawCR)
        return j;
    if (j > i && i > 0 && (*textH)[offset + i - 1] == '|' && (*textH)[offset + i] == ' ')
        i++;
    return i;
}

/* A line of a table, or what is left of one: even if it is empty. */
static Boolean IsTableLineAt(long lineStart)
{
    return lineStart < (**gHiddenTE).teLength &&
           MD_KIND(TagAt(lineStart)) == MD_KIND_TABLE;
}

/*
    Return was typed in a table whose markdown is md, at offset count of
    it: a new empty row is put in after the row it was typed in (after
    the rule under it, if it is the header, which gets one if it had
    none) and the caret goes to its first cell. Returns where the caret
    is to be.
*/
static long TableReturn(Handle md, long *mdLen, long count)
{
    long len = *mdLen;
    long ls = count, le = count;
    long at, ns, ne, t, i;
    short pipes = 0, n, k;
    Boolean lead, tail = false, makeRule = false;
    char buf[160];
    long bufLen = 0, rowLen;

    while (ls > 0 && (*md)[ls - 1] != '\r')
        ls--;
    while (le < len && (*md)[le] != '\r')
        le++;

    if (le == ls) {
        buf[bufLen++] = '\r';
        at = ls;
        count = ls + 1;
    } else {
        t = ls;
        while (t < le && (*md)[t] == ' ')
            t++;
        lead = ((*md)[t] == '|');
        for (i = ls; i < le; i++) {
            char c = (*md)[i];

            if (c == '\\' && i + 1 < le) {
                i++;
                tail = false;
            } else if (c == '|') {
                pipes++;
                tail = true;
            } else if (c != ' ')
                tail = false;
        }
        n = pipes + 1 - (lead ? 1 : 0) - (tail ? 1 : 0);
        if (n < 1) n = 1;
        if (n > 16) n = 16;

        at = le;
        if (ls == 0 && !MdIsDelimRow(*md + ls, le - ls)) {
            ns = ne = le + 1;
            while (ne < len && (*md)[ne] != '\r')
                ne++;
            if (le < len && MdIsDelimRow(*md + ns, ne - ns))
                at = ne;
            else
                makeRule = true;
        }
        if (makeRule) {
            buf[bufLen++] = '\r';
            buf[bufLen++] = '|';
            for (k = 0; k < n; k++) {
                BlockMove("---|", buf + bufLen, 4);
                bufLen += 4;
            }
        }
        buf[bufLen++] = '\r';
        rowLen = 1 + 3L * n;
        buf[bufLen++] = '|';
        for (k = 0; k < n; k++) {
            BlockMove("  |", buf + bufLen, 3);
            bufLen += 3;
        }
        count = at + bufLen - rowLen + 2;
    }

    SetHandleSize(md, len + bufLen + 1);
    BlockMove(*md + at, *md + at + bufLen, len - at);
    BlockMove(buf, *md + at, bufLen);
    *mdLen = len + bufLen;
    return count;
}

/*
    A table is shown with its columns lined up and a line above and
    below it (see MD_PAD), none of which is in the markdown. After a row
    has been typed or changed that no longer fits: this writes the table
    that the line at pos is part of as markdown and reads it in again.
    The caret stays with the text it was in.
*/
static void RealignTable(long pos, Boolean returnTyped)
{
    long len = (**gHiddenTE).teLength;
    long caret = (**gHiddenTE).selEnd;
    long blockStart = pos;
    long blockEnd;
    long count = -1;
    long nRuns, outLen, mdLen;
    Handle runsH, md, outH;
    MdTables tab;

    while (blockStart > 0 && HCH(blockStart - 1) != '\r')
        blockStart--;
    while (blockStart > 0) {
        long prev = blockStart - 1;

        while (prev > 0 && HCH(prev - 1) != '\r')
            prev--;
        if (!IsTableLineAt(prev))
            break;
        blockStart = prev;
    }
    blockEnd = pos;
    for (;;) {
        while (blockEnd < len && HCH(blockEnd) != '\r')
            blockEnd++;
        if (blockEnd >= len)
            break;
        if (!IsTableLineAt(blockEnd + 1)) {
            /* with the end of its last line, if that is the table's */
            if (MD_KIND(TagAt(blockEnd)) == MD_KIND_TABLE)
                blockEnd++;
            break;
        }
        blockEnd++;
    }

    runsH = CollectRuns(gHiddenTE, blockStart, blockEnd, &nRuns);
    if (caret >= blockStart && caret <= blockEnd)
        count = RealCount(runsH, nRuns, caret - blockStart);

    GetTables(&tab);
    HLock((**gHiddenTE).hText);
    HLock(runsH);
    mdLen = MdEmit(*(**gHiddenTE).hText + blockStart, blockEnd - blockStart,
                   (MdRun *) *runsH, nRuns, true, NULL, &tab);
    md = NewHandle(mdLen + 1);
    MdEmit(*(**gHiddenTE).hText + blockStart, blockEnd - blockStart,
           (MdRun *) *runsH, nRuns, true, *md, &tab);
    HUnlock((**gHiddenTE).hText);
    DisposeHandle(runsH);
    if (returnTyped && count >= 0)
        count = TableReturn(md, &mdLen, count);

    TESetSelect((short) blockStart, (short) blockEnd, gHiddenTE);
    TEDelete(gHiddenTE);
    runsH = ParseMarkdown(md, mdLen, MD_OPT_LINE_START, gLinkCount, gFenceCount,
                          kTextMax - (**gHiddenTE).teLength, &outH, &outLen, &nRuns);
    DisposeHandle(md);
    InsertStyled(gHiddenTE, outH, outLen, runsH, nRuns);
    DisposeHandle(outH);

    if (count >= 0)
        caret = blockStart + RealToPos((**gHiddenTE).hText, blockStart, outLen,
                                       runsH, nRuns, count);
    else if (caret > blockEnd)
        caret += outLen - (blockEnd - blockStart);
    DisposeHandle(runsH);
    TESetSelect((short) caret, (short) caret, gHiddenTE);
}

/*
    Writes the Writer view again from the markdown: lines tables up,
    gives list items the bullet that goes with how deep they are, and so
    on. The caret stays with the text it was in.
*/
void RerenderWriterView(void)
{
    long len = (**gHiddenTE).teLength;
    long nRuns, count, caret;
    Handle runsH;

    runsH = CollectRuns(gHiddenTE, 0, len, &nRuns);
    count = RealCount(runsH, nRuns, (**gHiddenTE).selEnd);
    DisposeHandle(runsH);

    SyncHiddenToCanonical();
    BuildHiddenView();

    len = (**gHiddenTE).teLength;
    runsH = CollectRuns(gHiddenTE, 0, len, &nRuns);
    caret = RealToPos((**gHiddenTE).hText, 0, len, runsH, nRuns, count);
    DisposeHandle(runsH);
    TESetSelect((short) caret, (short) caret, gHiddenTE);
    InvalidateHeightCache();
}

/* The line above or below a table: all of it put in to be shown. */
static Boolean IsBorderLine(long lineStart)
{
    long len = (**gHiddenTE).teLength;
    long i = lineStart;

    if (lineStart >= len || HCH(lineStart) == '\r')
        return false;
    while (i < len && HCH(i) != '\r' && (TagAt(i) & MD_PAD))
        i++;
    return i >= len || HCH(i) == '\r';
}

/*
    The line above and below a table is not text: typing into it would
    put what is typed in a row of the table, or nowhere. Return is let
    through, which makes a new line before or after the table.
*/
Boolean WriterKeyAllowed(char key)
{
    long caret = (**gHiddenTE).selStart;
    long lineStart = caret;

    if (caret != (**gHiddenTE).selEnd || key == '\r')
        return true;
    while (lineStart > 0 && HCH(lineStart - 1) != '\r')
        lineStart--;
    if (IsBorderLine(lineStart))
        return false;
    if (key == 8 && caret > 0 && HCH(caret - 1) == '\r' && (TagAt(caret - 1) & MD_PAD))
        return false;
    return true;
}

/* ---- List items ---- */

typedef struct {
    long end;           /* end of the line */
    short indent;       /* spaces before the marker */
    short markLen;      /* the marker and the space after it */
    unsigned short mark;    /* MD_MARK bits of a bullet, 0 for a number */
    long num;
} ItemInfo;

static long PrevLineStart(long lineStart)
{
    long p = lineStart - 1;

    if (lineStart <= 0)
        return -1;
    while (p > 0 && HCH(p - 1) != '\r')
        p--;
    return p;
}

static Boolean ItemAt(long lineStart, ItemInfo *it)
{
    long len = (**gHiddenTE).teLength;
    long q = lineStart;
    long d;

    it->end = lineStart;
    while (it->end < len && HCH(it->end) != '\r')
        it->end++;
    while (q < it->end && HCH(q) == ' ')
        q++;
    it->indent = (short) (q - lineStart);
    it->mark = 0;
    it->num = 0;
    if (it->indent > 32 || q >= it->end || IsVerbatimKind(LineKindAt(gHiddenTE, lineStart)))
        return false;

    if (MdIsBullet(HCH(q)) && q + 1 < it->end && HCH(q + 1) == ' ') {
        it->mark = TagAt(q) & MD_MARK_MASK;
        it->markLen = 2;
        return it->mark != 0;
    }
    d = q;
    while (d < it->end && d - q < 4 && HCH(d) >= '0' && HCH(d) <= '9') {
        it->num = it->num * 10 + (HCH(d) - '0');
        d++;
    }
    if (d > q && d + 1 < it->end && HCH(d) == '.' && HCH(d + 1) == ' ') {
        it->markLen = (short) (d - q + 2);
        return true;
    }
    return false;
}

/* How deep the item at lineStart is: the same answer as mdparse.c's
   ListLevel gives when it reads the saved file. */
static short ItemLevel(long lineStart, short indent)
{
    short level = 0;
    long p = lineStart;
    ItemInfo it;

    while (indent > 0 && (p = PrevLineStart(p)) >= 0) {
        if (ItemAt(p, &it)) {
            if (it.indent < indent) {
                level++;
                indent = it.indent;
            }
        } else if (it.end > p && HCH(p) != ' ')
            break;
    }
    return level;
}

/* Gives the item at lineStart the bullet for its level. */
static void FixBullet(long lineStart)
{
    ItemInfo it;
    char want;
    long q;

    if (!ItemAt(lineStart, &it) || it.mark == 0)
        return;
    q = lineStart + it.indent;
    want = MdBulletForLevel(ItemLevel(lineStart, it.indent));
    if (HCH(q) == want)
        return;
    TESetSelect((short) q, (short) (q + 1), gHiddenTE);
    TEDelete(gHiddenTE);
    TEInsert(&want, 1, gHiddenTE);
    SetAttrStyle(q, q + 1, it.mark, 0);
}

Boolean CaretInListItem(void)
{
    long lineStart = (**gHiddenTE).selStart;
    ItemInfo it;

    while (lineStart > 0 && HCH(lineStart - 1) != '\r')
        lineStart--;
    return ItemAt(lineStart, &it);
}

/*
    Tab and Shift-Tab in a list item: one level in or out, for every
    item the selection touches. An item goes in as far as the text of
    the item above it starts (two spaces under a bullet, three under
    "1. "), which is what makes it that item's child in markdown, and
    no deeper than one level below the item above it.
*/
void ShiftListItems(Boolean outdent)
{
    long selStart = (**gHiddenTE).selStart;
    long selEnd = (**gHiddenTE).selEnd;
    long first = selStart;
    long line, p;
    ItemInfo it, a;
    short target, delta;
    short guard;
    Boolean restart = false;

    while (first > 0 && HCH(first - 1) != '\r')
        first--;
    if (!ItemAt(first, &it))
        return;

    if (outdent) {
        if (it.indent == 0)
            return;
        target = 0;
        p = first;
        while ((p = PrevLineStart(p)) >= 0) {
            if (ItemAt(p, &a)) {
                if (a.indent < it.indent) {
                    target = a.indent;
                    break;
                }
            } else if (a.end > p && HCH(p) != ' ')
                break;
        }
    } else {
        p = PrevLineStart(first);
        if (p < 0 || !ItemAt(p, &a) || it.indent > a.indent)
            return;
        if (it.indent == a.indent) {
            target = a.indent + a.markLen;
            restart = true;
        } else {
            /* next to the nearest item above that is one level deeper */
            target = a.indent;
            while ((p = PrevLineStart(p)) >= 0 && ItemAt(p, &a) && a.indent > it.indent)
                if (a.indent < target)
                    target = a.indent;
        }
        if (target > 30)
            return;
    }
    delta = target - it.indent;

    line = first;
    for (;;) {
        if (ItemAt(line, &it)) {
            short d = delta;

            if (it.indent + d < 0)
                d = -it.indent;
            if (d > 0) {
                char spaces[32];
                short k;

                for (k = 0; k < d; k++)
                    spaces[k] = ' ';
                TESetSelect((short) line, (short) line, gHiddenTE);
                TEInsert(spaces, d, gHiddenTE);
                TESetSelect((short) line, (short) (line + d), gHiddenTE);
                SetBaseStyle(gHiddenTE);
            } else if (d < 0) {
                TESetSelect((short) line, (short) (line - d), gHiddenTE);
                TEDelete(gHiddenTE);
            }
            if (line == first) {
                selStart += d;
                if (selStart < line)
                    selStart = line;
            }
            selEnd += d;
            if (selEnd < line)
                selEnd = line;
            if (line == first && restart && it.mark == 0 && it.markLen > 2) {
                /* the first item of a numbered list of its own */
                long q = line + it.indent + d;
                short digits = it.markLen - 2;

                TESetSelect((short) q, (short) (q + digits), gHiddenTE);
                TEDelete(gHiddenTE);
                TEInsert("1", 1, gHiddenTE);
                TESetSelect((short) q, (short) (q + 1), gHiddenTE);
                SetBaseStyle(gHiddenTE);
                if (selStart > q)
                    selStart -= digits - 1;
                selEnd -= digits - 1;
            }
            FixBullet(line);
            ItemAt(line, &it);
        }
        if (it.end >= (**gHiddenTE).teLength || it.end + 1 >= selEnd)
            break;
        line = it.end + 1;
    }

    /* The items under the ones moved are a level deeper or higher too. */
    for (guard = 0; guard < 40 && it.end < (**gHiddenTE).teLength; guard++) {
        line = it.end + 1;
        if (!ItemAt(line, &it) || it.indent == 0)
            break;
        FixBullet(line);
        ItemAt(line, &it);
    }

    TESetSelect((short) selStart, (short) selEnd, gHiddenTE);
    InvalidateHeightCache();
}

/*
    Return in a row of a table that is lined up as it should be, and is
    not its header or the line above or below it: the new empty row can be put in under it as it is,
    made from the line above the table, which is much quicker than
    reading the whole table in again (RealignTable does the other
    cases). rowStart and rowEnd are the row the caret is in.
*/
static Boolean QuickTableRow(long rowStart, long rowEnd)
{
    long top = rowStart;
    long topEnd, width, i, k;
    long n = 0;
    short lines = 0;
    Handle newRuns, textH;
    char buf[260];
    MdRun *r;
    unsigned short tableAttr = MD_KIND_TABLE << MD_KIND_SHIFT;

    for (;;) {
        long prev = PrevLineStart(top);

        if (prev < 0 || !IsTableLineAt(prev))
            break;
        top = prev;
        lines++;
    }
    topEnd = top;
    while (topEnd < (**gHiddenTE).teLength && HCH(topEnd) != '\r')
        topEnd++;
    width = topEnd - top;
    if (lines < 2 || width != rowEnd - rowStart || width < 3 || width > 250 ||
        !(TagAt(top) & MD_PAD) || IsBorderLine(rowStart))
        return false;
    for (i = top; i < topEnd; i++)
        if (HCH(i) != '+' && HCH(i) != '-')
            return false;

    /* "|" for every "+" of the line above, with one space of the
       markdown on either side of it, and padding between them */
    newRuns = NewHandle((width + 2) * sizeof(MdRun));
    r = (MdRun *) *newRuns;
    buf[0] = '\r';
    r[n].start = 0;
    r[n].attr = tableAttr;
    r[n++].link = 0;
    for (i = 0; i < width; i++) {
        Boolean bar = (HCH(top + i) == '+');
        unsigned short attr = bar ? tableAttr : (tableAttr | MD_PAD);
        unsigned short link = !bar ? 0 : (i == 0) ? 0x0001 : (i == width - 1) ? 0x0100 : 0x0101;

        buf[1 + i] = bar ? '|' : ' ';
        if (attr != r[n - 1].attr || link != r[n - 1].link) {
            r[n].start = 1 + i;
            r[n].attr = attr;
            r[n++].link = link;
        }
    }

    TESetSelect((short) rowEnd, (short) rowEnd, gHiddenTE);
    PtrToHand(buf, &textH, width + 1);
    InsertStyled(gHiddenTE, textH, width + 1, newRuns, n);
    DisposeHandle(textH);
    DisposeHandle(newRuns);
    TESetSelect((short) (rowEnd + 3), (short) (rowEnd + 3), gHiddenTE);
    return true;
}

/* ---- Tab in a table ---- */

/* A "|" that stands between two cells: not one written "\|" in a cell. */
static Boolean IsBarAt(long pos)
{
    return HCH(pos) == '|' && !(pos > 0 && HCH(pos - 1) == '\\');
}

static long LineEndAt(long lineStart)
{
    long len = (**gHiddenTE).teLength;

    while (lineStart < len && HCH(lineStart) != '\r')
        lineStart++;
    return lineStart;
}

/* The row with the rule under a table's header. */
static Boolean IsRuleLine(long lineStart)
{
    long end = LineEndAt(lineStart);
    long i;

    for (i = lineStart; i < end; i++)
        if (HCH(i) == '=' && (TagAt(i) & MD_JOIN))
            return true;
    return false;
}

/* A row of a table that has cells to be in. */
static Boolean IsCellRow(long lineStart)
{
    return lineStart >= 0 && lineStart < (**gHiddenTE).teLength &&
           HCH(lineStart) != '\r' && IsTableLineAt(lineStart) &&
           !IsBorderLine(lineStart) && !IsRuleLine(lineStart);
}

/* Selects what is in the cell between the bars at b1 and b2, or puts
   the caret in it if it is empty. */
static void SelectCell(long b1, long b2)
{
    long s = b1 + 1;
    long e = b2;

    while (s < e && (TagAt(s) & MD_PAD))
        s++;
    while (e > s && (TagAt(e - 1) & MD_PAD))
        e--;
    if (s == e) {
        /* after the space that every cell starts with */
        s = e = (b1 + 1 < b2 && HCH(b1 + 1) == ' ') ? b1 + 2 : b1 + 1;
        if (s > b2)
            s = e = b2;
    }
    TESetSelect((short) s, (short) e, gHiddenTE);
}

/* The bars of the first (or last) cell of the row at lineStart. */
static Boolean EdgeCell(long lineStart, Boolean last, long *b1, long *b2)
{
    long end = LineEndAt(lineStart);
    long i;

    *b1 = *b2 = -1;
    for (i = lineStart; i < end; i++) {
        if (!IsBarAt(i))
            continue;
        if (*b1 < 0)
            *b1 = i;
        else if (*b2 < 0 || last) {
            if (*b2 >= 0)
                *b1 = *b2;
            *b2 = i;
            if (!last)
                break;
        }
    }
    return *b2 >= 0;
}

Boolean CaretInTableRow(void)
{
    long lineStart = (**gHiddenTE).selEnd;

    while (lineStart > 0 && HCH(lineStart - 1) != '\r')
        lineStart--;
    /* the rule under the header too: Tab leaves it for a cell */
    return IsCellRow(lineStart) ||
           (lineStart < (**gHiddenTE).teLength && IsTableLineAt(lineStart) &&
            IsRuleLine(lineStart));
}

static Boolean QuickTableRow(long rowStart, long rowEnd);

/*
    Tab in a row of a table: to the next cell, whose text is selected so
    that it can be typed over; from the last cell of a row to the first
    of the next, and from the last cell of the table to a new row.
    Shift-Tab goes the other way. From the rule under the header Tab
    goes to the first cell under it, and Shift-Tab to the last cell of
    the header. A row that is out of line after what was typed into it
    is lined up again first.
*/
void TableTab(Boolean back)
{
    long caret = back ? (**gHiddenTE).selStart : (**gHiddenTE).selEnd;
    long lineStart = caret;
    long lineEnd, other, b1 = -1, b2 = -1, i;
    Boolean rule;

    while (lineStart > 0 && HCH(lineStart - 1) != '\r')
        lineStart--;
    lineEnd = LineEndAt(lineStart);

    /* Out of line: longer or shorter than the line above it. */
    other = PrevLineStart(lineStart);
    if (other >= 0 && IsTableLineAt(other) &&
        LineEndAt(other) - other != lineEnd - lineStart) {
        TESetSelect((short) caret, (short) caret, gHiddenTE);
        RealignTable(lineStart, false);
        caret = (**gHiddenTE).selEnd;
        lineStart = caret;
        while (lineStart > 0 && HCH(lineStart - 1) != '\r')
            lineStart--;
        lineEnd = LineEndAt(lineStart);
        if (!IsCellRow(lineStart) && !IsRuleLine(lineStart))
            return;
    }
    rule = IsRuleLine(lineStart);

    if (!back) {
        for (i = caret; !rule && i < lineEnd && b1 < 0; i++)
            if (IsBarAt(i))
                b1 = i;
        for (i = b1 + 1; b1 >= 0 && i < lineEnd && b2 < 0; i++)
            if (IsBarAt(i))
                b2 = i;
        if (b2 < 0) {
            /* past the end of the row: the next one that has cells */
            long next = lineEnd + 1;

            while (next < (**gHiddenTE).teLength && IsRuleLine(next))
                next = LineEndAt(next) + 1;
            if (IsCellRow(next)) {
                if (!EdgeCell(next, false, &b1, &b2))
                    return;
            } else {
                /* there is none: a new row, as Return makes */
                PushUndoSnapshot();
                gDirty = true;
                gHiddenDirty = true;
                TESetSelect((short) lineEnd, (short) lineEnd, gHiddenTE);
                if (!QuickTableRow(lineStart, lineEnd))
                    RealignTable(lineStart, true);
                caret = (**gHiddenTE).selEnd;
                SetAttrStyle(caret, caret, MD_KIND_TABLE << MD_KIND_SHIFT, 0);
                InvalidateHeightCache();
                return;
            }
        }
    } else {
        /* the bar the caret's cell starts with, and the one before it */
        for (i = caret - 1; !rule && i >= lineStart && b2 < 0; i--)
            if (IsBarAt(i))
                b2 = i;
        for (i = b2 - 1; b2 >= 0 && i >= lineStart && b1 < 0; i--)
            if (IsBarAt(i))
                b1 = i;
        if (b1 < 0) {
            long prev = PrevLineStart(lineStart);

            while (prev >= 0 && IsRuleLine(prev))
                prev = PrevLineStart(prev);
            if (!IsCellRow(prev) || !EdgeCell(prev, true, &b1, &b2))
                return;
        }
    }
    SelectCell(b1, b2);
}

/*
    Return was typed.

    A line of "```" starts a code block: the line itself goes (it is
    kept in gFenceText and written back on saving) and what is typed
    next is code. Return on an empty line at the end of the block, or a
    closing "```", ends it.

    In a row of a table it makes a new row under it (see TableReturn),
    and on the line above or below a table an empty line there.

    After a list item the next item's marker is typed for you, and
    Return on an item that is still empty ends the list instead (or, if
    the item is indented, moves it out a level).
*/
static void ReturnTyped(void)
{
    Handle textH = (**gHiddenTE).hText;
    long caret = (**gHiddenTE).selEnd;
    long lineEnd = caret - 1;
    long prevStart = lineEnd;
    long q, d;
    short kind;
    char buf[48];
    short n = 0;
    unsigned short mark = 0;
    unsigned char id;
    ItemInfo it;
    Boolean isItem = false, isEmpty = false;
    Boolean isFence;

    if (caret < 1) {
        SetTypingStyleNormal((short) caret);
        return;
    }
    while (prevStart > 0 && (*textH)[prevStart - 1] != '\r')
        prevStart--;
    kind = LineKindAt(gHiddenTE, prevStart);

    q = prevStart;
    while (q < lineEnd && (*textH)[q] == ' ')
        q++;

    HLock(textH);
    isFence = MdIsFenceLine(*textH + prevStart, lineEnd - prevStart);
    HUnlock(textH);

    id = CodeIdAt(prevStart);
    if (id != 0) {
        /* In a code block whose fences are not in the text. */
        Boolean more = (caret < (**gHiddenTE).teLength && CodeIdAt(caret) == id);

        if (!more && (isFence || prevStart == lineEnd)) {
            TESetSelect((short) prevStart, (short) caret, gHiddenTE);
            TEDelete(gHiddenTE);
            SetTypingStyleNormal((short) prevStart);
        } else
            SetAttrStyle(caret, caret, MD_KIND_CODE << MD_KIND_SHIFT, id);
        InvalidateHeightCache();
        return;
    }

    if (kind == MD_KIND_CODE || isFence) {
        Boolean wasOpen, inFence;

        HLock(textH);
        wasOpen = MdFenceOpenAt(*textH, prevStart);
        inFence = MdFenceOpenAt(*textH, caret);
        HUnlock(textH);

        if (isFence && !wasOpen && gFenceCount < MAX_FENCES &&
            lineEnd - prevStart <= MD_FENCE_MAX) {
            /* A new code block: keep its fences out of the text. */
            unsigned char *entry = gFenceText[++gFenceCount];
            char fenceCh = (*textH)[q];
            short k = 0;

            entry[0] = (unsigned char) (lineEnd - prevStart);
            BlockMove(*textH + prevStart, entry + 1, lineEnd - prevStart);
            while (q + k < lineEnd && (*textH)[q + k] == fenceCh) {
                entry[65 + k] = fenceCh;
                k++;
            }
            entry[64] = (unsigned char) k;

            TESetSelect((short) prevStart, (short) caret, gHiddenTE);
            TEDelete(gHiddenTE);
            SetAttrStyle(prevStart, prevStart, MD_KIND_CODE << MD_KIND_SHIFT,
                         (unsigned char) gFenceCount);
            InvalidateHeightCache();
            return;
        }

        /* A code block shown with its fences (one that is not closed). */
        if (kind != MD_KIND_CODE && inFence)
            SetAttrStyle(prevStart, lineEnd, MD_KIND_CODE << MD_KIND_SHIFT, 0);
        if (inFence)
            SetAttrStyle(caret, caret, MD_KIND_CODE << MD_KIND_SHIFT, 0);
        else
            SetTypingStyleNormal((short) caret);
        InvalidateHeightCache();
        return;
    }

    if (kind == MD_KIND_TABLE) {
        /* Return makes a new row: the line ending itself is not kept */
        TESetSelect((short) lineEnd, (short) caret, gHiddenTE);
        TEDelete(gHiddenTE);
        if (IsBorderLine(prevStart)) {
            /* On the line above or below the table: an empty line
               before or after it, which is the way out of a table. */
            long at = prevStart;
            long prev = PrevLineStart(prevStart);
            short n = 1;
            short after = 0;

            if (prev >= 0 && IsTableLineAt(prev)) {
                /* Below: two line endings, since text right under a
                   table would be read as one more row of it. The caret
                   goes between them, or after both if the first is what
                   ends the last row (the table was the end of the
                   text). */
                n = 2;
                after = 2;
                while (at < (**gHiddenTE).teLength && HCH(at) != '\r')
                    at++;
                if (at < (**gHiddenTE).teLength) {
                    at++;
                    after = 1;
                }
            }
            TESetSelect((short) at, (short) at, gHiddenTE);
            TEInsert("\r\r", n, gHiddenTE);
            TESetSelect((short) at, (short) (at + n), gHiddenTE);
            SetBaseStyle(gHiddenTE);
            /* Where the first of them ends the border line itself, it is
               in the table's style: as ordinary text it would make that
               line as tall as a line of text, with a gap above it. */
            if (after == 2)
                SetAttrStyle(at, at + 1, MD_KIND_TABLE << MD_KIND_SHIFT, 0);
            TESetSelect((short) (at + after), (short) (at + after), gHiddenTE);
        } else if (!QuickTableRow(prevStart, lineEnd))
            RealignTable(prevStart, true);

        /* What is typed next is in the table's style if the caret is in
           a row: the style at the caret counts for the height of its
           line even before anything is typed. */
        caret = (**gHiddenTE).selEnd;
        q = caret;
        while (q > 0 && HCH(q - 1) != '\r')
            q--;
        if (q < (**gHiddenTE).teLength && HCH(q) != '\r' && IsTableLineAt(q))
            SetAttrStyle(caret, caret, MD_KIND_TABLE << MD_KIND_SHIFT, 0);
        else
            SetTypingStyleNormal((short) caret);
        InvalidateHeightCache();
        return;
    }

    if (ItemAt(prevStart, &it)) {
        /* ItemAt saw the line as it is now, with its line ending typed */
        isItem = true;
        isEmpty = (q + it.markLen >= lineEnd);
        for (d = prevStart; d < q; d++)
            buf[n++] = ' ';
        if (it.mark != 0) {
            mark = it.mark;
            buf[n++] = HCH(q);
            buf[n++] = ' ';
        } else {
            Str255 numStr;

            NumToString(it.num + 1, numStr);
            BlockMove(numStr + 1, buf + n, numStr[0]);
            n += numStr[0];
            buf[n++] = '.';
            buf[n++] = ' ';
        }
    }

    if (isItem && isEmpty && q > prevStart) {
        /* an empty item that is indented goes out one level instead */
        TESetSelect((short) lineEnd, (short) caret, gHiddenTE);
        TEDelete(gHiddenTE);
        ShiftListItems(true);
        SetTypingStyleNormal((**gHiddenTE).selEnd);
    } else if (isItem && isEmpty) {
        TESetSelect((short) prevStart, (short) caret, gHiddenTE);
        TEDelete(gHiddenTE);
        SetTypingStyleNormal((short) prevStart);
    } else if (isItem) {
        SetTypingStyleNormal((short) caret);
        TEInsert(buf, n, gHiddenTE);
        TESetSelect((short) caret, (short) (caret + n), gHiddenTE);
        SetBaseStyle(gHiddenTE);
        if (mark != 0)
            SetAttrStyle(caret + n - 2, caret + n - 1, mark, 0);
        SetTypingStyleNormal((short) (caret + n));
    } else
        SetTypingStyleNormal((short) caret);
    InvalidateHeightCache();
}

/*
    Live "type the markdown, get the formatting" for Writer mode: called
    after every keystroke. Looks backward from the caret for a delimiter
    pair that the just-typed character completed, and if found, strips
    both delimiters and applies the corresponding style in place.
    Strikethrough has no native classic Mac text style, so it stays
    menu-only; everything else, including links, converts live.

    A marker only counts where it would in the saved file: not after a
    backslash, not next to a space on its inner side, and not at all
    in a line of a code block or a table.
*/
void DetectInlineMarkdown(char justTyped)
{
    Handle textH;
    long len;
    long caret;
    long lineStart;
    long lineEnd;

    if (justTyped == '\r') {
        ReturnTyped();
        return;
    }

    textH = (**gHiddenTE).hText;
    len = (**gHiddenTE).teLength;
    caret = (**gHiddenTE).selEnd;

    HLock(textH);

    lineStart = caret;
    while (lineStart > 0 && (*textH)[lineStart - 1] != '\r')
        lineStart--;

    lineEnd = caret;
    while (lineEnd < len && (*textH)[lineEnd] != '\r')
        lineEnd++;

    if (justTyped == '|' && caret - 1 == lineStart &&
        LineKindAt(gHiddenTE, lineStart) != MD_KIND_TABLE) {
        /* A line that starts with "|" is a row of a table. */
        HUnlock(textH);
        SetAttrStyle(lineStart, lineEnd, MD_KIND_TABLE << MD_KIND_SHIFT, 0);
        TESetSelect((short) caret, (short) caret, gHiddenTE);
        InvalidateHeightCache();
        return;
    }

    if (IsVerbatimKind(LineKindAt(gHiddenTE, lineStart)) ||
        (justTyped != ' ' && caret >= 2 && (*textH)[caret - 2] == '\\')) {
        HUnlock(textH);
        /* What is typed into a table row must not take on the style of
           the padding next to it: padding is not saved. */
        if (LineKindAt(gHiddenTE, lineStart) == MD_KIND_TABLE && caret >= 1 &&
            justTyped != 8 && justTyped != 0x7F) {
            SetAttrStyle(caret - 1, caret, MD_KIND_TABLE << MD_KIND_SHIFT, 0);
            TESetSelect((short) caret, (short) caret, gHiddenTE);
        }
        return;
    }

    if (justTyped == ' ') {
        short level = 0;
        long p = lineStart;

        while (level < 6 && p < caret - 1 && (*textH)[p] == '#') {
            level++;
            p++;
        }
        if (level > 0 && p == caret - 1) {
            long restEnd = lineEnd - (caret - lineStart);

            HUnlock(textH);
            TESetSelect((short) lineStart, (short) caret, gHiddenTE);
            TEDelete(gHiddenTE);
            if (restEnd > lineStart)
                SetAttrStyle(lineStart, restEnd, (unsigned short) (level << MD_KIND_SHIFT), 0);
            /* last, since selecting again would drop the typing style */
            SetAttrStyle(lineStart, lineStart, (unsigned short) (level << MD_KIND_SHIFT), 0);
            InvalidateHeightCache();
            return;
        }

        /* "- ", "* " or "+ " at the start of a line: a list item, shown
           with a bullet. */
        p = lineStart;
        while (p < caret - 2 && (*textH)[p] == ' ')
            p++;
        if (p == caret - 2 && p >= lineStart &&
            ((*textH)[p] == '-' || (*textH)[p] == '*' || (*textH)[p] == '+')) {
            short mark = ((*textH)[p] == '-') ? 1 : ((*textH)[p] == '*') ? 2 : 3;
            char bullet = MD_BULLET;

            HUnlock(textH);
            TESetSelect((short) p, (short) (p + 1), gHiddenTE);
            TEDelete(gHiddenTE);
            TEInsert(&bullet, 1, gHiddenTE);
            SetAttrStyle(p, p + 1, (unsigned short) (mark << MD_MARK_SHIFT), 0);
            FixBullet(lineStart);
            SetTypingStyleNormal((short) caret);
            InvalidateHeightCache();
            return;
        }
    } else if (justTyped == '*') {
        if (caret >= 4 && (*textH)[caret - 2] == '*' && (*textH)[caret - 1] == '*') {
            long p = caret - 4;

            while (p >= lineStart) {
                if ((*textH)[p] == '*' && (*textH)[p + 1] == '*' && p + 2 < caret - 2 &&
                    (*textH)[p + 2] != ' ' && (*textH)[caret - 3] != ' ') {
                    long innerStart = p + 2;
                    long innerEnd = caret - 2;
                    TextStyle ts;

                    HUnlock(textH);
                    TESetSelect((short) innerEnd, (short) caret, gHiddenTE);
                    TEDelete(gHiddenTE);
                    TESetSelect((short) p, (short) innerStart, gHiddenTE);
                    TEDelete(gHiddenTE);

                    ts.tsFace = bold;
                    TESetSelect((short) p, (short) (innerEnd - 2), gHiddenTE);
                    TESetStyle(doFace, &ts, true, gHiddenTE);
                    SetTypingStyleNormal((short) (innerEnd - 2));
                    InvalidateHeightCache();
                    return;
                }
                p--;
            }

            /* No opening ** behind the caret -- the just-typed ** may
               instead be an OPENING delimiter for a closing ** that's
               already sitting later in the line (going back to bold
               text that was typed earlier, closing delimiter first). */
            {
                long q = caret + 1;

                while (q + 1 < lineEnd) {
                    if ((*textH)[q] == '*' && (*textH)[q + 1] == '*' &&
                        (*textH)[caret] != ' ' && (*textH)[q - 1] != ' ') {
                        long innerEnd = q;
                        TextStyle ts;

                        HUnlock(textH);
                        TESetSelect((short) innerEnd, (short) (innerEnd + 2), gHiddenTE);
                        TEDelete(gHiddenTE);
                        TESetSelect((short) (caret - 2), (short) caret, gHiddenTE);
                        TEDelete(gHiddenTE);

                        ts.tsFace = bold;
                        TESetSelect((short) (caret - 2), (short) (innerEnd - 2), gHiddenTE);
                        TESetStyle(doFace, &ts, true, gHiddenTE);
                        SetTypingStyleNormal((short) (caret - 2));
                        InvalidateHeightCache();
                        return;
                    }
                    q++;
                }
            }
        } else if (caret >= 3 && (*textH)[caret - 2] != '*') {
            long p = caret - 2;

            while (p >= lineStart) {
                if ((*textH)[p] == '*' &&
                    (p == lineStart || (*textH)[p - 1] != '*') &&
                    (*textH)[p + 1] != '*' && p + 1 < caret - 1 &&
                    (*textH)[p + 1] != ' ' && (*textH)[caret - 2] != ' ') {
                    long innerStart = p + 1;
                    long innerEnd = caret - 1;
                    TextStyle ts;

                    HUnlock(textH);
                    TESetSelect((short) innerEnd, (short) caret, gHiddenTE);
                    TEDelete(gHiddenTE);
                    TESetSelect((short) p, (short) innerStart, gHiddenTE);
                    TEDelete(gHiddenTE);

                    ts.tsFace = italic;
                    TESetSelect((short) p, (short) (innerEnd - 1), gHiddenTE);
                    TESetStyle(doFace, &ts, true, gHiddenTE);
                    SetTypingStyleNormal((short) (innerEnd - 1));
                    InvalidateHeightCache();
                    return;
                }
                p--;
            }

            /* No opening * behind the caret -- the just-typed * may
               instead be an OPENING italic delimiter for a closing *
               that's already sitting later in the line. */
            {
                long q = caret;

                while (q < lineEnd) {
                    if ((*textH)[q] == '*' &&
                        (*textH)[q - 1] != '*' &&
                        (q + 1 == lineEnd || (*textH)[q + 1] != '*') &&
                        q > caret &&
                        (*textH)[caret] != ' ' && (*textH)[q - 1] != ' ') {
                        long innerEnd = q;
                        TextStyle ts;

                        HUnlock(textH);
                        TESetSelect((short) innerEnd, (short) (innerEnd + 1), gHiddenTE);
                        TEDelete(gHiddenTE);
                        TESetSelect((short) (caret - 1), (short) caret, gHiddenTE);
                        TEDelete(gHiddenTE);

                        ts.tsFace = italic;
                        TESetSelect((short) (caret - 1), (short) (innerEnd - 1), gHiddenTE);
                        TESetStyle(doFace, &ts, true, gHiddenTE);
                        SetTypingStyleNormal((short) (caret - 1));
                        InvalidateHeightCache();
                        return;
                    }
                    q++;
                }
            }
        }
    } else if (justTyped == '`') {
        long p = caret - 2;

        /* Two or more in a row are a code fence being typed. */
        if (caret >= 2 && (*textH)[caret - 2] == '`') {
            HUnlock(textH);
            return;
        }

        while (p >= lineStart) {
            if ((*textH)[p] == '`' && p + 1 < caret - 1) {
                long innerStart = p + 1;
                long innerEnd = caret - 1;
                TextStyle ts;

                HUnlock(textH);
                TESetSelect((short) innerEnd, (short) caret, gHiddenTE);
                TEDelete(gHiddenTE);
                TESetSelect((short) p, (short) innerStart, gHiddenTE);
                TEDelete(gHiddenTE);

                GetFNum("\pMonaco", &ts.tsFont);
                ts.tsSize = CodeFontSize(CurrentFontSize());
                TESetSelect((short) p, (short) (innerEnd - 1), gHiddenTE);
                TESetStyle(doFont + doSize, &ts, true, gHiddenTE);
                SetTypingStyleNormal((short) (innerEnd - 1));
                InvalidateHeightCache();
                return;
            }
            p--;
        }

        /* No opening ` behind the caret -- the just-typed ` may instead
           be an OPENING code delimiter for a closing ` already sitting
           later in the line. */
        {
            long q = caret;

            while (q < lineEnd) {
                if ((*textH)[q] == '`' && q > caret) {
                    long innerEnd = q;
                    TextStyle ts;

                    HUnlock(textH);
                    TESetSelect((short) innerEnd, (short) (innerEnd + 1), gHiddenTE);
                    TEDelete(gHiddenTE);
                    TESetSelect((short) (caret - 1), (short) caret, gHiddenTE);
                    TEDelete(gHiddenTE);

                    GetFNum("\pMonaco", &ts.tsFont);
                    ts.tsSize = CodeFontSize(CurrentFontSize());
                    TESetSelect((short) (caret - 1), (short) (innerEnd - 1), gHiddenTE);
                    TESetStyle(doFont + doSize, &ts, true, gHiddenTE);
                    SetTypingStyleNormal((short) (caret - 1));
                    InvalidateHeightCache();
                    return;
                }
                q++;
            }
        }
    } else if (justTyped == ')') {
        long closeParenPos = caret - 1;
        long p = closeParenPos - 1;

        while (p >= lineStart && (*textH)[p] != '(')
            p--;

        if (p >= lineStart && p > lineStart && (*textH)[p - 1] == ']') {
            long openParenPos = p;
            long closeBracketPos = openParenPos - 1;
            long urlStart = openParenPos + 1;
            long urlLen = closeParenPos - urlStart;
            long q = closeBracketPos - 1;

            while (q >= lineStart && (*textH)[q] != '[')
                q--;

            if (q >= lineStart) {
                long openBracketPos = q;
                Str255 url;
                short linkID;
                TextStyle ts;

                if (urlLen < 0) urlLen = 0;
                if (urlLen > 255) urlLen = 255;
                url[0] = (unsigned char) urlLen;
                BlockMove(*textH + urlStart, url + 1, urlLen);

                HUnlock(textH);

                TESetSelect((short) closeBracketPos, (short) caret, gHiddenTE);
                TEDelete(gHiddenTE);
                TESetSelect((short) openBracketPos, (short) (openBracketPos + 1), gHiddenTE);
                TEDelete(gHiddenTE);

                linkID = AddLinkURL(url);

                ts.tsFace = underline;
                ts.tsColor.red = linkID;
                ts.tsColor.green = 0;
                ts.tsColor.blue = 0;
                TESetSelect((short) openBracketPos, (short) (closeBracketPos - 1), gHiddenTE);
                TESetStyle(doFace + doColor, &ts, true, gHiddenTE);
                SetTypingStyleNormal((short) (closeBracketPos - 1));
                InvalidateHeightCache();
                return;
            }
        }
    }

    HUnlock(textH);
}

/* "None" in Writer mode: just clear the applied style on the selection. */
void ClearSelectionStyleHidden(void)
{
    TextStyle ts;
    short fontNum;

    if ((**gHiddenTE).selStart == (**gHiddenTE).selEnd)
        return;

    GetFNum("\pTimes", &fontNum);
    ts.tsFont = fontNum;
    ts.tsFace = normal;
    ts.tsSize = CurrentFontSize();
    ts.tsColor.red = ts.tsColor.green = ts.tsColor.blue = 0;
    TESetStyle(doFont + doFace + doSize + doColor, &ts, true, gHiddenTE);
}

/*
    "None" in Markdown mode: takes the markdown markers out of the
    selection -- whatever MdParse would take out of that text on its
    own, so a marker whose other half is outside the selection stays.
    Lines of a code block or a table are left alone.
*/
void ClearMarkdownInSelection(void)
{
    Handle textH;
    short selStart, selEnd;
    Handle outH;
    long outLen;
    long nRuns;
    MdRun runs[4];
    short options = MD_OPT_PLAIN;

    selStart = (**gTE).selStart;
    selEnd = (**gTE).selEnd;
    if (selStart == selEnd)
        return;

    textH = (**gTE).hText;
    outH = NewHandle(selEnd - selStart + 1);
    if (selStart == 0 || (*textH)[selStart - 1] == '\r')
        options |= MD_OPT_LINE_START;

    HLock(textH);
    HLock(outH);
    outLen = MdParse(*textH + selStart, selEnd - selStart, options, *outH,
                     selEnd - selStart + 1, runs, 4, &nRuns, NULL);
    HUnlock(textH);

    TESetSelect(selStart, selEnd, gTE);
    TEDelete(gTE);
    TEInsert(*outH, outLen, gTE);
    DisposeHandle(outH);

    TESetSelect(selStart, (short) (selStart + outLen), gTE);
}

/* ---- List and Table in the Style menu ---- */

/*
    "List" and "Numbered" in Writer mode, for every line the selection
    touches: makes it an item of that kind, or, if the first of them
    already is one, makes them ordinary lines again.
*/
void ToggleListHidden(Boolean numbered)
{
    long selStart = (**gHiddenTE).selStart;
    long selEnd = (**gHiddenTE).selEnd;
    long first = selStart;
    long line;
    ItemInfo it;
    Boolean remove;
    long num = 1;

    while (first > 0 && HCH(first - 1) != '\r')
        first--;
    remove = ItemAt(first, &it) && ((it.mark == 0) == numbered);
    if (numbered && !remove) {
        /* carries on from a numbered item right above */
        long p = PrevLineStart(first);
        ItemInfo a;
        short indent = it.indent;

        if (p >= 0 && ItemAt(p, &a) && a.mark == 0 && a.indent == indent)
            num = a.num + 1;
    }

    line = first;
    for (;;) {
        Boolean isItem = ItemAt(line, &it);
        short kind = LineKindAt(gHiddenTE, line);
        long q = line + it.indent;
        long d = 0;

        if (kind == 0 && (it.end > line || line == first)) {
            if (isItem) {
                TESetSelect((short) q, (short) (q + it.markLen), gHiddenTE);
                TEDelete(gHiddenTE);
                d -= it.markLen;
            }
            if (!remove) {
                char buf[16];
                short n = 0;

                if (numbered) {
                    Str255 numStr;

                    NumToString(num++, numStr);
                    BlockMove(numStr + 1, buf, numStr[0]);
                    n = numStr[0];
                    buf[n++] = '.';
                } else
                    buf[n++] = MD_BULLET;
                buf[n++] = ' ';
                TESetSelect((short) q, (short) q, gHiddenTE);
                TEInsert(buf, n, gHiddenTE);
                TESetSelect((short) q, (short) (q + n), gHiddenTE);
                SetBaseStyle(gHiddenTE);
                if (!numbered) {
                    SetAttrStyle(q, q + 1, 1 << MD_MARK_SHIFT, 0);
                    FixBullet(line);
                }
                d += n;
            }
            if (line == first && selStart >= q)
                selStart = (selStart + d < q) ? q : selStart + d;
            selEnd = (selEnd + d < q) ? q : selEnd + d;
            ItemAt(line, &it);
        }
        if (it.end >= (**gHiddenTE).teLength || it.end + 1 >= selEnd)
            break;
        line = it.end + 1;
    }
    if (selStart > selEnd)
        selStart = selEnd;
    TESetSelect((short) selStart, (short) selEnd, gHiddenTE);
    InvalidateHeightCache();
}

/* The same in Markdown mode, where the marker is "- " or "1. ". */
void ToggleListMarkdown(Boolean numbered)
{
    long selStart = (**gTE).selStart;
    long selEnd = (**gTE).selEnd;
    long first = selStart;
    long line;
    long num = 1;
    Boolean remove = false;
    Boolean firstLine = true;

#define GCH(i) ((*(**gTE).hText)[i])
    while (first > 0 && GCH(first - 1) != '\r')
        first--;

    line = first;
    for (;;) {
        long len = (**gTE).teLength;
        long end = line, q = line, x;
        short markLen = 0;
        Boolean isNum = false;
        long d = 0;

        while (end < len && GCH(end) != '\r')
            end++;
        while (q < end && GCH(q) == ' ')
            q++;
        if (q + 1 < end && (GCH(q) == '-' || GCH(q) == '*' || GCH(q) == '+') && GCH(q + 1) == ' ')
            markLen = 2;
        else {
            x = q;
            while (x < end && x - q < 4 && GCH(x) >= '0' && GCH(x) <= '9')
                x++;
            if (x > q && x + 1 < end && GCH(x) == '.' && GCH(x + 1) == ' ') {
                markLen = (short) (x - q + 2);
                isNum = true;
            }
        }
        if (firstLine)
            remove = (markLen > 0 && isNum == numbered);

        if (end > line || firstLine) {
            if (markLen > 0) {
                TESetSelect((short) q, (short) (q + markLen), gTE);
                TEDelete(gTE);
                d -= markLen;
            }
            if (!remove) {
                char buf[16];
                short n = 0;

                if (numbered) {
                    Str255 numStr;

                    NumToString(num++, numStr);
                    BlockMove(numStr + 1, buf, numStr[0]);
                    n = numStr[0];
                    buf[n++] = '.';
                } else
                    buf[n++] = '-';
                buf[n++] = ' ';
                TESetSelect((short) q, (short) q, gTE);
                TEInsert(buf, n, gTE);
                d += n;
            }
            if (firstLine && selStart >= q)
                selStart = (selStart + d < q) ? q : selStart + d;
            selEnd = (selEnd + d < q) ? q : selEnd + d;
            end += d;
        }
        firstLine = false;
        if (end >= (**gTE).teLength || end + 1 >= selEnd)
            break;
        line = end + 1;
    }
#undef GCH
    if (selStart > selEnd)
        selStart = selEnd;
    TESetSelect((short) selStart, (short) selEnd, gTE);
}

/*
    "Table" in either mode: puts a small table in after the line the
    caret is on (on it, if it is empty), with the first heading selected
    so that it can be typed over.
*/
void InsertTableTemplate(void)
{
    static char kTable[] = "\r\r| Column 1 | Column 2 | Column 3 |\r|:--|:-:|--:|\r"
                           "| Item 1 | Foo | Bar |\r| Item 2 | Fiz | Fuz |";
    TEHandle te = gHideMarkdown ? gHiddenTE : gTE;
    long len = (**te).teLength;
    long pos = (**te).selEnd;
    long lineStart = pos;
    long skip, start, i;
    Handle h;

    while (lineStart > 0 && (*(**te).hText)[lineStart - 1] != '\r')
        lineStart--;
    while (pos < len && (*(**te).hText)[pos] != '\r')
        pos++;
    if (gHideMarkdown && LineKindAt(te, lineStart) != 0)
        return;     /* not inside a code block, a table or a heading */
    skip = (pos == lineStart) ? 2 : 0;
    if (len + sizeof(kTable) > kTextMax - 200)
        return;

    TESetSelect((short) pos, (short) pos, te);
    if (gHideMarkdown) {
        PtrToHand(kTable + skip, &h, sizeof(kTable) - 1 - skip);
        InsertMarkdownAsStyled(h, sizeof(kTable) - 1 - skip, te);
        DisposeHandle(h);
        InvalidateHeightCache();
    } else
        TEInsert(kTable + skip, sizeof(kTable) - 1 - skip, te);

    start = pos;
    len = (**te).teLength;
    for (i = pos; i + 8 <= len; i++)
        if ((*(**te).hText)[i] == 'C') {
            start = i;
            break;
        }
    TESetSelect((short) start, (short) ((start > pos) ? start + 8 : start), te);
}

/* ---- Following a link ---- */

/*
    Puts the caret on the heading a "#..." link names and scrolls it to
    the top of the window. The name is the heading's text as MdSlug
    makes it; of several headings with the same text, the second is
    "name-1", the third "name-2" and so on.
*/
static Boolean JumpToAnchor(const char *anchor, short anchorLen)
{
    long len = (**gHiddenTE).teLength;
    short pass;

    for (pass = 0; pass < 2; pass++) {
        short want = anchorLen;
        long skip = 0;
        long line = 0;

        if (pass == 1) {
            /* "name-2": the third heading that is "name" */
            short d = anchorLen;
            long mul = 1;

            while (d > 0 && anchor[d - 1] >= '0' && anchor[d - 1] <= '9') {
                skip += (anchor[d - 1] - '0') * mul;
                mul *= 10;
                d--;
            }
            if (d == anchorLen || d < 2 || anchor[d - 1] != '-' || skip == 0)
                return false;
            want = d - 1;
        }

        while (line < len) {
            long end = line;
            short kind;

            while (end < len && HCH(end) != '\r')
                end++;
            kind = LineKindAt(gHiddenTE, line);
            if (kind >= 1 && kind <= 6) {
                char slug[256];
                short n;

                HLock((**gHiddenTE).hText);
                n = MdSlug(*(**gHiddenTE).hText + line, end - line, slug, 255);
                HUnlock((**gHiddenTE).hText);
                if (n == want && memcmp(slug, anchor, n) == 0 && skip-- == 0) {
                    TESetSelect((short) line, (short) line, gHiddenTE);
                    ScrollCaretToTop();
                    return true;
                }
            }
            line = end + 1;
        }
    }
    return false;
}

/*
    Command-click in Writer mode, at where in the window: if that is on
    a link, goes where it points. "#name" is a heading of this document;
    a path is another document, which is opened in its place. Returns
    false if there is no link there, so that the click can be an
    ordinary one.
*/
Boolean FollowLinkAt(Point where)
{
    short offset = TEGetOffset(where, gHiddenTE);
    short tries;
    short id = 0;
    unsigned char *url;
    Str255 path;

    for (tries = 0; tries < 2 && id == 0; tries++) {
        short pos = offset - tries;
        TextStyle st;
        short lh, fa;

        if (pos < 0 || pos >= (**gHiddenTE).teLength)
            continue;
        TEGetStyle(pos, &st, &lh, &fa, gHiddenTE);
        if ((st.tsFace & underline) && StyleLineKind(&st) != MD_KIND_TABLE &&
            st.tsColor.red >= 1 && st.tsColor.red <= gLinkCount)
            id = st.tsColor.red;
    }
    if (id == 0)
        return false;

    url = gLinkURLs[id];
    if (url[0] >= 2 && url[1] == '#') {
        if (!JumpToAnchor((char *) url + 2, url[0] - 1))
            SysBeep(1);
    } else if (!MdLinkToMacPath((char *) url + 1, url[0], path) || !OpenLinkedFile(path))
        SysBeep(1);
    return true;
}
