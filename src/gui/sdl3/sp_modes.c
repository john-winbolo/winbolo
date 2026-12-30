/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          Single Player modes
*Filename:      sp_modes.c
*Purpose:
*  Reads data/single_player.json into the picker's modes,
*  keeps the picker's bot counts within each setting's range
*  and the mode's cap, turns the counts into teams, and holds
*  the picker preference and the plan the lobby carries out.
*********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "cJSON.h"
#include "../../common/wb_log.h"
#include "../../common/prefs.h"
#include "sp_modes.h"

/* ------------------------------------------------------------------ */
/* Reading the file                                                    */
/* ------------------------------------------------------------------ */

/* A string member copied into out, or "" when it is missing or not a
   string. */
static void spJsonString(const cJSON *obj, const char *key, char *out,
                         size_t outLen) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (outLen == 0) return;
    out[0] = '\0';
    if (cJSON_IsString(item) && item->valuestring != NULL) {
        SDL_strlcpy(out, item->valuestring, outLen);
    }
}

static int spJsonInt(const cJSON *obj, const char *key, int def) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(item) ? (int)item->valuedouble : def;
}

static float spJsonFloat(const cJSON *obj, const char *key, float def) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(item) ? (float)item->valuedouble : def;
}

static bool spSideFromName(const char *name, SpBotSide *out) {
    if (SDL_strcmp(name, "enemy") == 0) {
        *out = SP_SIDE_ENEMY;
    } else if (SDL_strcmp(name, "ally") == 0) {
        *out = SP_SIDE_ALLY;
    } else if (SDL_strcmp(name, "free_for_all") == 0) {
        *out = SP_SIDE_FREE_FOR_ALL;
    } else {
        return false;
    }
    return true;
}

static bool spGroupKnown(const SpModeList *list, const char *id) {
    for (int i = 0; i < list->groupCount; i++) {
        if (SDL_strcmp(list->groups[i].id, id) == 0) return true;
    }
    return false;
}

/* One bot setting. False when it names no side the picker knows, so the
   setting is left out rather than guessed at. */
static bool spReadBotSetting(const cJSON *obj, SpBotSetting *out) {
    char side[SP_ID_LEN];
    memset(out, 0, sizeof(*out));
    spJsonString(obj, "id", out->id, sizeof(out->id));
    spJsonString(obj, "label", out->label, sizeof(out->label));
    spJsonString(obj, "side", side, sizeof(side));
    if (out->id[0] == '\0' || out->label[0] == '\0' ||
        !spSideFromName(side, &out->side)) {
        return false;
    }
    out->min = spJsonInt(obj, "min", 0);
    out->max = spJsonInt(obj, "max", SP_BOTS_MAX);
    if (out->min < 0) out->min = 0;
    if (out->max > SP_BOTS_MAX) out->max = SP_BOTS_MAX;
    if (out->max < out->min) out->max = out->min;
    out->def = spJsonInt(obj, "default", out->min);
    if (out->def < out->min) out->def = out->min;
    if (out->def > out->max) out->def = out->max;
    return true;
}

