/* gw2 (jdrly/gw2-on-mac#422): the Mac driver's native fullscreen decision
 * (dlls/winemac.drv/nativefs.h), built natively and run without AppKit or Wine. SWTOR on Mac's
 * scripts/nativefs-decide-test.c, with the same cases, and since jdrly/gw2-on-mac#548 the strip a
 * Space leaves out for a camera housing. tests/gw2/native/nativefs.zsh builds it, runs it, and
 * builds it again against seven broken stubs, which have to fail it: -DSTUB_NEVER_ENTER, a decision
 * that never enters, -DSTUB_IGNORE_DECLINED, one that forgets the player's exit,
 * -DSTUB_NO_MAXIMIZED, #422's, which never takes a maximized window (jdrly/gw2-on-mac#435),
 * -DSTUB_FORGET_REFUSAL, one that enters again while the game resizes its borderless window,
 * -DSTUB_SAFE_AREA_ALONE, a strip a point short of where the Space starts (both #548),
 * -DSTUB_IGNORE_GIVEN_BACK, one that takes the user's display mode, given back while the application
 * is inactive, for the program's, and -DSTUB_IGNORE_STORED_MODE, one that lets AppKit move a window
 * that fills a mode still waiting for the activation. The last two name nothing their fixes added to
 * nativefs.h, so each also builds against a nativefs.h from before.
 *
 * Prints one line per failed check, then "<n> checks, <m> failed", and exits 1 if any failed. */
#include <stdio.h>

#include "../../../dlls/winemac.drv/nativefs.h"

#if defined(STUB_NEVER_ENTER)
static struct nfs_decision step(struct nfs_state *s, const struct nfs_facts *f, double now)
{
    struct nfs_decision d = nfs_step(s, f, now);
    if (d.action == NFS_ENTER) d.action = NFS_NOTHING;
    return d;
}
#elif defined(STUB_IGNORE_DECLINED)
static struct nfs_decision step(struct nfs_state *s, const struct nfs_facts *f, double now)
{
    s->declined = 0;
    return nfs_step(s, f, now);
}
#elif defined(STUB_NO_MAXIMIZED)
static struct nfs_decision step(struct nfs_state *s, const struct nfs_facts *f, double now)
{
    struct nfs_facts g = *f;
    if (g.maximized) g.borderless = 0;
    return nfs_step(s, &g, now);
}
#elif defined(STUB_FORGET_REFUSAL)
static struct nfs_decision step(struct nfs_state *s, const struct nfs_facts *f, double now)
{
    s->refused = 0;
    return nfs_step(s, f, now);
}
#else
#define step nfs_step
#endif

#if defined(STUB_SAFE_AREA_ALONE)
#define housing_strip(safe_top, visible_top) ((void)(visible_top), (int)(safe_top))
#else
#define housing_strip nfs_housing_strip
#endif

/* the display's mode given back, and whether Wine hears the Space's frame */
#if defined(STUB_IGNORE_GIVEN_BACK)
enum { TELL_NOTHING, TELL_FRAME, TELL_REFUSED };
static void give_back(struct nfs_facts *f, int given_back) { (void)f; (void)given_back; }
static int tell_wine(const struct nfs_facts *f, int told, int came)
{
    /* nfsTellWineRealFrame's rule before the hold */
    if (f->request_is_content) return TELL_NOTHING;
    if (!told) return TELL_FRAME;
    return came ? TELL_REFUSED : TELL_NOTHING;
}
#else
enum { TELL_NOTHING = NFS_TELL_NOTHING, TELL_FRAME = NFS_TELL_FRAME, TELL_REFUSED = NFS_TELL_REFUSED };
static void give_back(struct nfs_facts *f, int given_back) { f->mode_given_back = given_back; }
static int tell_wine(const struct nfs_facts *f, int told, int came) { return nfs_tell_wine(f, told, came); }
#endif

/* whether a window fills the mode stored for its display */
#if defined(STUB_IGNORE_STORED_MODE)
static int fills_stored_mode(double left, double top, double right, double bottom, int width, int height, int strip)
{
    (void)left; (void)top; (void)right; (void)bottom; (void)width; (void)height; (void)strip;
    return 0;
}
#else
#define fills_stored_mode nfs_fills_stored_mode
#endif

