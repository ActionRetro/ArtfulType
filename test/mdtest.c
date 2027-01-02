/*
    Round-trip test for app/mdparse.c, for the build machine (not the Mac):

        cc -Wall -o /tmp/mdtest test/mdtest.c app/mdparse.c && /tmp/mdtest

    1. Sample markdown must come back from MdParse + MdEmit byte for byte.
    2. Random markdown, and random styled text, must settle: what MdEmit
       writes must read back and be written again the same.
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../app/mdparse.h"

#define MAXLEN 4096
#define MAXRUNS 4096
#define MAXLINKS 64

#define MAXFENCES 32

static unsigned char gUrls[MAXLINKS + 1][256];
static unsigned char gFences[MAXFENCES + 1][128];
static int gFailures = 0;

typedef struct {
    char txt[MAXLEN];
    long len;
    MdRun runs[MAXRUNS];
    long nRuns;
    MdTables tab;
} Doc;

static void Parse(const char *md, long len, Doc *d)
{
    d->tab.urls = (unsigned char *) gUrls;
    d->tab.linkCount = 0;
    d->tab.maxLinks = MAXLINKS;
    d->tab.fences = (unsigned char *) gFences;
    d->tab.fenceCount = 0;
    d->tab.maxFences = MAXFENCES;
    d->len = MdParse(md, len, MD_OPT_LINE_START, d->txt, MAXLEN, d->runs, MAXRUNS,
                     &d->nRuns, &d->tab);
    if (d->nRuns < 0) {
        printf("runs overflow\n");
        exit(2);
    }
}

static long Emit(const Doc *d, char *out)
{
    long need = MdEmit(d->txt, d->len, d->runs, d->nRuns, 1, NULL, &d->tab);
    long got = MdEmit(d->txt, d->len, d->runs, d->nRuns, 1, out, &d->tab);

    if (need != got || need >= MAXLEN * 4) {
        printf("length mismatch %ld %ld\n", need, got);
        exit(2);
    }
    return got;
}

static void Show(const char *label, const char *s, long len)
{
    long i;

    printf("    %s: \"", label);
    for (i = 0; i < len; i++) {
        if (s[i] == '\r')
            printf("\\r");
        else
            putchar(s[i]);
    }
    printf("\"\n");
}

/* Returns 0 if the same, 1 if it settled on something else, 2 if it never settled. */
static int RoundTrip(const char *md, long len, int verbose)
{
    static Doc d1, d2;
    static char m1[MAXLEN * 4], m2[MAXLEN * 4];
    long l1, l2;

    Parse(md, len, &d1);
    l1 = Emit(&d1, m1);
    Parse(m1, l1, &d2);
    l2 = Emit(&d2, m2);

    if (l1 != l2 || memcmp(m1, m2, l1) != 0) {
        if (verbose) {
            printf("  NOT STABLE\n");
            Show("in ", md, len);
            Show("1st", m1, l1);
            Show("2nd", m2, l2);
        }
        return 2;
    }
    if (l1 != len || memcmp(m1, md, len) != 0) {
        if (verbose) {
            printf("  CHANGED\n");
            Show("in ", md, len);
            Show("out", m1, l1);
        }
        return 1;
    }
    return 0;
}