static bool spReadMode(const cJSON *obj, const SpModeList *list, SpMode *m) {
    const cJSON *arr;
    const cJSON *item;
    const cJSON *rec;

    memset(m, 0, sizeof(*m));
    spJsonString(obj, "id", m->id, sizeof(m->id));
    spJsonString(obj, "group", m->group, sizeof(m->group));
    spJsonString(obj, "name", m->name, sizeof(m->name));
    if (m->id[0] == '\0' || m->name[0] == '\0') {
        WB_LOG_WARN(WB_LOG_CAT_ASSET,
                    "%s: a mode with no id or name is left out", SP_MODES_FILE);
        return false;
    }
    if (!spGroupKnown(list, m->group)) {
        WB_LOG_WARN(WB_LOG_CAT_ASSET,
                    "%s: mode '%s' names group '%s', which is not listed; "
                    "left out", SP_MODES_FILE, m->id, m->group);
        return false;
    }
    spJsonString(obj, "summary", m->summary, sizeof(m->summary));
    spJsonString(obj, "how_to_win", m->howToWin, sizeof(m->howToWin));
    spJsonString(obj, "map", m->map, sizeof(m->map));
    spJsonString(obj, "bot_note", m->botNote, sizeof(m->botNote));
    m->maxTotal = spJsonInt(obj, "max_total", 0);

    arr = cJSON_GetObjectItemCaseSensitive(obj, "facts");
    cJSON_ArrayForEach(item, arr) {
        if (m->factCount >= SP_FACTS_MAX) break;
        SpFact *f = &m->facts[m->factCount];
        spJsonString(item, "label", f->label, sizeof(f->label));
        spJsonString(item, "value", f->value, sizeof(f->value));
        if (f->label[0] != '\0') m->factCount++;
    }

    arr = cJSON_GetObjectItemCaseSensitive(obj, "rules");
    cJSON_ArrayForEach(item, arr) {
        if (m->ruleCount >= SP_RULES_MAX) break;
        if (cJSON_IsString(item) && item->valuestring != NULL) {
            SDL_strlcpy(m->rules[m->ruleCount], item->valuestring,
                        sizeof(m->rules[0]));
            m->ruleCount++;
        }
    }

    arr = cJSON_GetObjectItemCaseSensitive(obj, "scripts");
    cJSON_ArrayForEach(item, arr) {
        if (m->scriptCount >= SP_SCRIPTS_MAX) break;
        if (cJSON_IsString(item) && item->valuestring != NULL &&
            item->valuestring[0] != '\0') {
            SDL_strlcpy(m->scripts[m->scriptCount], item->valuestring,
                        sizeof(m->scripts[0]));
            m->scriptCount++;
        }
    }

    arr = cJSON_GetObjectItemCaseSensitive(obj, "bots");
    cJSON_ArrayForEach(item, arr) {
        if (m->botCount >= SP_BOT_SETTINGS_MAX) break;
        if (spReadBotSetting(item, &m->bots[m->botCount])) {
            m->botCount++;
        } else {
            WB_LOG_WARN(WB_LOG_CAT_ASSET,
                        "%s: mode '%s' has a bot setting with no id, label or "
                        "known side (enemy, ally, free_for_all); left out",
                        SP_MODES_FILE, m->id);
        }
    }

    m->zoom = 1.0f;
    rec = cJSON_GetObjectItemCaseSensitive(obj, "recording");
    if (cJSON_IsObject(rec)) {
        spJsonString(rec, "file", m->recording, sizeof(m->recording));
        m->zoom = spJsonFloat(rec, "zoom", 1.0f);
        if (!(m->zoom > 0.0f)) m->zoom = 1.0f;
        arr = cJSON_GetObjectItemCaseSensitive(rec, "beats");
        cJSON_ArrayForEach(item, arr) {
            if (m->beatCount >= SP_BEATS_MAX) {
                WB_LOG_WARN(WB_LOG_CAT_ASSET,
                            "%s: mode '%s' has more than %d beats; the rest "
                            "are left out", SP_MODES_FILE, m->id, SP_BEATS_MAX);
                break;
            }
            if (!cJSON_IsObject(item)) continue;
            SpBeat *b = &m->beats[m->beatCount];
            b->start = spJsonFloat(item, "start", 0.0f);
            b->end   = spJsonFloat(item, "end", 0.0f);
            if (b->start < 0.0f) b->start = 0.0f;
            if (b->end < 0.0f) b->end = 0.0f;
            b->zoom  = spJsonFloat(item, "zoom", 0.0f);
            if (!(b->zoom > 0.0f)) b->zoom = 0.0f;
            spJsonString(item, "follow", b->follow, sizeof(b->follow));
            spJsonString(item, "caption", b->caption, sizeof(b->caption));
            spJsonString(item, "text", b->text, sizeof(b->text));
            m->beatCount++;
        }
        /* A recording with no beats plays whole, with no caption. */
        if (m->recording[0] != '\0' && m->beatCount == 0) {
            m->beatCount = 1;
        }
    }
    return true;
}

bool spModesLoadFile(const char *path, SpModeList *out) {
    size_t len = 0;
    char *text;
    cJSON *root;
    const cJSON *arr;
    const cJSON *item;

    memset(out, 0, sizeof(*out));
    text = (char *)SDL_LoadFile(path, &len);
    if (text == NULL) return false;
    root = cJSON_ParseWithLength(text, len);
    SDL_free(text);
    if (root == NULL) {
        WB_LOG_WARN(WB_LOG_CAT_ASSET, "%s does not parse as JSON", path);
        return false;
    }

    arr = cJSON_GetObjectItemCaseSensitive(root, "groups");
    cJSON_ArrayForEach(item, arr) {
        if (out->groupCount >= SP_GROUPS_MAX) break;
        SpGroup *g = &out->groups[out->groupCount];
        spJsonString(item, "id", g->id, sizeof(g->id));
        spJsonString(item, "label", g->label, sizeof(g->label));
        if (g->id[0] != '\0') out->groupCount++;
    }

    arr = cJSON_GetObjectItemCaseSensitive(root, "modes");
    cJSON_ArrayForEach(item, arr) {
        if (out->modeCount >= SP_MODES_MAX) {
            WB_LOG_WARN(WB_LOG_CAT_ASSET,
                        "%s: more than %d modes; the rest are left out", path,
                        SP_MODES_MAX);
            break;
        }
        if (spReadMode(item, out, &out->modes[out->modeCount])) {
            out->modeCount++;
        }
    }
    cJSON_Delete(root);
    return out->modeCount > 0;
}