static int failures, checks;

#define CHECK(cond, what) do { checks++; if (!(cond)) { failures++; printf("FAIL line %d: %s\n", __LINE__, what); } } while (0)

/* A display's monitor in Windows pixels: its rect in points, `scale` pixels to one, without the
   strip. */
static int monitor_is(int x, int y, int w, int h, int strip, int scale, int left, int top, int right, int bottom)
{
    return x * scale == left && (y + strip) * scale == top && (x + w) * scale == right && (y + h) * scale == bottom;
}

/* jdrly/gw2-on-mac#548: the strip a fullscreen Space leaves out at the top of a screen */
static void test_housing(void)
{
    struct nfs_strips strips;
    int strip, i;

    /* a 14-inch MacBook Pro at 1512x982: the Space's content is 1512x949, on the desktop and in
       the Space, where the visible frame starts higher */
    strip = housing_strip(32, 33);
    CHECK(monitor_is(0, 0, 1512, 982, strip, 2, 0, 66, 3024, 1964), "14-inch: (0,66)-(3024,1964)");
    CHECK(housing_strip(32, 32) == 33 && housing_strip(32, 0) == 33, "14-inch, no menu bar: the same strip");
    /* a 16-inch at 1800x1169 */
    strip = housing_strip(38, 39);
    CHECK(monitor_is(0, 0, 1800, 1169, strip, 2, 0, 78, 3600, 2338), "16-inch: 1130 points high");
    /* an external 4K display: a menu bar, but no housing */
    strip = housing_strip(0, 25);
    CHECK(monitor_is(0, 0, 1920, 1080, strip, 2, 0, 0, 3840, 2160), "no housing: the whole display");
    /* the MacBook's display as the second one, left of and below the main one */
    strip = housing_strip(32, 33);
    CHECK(monitor_is(-1512, 98, 1512, 982, strip, 2, -3024, 262, 0, 2160), "a second display: its own top moves");
    CHECK(housing_strip(31.5, 0) == 33, "a fraction of a point: the next whole one");

    /* the largest strip of a display at a size holds, so its height never changes */
    memset(&strips, 0, sizeof(strips));
    CHECK(nfs_keep_strip(&strips, 1, 1512, 982, 0) == 0 && strips.count == 0, "nothing seen: 0, and no place taken");
    CHECK(nfs_keep_strip(&strips, 1, 1512, 982, 33) == 33, "seen: 33");
    CHECK(nfs_keep_strip(&strips, 1, 1512, 982, 38) == 38, "a taller one: 38");
    CHECK(nfs_keep_strip(&strips, 1, 1512, 982, 33) == 38 && nfs_keep_strip(&strips, 1, 1512, 982, 0) == 38,
          "a smaller one or none: 38 stays");
    CHECK(nfs_keep_strip(&strips, 1, 1800, 1169, 0) == 0, "another size of the display: its own strip");
    CHECK(nfs_keep_strip(&strips, 2, 1512, 982, 0) == 0, "another display of the size: its own strip");
    for (i = 0; i < 2 * NFS_STRIPS; i++) nfs_keep_strip(&strips, 3, 1000 + i, 700, 33);
    CHECK(strips.count == NFS_STRIPS && nfs_keep_strip(&strips, 3, 5000, 700, 33) == 33 &&
          nfs_keep_strip(&strips, 1, 1512, 982, 0) == 38, "a full table: the given strip, and the seen ones stay");

    CHECK(nfs_parse_housing("59") == 59 && nfs_parse_housing("200") == 200, "WINE_MACDRV_FAKE_HOUSING: 59, 200");
    CHECK(!nfs_parse_housing("") && !nfs_parse_housing("0") && !nfs_parse_housing("201") && !nfs_parse_housing("-5") &&
          !nfs_parse_housing("59pt") && !nfs_parse_housing("99999999999"), "WINE_MACDRV_FAKE_HOUSING: refused");
}

/* docs/gw2/adr/0026: a mode set while the application is inactive, 1920x1200 on a Retina desktop.  A
   window that fills it keeps its place, and AppKit puts any other below the menu bar. */
