/*
 * The tank list and the builder list (src/bolo/screentank.c, screenlgm.c),
 * which the game and the log viewer both fill.
 *
 * The log viewer draws its tanks from a team, a 16 step facing and an
 * on-a-boat flag, and its builders' hit boxes from whose builder each is.
 * The game's add functions do not take these: the viewer sets them on the
 * entry it has just added (screenTanksSetLastLook, screenLgmSetLastSlot).
 * These cases check that the set lands on the last entry only, that an
 * entry the game adds with no set reads zero, and that a name longer than
 * an entry holds is cut to fit, as the viewer's names can be ("[AI] " and
 * a location on the end).
 */
#include <string.h>

#include "global.h"
#include "screentank.h"
#include "screenlgm.h"

#include "test_harness.h"

int run_screen_lists_tank_look(void) {
    screenTanks tks;
    char first[] = "first";
    char second[] = "second";
    char name[PLAYER_NAME_LEN];
    BYTE team = 0xAA, dir = 0xAA, playerNum = 0;
    BYTE mx = 0, my = 0, px = 0, py = 0, frame = 0;
    bool onBoat = true;

    screenTanksCreate(&tks);

    /* On an empty list the set changes nothing. */
    screenTanksSetLastLook(&tks, 3, 7, true);
    UT_ASSERT(screenTanksGetNumEntries(&tks) == 0);

    /* Added as the game adds it: the look reads zero. */
    screenTanksAddItem(&tks, 1, 2, 3, 4, 5, 6, first, 48, 64, 80);
    screenTanksGetLook(&tks, 1, &team, &dir, &onBoat);
    UT_ASSERT_MSG(team == 0 && dir == 0 && onBoat == false,
                  "a game-style add read team %u dir %u onBoat %d, "
                  "expected all zero", team, dir, (int)onBoat);

    /* The set lands on the entry added last and on no other. */
    screenTanksAddItem(&tks, 9, 10, 11, 12, 13, 14, second, 176, 192, 208);
    screenTanksSetLastLook(&tks, 3, 7, true);
    screenTanksGetLook(&tks, 2, &team, &dir, &onBoat);
    UT_ASSERT_MSG(team == 3 && dir == 7 && onBoat == true,
                  "the last entry read team %u dir %u onBoat %d, "
                  "expected 3 7 1", team, dir, (int)onBoat);
    screenTanksGetLook(&tks, 1, &team, &dir, &onBoat);
    UT_ASSERT_MSG(team == 0 && dir == 0 && onBoat == false,
                  "the first entry read team %u dir %u onBoat %d after a "
                  "set on the second, expected all zero",
                  team, dir, (int)onBoat);

    /* The rest of the entry is what the add was given. */
    screenTanksGetItem(&tks, 2, &mx, &my, &px, &py, &frame, &playerNum, name);
    UT_ASSERT(mx == 9 && my == 10 && px == 11 && py == 12);
    UT_ASSERT(frame == 13 && playerNum == 14);
    UT_ASSERT(strcmp(name, "second") == 0);

    /* An item number off the list writes nothing. */
    team = 0xAA; dir = 0xAA; onBoat = true;
    screenTanksGetLook(&tks, 3, &team, &dir, &onBoat);
    UT_ASSERT(team == 0xAA && dir == 0xAA && onBoat == true);
    screenTanksGetLook(&tks, 0, &team, &dir, &onBoat);
    UT_ASSERT(team == 0xAA && dir == 0xAA && onBoat == true);

    screenTanksDestroy(&tks);
    return 0;
}

int run_screen_lists_tank_name_cut(void) {
    screenTanks tks;
    char longName[PLAYER_NAME_LEN + 40];
    char name[PLAYER_NAME_LEN + 40];
    BYTE mx, my, px, py, frame, playerNum;
    size_t i;

    for (i = 0; i < sizeof(longName) - 1; i++) {
        longName[i] = (char)('a' + (i % 26));
    }
    longName[sizeof(longName) - 1] = '\0';

    screenTanksCreate(&tks);
    screenTanksAddItem(&tks, 1, 1, 0, 0, 0, 0, longName, 0, 0, 0);
    memset(name, 'z', sizeof(name));
    screenTanksGetItem(&tks, 1, &mx, &my, &px, &py, &frame, &playerNum, name);

    UT_ASSERT_MSG(strlen(name) == PLAYER_NAME_LEN - 1,
                  "a %u character name came back %u long, expected %u",
                  (unsigned)strlen(longName), (unsigned)strlen(name),
                  (unsigned)(PLAYER_NAME_LEN - 1));
    UT_ASSERT(strncmp(name, longName, PLAYER_NAME_LEN - 1) == 0);
    UT_ASSERT(tks.pos[0].playerName[PLAYER_NAME_LEN - 1] == '\0');

    screenTanksDestroy(&tks);
    return 0;
}

int run_screen_lists_lgm_slot(void) {
    screenLgm lgms;

    screenLgmCreate(&lgms);

    /* On an empty list the set changes nothing, and there is no item 1. */
    screenLgmSetLastSlot(&lgms, 5);
    UT_ASSERT(screenLgmGetNumEntries(&lgms) == 0);
    UT_ASSERT(screenLgmGetSlot(&lgms, 1) == NEUTRAL);

    /* Added as the game adds it: the slot reads zero. */
    screenLgmAddItem(&lgms, 1, 2, 3, 4, 0, 48, 64);
    UT_ASSERT_MSG(screenLgmGetSlot(&lgms, 1) == 0,
                  "a game-style add read slot %u, expected 0",
                  screenLgmGetSlot(&lgms, 1));

    /* The set lands on the entry added last, which is item 1: the list
       puts each new entry at its head. */
    screenLgmAddItem(&lgms, 5, 6, 7, 8, 1, 112, 128);
    screenLgmSetLastSlot(&lgms, 5);
    UT_ASSERT_MSG(screenLgmGetSlot(&lgms, 1) == 5,
                  "the last entry read slot %u, expected 5",
                  screenLgmGetSlot(&lgms, 1));
    UT_ASSERT_MSG(screenLgmGetSlot(&lgms, 2) == 0,
                  "the first entry read slot %u after a set on the second, "
                  "expected 0", screenLgmGetSlot(&lgms, 2));

    /* An item number off the list is NEUTRAL. */
    UT_ASSERT(screenLgmGetSlot(&lgms, 3) == NEUTRAL);
    UT_ASSERT(screenLgmGetSlot(&lgms, 0) == NEUTRAL);

    /* Neither is the player's own until marked, and the mark lands on the
       entry added last alone. Off the list reads FALSE. */
    UT_ASSERT(screenLgmIsOwn(&lgms, 1) == FALSE);
    UT_ASSERT(screenLgmIsOwn(&lgms, 2) == FALSE);
    screenLgmSetLastOwn(&lgms);
    UT_ASSERT(screenLgmIsOwn(&lgms, 1) == TRUE);
    UT_ASSERT(screenLgmIsOwn(&lgms, 2) == FALSE);
    UT_ASSERT(screenLgmIsOwn(&lgms, 3) == FALSE);

    screenLgmDestroy(&lgms);
    UT_ASSERT(screenLgmGetNumEntries(&lgms) == 0);
    return 0;
}
