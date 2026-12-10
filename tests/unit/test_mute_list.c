/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Tests for the saved mute list in src/client_frontend/mute_list.c: the file
 * round trip, what an unreadable file loads as, the entry cap, which kind of
 * entry matches a verified slot and which an unverified one, and the name
 * comparison rules (playerNameCompare: NFC, ASCII letters case-blind).
 */

#include "test_harness.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "client_frontend/mute_list.h"

static bool writeText(const char *path, const char *text) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    size_t len = strlen(text);
    bool ok = fwrite(text, 1, len, fp) == len;
    return fclose(fp) == 0 && ok;
}

int run_mute_list_roundtrip(void) {
    char path[1024];
    UT_ASSERT(utScratchPath(path, sizeof(path), "MuteList.json"));

    MuteList list;
    muteListInit(&list);
    UT_ASSERT(muteListSet(&list, MUTE_KIND_WBN, "Marlowe_7",
                          true, true, false, 1765400000, true));
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "xX_Sn1per_Xx",
                          true, false, true, 1765400100, true));
    /* Quotes, a backslash and non-ASCII survive the JSON. */
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "Q\"uo\\te \xc3\xa9",
                          false, true, false, 42, true));
    UT_ASSERT_MSG(list.count == 3, "count %d", list.count);
    UT_ASSERT(muteListSaveFile(&list, path));

    MuteList back;
    muteListInit(&back);
    MuteLoadResult r = muteListLoadFile(&back, path);
    UT_ASSERT_MSG(r == MUTE_LOAD_OK, "load result %d", (int)r);
    UT_ASSERT_MSG(back.count == 3, "loaded %d entries", back.count);
    for (int i = 0; i < 3; i++) {
        const MuteEntry *a = &list.entries[i];
        const MuteEntry *b = &back.entries[i];
        UT_ASSERT_MSG(a->kind == b->kind, "entry %d kind", i);
        UT_ASSERT_MSG(strcmp(a->name, b->name) == 0,
                      "entry %d name '%s' vs '%s'", i, a->name, b->name);
        UT_ASSERT_MSG(a->chat == b->chat && a->voice == b->voice &&
                      a->pings == b->pings, "entry %d switches", i);
        UT_ASSERT_MSG(a->addedAt == b->addedAt, "entry %d addedAt %lld",
                      i, (long long)b->addedAt);
    }

    /* A file written by a later version, with fields this one does not
     * know, still reads. */
    UT_ASSERT(writeText(path,
        "{\"version\":2,\"syncedAt\":5,\"entries\":["
        "{\"kind\":\"wbn\",\"name\":\"Pellucid\",\"chat\":false,"
        "\"voice\":true,\"pings\":false,\"addedAt\":7,\"serverId\":99}]}"));
    r = muteListLoadFile(&back, path);
    UT_ASSERT_MSG(r == MUTE_LOAD_OK, "later version result %d", (int)r);
    UT_ASSERT(back.count == 1 && back.entries[0].voice &&
              !back.entries[0].chat);

    /* An addedAt no time can be reads as 0 and the entry is kept. */
    UT_ASSERT(writeText(path,
        "{\"version\":1,\"entries\":["
        "{\"kind\":\"wbn\",\"name\":\"Huge\",\"chat\":true,\"addedAt\":1e300},"
        "{\"kind\":\"wbn\",\"name\":\"Neg\",\"chat\":true,\"addedAt\":-5},"
        "{\"kind\":\"wbn\",\"name\":\"Text\",\"chat\":true,\"addedAt\":\"x\"}]}"));
    r = muteListLoadFile(&back, path);
    UT_ASSERT_MSG(r == MUTE_LOAD_OK, "odd addedAt result %d", (int)r);
    UT_ASSERT_MSG(back.count == 3, "odd addedAt kept %d", back.count);
    for (int i = 0; i < 3; i++) {
        UT_ASSERT_MSG(back.entries[i].addedAt == 0, "entry %d addedAt %lld",
                      i, (long long)back.entries[i].addedAt);
    }

    muteListFree(&list);
    muteListFree(&back);
    return 0;
}