static void test_stored_mode(void)
{
    CHECK(fills_stored_mode(0, 0, 1920, 1200, 1920, 1200, 0), "stored mode: filled from the top left corner");
    CHECK(fills_stored_mode(0, 1, 1920, 1199, 1920, 1200, 0), "stored mode: Cocoa's rounding");
    CHECK(!fills_stored_mode(0, 66, 1920, 1266, 1920, 1200, 0), "stored mode: below the menu bar");
    CHECK(!fills_stored_mode(66, 0, 1986, 1200, 1920, 1200, 0), "stored mode: right of the corner");
    CHECK(!fills_stored_mode(0, 0, 1280, 1200, 1920, 1200, 0) && !fills_stored_mode(0, 0, 1920, 800, 1920, 1200, 0),
          "stored mode: a smaller window");
    CHECK(!fills_stored_mode(0, 0, 1920, 1200, 0, 0, 0), "no stored mode");
    /* 1512x982 with a strip of 33 points: Windows has the monitor (0,33)-(1512,982) */
    CHECK(fills_stored_mode(0, 33, 1512, 982, 1512, 982, 33), "stored mode below a housing: filled");
    CHECK(!fills_stored_mode(0, 33, 1512, 982, 1512, 982, 0), "stored mode, no strip: 33 pixels lower");
    CHECK(!fills_stored_mode(0, 99, 1512, 1048, 1512, 982, 33), "stored mode below a housing: below the menu bar");
}

/* The game's fullscreen window on screen 1, the app active, nothing in a Space. */
static struct nfs_facts game(void)
{
    struct nfs_facts f;
    memset(&f, 0, sizeof(f));
    f.option = f.top_level = f.ordered_in = f.borderless = 1;
    f.screen = 1;
    f.separate_spaces = 1;
    f.screens = 1;
    f.app_active = f.on_active_space = 1;
    return f;
}

static struct nfs_facts in_space(struct nfs_facts f)
{
    f.in_space = 1;
    f.space_screen = 1;
    f.request_is_content = 1;
    return f;
}

static enum nfs_action act(struct nfs_state *s, struct nfs_facts f, double now)
{
    return step(s, &f, now).action;
}

/* Settled in the Space: entered at 0.3 and in it since 1.0. */
static void settle_in_space(struct nfs_state *s, struct nfs_facts f)
{
    memset(s, 0, sizeof(*s));
    act(s, f, 0);
    act(s, f, 0.3);
    act(s, in_space(f), 1.0);
}

/* The window's side as nfsReconcile and nfsTellWineRealFrame have it, for one request that stays */
struct window
{
    struct nfs_state s;
    int told, tells, exits;
    enum nfs_reason reason;
};

static void reconcile(struct window *w, struct nfs_facts f, int came, double now)
{
    struct nfs_decision d = step(&w->s, &f, now);

    if (d.action == NFS_EXIT)
    {
        w->exits++;
        w->reason = d.reason;
    }
    if (d.action != NFS_NOTHING || !f.in_space) return;
    switch (tell_wine(&f, w->told, came))
    {
    case TELL_FRAME:
        w->told = 1;
        w->tells++;
        if (nfs_correction(&w->s, now)) reconcile(w, f, 0, now);
        break;
    case TELL_REFUSED:
        nfs_refuse(&w->s);
        reconcile(w, f, 0, now);
        break;
    }
}

static int corrections(const struct nfs_state *s)
{
    int i, n = 0;

    for (i = 0; i <= NFS_FIGHT_COUNT; i++) n += s->corrections[i] > 0;
    return n;
}

static void displays_changed(struct window *w, double now)
{
    nfs_displays_changed(&w->s, now);
    w->told = 0;
}

/* The game set 1920x1200 on a 1728x1117 desktop and is in its Space. The application is deactivated at
   10: the display is 1728x1117 again and the Space with it, and the game keeps asking for 1920x1200. */
static struct nfs_facts deactivate(struct window *w, int request_covers_screen)
{
    struct nfs_facts f = in_space(game());
    double now;

    memset(w, 0, sizeof(*w));
    settle_in_space(&w->s, game());
    f.app_active = f.on_active_space = f.request_is_content = 0;
    f.screen = request_covers_screen;
    give_back(&f, 1);
    displays_changed(w, 10);
    for (now = 10; now < 20; now += 0.25) reconcile(w, f, 1, now);
    return f;
}

