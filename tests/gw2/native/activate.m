/* gw2 (jdrly/gw2-on-mac#422): fullscreen.exe's helper. tests/gw2/fullscreen.c runs it through
 * ntdll's __wine_unix_spawnvp, so its parent is the Wine process with the window. tests/gw2/layered.c
 * runs it too, for its lower window's process (jdrly/gw2-on-mac#610).
 *
 * The Mac driver takes a window into its own Space only while its application is the active one,
 * and on GitHub's runner nothing makes a Wine process active: Finder stays frontmost. So this
 * sends the parent the activate Apple event (kAEMiscStandards, kAEActivate), which AppleScript's
 * "activate" sends, and waits up to 3 s for the parent to be the frontmost application. The reopen
 * Apple event in #160 got through on the runner, so this one may too.
 *
 * Prints what it does on lines fullscreen.exe's log shows ("gw2 test fullscreen: activate: ...").
 * Exits 0 when the parent is frontmost, 2 when the system refuses the Apple event, and 1 when the
 * parent stays in the background or the event fails otherwise. */
#import <AppKit/AppKit.h>
#include <CoreServices/CoreServices.h>
#include <stdio.h>
#include <unistd.h>

/* whether <pid> is the frontmost application, after 10 ms in which this thread's run loop can
   take NSWorkspace's notice of a change (without a source it returns at once, so the sleep paces
   the checks) */
static BOOL frontmost( pid_t pid )
{
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    usleep( 10000 );
    return [[NSWorkspace sharedWorkspace] frontmostApplication].processIdentifier == pid;
}

int main( void )
{
    @autoreleasepool
    {
        pid_t pid = getppid();
        AEAddressDesc target;
        AppleEvent event, reply = { typeNull, NULL };
        OSStatus status;
        NSTimeInterval deadline;

        setvbuf( stdout, NULL, _IONBF, 0 );
        if (frontmost( pid ))
        {
            printf( "gw2 test fullscreen: activate: frontmost already\n" );
            return 0;
        }
        if ((status = AECreateDesc( typeKernelProcessID, &pid, sizeof(pid), &target ))) goto failed;
        status = AECreateAppleEvent( kAEMiscStandards, kAEActivate, &target, kAutoGenerateReturnID,
                                     kAnyTransactionID, &event );
        AEDisposeDesc( &target );
        if (status) goto failed;
        /* waits until the parent's main thread has handled it, 5 seconds at most (300 ticks) */
        status = AESendMessage( &event, &reply, kAEWaitReply | kAENeverInteract | kAEDoNotPromptForUserConsent, 300 );
        AEDisposeDesc( &event );
        AEDisposeDesc( &reply );
        if (status == errAEEventNotPermitted || status == errAEEventWouldRequireUserConsent)
        {
            printf( "gw2 test fullscreen: activate: the system refused the activate event (%d)\n", (int)status );
            return 2;
        }
        /* a timeout leaves the event queued, and an application may answer it as not handled and
           still be activated: what counts is whether it comes to the front */
        if (status && status != errAETimeout && status != errAEEventNotHandled) goto failed;
        for (deadline = [[NSProcessInfo processInfo] systemUptime] + 3; [[NSProcessInfo processInfo] systemUptime] < deadline;)
        {
            if (frontmost( pid ))
            {
                printf( "gw2 test fullscreen: activate: frontmost after the activate event\n" );
                return 0;
            }
        }
        printf( "gw2 test fullscreen: activate: still in the background 3 s after the activate event (%d)\n",
                (int)status );
        return 1;

    failed:
        printf( "gw2 test fullscreen: activate: the Apple event failed (%d)\n", (int)status );
        return 1;
    }
}
