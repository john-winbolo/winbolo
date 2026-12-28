/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Scenario Page Eval
 *Filename:      scenario_page_eval.h
 *Purpose:
 *  The two things on a scenario's page that are worked out
 *  while it is drawn.
 *
 *  A condition (when, enabled, on) is
 *
 *    save.beat_joshua
 *    not save.beat_joshua
 *    setting.rounds > 3 and setting.boss == "Joshua"
 *
 *  Names are save.<key>, what the script saved with
 *  game.save_set, and setting.<id>, what the host chose.
 *  "and" binds tighter than "or", and there are no brackets.
 *  A value is false when it is false, 0, empty or was never
 *  saved.
 *
 *  Text holds values in braces:
 *
 *    {save.wins}  {save.best:time}  {save.best:time|none}
 *
 *  with :time writing a number of seconds as 4:05, and the
 *  words after | standing in for a value that was never
 *  saved. {{ is one brace.
 *********************************************************/

#ifndef SCENARIO_PAGE_EVAL_H
#define SCENARIO_PAGE_EVAL_H

#include "scenario_page.h"

#define SCN_PAGE_NAME_LEN  64
#define SCN_PAGE_VALUE_LEN 128

/* One value by its whole name ("save.wins") as text: true and false for a
 * bool, a number in digits. False when there is no such value. */
typedef bool (*ScnPageLookup)(void *ud, const char *name, char *out,
                              size_t outLen);

typedef struct {
    const char   *at;
    ScnPageLookup get;     /* NULL to only check the condition */
    void         *ud;
    const char   *problem;
} ScnPageCond;

static inline bool scnPageNameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '.';
}

static inline bool scnPageNameOk(const char *n) {
    return (strncmp(n, "save.", 5) == 0 && n[5] != '\0') ||
           (strncmp(n, "setting.", 8) == 0 && n[8] != '\0');
}

static inline void scnPageCondSpace(ScnPageCond *c) {
    while (*c->at == ' ' || *c->at == '\t') c->at++;
}

/* The keyword w when it is next, stepped over. */
static inline bool scnPageCondWord(ScnPageCond *c, const char *w) {
    size_t n = strlen(w);

    scnPageCondSpace(c);
    if (strncmp(c->at, w, n) != 0 || scnPageNameChar(c->at[n])) return false;
    c->at += n;
    return true;
}

static inline bool scnPageCondFail(ScnPageCond *c, const char *why) {
    if (c->problem == NULL) c->problem = why;
    return false;
}

static inline bool scnPageNumber(const char *t, double *out) {
    char *end;

    if (t[0] == '\0') return false;
    *out = strtod(t, &end);
    return *end == '\0';
}

static inline bool scnPageTruthy(const char *t) {
    double v;

    if (t[0] == '\0' || strcmp(t, "false") == 0) return false;
    return !scnPageNumber(t, &v) || v != 0;
}

/* The value on the right of an operator into out. */
static inline bool scnPageCondLiteral(ScnPageCond *c, char *out,
                                      size_t outLen) {
    char   quote = '\0';
    size_t n     = 0;
    double v;

    scnPageCondSpace(c);
    if (*c->at == '"' || *c->at == '\'') quote = *c->at++;
    while (*c->at != '\0' &&
           (quote != '\0' ? *c->at != quote
                          : scnPageNameChar(*c->at) || *c->at == '-')) {
        if (n + 1 < outLen) out[n++] = *c->at;
        c->at++;
    }
    out[n] = '\0';
    if (quote != '\0') {
        if (*c->at != quote) {
            return scnPageCondFail(c, "a word is missing its closing quote");
        }
        c->at++;
        return true;
    }
    if (strcmp(out, "true") != 0 && strcmp(out, "false") != 0 &&
        !scnPageNumber(out, &v)) {
        return scnPageCondFail(c, "a condition compares with a number, true, "
                                  "false or a quoted word");
    }
    return true;
}

static inline bool scnPageCondTerm(ScnPageCond *c) {
    static const char *const ops[] = { "==", "~=", "!=", "<=",
                                       ">=", "<",  ">" };
    const int nops = (int)(sizeof(ops) / sizeof(ops[0]));
    char      name[SCN_PAGE_NAME_LEN];
    char      have[SCN_PAGE_VALUE_LEN];
    char      want[SCN_PAGE_VALUE_LEN];
    bool      negate = false;
    bool      found  = false;
    bool      result = false;
    size_t    n      = 0;
    int       op;
    double    a;
    double    b;

    while (scnPageCondWord(c, "not")) negate = !negate;
    scnPageCondSpace(c);
    while (scnPageNameChar(*c->at)) {
        if (n + 1 < sizeof(name)) name[n++] = *c->at;
        c->at++;
    }
    name[n] = '\0';
    if (strcmp(name, "true") == 0 || strcmp(name, "false") == 0) {
        /* A page function that worked the answer out itself. */
        snprintf(have, sizeof(have), "%s", name);
        found = true;
    } else if (!scnPageNameOk(name)) {
        return scnPageCondFail(c, "a condition reads save.<key> or "
                                  "setting.<id>");
    } else {
        have[0] = '\0';
        if (c->get != NULL) found = c->get(c->ud, name, have, sizeof(have));
        if (!found) have[0] = '\0';
    }

    scnPageCondSpace(c);
    for (op = 0; op < nops; op++) {
        if (strncmp(c->at, ops[op], strlen(ops[op])) == 0) break;
    }
    if (op == nops) return scnPageTruthy(have) != negate;
    c->at += strlen(ops[op]);
    if (!scnPageCondLiteral(c, want, sizeof(want))) return false;

    if (op <= 2) {
        /* A value never saved equals false and nothing else. */
        bool same = strcmp(found ? have : "false", want) == 0;

        if (scnPageNumber(have, &a) && scnPageNumber(want, &b)) same = a == b;
        result = same == (op == 0);
    } else if (scnPageNumber(have, &a) && scnPageNumber(want, &b)) {
        result = op == 3   ? a <= b
                 : op == 4 ? a >= b
                 : op == 5 ? a < b
                           : a > b;
    }
    return result != negate;
}

/* Every term is read whatever the ones before it said, so a mistake late in
 * a condition is found when it is checked and not when it first matters. */
static inline bool scnPageCondRun(ScnPageCond *c) {
    bool any = false;

    do {
        bool all = true;

        do {
            all = scnPageCondTerm(c) && all;
        } while (c->problem == NULL && scnPageCondWord(c, "and"));
        any = any || all;
    } while (c->problem == NULL && scnPageCondWord(c, "or"));
    scnPageCondSpace(c);
    if (*c->at != '\0') {
        (void)scnPageCondFail(c, "a condition has words after its end");
    }
    return c->problem == NULL && any;
}

/* NULL for a condition that reads, else what is wrong with it. */
static inline const char *scnPageCondProblem(const char *cond) {
    ScnPageCond c;

    c.at      = cond;
    c.get     = NULL;
    c.ud      = NULL;
    c.problem = NULL;
    (void)scnPageCondRun(&c);
    return c.problem;
}

static inline bool scnPageCondHolds(const char *cond, ScnPageLookup get,
                                    void *ud) {
    ScnPageCond c;

    c.at      = cond;
    c.get     = get;
    c.ud      = ud;
    c.problem = NULL;
    return scnPageCondRun(&c);
}

/* A number of seconds as 4:05, or 1:04:05 past an hour. */
static inline void scnPageTimeText(double seconds, char *out, size_t outLen) {
    long s = (long)seconds;

    if (s >= 3600) {
        snprintf(out, outLen, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60,
                 s % 60);
    } else {
        snprintf(out, outLen, "%ld:%02ld", s / 60, s % 60);
    }
}

/* Text with its braces filled in, cut short at outLen. */
static inline void scnPageFormat(const char *text, ScnPageLookup get,
                                 void *ud, char *out, size_t outLen) {
    size_t n = 0;

    if (outLen == 0) return;
    while (*text != '\0' && n + 1 < outLen) {
        char        inner[SCN_PAGE_NAME_LEN + SCN_PAGE_VALUE_LEN];
        char        value[SCN_PAGE_VALUE_LEN];
        const char *end;
        const char *show;
        char       *other;
        char       *how;
        double      v;
        size_t      len;

        if (text[0] == '{' && text[1] == '{') {
            out[n++] = '{';
            text += 2;
            continue;
        }
        end = text[0] == '{' ? strchr(text, '}') : NULL;
        len = end != NULL ? (size_t)(end - text - 1) : 0;
        if (end == NULL || len >= sizeof(inner)) {
            out[n++] = *text++;
            continue;
        }
        memcpy(inner, text + 1, len);
        inner[len] = '\0';
        other = strchr(inner, '|');
        if (other != NULL) *other++ = '\0';
        how = strchr(inner, ':');
        if (how != NULL) *how++ = '\0';
        if (!scnPageNameOk(inner)) {
            /* Not a value: the author's own braces, left as written. */
            out[n++] = *text++;
            continue;
        }
        text = end + 1;
        show = value;
        if (get == NULL || !get(ud, inner, value, sizeof(value))) {
            show = other != NULL ? other : "-";
        } else if (how != NULL && strcmp(how, "time") == 0 &&
                   scnPageNumber(value, &v) && v >= 0 && v < 1e9) {
            scnPageTimeText(v, value, sizeof(value));
        }
        while (*show != '\0' && n + 1 < outLen) out[n++] = *show++;
    }
    out[n] = '\0';
}

/* ── What a button sets ─────────────────────────────────────────────── */

/* The next id=value line of a button's set, stepped over. False at the end,
 * and for a line that is not one, which leaves *at on it. */
static inline bool scnPageSetNext(const char **at, char *id, size_t idLen,
                                  char *value, size_t valueLen) {
    const char *eq  = strchr(*at, '=');
    const char *end = strchr(*at, '\n');
    size_t      n;

    if (end == NULL) end = *at + strlen(*at);
    if (**at == '\0' || eq == NULL || eq > end) return false;
    n = (size_t)(eq - *at);
    if (n == 0 || n >= idLen || (size_t)(end - eq) > valueLen) return false;
    memcpy(id, *at, n);
    id[n] = '\0';
    n = (size_t)(end - eq - 1);
    memcpy(value, eq + 1, n);
    value[n] = '\0';
    *at = *end == '\n' ? end + 1 : end;
    return true;
}

/* A set of values as those lines. False when they do not fit. */
static inline bool scnPageSetText(const ScnPreset *pr, const ScnSetting *rows,
                                  int n, char *out, size_t outLen) {
    size_t len = 0;
    int    i;

    out[0] = '\0';
    for (i = 0; i < (int)pr->numValues; i++) {
        char value[SCN_PAGE_VALUE_LEN];
        int  put;

        scnSettingToText(scnSettingFind(rows, n, pr->id[i]), pr->value[i],
                         value, sizeof(value));
        put = snprintf(out + len, outLen - len, "%s%s=%s", i > 0 ? "\n" : "",
                       pr->id[i], value);
        if (put < 0 || (size_t)put >= outLen - len) return false;
        len += (size_t)put;
    }
    return true;
}

static inline const char *scnPageSetProblem(const char *set,
                                            const ScnSetting *rows, int n) {
    char    id[SCN_PAGE_NAME_LEN];
    char    value[SCN_PAGE_VALUE_LEN];
    int32_t v;

    while (scnPageSetNext(&set, id, sizeof(id), value, sizeof(value))) {
        const ScnSetting *s = scnSettingFind(rows, n, id);

        if (s == NULL) return "sets a setting this script does not declare";
        if (!scnSettingFromText(s, value, &v)) {
            return "sets a value the setting cannot hold";
        }
    }
    return *set != '\0' ? "has a set that is not id = value" : NULL;
}

/* ── Checking an element ────────────────────────────────────────────── */

/* NULL when the element is one a page can draw for a script that declares
 * these settings, else the reason in a few words. Both manifest readers ask
 * this. */
static inline const char *scnPageNodeProblem(const ScnPage *p, int node,
                                             const ScnSetting *rows, int n) {
    static const int conds[] = { SCN_PAGE_A_WHEN, SCN_PAGE_A_ENABLED,
                                 SCN_PAGE_A_ON };
    const char       *color = scnPageAttr(p, node, SCN_PAGE_A_COLOR);
    const char       *w     = scnPageAttr(p, node, SCN_PAGE_A_WEIGHT);
    const ScnSetting *s;
    int32_t           v;
    int               i;

    for (i = 0; i < 3; i++) {
        const char *why;

        if (!scnPageHas(p, node, conds[i])) continue;
        why = scnPageCondProblem(scnPageAttr(p, node, conds[i]));
        if (why != NULL) return why;
    }
    if (color[0] != '\0' && strcmp(color, "good") != 0 &&
        strcmp(color, "warn") != 0 && strcmp(color, "bad") != 0 &&
        strcmp(color, "muted") != 0 && strcmp(color, "accent") != 0) {
        return "color is not good, warn, bad, muted or accent";
    }
    if (w[0] != '\0' && (w[0] < '1' || w[0] > '9' || w[1] != '\0')) {
        return "weight is not 1 to 9";
    }
    switch (p->nodes[node].type) {
    case SCN_PAGE_HEADING:
    case SCN_PAGE_TEXT:
    case SCN_PAGE_RULE:
    case SCN_PAGE_GOAL:
        if (!scnPageHas(p, node, SCN_PAGE_A_TEXT)) return "needs text";
        break;
    case SCN_PAGE_FACT:
        if (!scnPageHas(p, node, SCN_PAGE_A_LABEL) ||
            !scnPageHas(p, node, SCN_PAGE_A_VALUE)) {
            return "needs a label and a value";
        }
        break;
    case SCN_PAGE_CHECK:
        if (!scnPageHas(p, node, SCN_PAGE_A_ON)) {
            return "needs on, the condition that ticks it";
        }
        break;
    case SCN_PAGE_PANEL:
        if (!scnPageHas(p, node, SCN_PAGE_A_NAME)) return "needs a name";
        break;
    case SCN_PAGE_BUTTON:
        if (!scnPageHas(p, node, SCN_PAGE_A_TEXT)) return "needs text";
        if (!scnPageHas(p, node, SCN_PAGE_A_SET)) {
            return scnPageHas(p, node, SCN_PAGE_A_ADD_BOT)
                       ? NULL
                       : "needs click, set or add_bot, what it does";
        }
        return scnPageSetProblem(scnPageAttr(p, node, SCN_PAGE_A_SET), rows,
                                 n);
    case SCN_PAGE_SETTING:
    case SCN_PAGE_OPTION:
        s = scnSettingFind(rows, n,
                           scnPageAttr(p, node, SCN_PAGE_A_SETTING));
        if (s == NULL) return "names no setting this script declares";
        if (p->nodes[node].type == SCN_PAGE_OPTION &&
            !scnSettingFromText(s, scnPageAttr(p, node, SCN_PAGE_A_VALUE),
                                &v)) {
            return "its value is not one the setting can hold";
        }
        break;
    default:
        break;
    }
    return NULL;
}

/* One preset row checked against the settings, and its value added. NULL
 * when it was, else the reason. */
static inline const char *scnPresetPut(ScnPreset *pr, const ScnSetting *rows,
                                       int n, const char *id,
                                       const char *text) {
    const ScnSetting *s = scnSettingFind(rows, n, id);
    int32_t           v;
    int               at;

    if (s == NULL) return "names no setting this script declares";
    if (!scnSettingFromText(s, text, &v)) {
        return "gives a value the setting cannot hold";
    }
    for (at = 0; at < (int)pr->numValues; at++) {
        if (strcmp(pr->id[at], id) == 0) {
            pr->value[at] = v;
            return NULL;
        }
    }
    if (pr->numValues >= SCN_SETTINGS_MAX) return "sets too many settings";
    /* Kept in the settings' own order, so a Lua table, which has none, and
       a manifest.json make the same bytes. */
    for (at = pr->numValues; at > 0; at--) {
        if (scnSettingFind(rows, n, pr->id[at - 1]) < s) break;
        memcpy(pr->id[at], pr->id[at - 1], sizeof(pr->id[at]));
        pr->value[at] = pr->value[at - 1];
    }
    memcpy(pr->id[at], s->id, sizeof(pr->id[at]));
    pr->value[at] = v;
    pr->numValues++;
    return NULL;
}

#endif /* SCENARIO_PAGE_EVAL_H */