static void test_mode_given_back(void)
{
    struct window w;
    struct nfs_facts f, g;
    int covers;

    /* the request covers no screen now, or (the screen before its Space) still does */
    for (covers = 0; covers < 2; covers++)
    {
        f = deactivate(&w, covers);
        CHECK(!w.exits, "mode given back: stays in the Space");
        CHECK(!w.tells && !corrections(&w.s), "mode given back: Wine hears no resize, no correction counted");

        /* active again, the game's mode set: first the Space is still small, then it fits */
        f.app_active = 1;
        displays_changed(&w, 20);
        reconcile(&w, f, 1, 20);
        reconcile(&w, f, 1, 21);
        f.on_active_space = f.screen = f.request_is_content = 1;
        reconcile(&w, f, 0, 21.5);
        give_back(&f, 0);
        reconcile(&w, f, 0, 22.5);
        reconcile(&w, f, 0, 30);
        CHECK(!w.exits && !w.tells && !corrections(&w.s), "mode set again: in the Space, no resize, no correction");
    }

    /* the mode can't be set again: the hold is over and the size still differs */
    f = deactivate(&w, 1);
    f.app_active = f.on_active_space = 1;
    give_back(&f, 0);
    reconcile(&w, f, 0, 20);
    reconcile(&w, f, 0, 20.5);
    reconcile(&w, f, 0, 25);
    CHECK(!w.exits && w.tells == 1 && corrections(&w.s) == 1, "mode not set again: one correction");
    f = deactivate(&w, 0);
    give_back(&f, 0);
    reconcile(&w, f, 0, 20);
    reconcile(&w, f, 0, 20.2);
    CHECK(w.exits == 1 && w.reason == NFS_REASON_WINDOWED, "mode not set again, no screen covered: exit, windowed");

    /* hidden or minimized, the window leaves all the same */
    f = deactivate(&w, 0);
    w.exits = 0;
    g = f; g.ordered_in = 0;
    reconcile(&w, g, 0, 20);
    reconcile(&w, g, 0, 20.2);
    CHECK(w.exits == 1 && w.reason == NFS_REASON_HIDDEN, "mode given back, hidden: exit, reason hidden");
    f = deactivate(&w, 0);
    w.exits = 0;
    g = f; g.minimized = 1;
    reconcile(&w, g, 0, 20);
    reconcile(&w, g, 0, 20.2);
    CHECK(w.exits == 1 && w.reason == NFS_REASON_HIDDEN, "mode given back, minimized: exit, reason hidden");

    /* without it as before: a display change or a notch is told once, the same request again is a fight */
    memset(&w, 0, sizeof(w));
    settle_in_space(&w.s, game());
    f = in_space(game()); f.request_is_content = 0;
    displays_changed(&w, 10);
    reconcile(&w, f, 0, 10.5);
    CHECK(!w.tells, "a real display change: silent until it settles");
    reconcile(&w, f, 0, 11);
    reconcile(&w, f, 0, 12);
    CHECK(w.tells == 1 && !w.exits, "a real display change or a notch: told once");
    reconcile(&w, f, 1, 13);
    CHECK(w.exits == 1 && w.reason == NFS_REASON_FIGHT, "the same request again: exit, reason fight");
}

