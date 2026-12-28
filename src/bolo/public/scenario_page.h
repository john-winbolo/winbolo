/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Scenario Page
 *Filename:      scenario_page.h
 *Purpose:
 *  The page a script describes for itself: what the Single
 *  Player screen and the lobby draw for it. A script writes
 *  it in its scenario table as nested elements,
 *
 *    page = {
 *      { type = "presets" },
 *      { type = "setting", setting = "rounds" },
 *      { type = "row",
 *        { type = "check", on = "save.beat_joshua" },
 *        { type = "text",
 *          text = "Best {save.best_joshua:time|none yet}" } },
 *    }
 *
 *  with its presets beside it,
 *
 *    presets = {
 *      { name = "Easy", settings = { rounds = 3 } },
 *    }
 *
 *  and a package's manifest.json carries the same elements
 *  as objects, an element's children under "children".
 *
 *  page may instead be a function that returns the elements.
 *  It is run again with the values now chosen each time one
 *  changes, on the computer that runs the script, and what
 *  it returns is an ordinary page with the live flag set. A
 *  button's click is run then too, and the settings it sets
 *  are kept on the button as text, so pressing one is a
 *  change of settings like any other.
 *
 *  An element says what it is and never where it goes in
 *  pixels, so one page fits the Single Player screen, a wide
 *  lobby and a phone. Every attribute is held as text. The
 *  conditions and the values in braces are read by
 *  scenario_page_eval.h.
 *
 *  The blob is how a page is held in a manifest, kept in the
 *  directory cache and sent to a lobby:
 *
 *    [version 1][flags 1]
 *    [presets 1] then for each
 *      [nameLen 1][name][values 1] then for each
 *        [idLen 1][id][value 4]
 *    [nodes 1] then for each, a parent before its children,
 *      [type 1][children 1][attrs 1] then for each
 *        [attr 1][len 2][bytes]
 *
 *  numbers big-endian. A type or an attribute this build does
 *  not know is stepped over: an unknown element keeps its
 *  children, which are drawn in its place. A script with no
 *  page and no presets is no bytes at all.
 *
 *  Inline and in public/ for the reason scenario_settings.h
 *  is.
 *********************************************************/

#ifndef SCENARIO_PAGE_H
#define SCENARIO_PAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "scenario_settings.h"

#define SCN_PAGE_VERSION 1

/* The flags byte: the script makes this page with a function, so it is asked
 * for again when a value it may have read changes. */
#define SCN_PAGE_F_LIVE 0x01

/* What a package's manifest.json has for "page" in place of the elements when
 * the script makes them with a function. */
#define SCN_PAGE_FUNCTION_WORD "function"

/* The most elements a page holds and how deep they nest. */
#define SCN_PAGE_NODES_MAX 160
#define SCN_PAGE_DEPTH_MAX 8

/* One attribute's text, without a terminator. */
#define SCN_PAGE_TEXT_MAX 767

/* The largest blob. */
#define SCN_PAGE_BLOB_MAX 8192

#define SCN_PRESETS_MAX     8
#define SCN_PRESET_NAME_LEN 24

/* What an element is. Bytes on the wire, so the numbers are fixed. */
typedef enum {
    SCN_PAGE_UNKNOWN = 0,
    SCN_PAGE_COLUMN  = 1,  /* children one under another                   */
    SCN_PAGE_ROW     = 2,  /* children side by side, wrapping when narrow  */
    SCN_PAGE_BOX     = 3,  /* a framed column, with an optional label      */
    SCN_PAGE_OPTION  = 4,  /* a framed column that picks a setting's value */
    SCN_PAGE_HEADING = 5,
    SCN_PAGE_TEXT    = 6,
    SCN_PAGE_RULE    = 7,  /* one line of how it works                     */
    SCN_PAGE_FACT    = 8,  /* a label and a value                          */
    SCN_PAGE_GOAL    = 9,  /* how to win                                   */
    SCN_PAGE_PRESETS = 10, /* the preset buttons and Custom                */
    SCN_PAGE_SETTING = 11, /* one setting's control                        */
    SCN_PAGE_CHECK   = 12, /* a green check, or an empty box               */
    SCN_PAGE_LINE    = 13, /* a line across the page                       */
    SCN_PAGE_PANEL   = 14, /* a panel the game draws in code, by name; its
                              children where the game has no such panel    */
    SCN_PAGE_BUTTON  = 15, /* gives settings the values in set, or adds
                              bots to the lobby                            */
    SCN_PAGE_TYPE_COUNT
} ScnPageType;