bool spModesLoadDefault(SpModeList *out) {
    const char *base = SDL_GetBasePath();
    if (base != NULL && base[0] != '\0') {
        char path[1024];
        SDL_snprintf(path, sizeof(path), "%s%s", base, SP_MODES_FILE);
        if (spModesLoadFile(path, out)) return true;
    }
    return spModesLoadFile(SP_MODES_FILE, out);
}

/* ------------------------------------------------------------------ */
/* Bot counts                                                          */
/* ------------------------------------------------------------------ */

int spModeBotCap(const SpMode *mode) {
    if (mode->maxTotal > 0 && mode->maxTotal < SP_BOTS_MAX) {
        return mode->maxTotal;
    }
    return SP_BOTS_MAX;
}

int spModeBotTotal(const SpMode *mode, const int values[SP_BOT_SETTINGS_MAX]) {
    int total = 0;
    for (int i = 0; i < mode->botCount; i++) total += values[i];
    return total;
}

void spModeBotDefaults(const SpMode *mode, int values[SP_BOT_SETTINGS_MAX]) {
    const int cap = spModeBotCap(mode);
    int total = 0;
    for (int i = 0; i < SP_BOT_SETTINGS_MAX; i++) values[i] = 0;
    /* Each at its minimum first, so a cap the defaults overrun takes from
       the later settings' extra bots and never from a minimum. */
    for (int i = 0; i < mode->botCount; i++) {
        values[i] = mode->bots[i].min;
        total += values[i];
    }
    for (int i = 0; i < mode->botCount; i++) {
        int extra = mode->bots[i].def - mode->bots[i].min;
        if (extra > cap - total) extra = cap - total;
        if (extra > 0) {
            values[i] += extra;
            total += extra;
        }
    }
}

bool spModeBotCanAdd(const SpMode *mode, const int values[SP_BOT_SETTINGS_MAX],
                     int setting) {
    if (setting < 0 || setting >= mode->botCount) return false;
    return values[setting] < mode->bots[setting].max &&
           spModeBotTotal(mode, values) < spModeBotCap(mode);
}

bool spModeBotCanRemove(const SpMode *mode,
                        const int values[SP_BOT_SETTINGS_MAX], int setting) {
    if (setting < 0 || setting >= mode->botCount) return false;
    return values[setting] > mode->bots[setting].min;
}

void spModeBotSides(const SpMode *mode, const int values[SP_BOT_SETTINGS_MAX],
                    int *enemies, int *allies, int *everyone) {
    *enemies = *allies = *everyone = 0;
    for (int i = 0; i < mode->botCount; i++) {
        switch (mode->bots[i].side) {
            case SP_SIDE_ENEMY:        *enemies  += values[i]; break;
            case SP_SIDE_ALLY:         *allies   += values[i]; break;
            case SP_SIDE_FREE_FOR_ALL: *everyone += values[i]; break;
        }
    }
}

int spModeBotTeams(const SpMode *mode, const int values[SP_BOT_SETTINGS_MAX],
                   uint8_t *playerTeam, uint8_t teams[SP_BOTS_MAX]) {
    int enemies, allies, everyone;
    int n = 0;
    spModeBotSides(mode, values, &enemies, &allies, &everyone);
    /* A free-for-all puts nobody on a team, the player included; any side
       of teams puts the player on team 1. */
    *playerTeam = (enemies > 0 || allies > 0) ? 1 : 0;
    for (int i = 0; i < mode->botCount; i++) {
        uint8_t team = 0;
        if (mode->bots[i].side == SP_SIDE_ENEMY) team = 2;
        if (mode->bots[i].side == SP_SIDE_ALLY)  team = 1;
        for (int k = 0; k < values[i] && n < SP_BOTS_MAX; k++) {
            teams[n++] = team;
        }
    }
    return n;
}

/* ------------------------------------------------------------------ */
/* Preference and lobby plan                                           */
/* ------------------------------------------------------------------ */

#define SP_PICKER_PREF_SECTION "MENU"
#define SP_PICKER_PREF_KEY     "Single Player Picker"

bool spPickerEnabled(void) {
    char buf[16];
    prefsGetString(SP_PICKER_PREF_SECTION, SP_PICKER_PREF_KEY, "Yes", buf,
                   sizeof(buf));
    return SDL_strcasecmp(buf, "No") != 0;
}

void spPickerSetEnabled(bool on) {
    prefsSetString(SP_PICKER_PREF_SECTION, SP_PICKER_PREF_KEY,
                   on ? "Yes" : "No");
}

static SpLobbyPlan s_lobbyPlan;

SpLobbyPlan *spLobbyPlan(void) {
    return &s_lobbyPlan;
}

void spLobbyPlanClear(void) {
    memset(&s_lobbyPlan, 0, sizeof(s_lobbyPlan));
}
