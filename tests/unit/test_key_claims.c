/*
 * Game-binding claim predicate (key_claims.h). keyIsClaimedByGame() decides
 * which keys a second window that also drives the game — the Map Overview
 * pop-out — must leave alone, so the player's binding always wins over the
 * window's own shortcut.
 */
#include "key_claims.h"
#include "test_harness.h"

/* One distinct scancode per keyItems field.  Every one must come back claimed:
 * that is what catches a field added to keyItems later and not added to the
 * predicate, which would be a key the game owns and the overview silently
 * steals.  The fields are listed in the order the struct declares them and a
 * new field takes the next sentinel, so the two orders drift apart as fields
 * are added — only distinctness matters. */
#define KC_FIRST_SENTINEL 101
#define KC_FIELD_COUNT    28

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

        for (i = 0; i < KC_FIELD_COUNT; i++) {
            UT_ASSERT_MSG(keyIsClaimedByGame(&k, KC_FIRST_SENTINEL + i),
                          "scancode %d is bound to an action and must be "
                          "claimed — a keyItems field is missing from the "
                          "predicate", KC_FIRST_SENTINEL + i);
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
        k.kiGunDecrease  = 40;   /* SDL_SCANCODE_RETURN  */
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

        /* The Pause key pauses a single player game, so the overview must
         * leave it alone. */
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 72),  /* SDL_SCANCODE_PAUSE */
                      "the Pause key pauses the game by default");

        /* F8 goes into the 3D view's photo mode, so the overview leaves it
         * alone too. */
        UT_ASSERT_MSG(keyIsClaimedByGame(&k, 65),  /* SDL_SCANCODE_F8 */
                      "F8 goes into photo mode by default");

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

    return 0;
}