/* What an element says about itself. Bytes on the wire as well. */
typedef enum {
    SCN_PAGE_A_NONE    = 0,
    SCN_PAGE_A_TEXT    = 1,
    SCN_PAGE_A_LABEL   = 2,
    SCN_PAGE_A_VALUE   = 3,
    SCN_PAGE_A_SETTING = 4,
    SCN_PAGE_A_WHEN    = 5,  /* a condition: drawn only while it holds    */
    SCN_PAGE_A_ENABLED = 6,  /* a condition: can be used while it holds   */
    SCN_PAGE_A_ON      = 7,  /* a condition: the check is green           */
    SCN_PAGE_A_COLOR   = 8,  /* good, warn, bad, muted or accent          */
    SCN_PAGE_A_NAME    = 9,  /* a panel's name                            */
    SCN_PAGE_A_WEIGHT  = 10, /* its share of a row, 1 to 9                */
    SCN_PAGE_A_SET     = 11, /* what a button sets: lines of id=value     */
    SCN_PAGE_A_ADD_BOT = 12, /* the brain mode of the bots a button adds  */
    SCN_PAGE_A_BOTS    = 13, /* how many it adds                          */
    SCN_PAGE_A_TEAM    = 14, /* the lobby team they join, 0 for any       */
    SCN_PAGE_A_COUNT
} ScnPageAttr;

typedef struct {
    uint8_t  type;                     /* ScnPageType                      */
    uint8_t  depth;
    int16_t  child;                    /* first child, or -1               */
    int16_t  last;                     /* last child, or -1                */
    int16_t  next;                     /* next sibling, or -1              */
    uint16_t attr[SCN_PAGE_A_COUNT];   /* offset into text, 0 = not given  */
} ScnPageNode;

typedef struct {
    char    name[SCN_PRESET_NAME_LEN];
    uint8_t numValues;
    char    id[SCN_SETTINGS_MAX][SCN_SETTING_ID_LEN];
    int32_t value[SCN_SETTINGS_MAX];
} ScnPreset;

/* A page unpacked. Too large for a stack that is not known to be deep: a
 * caller allocates one, or keeps one. */
typedef struct {
    bool        live;                  /* SCN_PAGE_F_LIVE                  */
    uint8_t     numPresets;
    ScnPreset   presets[SCN_PRESETS_MAX];
    int16_t     first;                 /* first top-level element, or -1   */
    int16_t     last;
    int16_t     numNodes;
    ScnPageNode nodes[SCN_PAGE_NODES_MAX];
    size_t      textLen;
    char        text[SCN_PAGE_BLOB_MAX];
} ScnPage;

/* What a page made by a function is made from: the values chosen now, and
 * the file whose saves may be read, NULL for none. values[i] is rows[i]'s, and
 * a setting that is not among them is at its default. */
typedef struct {
    const ScnSetting *rows;
    const int32_t    *values;
    int               num;
    const char       *saves;
} ScnPageAsk;

static inline const char *scnPageTypeName(int type) {
    static const char *const names[SCN_PAGE_TYPE_COUNT] = {
        "",     "column", "row",  "box",     "option",  "heading", "text",
        "rule", "fact",   "goal", "presets", "setting", "check",   "line",
        "panel", "button"
    };
    return type > 0 && type < SCN_PAGE_TYPE_COUNT ? names[type] : "";
}

