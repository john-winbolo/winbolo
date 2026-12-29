/*
 * Game-binding claim predicate (key_claims.h). keyIsClaimedByGame() decides
 * which keys a second window that also drives the game — the Map Overview
 * pop-out — must leave alone, so the player's binding always wins over the
 * window's own shortcut.
 */
#include <string.h>

#include "key_claims.h"
#include "test_harness.h"

/* One distinct scancode per keyItems field.  Every one must come back claimed:
 * that is what catches a field added to keyItems later and not added to the
 * predicate, which would be a key the game owns and the overview silently
 * steals.  The fields are listed in the order the struct declares them and a
 * new field takes the next sentinel, so the two orders drift apart as fields
 * are added — only distinctness matters. */
#define KC_FIRST_SENTINEL 101
#define KC_FIELD_COUNT    26   /* claimed in every build */

/* An unbound scancode — outside the sentinel block above. */
#define KC_UNBOUND_SCANCODE 200

int run_key_claims(void) {
    int i;

    /* Every field is checked. */
    {
        keyItems k;
        k.kiForward      = KC_FIRST_SENTINEL + 0;
        k.kiBackward     = KC_FIRST_SENTINEL + 1;
        k.kiLeft         = KC_FIRST_SENTINEL + 2;
        k.kiRight        = KC_FIRST_SENTINEL + 3;
        k.kiShoot        = KC_FIRST_SENTINEL + 4;
        k.kiLayMine      = KC_FIRST_SENTINEL + 5;
        k.kiGunIncrease  = KC_FIRST_SENTINEL + 6;
        k.kiGunDecrease  = KC_FIRST_SENTINEL + 7;
        k.kiTankView     = KC_FIRST_SENTINEL + 8;
        k.kiPillView     = KC_FIRST_SENTINEL + 9;
        k.kiOverviewZoom = KC_FIRST_SENTINEL + 10;
        k.kiOverviewFollow  = KC_FIRST_SENTINEL + 22;
        k.kiOverviewZoomIn  = KC_FIRST_SENTINEL + 23;
        k.kiOverviewZoomOut = KC_FIRST_SENTINEL + 24;
        k.kiScrollUp     = KC_FIRST_SENTINEL + 11;
        k.kiScrollDown   = KC_FIRST_SENTINEL + 12;
        k.kiScrollLeft   = KC_FIRST_SENTINEL + 13;
        k.kiScrollRight  = KC_FIRST_SENTINEL + 14;
        k.kiAllyView     = KC_FIRST_SENTINEL + 15;
        k.kiBaseView     = KC_FIRST_SENTINEL + 16;
        k.kiQuickTree    = KC_FIRST_SENTINEL + 17;
        k.kiQuickRoad    = KC_FIRST_SENTINEL + 18;
        k.kiQuickWall    = KC_FIRST_SENTINEL + 19;
        k.kiQuickPillbox = KC_FIRST_SENTINEL + 20;
        k.kiQuickMine    = KC_FIRST_SENTINEL + 21;
        k.kiPause        = KC_FIRST_SENTINEL + 25;
        k.kiFrameGraph   = KC_FIRST_SENTINEL + 26;
        k.kiPhotoMode    = KC_FIRST_SENTINEL + 27;
        k.kiView3d          = KC_FIRST_SENTINEL + 28;
        k.kiView3dSlideUp   = KC_FIRST_SENTINEL + 29;
        k.kiView3dSlideDown = KC_FIRST_SENTINEL + 30;
        k.kiView3dStraightDown = KC_FIRST_SENTINEL + 31;
        for (i = 0; i < PING_BIND_SLOTS; i++) k.kiPing[i] = 0;
        for (i = 0; i < PING_BIND_DIRECT_SLOTS; i++) k.kiPingDirect[i] = 0;
        for (i = 0; i < MESSAGE_BIND_SLOTS; i++) k.kiMessage[i] = 0;

        for (i = 0; i < KC_FIELD_COUNT; i++) {
            UT_ASSERT_MSG(keyIsClaimedByGame(&k, KC_FIRST_SENTINEL + i),
                          "scancode %d is bound to an action and must be "
                          "claimed — a keyItems field is missing from the "
                          "predicate", KC_FIRST_SENTINEL + i);
        }

        /* The frame graph's key and the 3D view's are claimed only in the
         * builds that have them: elsewhere nothing acts on those keys. */
#if defined(WINBOLO_FRAME_GRAPH)
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, KC_FIRST_SENTINEL + 26),
                      "the frame graph's key must be claimed");