int run_mute_list_corrupt_file(void) {
    char path[1024];
    UT_ASSERT(utScratchPath(path, sizeof(path), "MuteList.json"));
    MuteList list;
    muteListInit(&list);
    UT_ASSERT(muteListSet(&list, MUTE_KIND_WBN, "Left", true, true, true,
                          1, true));

    /* No file at all: an empty list, and not a fault. */
    remove(path);
    UT_ASSERT(muteListLoadFile(&list, path) == MUTE_LOAD_MISSING);
    UT_ASSERT(list.count == 0);

    /* Not JSON. */
    UT_ASSERT(writeText(path, "{ this is not json"));
    UT_ASSERT(muteListLoadFile(&list, path) == MUTE_LOAD_CORRUPT);
    UT_ASSERT(list.count == 0);

    /* Empty file. */
    UT_ASSERT(writeText(path, ""));
    UT_ASSERT(muteListLoadFile(&list, path) == MUTE_LOAD_CORRUPT);

    /* JSON, wrong shape. */
    UT_ASSERT(writeText(path, "[1,2,3]"));
    UT_ASSERT(muteListLoadFile(&list, path) == MUTE_LOAD_CORRUPT);
    UT_ASSERT(writeText(path, "{\"entries\":\"nope\"}"));
    UT_ASSERT(muteListLoadFile(&list, path) == MUTE_LOAD_CORRUPT);
    UT_ASSERT(list.count == 0);

    /* Good entries kept, bad ones dropped and reported. */
    UT_ASSERT(writeText(path,
        "{\"version\":1,\"entries\":["
        "{\"kind\":\"wbn\",\"name\":\"Good\",\"chat\":true},"
        "{\"kind\":\"wbn\"},"
        "{\"kind\":\"alien\",\"name\":\"X\"},"
        "{\"kind\":\"name\",\"name\":\"\"},"
        "7,"
        "{\"kind\":\"wbn\",\"name\":\"GOOD\",\"voice\":true},"
        "{\"kind\":\"name\",\"name\":\"Good\",\"pings\":\"yes\"}]}"));
    MuteLoadResult r = muteListLoadFile(&list, path);
    UT_ASSERT_MSG(r == MUTE_LOAD_PARTIAL, "partial result %d", (int)r);
    /* "GOOD" is the same account as "Good", so the first one stands; the
     * name entry is a different kind and stays. */
    UT_ASSERT_MSG(list.count == 2, "kept %d", list.count);
    UT_ASSERT(list.entries[0].kind == MUTE_KIND_WBN && list.entries[0].chat &&
              !list.entries[0].voice);
    UT_ASSERT(list.entries[1].kind == MUTE_KIND_NAME &&
              !list.entries[1].pings);

    /* Text straight in, NULL included. */
    UT_ASSERT(muteListFromJson(&list, NULL) == MUTE_LOAD_CORRUPT);
    UT_ASSERT(list.count == 0);

    muteListFree(&list);
    return 0;
}

int run_mute_list_cap(void) {
    MuteList list;
    muteListInit(&list);
    char name[32];
    for (int i = 0; i < MUTE_LIST_MAX; i++) {
        snprintf(name, sizeof(name), "Player%d", i);
        UT_ASSERT_MSG(muteListSet(&list, MUTE_KIND_NAME, name, true, false,
                                  false, i, true), "add %d", i);
    }
    UT_ASSERT(list.count == MUTE_LIST_MAX);
    /* One past the cap is refused and changes nothing. */
    unsigned v = list.version;
    UT_ASSERT(!muteListSet(&list, MUTE_KIND_NAME, "OneTooMany", true, false,
                           false, 0, true));
    UT_ASSERT(list.count == MUTE_LIST_MAX && list.version == v);
    /* An entry already there can still be changed at the cap. */
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "Player5", true, true,
                          false, 0, true));
    UT_ASSERT(list.entries[5].voice);
    /* And once one is removed there is room again. */
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "Player6", false, false,
                          false, 0, true));
    UT_ASSERT(list.count == MUTE_LIST_MAX - 1);
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "OneTooMany", true, false,
                          false, 0, true));

    /* A file holding more than the cap reads up to it. */
    char path[1024];
    UT_ASSERT(utScratchPath(path, sizeof(path), "MuteList.json"));
    FILE *fp = fopen(path, "wb");
    UT_ASSERT(fp != NULL);
    fputs("{\"version\":1,\"entries\":[", fp);
    for (int i = 0; i < MUTE_LIST_MAX + 5; i++) {
        fprintf(fp, "%s{\"kind\":\"wbn\",\"name\":\"Acct%d\",\"chat\":true}",
                i ? "," : "", i);
    }
    fputs("]}", fp);
    UT_ASSERT(fclose(fp) == 0);
    MuteLoadResult r = muteListLoadFile(&list, path);
    UT_ASSERT_MSG(r == MUTE_LOAD_PARTIAL, "over-cap result %d", (int)r);
    UT_ASSERT_MSG(list.count == MUTE_LIST_MAX, "over-cap count %d",
                  list.count);

    /* Names that cannot be kept whole are refused. */
    char longName[MUTE_NAME_MAX + 4];
    memset(longName, 'a', sizeof(longName) - 1);
    longName[sizeof(longName) - 1] = '\0';
    muteListClear(&list);
    UT_ASSERT(!muteListSet(&list, MUTE_KIND_NAME, longName, true, false,
                           false, 0, true));
    UT_ASSERT(!muteListSet(&list, MUTE_KIND_NAME, "", true, false, false, 0,
                           true));
    UT_ASSERT(!muteListSet(&list, MUTE_KIND_NAME, NULL, true, false, false, 0,
                           true));
    UT_ASSERT(list.count == 0);

    muteListFree(&list);
    return 0;
}