static inline int scnPageTypeFind(const char *name) {
    int i;

    for (i = 1; name != NULL && i < SCN_PAGE_TYPE_COUNT; i++) {
        if (strcmp(scnPageTypeName(i), name) == 0) return i;
    }
    return SCN_PAGE_UNKNOWN;
}

static inline const char *scnPageAttrName(int attr) {
    static const char *const names[SCN_PAGE_A_COUNT] = {
        "",        "text", "label", "value", "setting", "when",
        "enabled", "on",   "color", "name",  "weight",  "set",
        "add_bot", "count", "team"
    };
    return attr > 0 && attr < SCN_PAGE_A_COUNT ? names[attr] : "";
}

static inline int scnPageAttrFind(const char *name) {
    int i;

    for (i = 1; name != NULL && i < SCN_PAGE_A_COUNT; i++) {
        if (strcmp(scnPageAttrName(i), name) == 0) return i;
    }
    return SCN_PAGE_A_NONE;
}

/* May an element of this type hold others? */
static inline bool scnPageTypeHolds(int type) {
    return type == SCN_PAGE_COLUMN || type == SCN_PAGE_ROW ||
           type == SCN_PAGE_BOX || type == SCN_PAGE_OPTION ||
           type == SCN_PAGE_PANEL || type == SCN_PAGE_UNKNOWN;
}

/* ── Building ───────────────────────────────────────────────────────── */

static inline void scnPageInit(ScnPage *p) {
    p->live       = false;
    p->numPresets = 0;
    p->first      = -1;
    p->last       = -1;
    p->numNodes   = 0;
    p->textLen    = 1;      /* offset 0 is the empty string of no attribute */
    p->text[0]    = '\0';
}

/* A new last child of parent, or of the page for -1. Answers its index, or
 * -1 when the page is full or the nesting is too deep. */
static inline int scnPageAdd(ScnPage *p, int parent, int type) {
    ScnPageNode *n;
    int16_t     *first;
    int16_t     *last;
    int          at = p->numNodes;
    int          depth;

    if (at >= SCN_PAGE_NODES_MAX || parent >= at) return -1;
    depth = parent < 0 ? 0 : p->nodes[parent].depth + 1;
    if (depth >= SCN_PAGE_DEPTH_MAX) return -1;
    n = &p->nodes[at];
    memset(n, 0, sizeof(*n));
    n->type  = (uint8_t)type;
    n->depth = (uint8_t)depth;
    n->child = n->last = n->next = -1;
    first = parent < 0 ? &p->first : &p->nodes[parent].child;
    last  = parent < 0 ? &p->last : &p->nodes[parent].last;
    if (*last >= 0) p->nodes[*last].next = (int16_t)at;
    if (*first < 0) *first = (int16_t)at;
    *last = (int16_t)at;
    p->numNodes++;
    return at;
}

/* Takes back the element scnPageAdd added last, which has no children. */
static inline void scnPageDropLast(ScnPage *p, int parent) {
    int16_t *first = parent < 0 ? &p->first : &p->nodes[parent].child;
    int16_t *last  = parent < 0 ? &p->last : &p->nodes[parent].last;
    int      at    = p->numNodes - 1;

    if (at < 0 || *last != at) return;
    if (*first == at) {
        *first = *last = -1;
    } else {
        int i = *first;

        while (p->nodes[i].next != at) i = p->nodes[i].next;
        p->nodes[i].next = -1;
        *last = (int16_t)i;
    }
    p->numNodes--;
}

/* One attribute's text. False for text that is too long, holds a NUL or
 * does not fit the page. */
static inline bool scnPageSet(ScnPage *p, int node, int attr,
                              const char *text, size_t len) {
    if (node < 0 || node >= p->numNodes || attr <= 0 ||
        attr >= SCN_PAGE_A_COUNT || len > SCN_PAGE_TEXT_MAX ||
        memchr(text, '\0', len) != NULL ||
        p->textLen + len + 1 > sizeof(p->text)) {
        return false;
    }
    memcpy(p->text + p->textLen, text, len);
    p->text[p->textLen + len] = '\0';
    p->nodes[node].attr[attr] = (uint16_t)p->textLen;
    p->textLen += len + 1;
    return true;
}