#else
        UT_ASSERT_MSG(!keyIsClaimedByGame(&k, KC_FIRST_SENTINEL + 26),
                      "no frame graph in this build, so its key is free");
#endif
        for (i = 27; i <= 31; i++) {
#if defined(WINBOLO_SCENE3D)
            UT_ASSERT_MSG(keyIsClaimedByGame(&k, KC_FIRST_SENTINEL + i),
                          "the 3D view's key %d must be claimed",
                          KC_FIRST_SENTINEL + i);
#else
            UT_ASSERT_MSG(!keyIsClaimedByGame(&k, KC_FIRST_SENTINEL + i),
                          "no 3D view in this build, so its key %d is free",
                          KC_FIRST_SENTINEL + i);
#endif
        }

        /* A scancode bound to nothing is free. */
        UT_ASSERT_MSG(!keyIsClaimedByGame(&k, KC_UNBOUND_SCANCODE),
                      "an unbound scancode must stay free");

        /* Scancode 0 is never claimed, even against a binding that is 0. */
        k.kiQuickMine = 0;
        UT_ASSERT_MSG(!keyIsClaimedByGame(&k, 0),
                      "scancode 0 means unbound and must never be claimed");
    }

    /* NULL bindings claim nothing. */
    UT_ASSERT_MSG(!keyIsClaimedByGame(NULL, KC_FIRST_SENTINEL),
                  "no bindings means no claim");

    /* The collision table under the shipped defaults: which of the overview's
     * own keys the game already owns.  The scancodes are copied from the
     * DEFAULT_* block in gamefront.h rather than included from it, so this
     * case documents today's collisions and does not track a later change to
     * the defaults. */
    {
        keyItems k;
        k.kiForward      = 26;   /* SDL_SCANCODE_W      */
        k.kiBackward     = 22;   /* SDL_SCANCODE_S      */
        k.kiLeft         = 4;    /* SDL_SCANCODE_A      */
        k.kiRight        = 7;    /* SDL_SCANCODE_D      */
        k.kiShoot        = 44;   /* SDL_SCANCODE_SPACE  */
        k.kiLayMine      = 225;  /* SDL_SCANCODE_LSHIFT */
        k.kiGunIncrease  = 87;   /* SDL_SCANCODE_KP_PLUS */
        k.kiGunDecrease  = 88;   /* SDL_SCANCODE_KP_ENTER */
        k.kiTankView     = 23;   /* SDL_SCANCODE_T      */
        k.kiPillView     = 10;   /* SDL_SCANCODE_G      */
        k.kiOverviewZoom = 224;  /* SDL_SCANCODE_LCTRL  */
        k.kiOverviewFollow  = 6;   /* SDL_SCANCODE_C      */
        k.kiOverviewZoomIn  = 46;  /* SDL_SCANCODE_EQUALS */
        k.kiOverviewZoomOut = 45;  /* SDL_SCANCODE_MINUS  */
        k.kiScrollUp     = 82;   /* SDL_SCANCODE_UP     */
        k.kiScrollDown   = 81;   /* SDL_SCANCODE_DOWN   */
        k.kiScrollLeft   = 80;   /* SDL_SCANCODE_LEFT   */
        k.kiScrollRight  = 79;   /* SDL_SCANCODE_RIGHT  */
        k.kiAllyView     = 28;   /* SDL_SCANCODE_Y      */
        k.kiBaseView     = 16;   /* SDL_SCANCODE_M      */
        k.kiQuickTree    = 30;   /* SDL_SCANCODE_1      */
        k.kiQuickRoad    = 31;   /* SDL_SCANCODE_2      */
        k.kiQuickWall    = 32;   /* SDL_SCANCODE_3      */
        k.kiQuickPillbox = 33;   /* SDL_SCANCODE_4      */
        k.kiQuickMine    = 34;   /* SDL_SCANCODE_5      */
        k.kiPause        = 72;   /* SDL_SCANCODE_PAUSE  */
        k.kiFrameGraph   = 59;   /* SDL_SCANCODE_F2     */
        k.kiPhotoMode    = 65;   /* SDL_SCANCODE_F8     */
        k.kiView3d          = 60;  /* SDL_SCANCODE_F3       */
        k.kiView3dSlideUp   = 75;  /* SDL_SCANCODE_PAGEUP   */
        k.kiView3dSlideDown = 78;  /* SDL_SCANCODE_PAGEDOWN */
        k.kiView3dStraightDown = 61;  /* SDL_SCANCODE_F4 */
        for (i = 0; i < PING_BIND_SLOTS; i++) k.kiPing[i] = 0;
        for (i = 0; i < PING_BIND_DIRECT_SLOTS; i++) k.kiPingDirect[i] = 0;
        for (i = 0; i < MESSAGE_BIND_SLOTS; i++) k.kiMessage[i] = 0;

        /* The Pause key pauses a single player game, so the overview must
         * leave it alone. */
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 72),  /* SDL_SCANCODE_PAUSE */
                      "the Pause key pauses the game by default");

        /* F8 goes into the 3D view's photo mode and F4 takes its camera
         * straight down and back, so the overview leaves them alone too — in
         * a build with the 3D view. Without one, F3, F4, F8 and Page Up and
         * Down do nothing in the game and stay free. */
