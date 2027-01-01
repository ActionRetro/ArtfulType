#include "Finder.r"
#include "Dialogs.r"
#include "Processes.r"

/*
    Replaces the SIZE resource Retro68 adds by default, which says the
    app knows nothing of MultiFinder or of Apple events. System 6 skips
    the flags it doesn't know (isHighLevelEventAware and later ones).

    Memory, measured on System 7.1: the heap grows to about 660K with
    a 30K document (TextEdit's limit is 32K) and a full undo stack --
    each of the 15 undo levels is a copy of the whole text -- and stack
    and globals take another 40K. Nothing checks for a full heap, so
    the preferred size covers that worst case with some room to spare.
    The minimum is enough for a document of about 18K.
*/
resource 'SIZE' (-1) {
    reserved,
    acceptSuspendResumeEvents,
    reserved,
    canBackground,
    doesActivateOnFGSwitch,
    backgroundAndForeground,
    dontGetFrontClicks,
    ignoreChildDiedEvents,
    is32BitCompatible,
    isHighLevelEventAware,
    onlyLocalHLEvents,
    notStationeryAware,
    dontUseTextEditServices,
    reserved,
    reserved,
    reserved,
    832 * 1024,
    512 * 1024
};

resource 'DITL' (130) {
    {
        {80, 204, 100, 284}, Button { enabled, "Save" },
        {80, 114, 100, 194}, Button { enabled, "Cancel" },
        {80, 14, 100, 104}, Button { enabled, "Don't Save" },
        {10, 14, 70, 284}, StaticText { disabled, "Save changes to \"^0\" before continuing?" }
    }
};

resource 'ALRT' (130) {
    {116, 106, 226, 406},
    130,
    {
        OK, visible, sound1,
        OK, visible, sound1,
        OK, visible, sound1,
        OK, visible, sound1
    },
    alertPositionMainScreen
};

data 'ZLvl' (128) {
    $"0002"
};

resource 'DITL' (131) {
    {
        {206, 60, 228, 180}, Button { enabled, "New Document" },
        {206, 200, 228, 320}, Button { enabled, "Open Document" },
        {12, 15, 196, 365}, UserItem { disabled }
    }
};

resource 'DLOG' (131) {
    {61, 66, 301, 446},
    dBoxProc,
    invisible,
    noGoAway,
    0,
    131,
    "",
    noAutoCenter
};

resource 'DITL' (132) {
    {
        {75, 165, 97, 245}, Button { enabled, "OK" },
        {75, 75, 97, 155}, Button { enabled, "Cancel" },
        {15, 20, 33, 300}, StaticText { disabled, "Link URL:" },
        {38, 20, 58, 300}, EditText { enabled, "" }
    }
};

resource 'DLOG' (132) {
    {126, 96, 236, 416},
    dBoxProc,
    visible,
    noGoAway,
    0,
    132,
    "",
    noAutoCenter
};

resource 'DITL' (133) {
    {
        {206, 140, 228, 240}, Button { enabled, "OK" },
        {12, 15, 196, 365}, UserItem { disabled }
    }
};

resource 'DLOG' (133) {
    {61, 66, 301, 446},
    dBoxProc,
    invisible,
    noGoAway,
    0,
    133,
    "",
    noAutoCenter
};

/*
    What the Finder shows in Get Info. Keep in step with kVersionString
    in splash.c.
*/
resource 'vers' (1) {
    0x00,
    0x13,
    alpha,
    0x00,
    verUS,
    "0.1.3a",
    "v0.1.3-alpha"
};

resource 'ICN#' (128) {
    {
        $"00000000000000000000000000000000"
        $"003FFF00004000800180008003FFFFC0"
        $"00200040002FFE8000200080004FFC80"
        $"004001000080010007FFFFE03FFFFFFC"
        $"2E0000742EFFFF743EFFFF7C07FFFFE0"
        $"044444201FFFFFF83FFFFFFC3000000C"
        $"3FFFFFFC1FFFFFF80000000000000000"
        $"00000000000000000000000000000000",
        $"00000000000000000000000000000000"
        $"003FFF00007FFF8001FFFF8003FFFFC0"
        $"003FFFC0003FFF80003FFF80007FFF80"
        $"007FFF0000FFFF000FFFFFF03FFFFFFC"
        $"3FFFFFFC3FFFFFFC3FFFFFFC0FFFFFF0"
        $"0FFFFFF03FFFFFFC3FFFFFFC3FFFFFFC"
        $"3FFFFFFC3FFFFFFC0000000000000000"
        $"00000000000000000000000000000000"
    }
};

resource 'FREF' (128) {
    'APPL', 0, ""
};

resource 'FREF' (129) {
    'TEXT', 0, ""
};

resource 'BNDL' (128) {
    'ArtT', 0,
    {
        'ICN#', {
            0, 128
        },
        'FREF', {
            0, 128,
            1, 129
        }
    }
};