/* An attribute's text, "" when it is not given. */
static inline const char *scnPageAttr(const ScnPage *p, int node, int attr) {
    return p->text + p->nodes[node].attr[attr];
}

static inline bool scnPageHas(const ScnPage *p, int node, int attr) {
    return p->nodes[node].attr[attr] != 0;
}

/* A number as an attribute or a preset gives it: whole numbers without a
 * point, so Lua's 3 and JSON's 3.0 are the same text. */
static inline void scnPageNumberText(double v, char *out, size_t outLen) {
    if (v >= -9e15 && v <= 9e15 && v == (double)(int64_t)v) {
        snprintf(out, outLen, "%lld", (long long)v);
    } else {
        snprintf(out, outLen, "%.14g", v);
    }
}

/* The value a word names for a setting: a whole number, true or false, or
 * one of its choices. False for one the setting cannot hold. */
static inline bool scnSettingFromText(const ScnSetting *s, const char *text,
                                      int32_t *out) {
    long long v;
    char     *end;

    if (s == NULL || text == NULL || text[0] == '\0') return false;
    if (s->type == SCN_SETTING_TYPE_CHOICE) {
        int at = scnSettingChoiceIndex(s, text);
        if (at < 0) return false;
        *out = at;
        return true;
    }
    if (s->type == SCN_SETTING_TYPE_BOOL) {
        if (strcmp(text, "true") != 0 && strcmp(text, "false") != 0) {
            return false;
        }
        *out = text[0] == 't' ? 1 : 0;
        return true;
    }
    v = strtoll(text, &end, 10);
    if (*end != '\0' || !scnSettingValueOk(s, (int64_t)v)) return false;
    *out = (int32_t)v;
    return true;
}

/* The other way round: a value as conditions and braces see it. */
static inline void scnSettingToText(const ScnSetting *s, int32_t v, char *out,
                                    size_t outLen) {
    if (s->type == SCN_SETTING_TYPE_CHOICE) {
        const char *w = scnSettingChoiceText(s, v);
        snprintf(out, outLen, "%s", w != NULL ? w : "");
    } else if (s->type == SCN_SETTING_TYPE_BOOL) {
        snprintf(out, outLen, "%s", v != 0 ? "true" : "false");
    } else {
        snprintf(out, outLen, "%d", (int)v);
    }
}

/* ── Presets ────────────────────────────────────────────────────────── */

/* Does any preset set this setting? One that a preset leaves out and
 * another names is at its default in the first. */
static inline bool scnPresetsCover(const ScnPage *p, const char *id) {
    int i;
    int j;

    for (i = 0; i < (int)p->numPresets; i++) {
        for (j = 0; j < (int)p->presets[i].numValues; j++) {
            if (strcmp(p->presets[i].id[j], id) == 0) return true;
        }
    }
    return false;
}

/* The value preset at gives a setting the presets cover. */
static inline int32_t scnPresetValue(const ScnPage *p, int at,
                                     const ScnSetting *s) {
    const ScnPreset *pr = &p->presets[at];
    int              j;

    for (j = 0; j < (int)pr->numValues; j++) {
        if (strcmp(pr->id[j], s->id) == 0) {
            return scnSettingResolve(s, true, pr->value[j]);
        }
    }
    return s->def;
}

/* The preset the values are, or -1 for values that are none of them, which
 * is Custom. values[i] is rows[i]'s value. */
static inline int scnPresetMatch(const ScnPage *p, const ScnSetting *rows,
                                 const int32_t *values, int n) {
    int i;
    int j;

    for (i = 0; i < (int)p->numPresets; i++) {
        for (j = 0; j < n; j++) {
            if (scnPresetsCover(p, rows[j].id) &&
                scnPresetValue(p, i, &rows[j]) != values[j]) {
                break;
            }
        }
        if (j == n) return i;
    }
    return -1;
}

