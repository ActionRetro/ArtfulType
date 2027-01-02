#ifndef ARTFULTYPE_MDPARSE_H
#define ARTFULTYPE_MDPARSE_H

/*
    The markdown <-> styled-text conversion itself, with no Toolbox calls
    in it, so the same code can be compiled and tested on the build
    machine (see test/mdtest.c). markdown.c turns the runs below into
    TextEdit styles and back.

    MdParse strips the markers out of markdown text and says, as a list
    of runs, what each stretch of the remaining text is. MdEmit is the
    reverse. What a run cannot say in a TextEdit style (which marker
    was used, that a line is part of a code block or a table) rides
    along in the bits above MD_INLINE_MASK.

    MdParse followed by MdEmit always gives back the text it started
    from, byte for byte: MdParse checks every line as it goes, and a
    line that would not come back the same is passed through as written
    (MD_KIND_VERBATIM) instead of being taken apart.
*/

/* What the text looks like. These four come back from the TextEdit
   style itself (face and font). */
#define MD_BOLD         0x0001
#define MD_ITALIC       0x0002
#define MD_CODE         0x0004
#define MD_LINK         0x0008
#define MD_INLINE_MASK  0x000F

/* What cannot be seen. markdown.c keeps these (attr >> MD_TAG_SHIFT) in
   the style's otherwise unused tsColor.green. */
#define MD_TAG_SHIFT    4
#define MD_ESC          0x0010  /* was written with a backslash before it */
#define MD_US_ITALIC    0x0020  /* italic was written with _ rather than * */
#define MD_US_BOLD      0x0040  /* bold was written with __ rather than ** */
#define MD_MARK_SHIFT   7       /* list marker shown as a bullet: */
#define MD_MARK_MASK    0x0180  /*   1 is "-", 2 is "*", 3 is "+" */
#define MD_KIND_SHIFT   9       /* kind of line, on every character of it: */
#define MD_KIND_MASK    0x1E00  /*   1 to 6 is a heading of that level */
#define MD_KIND_CODE    7       /*   line of a fenced code block, verbatim.
                                     The run's link says which block, if its
                                     fence lines are kept out of the text */
#define MD_KIND_TABLE   8       /*   row of a table, verbatim but for the
                                     spaces around its cells: a "|" has in
                                     its run's link how many came before it
                                     (high byte) and after it (low byte) */
#define MD_KIND_VERBATIM 9      /*   line MdEmit could not write back the
                                     same, so it is shown as written */
#define MD_LIT          0x2000  /* a "*", "_", "`" or "[" that was written
                                   bare and meant nothing; one without this
                                   gets a backslash when written out */

#define MD_PAD          0x4000  /* put in to line up the columns of a table;
                                   not part of the markdown */

#define MD_JOIN         0x8000  /* a "-" of the row under a table's header,
                                   shown as "="; with MD_PAD, a ":" of it
                                   shown as "=" */

#define MD_KIND(attr)   (((attr) & MD_KIND_MASK) >> MD_KIND_SHIFT)
#define MD_MARK(attr)   (((attr) & MD_MARK_MASK) >> MD_MARK_SHIFT)

/* A list marker is shown as a bullet that says how deep the item is:
   a dot, then a hollow diamond, then a dash (there is no hollow circle
   or square among the Mac's characters). */
#define MD_BULLET       ((char) 0xA5)
#define MD_BULLET_2     ((char) 0xD7)
#define MD_BULLET_3     ((char) 0xD0)

char MdBulletForLevel(short level);
short MdIsBullet(char c);

/* A run goes from its start up to the start of the next one. */
typedef struct {
    long start;
    unsigned short attr;
    unsigned short link;
} MdRun;

#define MD_OPT_LINE_START 1     /* src begins at the start of a line */
#define MD_OPT_PLAIN      2     /* leave list markers and escapes as written */

/*
    What does not fit in a run. urls is a table of Pascal strings, 256
    bytes each, entry 0 unused, one for every link. fences has 128 bytes
    for every code block whose fence lines are not shown: the opening
    line as a Pascal string, and at offset 64 the closing one. MdParse
    adds to both tables; the counts say how many entries are in use.
*/
typedef struct {
    unsigned char *urls;
    short linkCount;
    short maxLinks;
    unsigned char *fences;
    short fenceCount;
    short maxFences;
} MdTables;

#define MD_FENCE_MAX 63         /* longest fence line that can be kept */

/*
    out has room for outCap bytes, at least len: a table's rows get
    longer and it gets a line above and below, as far as there is room. tables may be NULL when only the
    text is wanted. Returns the length of out; *nRuns is -1 if the runs
    did not fit in maxRuns.
*/
long MdParse(const char *src, long len, short options, char *out, long outCap,
             MdRun *runs, long maxRuns, long *nRuns, MdTables *tables);

/*
    Returns the length of the markdown text; out may be NULL to only get
    that. blocks is false for a piece of a document (a selection), where
    heading lines are not written as headings.
*/
long MdEmit(const char *txt, long len, const MdRun *runs, long nRuns,
            short blocks, char *out, const MdTables *tables);

/* The same, writing no more than cap bytes to out: if what it returns
   is more than cap, out was too small and holds only the start. */
long MdEmitCap(const char *txt, long len, const MdRun *runs, long nRuns,
               short blocks, char *out, long cap, const MdTables *tables);

/* True if a fenced code block is still open at the end of txt. */
short MdFenceOpenAt(const char *txt, long len);

/* True if the line is the "|---|:-:|" row under a table's header. */
short MdIsDelimRow(const char *txt, long len);

/* True if the line is one that opens (or closes) a fenced code block. */
short MdIsFenceLine(const char *txt, long len);

/* ---- Following a link ---- */

/*
    The anchor a heading is known by in a "#..." link, the way GitHub
    makes it: small letters, "-" for every space, and nothing else but
    letters, digits, "-" and "_". Returns its length; out has room for
    max characters.
*/
short MdSlug(const char *txt, long len, char *out, short max);

/*
    What file a link points at, as a Macintosh path (a Pascal string,
    out[0] its length) to be read from the folder of the document the
    link is in. A path written with "/" is turned into one with ":", so
    that "notes/todo.md" or "../readme.md" means the same file here as
    on another system; "file:" in front is dropped, as is a "#..." at
    the end. Returns 0 if the link is to somewhere else ("http://...",
    "mailto:...") or does not fit.
*/
short MdLinkToMacPath(const char *url, long len, unsigned char *out);

#endif