#if defined(WINBOLO_SCENE3D)
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 65),  /* SDL_SCANCODE_F8 */
                      "F8 goes into photo mode by default");
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 61),  /* SDL_SCANCODE_F4 */
                      "F4 takes the 3D camera straight down by default");
#else
        UT_ASSERT_MSG(!keyIsClaimedByGame(&k, 61), /* SDL_SCANCODE_F4 */
                      "F4 is free without the 3D view");
        UT_ASSERT_MSG(!keyIsClaimedByGame(&k, 65), /* SDL_SCANCODE_F8 */
                      "F8 is free without the 3D view");
        UT_ASSERT_MSG(!keyIsClaimedByGame(&k, 60), /* SDL_SCANCODE_F3 */
                      "F3 is free without the 3D view");
        UT_ASSERT_MSG(!keyIsClaimedByGame(&k, 75), /* SDL_SCANCODE_PAGEUP */
                      "Page Up is free without the 3D view");
        UT_ASSERT_MSG(!keyIsClaimedByGame(&k, 78), /* SDL_SCANCODE_PAGEDOWN */
                      "Page Down is free without the 3D view");
#endif

        /* The arrows the overview pans with are the game's scroll bindings, so
         * the overview does without them; keypad plus is the game's, and no
         * longer anything of the overview's. */
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 80),  /* SDL_SCANCODE_LEFT  */
                      "left arrow scrolls the main view by default");
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 79),  /* SDL_SCANCODE_RIGHT */
                      "right arrow scrolls the main view by default");
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 82),  /* SDL_SCANCODE_UP    */
                      "up arrow scrolls the main view by default");
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 81),  /* SDL_SCANCODE_DOWN  */
                      "down arrow scrolls the main view by default");
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 87),  /* SDL_SCANCODE_KP_PLUS */
                      "keypad plus increases gun range by default");

        /* The wheel's zoom key is a binding of its own, so the overview must
         * not reach for it as a shortcut as well. */
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 224), /* SDL_SCANCODE_LCTRL */
                      "left control holds the overview's wheel on zoom");

        /* The overview's camera keys are bindings of their own, so they are
         * claimed like any other — which is what stops the keys the view
         * borrows shadowing them. The view reads these three off the keyboard
         * rather than through the borrowed-key path. */
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 46),  /* SDL_SCANCODE_EQUALS */
                      "equals zooms the overview in by default");
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 45),  /* SDL_SCANCODE_MINUS  */
                      "minus zooms the overview out by default");
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 6),   /* SDL_SCANCODE_C      */
                      "c toggles the overview's follow by default");

        /* Home is unbound in the stock set, so the overview keeps it; keypad
         * minus is unbound and belongs to nothing. */
        UT_ASSERT_MSG(!keyIsClaimedByGame(&k, 74),  /* SDL_SCANCODE_HOME     */
                      "home is unbound and still centres the overview");
        UT_ASSERT_MSG(!keyIsClaimedByGame(&k, 86),  /* SDL_SCANCODE_KP_MINUS */
                      "keypad minus is unbound by default");
    }

    /* A default key a newer build brought in gives way to a key the player
     * had already bound to something else, and only then: the player's own
     * binding is never changed, and a key the player set is kept. */
    {
        keyItems k;
        memset(&k, 0, sizeof(k));
        k.kiTankView   = 60;   /* SDL_SCANCODE_F3: the player's tank view */
        k.kiPushToTalk = 75;   /* SDL_SCANCODE_PAGEUP: the player's talk key */

        /* Not named in the player's file and already taken: unbound. */
        k.kiView3d = 60;
        UT_ASSERT_MSG(keyDefaultGiveWay(&k, &k.kiView3d, false),
                      "a default on the player's tank view key gives way");
        UT_ASSERT_MSG(k.kiView3d == 0, "kiView3d is %d, not 0", k.kiView3d);
        UT_ASSERT_MSG(k.kiTankView == 60, "kiTankView is %d, not 60", k.kiTankView);

        /* A voice key counts as a binding too. */
        k.kiView3dSlideUp = 75;
        UT_ASSERT_MSG(keyDefaultGiveWay(&k, &k.kiView3dSlideUp, false),
                      "a default on the player's talk key gives way");
        UT_ASSERT_MSG(k.kiView3dSlideUp == 0, "kiView3dSlideUp is %d, not 0", k.kiView3dSlideUp);
        UT_ASSERT_MSG(k.kiPushToTalk == 75, "kiPushToTalk is %d, not 75", k.kiPushToTalk);

        /* Named in the player's file: kept, clash and all. */
        k.kiView3d = 60;
        UT_ASSERT_MSG(!keyDefaultGiveWay(&k, &k.kiView3d, true),
                      "a key the player set is kept");
        UT_ASSERT_MSG(k.kiView3d == 60, "kiView3d is %d, not 60", k.kiView3d);

        /* A free default is kept, and does not find itself. */
        k.kiPhotoMode = 65;    /* SDL_SCANCODE_F8 */
        UT_ASSERT_MSG(!keyDefaultGiveWay(&k, &k.kiPhotoMode, false),
                      "a default on a free key is kept");
        UT_ASSERT_MSG(k.kiPhotoMode == 65, "kiPhotoMode is %d, not 65", k.kiPhotoMode);

        /* The straight down key's F4 on a key the player gave to another
         * action gives way the same way; F4 free, it is kept. */
        k.kiQuickMine = 61;    /* SDL_SCANCODE_F4: the player's quick mine */
        k.kiView3dStraightDown = 61;
        UT_ASSERT_MSG(keyDefaultGiveWay(&k, &k.kiView3dStraightDown, false),
                      "a default on the player's quick mine key gives way");
        UT_ASSERT_MSG(k.kiView3dStraightDown == 0, "kiView3dStraightDown is %d, not 0",
                      k.kiView3dStraightDown);
        UT_ASSERT_MSG(k.kiQuickMine == 61, "kiQuickMine is %d, not 61", k.kiQuickMine);
        k.kiQuickMine = 0;
        k.kiView3dStraightDown = 61;
        UT_ASSERT_MSG(!keyDefaultGiveWay(&k, &k.kiView3dStraightDown, false),
                      "a free F4 is kept");
        UT_ASSERT_MSG(k.kiView3dStraightDown == 61, "kiView3dStraightDown is %d, not 61",
                      k.kiView3dStraightDown);

        /* An unbound field stays unbound. */
        k.kiView3dSlideDown = 0;
        UT_ASSERT_MSG(!keyDefaultGiveWay(&k, &k.kiView3dSlideDown, false),
                      "an unbound key has nothing to give way");
        UT_ASSERT_MSG(k.kiView3dSlideDown == 0, "kiView3dSlideDown is %d, not 0", k.kiView3dSlideDown);
    }

    return 0;
}