/* ── The blob ───────────────────────────────────────────────────────── */

typedef struct {
    uint8_t *at;
    size_t   cap;
    size_t   len;
    bool     ok;
} ScnPageOut;

static inline void scnPageOutPut(ScnPageOut *o, const void *bytes,
                                 size_t n) {
    if (!o->ok || n > o->cap - o->len) {
        o->ok = false;
        return;
    }
    memcpy(o->at + o->len, bytes, n);
    o->len += n;
}

static inline void scnPageOutByte(ScnPageOut *o, int v) {
    uint8_t b = (uint8_t)v;
    scnPageOutPut(o, &b, 1);
}

static inline void scnPageOutNode(ScnPageOut *o, const ScnPage *p, int at) {
    const ScnPageNode *n        = &p->nodes[at];
    int                children = 0;
    int                attrs    = 0;
    int                i;

    for (i = n->child; i >= 0; i = p->nodes[i].next) children++;
    for (i = 1; i < SCN_PAGE_A_COUNT; i++) attrs += n->attr[i] != 0;
    scnPageOutByte(o, n->type);
    scnPageOutByte(o, children);
    scnPageOutByte(o, attrs);
    for (i = 1; i < SCN_PAGE_A_COUNT; i++) {
        size_t len;

        if (n->attr[i] == 0) continue;
        len = strlen(p->text + n->attr[i]);
        scnPageOutByte(o, i);
        scnPageOutByte(o, (int)(len >> 8));
        scnPageOutByte(o, (int)(len & 0xff));
        scnPageOutPut(o, p->text + n->attr[i], len);
    }
    for (i = n->child; i >= 0; i = p->nodes[i].next) {
        scnPageOutNode(o, p, i);
    }
}

/* The page as a blob. Answers its length, or 0 for a page that says nothing
 * or does not fit cap. */
static inline size_t scnPageBlobWrite(const ScnPage *p, uint8_t *blob,
                                      size_t cap) {
    ScnPageOut o;
    int        i;
    int        j;

    if (p->numNodes == 0 && p->numPresets == 0 && !p->live) return 0;
    o.at  = blob;
    o.cap = cap;
    o.len = 0;
    o.ok  = true;
    scnPageOutByte(&o, SCN_PAGE_VERSION);
    scnPageOutByte(&o, p->live ? SCN_PAGE_F_LIVE : 0);
    scnPageOutByte(&o, p->numPresets);
    for (i = 0; i < (int)p->numPresets; i++) {
        const ScnPreset *pr = &p->presets[i];

        scnPageOutByte(&o, (int)strlen(pr->name));
        scnPageOutPut(&o, pr->name, strlen(pr->name));
        scnPageOutByte(&o, pr->numValues);
        for (j = 0; j < (int)pr->numValues; j++) {
            uint8_t v[4];

            scnPageOutByte(&o, (int)strlen(pr->id[j]));
            scnPageOutPut(&o, pr->id[j], strlen(pr->id[j]));
            scnSettingsPutI32(v, pr->value[j]);
            scnPageOutPut(&o, v, 4);
        }
    }
    scnPageOutByte(&o, p->numNodes);
    for (i = p->first; i >= 0; i = p->nodes[i].next) scnPageOutNode(&o, p, i);
    return o.ok ? o.len : 0;
}

typedef struct {
    const uint8_t *at;
    size_t         len;
    size_t         pos;
    bool           ok;
} ScnPageIn;

static inline int scnPageInByte(ScnPageIn *in) {
    if (!in->ok || in->pos >= in->len) {
        in->ok = false;
        return 0;
    }
    return in->at[in->pos++];
}

static inline const uint8_t *scnPageInTake(ScnPageIn *in, size_t n) {
    const uint8_t *b;

    if (!in->ok || n > in->len - in->pos) {
        in->ok = false;
        return NULL;
    }
    b = in->at + in->pos;
    in->pos += n;
    return b;
}