static const char *kSamples[] = {
    "",
    "- a\r  - b\r    - c\r  - d\r- e\r\r1. one\r   - under\r   2. two\r\rtext\r  - not nested",
    "a|b\r-|-\r1|2",
    "|a|b|\r|:-|-:|\r|1|2|\r",
    "|a|b|\r|-|-|\r|1|2|\r```\rcode | x\r```\r|c|\r",
    "| only row |",
    "| col1 | col2 |\r|---|---|\r| value 1 | fee phi pho fum |\r| value 2 | iddy\rbitty |\r",
    "| l | c | r |\r|:--|:-:|--:|\r| a | b | c |\r| longer | longer | longer |",
    "a|b\r:-|-:\rlong one|x\r|y\rz",
    "| a | b | c |\r| :------ |  :----:  |-----------:|\r| 1 | 2 | 3 |",
    "|a|b|\r|- -|::|\r|1|2|",
    "|  a   |b|   |\r| --- |:-: | -:|\r|x|     y     |  \r   |  |  z\r",
    "  | indented |  \r|-|\r\\| not | a bar \\| |",
    "x\r| a | b |\r|---|---|\r\r| c |\rtext",
    "plain text",
    "# Heading 1\r## Heading 2\r### Heading 3\r#### Heading 4\r##### Heading 5\r###### Heading 6",
    "####### not a heading\r#no space\r# ",
    "**bold** and *italic* and `code` and [a link](http://example.com)",
    "__bold__ and _italic_ and snake_case_name and 2_3_4",
    "***both*** and ___both___ and **_mixed_** and __*mixed*__",
    "**bold *and italic* text** and *italic **and bold** text*",
    "**a***b* and *a***b** and **a *b***",
    "* one\r* two\r* three",
    "- one\r- two\r  - nested\r+ plus",
    "1. first\r2. second\r10. tenth",
    "- [ ] todo\r- [x] done",
    "```c\rint x = a * b;\r/* _not_ *markdown* */\r```\rafter *it*",
    "~~~\rtilde fence\r~~~",
    "```\r```",
    "```\r\r```",
    "```\r\r```\r",
    "```\ra\r\r```",
    "```\ra\r\r```\rafter",
    "```\ra\r```\r```js\rb\r```",
    "```\ra\r```\r\r\r```\rb\r```\r",
    "before\r   ```` info\r  indented\r   ````   \rafter",
    "|a|b|\r|-|-|\r|longer|x|\rno pipe here",
    "a|b\r-|-\rlonger cell|x\r",
    "| a \\| b | c |\r|:--|--:|\r|   spaced   |y|",
    "|a|b|\r```\rcode | pipe\r```",
    "```\rnever closed *x*",
    "text\r\r***\r\r---\r___\r* * *\rmore *it* here",
    "2 * 3 = 6\rand 4 * 5 = 20",
    "a * b * c and a*b*c",
    "| A | B |\r|---|---|\r| *x* | `y` |\r\rafter the *table*",
    "| a*b | c |\r| d | e*f |",
    "Name | Value\r--- | ---\r*x* | 1\r\r*done*",
    "# A **bold** title with [link](u)",
    "![alt](pic.png) and [**bold link**](u) and **[link in bold](u) more**",
    "> quoted *text*\r> more",
    "~~gone~~",
    "a \\* literal \\* star and \\_under\\_ and \\[x\\](y) and back\\slash",
    "`a*b` and `c*d` and ``double`` and ```triple",
    "x **** y and ** and * and ` and [] and [x] and [x]() and [](y)",
    "**bold** **bold** *it* *it*",
    "word**bold**word and word*it*word",
    "(*paren*) \"*quote*\" *end*.",
    "trailing space ** not bold ** and * not it *",
    "[one](a)[two](b) [three](c)",
    "line one\r\rline two\r",
    "    indented *code*\r\ttab",
    "<b>html</b> &amp; <http://auto.link>",
    "Setext\r======\rSecond\r------",
};

static unsigned long gSeed = 12345;

static unsigned long Rand(void)
{
    gSeed = gSeed * 1103515245UL + 12345UL;
    return (gSeed >> 16) & 0x7FFF;
}

/* Random text made mostly of the characters that mean something. */
static long RandomMarkdown(char *buf, long max)
{
    static const char *kBits[] = {
        "*", "*", "**", "**", "_", "__", "`", "``", "```", "[", "]", "(", ")",
        "](u)", "\\", "#", "# ", "- ", "* ", "+ ", "|", "---", "~", "\r", "\r",
        " ", " ", " ", "a", "b", "cd", "e f", "1. ", ".", "!", "    "
    };
    long n = 0;
    long want = 1 + Rand() % 60;

    while (want-- > 0) {
        const char *b = kBits[Rand() % (sizeof(kBits) / sizeof(kBits[0]))];
        long l = strlen(b);

        if (n + l >= max)
            break;
        memcpy(buf + n, b, l);
        n += l;
    }
    return n;
}