int run_mute_list_match_kinds(void) {
    MuteList list;
    muteListInit(&list);
    UT_ASSERT(muteListSet(&list, MUTE_KIND_WBN, "Marlowe_7", true, true,
                          true, 1, true));
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "Hammerhead", true, false,
                          false, 2, true));

    /* An account entry matches the verified slot only: an unverified player
     * calling themselves Marlowe_7 is somebody else. */
    const MuteEntry *e = muteListMatch(&list, "Marlowe_7", true);
    UT_ASSERT(e != NULL && e->kind == MUTE_KIND_WBN && e->voice);
    UT_ASSERT(muteListMatch(&list, "Marlowe_7", false) == NULL);

    /* A name entry matches unverified slots only: it must never catch the
     * verified account that owns the name. */
    e = muteListMatch(&list, "Hammerhead", false);
    UT_ASSERT(e != NULL && e->kind == MUTE_KIND_NAME && e->chat);
    UT_ASSERT(muteListMatch(&list, "Hammerhead", true) == NULL);

    UT_ASSERT(muteListMatch(&list, "Nobody", false) == NULL);
    UT_ASSERT(muteListMatch(&list, NULL, false) == NULL);
    UT_ASSERT(muteListMatch(&list, "", true) == NULL);

    /* Both kinds for one name are two entries. */
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "Marlowe_7", false, false,
                          true, 3, true));
    UT_ASSERT(list.count == 3);
    UT_ASSERT(muteListMatch(&list, "Marlowe_7", false)->pings);
    UT_ASSERT(!muteListMatch(&list, "Marlowe_7", false)->chat);
    UT_ASSERT(muteListMatch(&list, "Marlowe_7", true)->chat);

    /* Clearing every switch removes the entry when asked to, keeps it when
     * not, and version moves only on a real change. */
    unsigned v = list.version;
    UT_ASSERT(muteListSet(&list, MUTE_KIND_WBN, "Marlowe_7", true, true,
                          true, 9, true));
    UT_ASSERT(list.version == v);
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "Hammerhead", false, false,
                          false, 9, false));
    UT_ASSERT(list.count == 3 && list.version != v);
    UT_ASSERT(muteListMatch(&list, "Hammerhead", false) != NULL);
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "Hammerhead", false, false,
                          false, 9, true));
    UT_ASSERT(list.count == 2);
    UT_ASSERT(muteListMatch(&list, "Hammerhead", false) == NULL);
    /* An all-off set for a player with no entry adds nothing. */
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "Ghost", false, false,
                          false, 9, true));
    UT_ASSERT(list.count == 2);
    UT_ASSERT(muteListRemove(&list, 0));
    UT_ASSERT(!muteListRemove(&list, 5));
    UT_ASSERT(list.count == 1);

    muteListFree(&list);
    return 0;
}

int run_mute_list_name_case(void) {
    MuteList list;
    muteListInit(&list);
    UT_ASSERT(muteListSet(&list, MUTE_KIND_WBN, "Tansy Fox", true, false,
                          false, 1, true));
    /* "\xc3\x89mile": É precomposed (NFC). */
    UT_ASSERT(muteListSet(&list, MUTE_KIND_NAME, "\xc3\x89mile", true, false,
                          false, 1, true));

    /* ASCII letters match without regard to case. */
    UT_ASSERT(muteListMatch(&list, "tansy fox", true) != NULL);
    UT_ASSERT(muteListMatch(&list, "TANSY FOX", true) != NULL);
    /* Spaces and other characters still count. */
    UT_ASSERT(muteListMatch(&list, "TansyFox", true) == NULL);
    UT_ASSERT(muteListMatch(&list, "Tansy Fox ", true) == NULL);

    /* NFC first: E + combining acute is the same name as precomposed É. */
    UT_ASSERT(muteListMatch(&list, "E\xcc\x81mile", false) != NULL);
    /* Case folding is ASCII only: é is a different name from É. */
    UT_ASSERT(muteListMatch(&list, "\xc3\xa9mile", false) == NULL);
    /* ...while the ASCII part folds as usual. */
    UT_ASSERT(muteListMatch(&list, "\xc3\x89MILE", false) != NULL);

    /* Setting through a differently cased name changes the one entry rather
     * than adding a second. */
    UT_ASSERT(muteListSet(&list, MUTE_KIND_WBN, "TANSY FOX", true, true,
                          false, 2, true));
    UT_ASSERT(list.count == 2);
    UT_ASSERT(strcmp(list.entries[0].name, "Tansy Fox") == 0);
    UT_ASSERT(list.entries[0].voice);

    muteListFree(&list);
    return 0;
}