/* A short string of 1 to size - 1 bytes into dst. */
static inline void scnPageInStr(ScnPageIn *in, char *dst, size_t size) {
    size_t         n = (size_t)scnPageInByte(in);
    const uint8_t *b = scnPageInTake(in, n);

    if (b == NULL || n == 0 || n >= size || memchr(b, 0, n) != NULL) {
        in->ok = false;
        return;
    }
    memcpy(dst, b, n);
    dst[n] = '\0';
}

/* scnPageAdd holds the depth, so bytes off the wire cannot recurse past
 * SCN_PAGE_DEPTH_MAX. */
static inline void scnPageInNode(ScnPageIn *in, ScnPage *p, int parent) {
    int type     = scnPageInByte(in);
    int children = scnPageInByte(in);
    int attrs    = scnPageInByte(in);
    int at;

    if (!in->ok) return;
    if (type >= SCN_PAGE_TYPE_COUNT) type = SCN_PAGE_UNKNOWN;
    at = scnPageAdd(p, parent, type);
    if (at < 0) {
        in->ok = false;
        return;
    }
    while (attrs-- > 0 && in->ok) {
        int            a   = scnPageInByte(in);
        size_t         len = (size_t)scnPageInByte(in) << 8;
        const uint8_t *b;

        len |= (size_t)scnPageInByte(in);
        b = scnPageInTake(in, len);
        if (b != NULL && a > 0 && a < SCN_PAGE_A_COUNT &&
            !scnPageSet(p, at, a, (const char *)b, len)) {
            in->ok = false;
        }
    }
    while (children-- > 0 && in->ok) scnPageInNode(in, p, at);
}

/* A blob into p. False, with p an empty page, for bytes that are not one.
 * Zero bytes is an empty page. */
static inline bool scnPageBlobRead(const uint8_t *blob, size_t len,
                                   ScnPage *p) {
    ScnPageIn in;
    int       n;
    int       i;
    int       j;

    scnPageInit(p);
    if (len == 0) return true;
    if (blob == NULL || len > SCN_PAGE_BLOB_MAX) return false;
    in.at  = blob;
    in.len = len;
    in.pos = 0;
    in.ok  = true;
    if (scnPageInByte(&in) != SCN_PAGE_VERSION) return false;
    p->live = (scnPageInByte(&in) & SCN_PAGE_F_LIVE) != 0;
    n = scnPageInByte(&in);
    if (n > SCN_PRESETS_MAX) return false;
    for (i = 0; i < n && in.ok; i++) {
        ScnPreset *pr = &p->presets[i];
        int        values;

        memset(pr, 0, sizeof(*pr));
        scnPageInStr(&in, pr->name, sizeof(pr->name));
        values = scnPageInByte(&in);
        if (values > SCN_SETTINGS_MAX) in.ok = false;
        for (j = 0; j < values && in.ok; j++) {
            const uint8_t *v;

            scnPageInStr(&in, pr->id[j], sizeof(pr->id[j]));
            v = scnPageInTake(&in, 4);
            if (v != NULL) pr->value[j] = scnSettingsGetI32(v);
        }
        pr->numValues = (uint8_t)values;
    }
    p->numPresets = (uint8_t)n;
    n = scnPageInByte(&in);
    while (in.ok && p->numNodes < n) scnPageInNode(&in, p, -1);
    if (!in.ok || p->numNodes != n || in.pos != len) {
        scnPageInit(p);
        return false;
    }
    return true;
}

/* Does this blob say its page is made by a function? */
static inline bool scnPageBlobLive(const uint8_t *blob, size_t len) {
    return blob != NULL && len >= 2 && blob[0] == SCN_PAGE_VERSION &&
           (blob[1] & SCN_PAGE_F_LIVE) != 0;
}

#endif /* SCENARIO_PAGE_H */