/* Random text with random styles on it, as the Writer view could hold. */
static void RandomStyled(Doc *d, int wordEdges)
{
    /* Mostly words; now and then a character that means something. */
    static const char kChars[] = "ab c d e fg hi jk  lm no. , - ( ) xyz ab cd ef *_\\#|!\r";
    long n = 1 + Rand() % 50;
    long i = 0;

    d->len = n;
    d->nRuns = 0;
    d->tab.urls = (unsigned char *) gUrls;
    d->tab.linkCount = 2;
    d->tab.maxLinks = MAXLINKS;
    d->tab.fences = (unsigned char *) gFences;
    d->tab.fenceCount = 0;
    d->tab.maxFences = MAXFENCES;
    strcpy((char *) gUrls[1] + 1, "u1");
    gUrls[1][0] = 2;
    strcpy((char *) gUrls[2] + 1, "u2");
    gUrls[2][0] = 2;

    for (i = 0; i < n; i++)
        d->txt[i] = kChars[Rand() % (sizeof(kChars) - 1)];
    i = 0;
    while (i < n) {
        MdRun *r = &d->runs[d->nRuns++];
        unsigned short a = 0;

        r->start = i;
        if (Rand() % 3 == 0) a |= MD_BOLD;
        if (Rand() % 3 == 0) a |= MD_ITALIC;
        if (Rand() % 5 == 0) a |= MD_CODE;
        if (Rand() % 5 == 0) a |= MD_LINK;
        if (Rand() % 6 == 0) a |= MD_US_BOLD | MD_US_ITALIC;
        r->attr = a;
        r->link = (a & MD_LINK) ? (unsigned char) (1 + Rand() % 2) : 0;
        i += 1 + Rand() % 8;
        /* Styles mostly start and stop at the edges of words. */
        if (wordEdges)
            while (i < n && !(d->txt[i] != ' ' && d->txt[i - 1] == ' ') &&
                   !(d->txt[i] == ' ' && d->txt[i - 1] != ' '))
                i++;
    }
}

