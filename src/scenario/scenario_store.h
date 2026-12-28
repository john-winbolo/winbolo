/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Scenario Store
 *Filename:      scenario_store.h
 *Purpose:
 *  What a script remembers between games: who was beaten,
 *  the best time, what is unlocked. A script reads and
 *  writes it with game.save_get and game.save_set, and a
 *  page reads it as save.<key> (scenario_page_eval.h).
 *
 *  Each script has a save of its own, named after its file.
 *  A save belongs to the machine that runs the script, so in
 *  a hosted game it is the host's and nobody else's.
 *
 *  Where a save is kept is a backend. With none set it lasts
 *  as long as the program does, which is what a dedicated
 *  server has: it runs scripts other people send it, and
 *  those get no files of their own. scenarioStoreUseFiles is
 *  the one a player's own copy of the game sets. A backend
 *  that keeps saves with an account goes in the same place.
 *
 *  Every call may be made from any thread.
 *********************************************************/

#ifndef SCENARIO_STORE_H
#define SCENARIO_STORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCN_SAVE_KEY_LEN   48   /* with the terminator */
#define SCN_SAVE_VALUE_LEN 128
#define SCN_SAVE_KEYS_MAX  64
#define SCN_SAVE_NAME_LEN  64

/* The most bytes one save's text takes: every key and value at its longest,
 * with every character of the value escaped. */
#define SCN_SAVE_TEXT_MAX \
    (SCN_SAVE_KEYS_MAX * (SCN_SAVE_KEY_LEN + 2 * SCN_SAVE_VALUE_LEN + 8) + 64)

typedef enum {
    SCN_SAVE_NONE = 0,
    SCN_SAVE_BOOL,
    SCN_SAVE_NUMBER,
    SCN_SAVE_TEXT
} ScnSaveKind;

typedef struct {
    ScnSaveKind kind;
    double      number;                   /* and 0 or 1 for a bool */
    char        text[SCN_SAVE_VALUE_LEN];
} ScnSaveValue;

/* Where saves are kept. name is a save's own name, already safe to use as a
 * file name, and text is the whole save. load answers the length it read
 * into out, 0 for a save there is none of, or -1 for one it could not read,
 * in which case the save is not written over. store answers whether it was
 * kept; one that was not is offered again later. Both are called with the
 * store's lock held, so neither may call back into it. */
typedef struct {
    int  (*load)(void *ud, const char *name, char *out, size_t cap);
    bool (*store)(void *ud, const char *name, const char *text, size_t len);
    void  *ud;
} ScnStoreBackend;

/*********************************************************
 *NAME:          scenarioStoreSetBackend
 *PURPOSE:
 *  Writes out what is waiting, forgets every save held and
 *  reads from b from now on. NULL keeps saves in memory.
 *********************************************************/
void scenarioStoreSetBackend(const ScnStoreBackend *b);

/*********************************************************
 *NAME:          scenarioStoreUseFiles
 *PURPOSE:
 *  Keeps saves as one text file each in dir, which is made
 *  when the first is written. NULL uses ScenarioSaves in
 *  the player's own preferences directory.
 *********************************************************/
void scenarioStoreUseFiles(const char *dir);

/*********************************************************
 *NAME:          scenarioStoreName
 *PURPOSE:
 *  The name of a script file's save: the file without its
 *  directory and extension, in lower case, with anything
 *  that is not a letter, a digit, '-' or '_' made '_'.
 *  Survival.scenario.lua, Survival.lua and Survival.map
 *  share one. False, and "", for a file with no name.
 *********************************************************/
bool scenarioStoreName(const char *file, char *out, size_t outLen);

/* Is this a key: 1 to 47 letters, digits, '_' and '.'? */
bool scenarioStoreKeyOk(const char *key);

/*********************************************************
 *NAME:          scenarioStoreGet / scenarioStoreSet
 *PURPOSE:
 *  One value of the save of the script file. Get answers
 *  false for one that was never set. Set with a kind of
 *  SCN_SAVE_NONE removes it, and answers NULL when it was
 *  kept, else the reason in a few words.
 *********************************************************/
bool scenarioStoreGet(const char *file, const char *key, ScnSaveValue *out);
const char *scenarioStoreSet(const char *file, const char *key,
                             const ScnSaveValue *v);

/*********************************************************
 *NAME:          scenarioStoreText
 *PURPOSE:
 *  One value as a page reads it: true or false, a number in
 *  digits, or the text. False for one never set.
 *********************************************************/
bool scenarioStoreText(const char *file, const char *key, char *out,
                       size_t outLen);

/* A number that moves whenever any save changes or is forgotten, so what was
 * made from one is known to be out of date. */
uint32_t scenarioStoreRev(void);

/*********************************************************
 *NAME:          scenarioStoreFlush
 *PURPOSE:
 *  Hands every changed save to the backend. With now false
 *  only when the last time was over a second ago, which is
 *  what the scenario tick calls.
 *********************************************************/
void scenarioStoreFlush(bool now);

#ifdef __cplusplus
}
#endif

#endif /* SCENARIO_STORE_H */