#ifndef STUB_IGNORE_GIVEN_BACK
/* When a display's hold ends */
static void test_holds(void)
{
    struct nfs_holds h;
    unsigned int i;

    memset(&h, 0, sizeof(h));
    nfs_hold_mode_set(&h, 1, 1, 5);
    CHECK(!h.count, "a mode set on a display that isn't held: nothing");
    nfs_hold(&h, 1);
    nfs_hold(&h, 2);
    nfs_hold(&h, 1);
    CHECK(h.count == 2 && nfs_hold_index(&h, 1) >= 0 && nfs_hold_index(&h, 3) < 0, "two displays held, a third not");
    CHECK(!nfs_holds_settle(&h, 10) && !nfs_hold_over(&h, 1, 0, 1000), "inactive: no end, however long");
    nfs_hold_mode_set(&h, 2, 0, 20);
    CHECK(h.count == 1 && nfs_hold_index(&h, 2) < 0, "the mode can't be set: over at once");
    nfs_hold_mode_set(&h, 1, 1, 20);
    CHECK(!nfs_hold_over(&h, 1, 0, 20.9), "the mode set again: not before it settles");
    CHECK(nfs_holds_settle(&h, 20.5) && !nfs_hold_over(&h, 1, 0, 21.4), "a display change on the way: waits again");
    CHECK(!nfs_hold_over(&h, 1, 1, 30), "the game's Space not the active one: held");
    CHECK(nfs_holds_settle(&h, 31) && !nfs_hold_over(&h, 1, 0, 31.9) && nfs_hold_over(&h, 1, 0, 32),
          "its Space active: over once that settles");
    CHECK(!h.count && !nfs_hold_over(&h, 1, 0, 33), "over once");
    nfs_hold(&h, 1);
    nfs_hold_mode_set(&h, 1, 1, 40);
    nfs_hold(&h, 1);
    CHECK(!nfs_hold_over(&h, 1, 0, 50), "deactivated again before it settles: held");
    for (i = 0; i < 2 * NFS_HOLDS; i++) nfs_hold(&h, 10 + i);
    CHECK(h.count == NFS_HOLDS && nfs_hold_index(&h, 1) >= 0, "a full table: the held ones stay");
}
#endif

