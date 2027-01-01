#include "app.h"

/*
    The four required Apple events, which the System 7 Finder sends in
    place of the old startup file list and a simulated File -> Quit:
    Open Application, Open Documents, Print Documents, Quit Application.
    Only installed when the Apple Event Manager exists -- on System 6 it
    doesn't, and main() keeps doing things the old way.
*/

/* The splash screen belongs to startup only: once an Open Application or
   Open Documents event has been handled, a later Open Application must
   not put it up over a document that's being edited. */
static Boolean gStartupHandled = false;

static Boolean HasAppleEventManager(void)
{
    long response;

    /* Gestalt itself only exists from System 6.0.4 on */
    if (GetOSTrapAddress(_Gestalt) == GetToolTrapAddress(_Unimplemented))
        return false;

    if (Gestalt(gestaltAppleEventsAttr, &response) != noErr)
        return false;

    return (response & (1L << kAppleEventsPresentBit)) != 0;
}

/* An event that still has a required parameter nobody asked for wasn't
   understood -- the Apple Event Manager keeps track in this attribute,
   and not finding it is the good case. */
static OSErr CheckRequiredParams(const AppleEvent *event)
{
    DescType actualType;
    Size actualSize;
    OSErr err;

    err = AEGetAttributePtr((AppleEvent *) event, keyMissedKeywordAttr, typeWildCard,
                            &actualType, NULL, 0, &actualSize);
    if (err == errAEDescNotFound)
        return noErr;
    if (err == noErr)
        return errAEParamMissed;
    return err;
}

/*
    The Save Changes alert can't go up while another app is in front
    (Shut Down in the Finder sends Quit that way). This asks the system
    to bring ArtfulType forward first, or fails if the sender allows no
    interaction. The Apple Event Manager waits for the switch in an event
    loop of its own, so the resume event never reaches EventLoop -- do
    its work here.
*/
static OSErr ComeToFront(void)
{
    OSErr err;

    err = AEInteractWithUser(kAEDefaultTimeout, NULL, NULL);
    if (err == noErr) {
        SetPort(gWindow);
        DoSuspendResume(true);
    }
    return err;
}

/* What Quit and Open Documents do before they throw the document away:
   the same question as the File menu asks. */
static OSErr ConfirmDiscardForEvent(void)
{
    OSErr err;

    if (gDirty) {
        err = ComeToFront();
        if (err != noErr)
            return err;
    }
    if (!ConfirmDiscardChanges())
        return userCanceledErr;
    return noErr;
}

static pascal OSErr HandleOpenApplication(const AppleEvent *event, AppleEvent *reply, long refCon)
{
    OSErr err;

    err = CheckRequiredParams(event);
    if (err != noErr)
        return err;

    if (!gStartupHandled) {
        gStartupHandled = true;
        ShowSplashScreen();
    }
    return noErr;
}

/* The app holds one document, so only the first of the list is opened. */
static pascal OSErr HandleOpenDocuments(const AppleEvent *event, AppleEvent *reply, long refCon)
{
    AEDescList docList;
    AEKeyword keyword;
    DescType actualType;
    Size actualSize;
    FSSpec spec;
    OSErr err;

    err = AEGetParamDesc((AppleEvent *) event, keyDirectObject, typeAEList, &docList);
    if (err != noErr)
        return err;

    err = CheckRequiredParams(event);
    if (err == noErr)
        err = AEGetNthPtr(&docList, 1, typeFSS, &keyword, &actualType,
                          &spec, sizeof(spec), &actualSize);
    AEDisposeDesc(&docList);
    if (err != noErr)
        return err;

    gStartupHandled = true;

    err = ConfirmDiscardForEvent();
    if (err != noErr)
        return err;

    return DoOpenFromFinder(spec.name, spec.vRefNum, spec.parID);
}

/* ArtfulType doesn't print. */
static pascal OSErr HandlePrintDocuments(const AppleEvent *event, AppleEvent *reply, long refCon)
{
    return errAEEventNotHandled;
}

/* Same as File -> Quit. Saying userCanceledErr when the user cancels
   tells the sender (the Finder, shutting down) that the app lives on. */
static pascal OSErr HandleQuitApplication(const AppleEvent *event, AppleEvent *reply, long refCon)
{
    OSErr err;

    err = CheckRequiredParams(event);
    if (err != noErr)
        return err;

    err = ConfirmDiscardForEvent();
    if (err != noErr)
        return err;

    gDone = true;
    return noErr;
}

/* Returns whether the Apple Event Manager is there and now has the
   handlers -- if not, the caller falls back to the System 6 startup. */
Boolean InitAppleEvents(void)
{
    if (!HasAppleEventManager())
        return false;

    if (AEInstallEventHandler(kCoreEventClass, kAEOpenApplication,
            NewAEEventHandlerUPP(HandleOpenApplication), 0, false) != noErr)
        return false;
    if (AEInstallEventHandler(kCoreEventClass, kAEOpenDocuments,
            NewAEEventHandlerUPP(HandleOpenDocuments), 0, false) != noErr)
        return false;
    if (AEInstallEventHandler(kCoreEventClass, kAEPrintDocuments,
            NewAEEventHandlerUPP(HandlePrintDocuments), 0, false) != noErr)
        return false;
    if (AEInstallEventHandler(kCoreEventClass, kAEQuitApplication,
            NewAEEventHandlerUPP(HandleQuitApplication), 0, false) != noErr)
        return false;

    return true;
}