int main(void)
{
    static Doc d, d2;
    static char md[MAXLEN], m1[MAXLEN * 4], m2[MAXLEN * 4];
    long i, len, l1, l2;
    long same = 0, changed = 0, unstable = 0;
    int pass;

    printf("Samples\n");
    for (i = 0; i < (long) (sizeof(kSamples) / sizeof(kSamples[0])); i++) {
        if (RoundTrip(kSamples[i], strlen(kSamples[i]), 1) != 0)
            gFailures++;
    }

    /* Every row of a table, and every line of a code block, must come
       out as that kind of line, not just come back the same: the rows
       of the table padded to the same length, the code block without
       its fences. */
    {
        static const char *kBlocks = "| A | B |\r|---|---|\r| long cell | 2 |\r\r```c\rx\r\ry\r```\rend";
        static const char *kShown = "+-----------+---+\r| A         | B |\r|===========|===|\r"
                                    "| long cell | 2 |\r+-----------+---+\r\rx\r\ry\rend";
        static const short kKinds[] = { MD_KIND_TABLE, MD_KIND_TABLE, MD_KIND_TABLE, MD_KIND_TABLE,
                                        MD_KIND_TABLE, 0, MD_KIND_CODE, 0, MD_KIND_CODE, 0 };
        long line = 0, k, r = 0;

        printf("Line kinds\n");
        Parse(kBlocks, strlen(kBlocks), &d);
        if (d.len != (long) strlen(kShown) || memcmp(d.txt, kShown, d.len) != 0) {
            Show("shown as", d.txt, d.len);
            Show("expected", kShown, strlen(kShown));
            gFailures++;
        }
        for (k = 0; k <= d.len; k++) {
            if (k == d.len || d.txt[k] == '\r') {
                line++;
                continue;
            }
            if (k > 0 && d.txt[k - 1] != '\r')
                continue;
            while (r + 1 < d.nRuns && d.runs[r + 1].start <= k)
                r++;
            if (MD_KIND(d.runs[r].attr) != kKinds[line]) {
                printf("  line %ld is kind %d, not %d\n", line, MD_KIND(d.runs[r].attr), kKinds[line]);
                gFailures++;
            }
        }
    }

    {
        static const char *kPaths[][2] = {
            { "notes/todo.md", ":notes:todo.md" },
            { "todo.md", "todo.md" },
            { "./todo.md", ":todo.md" },
            { "../readme.md", "::readme.md" },
            { "../../a/b.md#part", ":::a:b.md" },
            { "a/../b.md", ":a::b.md" },
            { "/Disk/My%20Docs/x.md", "Disk:My Docs:x.md" },
            { "file:///Disk/x.md", "Disk:x.md" },
            { "file:sub/x.md", ":sub:x.md" },
            { "HD:Docs:x.md", "HD:Docs:x.md" },
            { ":Docs:x.md", ":Docs:x.md" },
            { "http://example.com/x.md", NULL },
            { "mailto:a@b.c", NULL },
            { "#top", NULL },
        };
        unsigned char out[256];
        char slug[64];
        unsigned long k;

        printf("Links\n");
        for (k = 0; k < sizeof(kPaths) / sizeof(kPaths[0]); k++) {
            short ok = MdLinkToMacPath(kPaths[k][0], strlen(kPaths[k][0]), out);
            const char *want = kPaths[k][1];

            if (ok != (want != NULL) ||
                (ok && (out[0] != strlen(want) || memcmp(out + 1, want, out[0]) != 0))) {
                printf("  %s: got %.*s\n", kPaths[k][0], ok ? out[0] : 0, out + 1);
                gFailures++;
            }
        }
        k = MdSlug("Getting Started: Part 2!", 24, slug, 64);
        if (k != 22 || memcmp(slug, "getting-started-part-2", 22) != 0) {
            printf("  slug: %.*s\n", (int) k, slug);
            gFailures++;
        }
    }

    printf("Random markdown\n");
    for (i = 0; i < 200000; i++) {
        int r;

        len = RandomMarkdown(md, MAXLEN);
        r = RoundTrip(md, len, 0);
        if (r == 0) same++;
        else if (r == 1) changed++;
        else {
            if (unstable < 5)
                RoundTrip(md, len, 1);
            unstable++;
        }
    }
    printf("  %ld same, %ld changed once then stable, %ld never stable\n",
           same, changed, unstable);
    gFailures += unstable;

    for (pass = 1; pass >= 0; pass--) {
    printf(pass ? "Random styled text, styles on word edges\n" : "Random styled text, styles anywhere\n");
    unstable = 0;
    changed = 0;
    for (i = 0; i < 200000; i++) {
        RandomStyled(&d, pass);
        l1 = Emit(&d, m1);
        Parse(m1, l1, &d2);
        l2 = Emit(&d2, m2);
        {
            long k;
            int fell = 0;

            for (k = 0; k < d2.nRuns; k++)
                if (MD_KIND(d2.runs[k].attr) == MD_KIND_VERBATIM)
                    fell = 1;
            if (fell) {
                if (changed < 8) {
                    printf("  FELL BACK\n");
                    Show("txt", d.txt, d.len);
                    Show("md ", m1, l1);
                }
                changed++;
            }
        }
        if (l1 != l2 || memcmp(m1, m2, l1) != 0) {
            if (unstable < 5) {
                printf("  NOT STABLE\n");
                Show("txt", d.txt, d.len);
                Show("1st", m1, l1);
                Show("2nd", m2, l2);
            }
            unstable++;
        }
    }
    printf("  %ld fell back to verbatim, %ld never stable\n", changed, unstable);
    gFailures += unstable;

    }
    printf(gFailures ? "FAILED (%d)\n" : "OK\n", gFailures);
    return gFailures != 0;
}