/* The chat line's keys default to Enter for the allies and Ctrl+Enter for
 * everybody. A player may already use the main Enter: it was Decrease Range's
 * default. */
int run_key_message_default(void) {
    const int enter = 40, keypadEnter = 88;
    const int ctrlEnter = pingBindingEncode(PING_BIND_MOD_CTRL, enter);
    keyItems k;
    int *allies = &k.kiMessage[MESSAGE_BIND_ALLIES];
    int *all    = &k.kiMessage[MESSAGE_BIND_ALL];

    /* Enter is free: both chords stay, and neither takes the other's. The
     * keypad's Enter is another key, so Decrease Range on it is no conflict. */
    memset(&k, 0, sizeof(k));
    k.kiGunDecrease = keypadEnter;
    k.kiOverviewZoom = 224;  /* SDL_SCANCODE_LCTRL */
    *allies = enter;
    *all    = ctrlEnter;
    UT_ASSERT(!keyChordDefaultGiveWay(&k, allies, false, true));
    UT_ASSERT(!keyChordDefaultGiveWay(&k, all, false, true));
    UT_ASSERT(*allies == enter && *all == ctrlEnter);

    /* One press fires the one it is, and only that. */
    UT_ASSERT(pingBindingMatchAny(k.kiMessage, MESSAGE_BIND_SLOTS, enter, 0)
              == MESSAGE_BIND_ALLIES);
    UT_ASSERT(pingBindingMatchAny(k.kiMessage, MESSAGE_BIND_SLOTS, enter,
                                  PING_BIND_MOD_CTRL) == MESSAGE_BIND_ALL);
    UT_ASSERT(pingBindingMatchAny(k.kiMessage, MESSAGE_BIND_SLOTS, enter,
                                  PING_BIND_MOD_ALT) == -1);

    /* Enter is Decrease Range: that binding stays, and as the game reads it
     * with Ctrl held too, both chords are unbound. */
    k.kiGunDecrease = enter;
    UT_ASSERT(keyChordDefaultGiveWay(&k, allies, false, true));
    UT_ASSERT(keyChordDefaultGiveWay(&k, all, false, true));
    UT_ASSERT(*allies == 0 && *all == 0);
    UT_ASSERT(k.kiGunDecrease == enter);

    /* A chord the player set is kept, whatever else is on it. */
    *all = ctrlEnter;
    UT_ASSERT(!keyChordDefaultGiveWay(&k, all, true, true));
    UT_ASSERT(*all == ctrlEnter);

    /* The same chord on a ping takes it; Enter alone then stays. */
    memset(&k, 0, sizeof(k));
    k.kiPing[2] = ctrlEnter;
    *allies = enter;
    *all    = ctrlEnter;
    UT_ASSERT(!keyChordDefaultGiveWay(&k, allies, false, true));
    UT_ASSERT(keyChordDefaultGiveWay(&k, all, false, true));
    UT_ASSERT(*allies == enter && *all == 0 && k.kiPing[2] == ctrlEnter);

    /* Ctrl+M stays with M alone on Base View, as both are defaults. The same
     * chord on a ping still takes it. */
    {
        const int ctrlM = pingBindingEncode(PING_BIND_MOD_CTRL, 16);
        int *last = &k.kiMessage[MESSAGE_BIND_LAST];
        memset(&k, 0, sizeof(k));
        k.kiBaseView = 16;
        *last = ctrlM;
        UT_ASSERT(!keyChordDefaultGiveWay(&k, last, false, false));
        UT_ASSERT(*last == ctrlM && k.kiBaseView == 16);
        k.kiPing[2] = ctrlM;
        UT_ASSERT(keyChordDefaultGiveWay(&k, last, false, false));
        UT_ASSERT(*last == 0);
    }

    /* The second window leaves the chat line's keys to the game. */
    memset(&k, 0, sizeof(k));
    k.kiMessage[MESSAGE_BIND_LAST] = pingBindingEncode(PING_BIND_MOD_CTRL, 16);
    *all = ctrlEnter;
    UT_ASSERT(keyIsClaimedByGame(&k, 16) && keyIsClaimedByGame(&k, enter));
    UT_ASSERT(!keyIsClaimedByGame(&k, keypadEnter));
    return 0;
}