int main(void)
{
    struct nfs_state s;
    struct nfs_facts f, g;
    struct nfs_decision d;

    test_housing();
    test_stored_mode();
    test_mode_given_back();
#ifndef STUB_IGNORE_GIVEN_BACK
    test_holds();
#endif

    /* the option off: nothing, whatever the window is */
    memset(&s, 0, sizeof(s));
    f = game(); f.option = 0;
    CHECK(act(&s, f, 0) == NFS_NOTHING && act(&s, f, 10) == NFS_NOTHING, "option off: nothing");

    /* qualifying: stable for 300 ms, then enter */
    memset(&s, 0, sizeof(s));
    f = game();
    d = step(&s, &f, 5.0);
    CHECK(d.action == NFS_WAIT && d.at > 5.29 && d.at < 5.31, "qualifying: wait 300 ms first");
    CHECK(act(&s, f, 5.2) == NFS_WAIT, "qualifying: still waiting at 200 ms");
    CHECK(act(&s, f, 5.3) == NFS_ENTER, "qualifying for 300 ms: enter");

    /* Q1-Q8, one at a time: none enters */
    {
        static const char *names[] = { "parent", "hidden", "minimized", "disabled", "no foreground",
                                       "maximized and see-through", "titled", "covers no screen", "captured",
                                       "shared Spaces, 2 screens", "maximized and titled",
                                       "maximized, covering no screen", "maximized and no-activate" };
        int i;
        for (i = 0; i < 13; i++)
        {
            memset(&s, 0, sizeof(s));
            f = game();
            switch (i)
            {
            case 0: f.top_level = 0; break;
            case 1: f.ordered_in = 0; break;
            case 2: f.minimized = 1; break;
            case 3: f.disabled = 1; break;
            case 4: f.no_foreground = 1; break;
            case 5: f.maximized = 1; f.see_through = 1; break;
            case 6: f.borderless = 0; break;
            case 7: f.screen = 0; break;
            case 8: f.displays_captured = 1; break;
            case 9: f.separate_spaces = 0; f.screens = 2; break;
            case 10: f.maximized = 1; f.borderless = 0; break;
            case 11: f.maximized = 1; f.screen = 0; break;
            case 12: f.maximized = 1; f.no_activate = 1; break;
            }
            act(&s, f, 0);
            CHECK(act(&s, f, 5) != NFS_ENTER, names[i]);
        }
    }
    /* GW2's DX11 Fullscreen as I take it, its borderless window maximized to the monitor (#435):
       enters, and stays when it is in the Space; a see-through window alone (not maximized) still
       enters, as in SWTOR's decision.  Maximized and turning see-through in the Space: leaves */
    memset(&s, 0, sizeof(s));
    f = game(); f.maximized = 1;
    act(&s, f, 0);
    CHECK(act(&s, f, 0.3) == NFS_ENTER, "maximized, borderless, covering a screen: enter");
    settle_in_space(&s, f);
    CHECK(act(&s, in_space(f), 9) == NFS_NOTHING, "maximized in the Space: stay");
    g = in_space(f); g.see_through = 1;
    act(&s, g, 10);
    d = step(&s, &g, 10.15);
    CHECK(d.action == NFS_EXIT && d.reason == NFS_REASON_OTHER, "maximized, turning see-through in the Space: exit");
    memset(&s, 0, sizeof(s));
    f = game(); f.see_through = 1;
    act(&s, f, 0);
    CHECK(act(&s, f, 0.3) == NFS_ENTER, "see-through, not maximized: enter");

    memset(&s, 0, sizeof(s));
    f = game(); f.displays_captured = 1;
    d = step(&s, &f, 0);
    CHECK(d.action == NFS_NOTHING && d.skipped && !strcmp(d.skipped, "displays captured"), "captured: skipped, named");
    memset(&s, 0, sizeof(s));
    f = game(); f.separate_spaces = 0; f.screens = 2;
    d = step(&s, &f, 0);
    CHECK(d.skipped && !strcmp(d.skipped, "displays share one Space"), "shared Spaces: skipped, named");
    memset(&s, 0, sizeof(s));
    f = game(); f.separate_spaces = 0; f.screens = 1;
    act(&s, f, 0);
    CHECK(act(&s, f, 0.3) == NFS_ENTER, "shared Spaces, one screen: enters");

    /* only the active app enters, and only with the window on the active Space */
    memset(&s, 0, sizeof(s));
    f = game(); f.app_active = 0;
    act(&s, f, 0);
    CHECK(act(&s, f, 5) == NFS_NOTHING, "inactive app: nothing");
    f.app_active = 1;
    CHECK(act(&s, f, 6) == NFS_WAIT, "activated: wait 300 ms from the activation");
    CHECK(act(&s, f, 6.3) == NFS_ENTER, "activated: then enter");
    memset(&s, 0, sizeof(s));
    f = game(); f.on_active_space = 0;
    act(&s, f, 0);
    CHECK(act(&s, f, 5) == NFS_NOTHING, "window on another Space: nothing");

    /* in a transition, or in a Space the player entered by hand: nothing */
    memset(&s, 0, sizeof(s));
    f = game(); f.in_transition = 1;
    act(&s, f, 0);
    CHECK(act(&s, f, 5) == NFS_NOTHING, "in a transition: nothing");
    memset(&s, 0, sizeof(s));
    f = game(); f.borderless = 0; f.in_other_space = 1;
    act(&s, f, 0);
    CHECK(act(&s, f, 5) == NFS_NOTHING, "the player's own Space: nothing");

    /* in the Space and still qualifying: stay */
    f = game();
    settle_in_space(&s, f);
    CHECK(act(&s, in_space(f), 9) == NFS_NOTHING, "in the Space, qualifying: stay");

    /* d9mt's leave: the style first, the frame a few ms later; exit 150 ms after the last */
    f = game();
    settle_in_space(&s, f);
    g = in_space(f); g.borderless = 0;
    CHECK(act(&s, g, 10.0) == NFS_WAIT, "style request: wait");
    g.screen = 0; g.request_is_content = 0;
    d = step(&s, &g, 10.005);
    CHECK(d.action == NFS_WAIT && d.at > 10.154 && d.at < 10.156, "frame request 5 ms later: the clock restarts");
    d = step(&s, &g, 10.16);
    CHECK(d.action == NFS_EXIT && d.reason == NFS_REASON_WINDOWED, "stable 150 ms: exit, reason windowed");

    /* hidden in the Space */
    f = game();
    settle_in_space(&s, f);
    g = in_space(f); g.ordered_in = 0;
    act(&s, g, 10);
    d = step(&s, &g, 10.15);
    CHECK(d.action == NFS_EXIT && d.reason == NFS_REASON_HIDDEN, "hidden: exit, reason hidden");

    /* the request equals the Space's content (a notch): stay */
    f = game();
    settle_in_space(&s, f);
    g = in_space(f); g.screen = 0; g.request_is_content = 1;
    act(&s, g, 10);
    CHECK(act(&s, g, 11) == NFS_NOTHING, "request = the Space's content: stay");

    /* a request on another screen: leave, then enter there */
    f = game();
    settle_in_space(&s, f);
    g = in_space(f); g.screen = 2; g.request_is_content = 0;
    act(&s, g, 10);
    d = step(&s, &g, 10.15);
    CHECK(d.action == NFS_EXIT && d.reason == NFS_REASON_OTHER_SCREEN, "other screen: exit, reason other-screen");
    g = game(); g.screen = 2;
    act(&s, g, 11);
    CHECK(act(&s, g, 11.3) == NFS_ENTER, "other screen: then enter there");

    /* the fight guard: more than 3 corrections in 2 s */
    f = game();
    settle_in_space(&s, f);
    CHECK(!nfs_correction(&s, 10.0) && !nfs_correction(&s, 10.5) && !nfs_correction(&s, 11.0), "3 corrections: no fight");
    CHECK(nfs_correction(&s, 11.5), "a 4th within 2 s: fight");
    g = in_space(f);
    d = step(&s, &g, 11.5);
    CHECK(d.action == NFS_EXIT && d.reason == NFS_REASON_FIGHT, "fight: exit at once, reason fight");
    g = game();
    act(&s, g, 12);
    CHECK(act(&s, g, 20) == NFS_NOTHING, "after a fight: stay out");
    g.borderless = 0;
    act(&s, g, 21);
    g.borderless = 1;
    act(&s, g, 22);
    CHECK(act(&s, g, 22.3) == NFS_ENTER, "after a fight and a mode switch: enter again");
    f = game();
    settle_in_space(&s, f);
    CHECK(!nfs_correction(&s, 10.0) && !nfs_correction(&s, 11.0) && !nfs_correction(&s, 12.1) &&
          !nfs_correction(&s, 13.2) && !nfs_correction(&s, 14.3), "corrections spread out: no fight");

    /* the game asks for the same rect again although it was told the Space's (#548): leaves at once
       and stays out, also through a borderless size of its own on the way to its next one */
    f = game();
    settle_in_space(&s, f);
    g = in_space(f); g.request_is_content = 0;
    CHECK(act(&s, g, 10) == NFS_NOTHING, "a request that isn't the content: stay, Wine is told");
    nfs_refuse(&s);
    d = step(&s, &g, 10.1);
    CHECK(d.action == NFS_EXIT && d.reason == NFS_REASON_FIGHT, "refused: exit at once, reason fight");
    act(&s, f, 11);
    CHECK(act(&s, f, 20) == NFS_NOTHING, "refused: stays out");
    g = f; g.screen = 0;
    act(&s, g, 21);
    act(&s, f, 22);
    CHECK(act(&s, f, 30) == NFS_NOTHING, "refused, then a 1x1 window on the way: stays out");
    g = f; g.borderless = 0;
    act(&s, g, 31);
    act(&s, f, 32);
    CHECK(act(&s, f, 32.3) == NFS_ENTER, "refused, then windowed: enter again");
    nfs_refuse(&s);
    act(&s, f, 33);
    nfs_taken_over(&s);
    CHECK(act(&s, f, 34) == NFS_ENTER, "refused, then the player enters by hand: the driver's again");

    /* failed entries: back off 2 s, 3 tries at most, until the game leaves fullscreen */
    memset(&s, 0, sizeof(s));
    f = game();
    act(&s, f, 0);
    CHECK(act(&s, f, 0.3) == NFS_ENTER, "first try");
    CHECK(nfs_enter_failed(&s, 0.9) == 1, "first failure counted");
    d = step(&s, &f, 1.0);
    CHECK(d.action == NFS_WAIT && d.at > 2.89 && d.at < 2.91, "failed: back off 2 s");
    CHECK(act(&s, f, 2.9) == NFS_ENTER, "second try after 2 s");
    nfs_enter_failed(&s, 3.5);
    CHECK(act(&s, f, 5.5) == NFS_ENTER, "third try");
    CHECK(nfs_enter_failed(&s, 6.0) == 3, "third failure counted");
    CHECK(act(&s, f, 9) == NFS_NOTHING && act(&s, f, 60) == NFS_NOTHING, "after 3 failures: no more tries");
    g = f; g.borderless = 0;
    act(&s, g, 61);
    act(&s, f, 62);
    CHECK(act(&s, f, 62.3) == NFS_ENTER, "the next mode switch: tries again");

    /* the player's exit wins: stay out until the game leaves fullscreen or the player enters */
    f = game();
    settle_in_space(&s, f);
    nfs_declined(&s);
    f.in_transition = 1;
    act(&s, f, 10);
    f.in_transition = 0;
    act(&s, f, 10.6);
    CHECK(act(&s, f, 11) == NFS_NOTHING && act(&s, f, 30) == NFS_NOTHING, "declined: stays out");
    g = f; g.borderless = 0;
    act(&s, g, 31);
    act(&s, f, 32);
    CHECK(act(&s, f, 32.3) == NFS_ENTER, "declined, then a mode switch: enter again");
    f = game();
    settle_in_space(&s, f);
    nfs_declined(&s);
    act(&s, f, 10.6);
    nfs_taken_over(&s);
    act(&s, f, 11);
    CHECK(act(&s, f, 11.3) == NFS_ENTER, "declined, then the player enters by hand: the driver's again");

    /* a display change: nothing for 1 s, then decide on what is true */
    memset(&s, 0, sizeof(s));
    f = game();
    act(&s, f, 0);
    nfs_displays_changed(&s, 0.1);
    d = step(&s, &f, 0.4);
    CHECK(d.action == NFS_WAIT && d.at > 1.09 && d.at < 1.11, "display change: wait for the settle");
    CHECK(act(&s, f, 1.1) == NFS_ENTER, "after the settle: enter");
    f = game();
    settle_in_space(&s, f);
    g = in_space(f); g.screen = 2; g.request_is_content = 0;
    nfs_displays_changed(&s, 10);
    CHECK(act(&s, g, 10.5) == NFS_WAIT, "display change in the Space: wait");
    CHECK(step(&s, &g, 11.0).reason == NFS_REASON_OTHER_SCREEN, "after the settle: leave for the other screen");

    /* the display holding the Space went away and the game didn't re-snap: leave, reason
       display-change (the window keeps the request's size on the screen AppKit moved it to) */
    f = game();
    settle_in_space(&s, f);
    g = in_space(f); g.screen = 0; g.request_is_content = 0; g.request_off_screens = 1; g.space_screen = 2;
    nfs_displays_changed(&s, 10);
    CHECK(act(&s, g, 10.5) == NFS_WAIT, "display gone: wait for the settle");
    d = step(&s, &g, 11.0);
    CHECK(d.action == NFS_EXIT && d.reason == NFS_REASON_DISPLAY_CHANGE, "display gone: exit, reason display-change");

    /* a failed exit: one retry after 1 s, then stuck */
    f = game();
    settle_in_space(&s, f);
    g = in_space(f); g.borderless = 0; g.screen = 0; g.request_is_content = 0;
    act(&s, g, 10);
    CHECK(act(&s, g, 10.15) == NFS_EXIT, "leaving");
    CHECK(nfs_exit_failed(&s, 10.8) == 1, "exit failed: retry");
    d = step(&s, &g, 11.0);
    CHECK(d.action == NFS_WAIT && d.at > 11.79 && d.at < 11.81, "exit failed: wait 1 s");
    d = step(&s, &g, 11.8);
    CHECK(d.action == NFS_EXIT && d.retry, "then retry once");
    CHECK(nfs_exit_failed(&s, 12.4) == 2, "failed again: stuck");
    CHECK(act(&s, g, 13) == NFS_NOTHING && act(&s, g, 30) == NFS_NOTHING, "stuck: nothing more");
    f = game();
    settle_in_space(&s, f);
    g = in_space(f); g.borderless = 0; g.screen = 0; g.request_is_content = 0;
    act(&s, g, 10);
    nfs_exit_failed(&s, 10.8);
    CHECK(act(&s, in_space(f), 11.0) == NFS_NOTHING, "exit failed, but the game is fullscreen again: stay");
    CHECK(s.exit_failures == 0, "... and the failure is forgotten");

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
