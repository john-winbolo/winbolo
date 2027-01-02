/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 * Name:          imgui_wbn_browser.cpp
 * Purpose:       Game Logs: find finished games on WinBolo.net
 *                (games/search) by conditions, list the
 *                player's own (logs/mine) and the recordings on
 *                this device, and watch, save, link or comment
 *                on one.
 *
 *                Three views chosen with buttons: Find a game,
 *                My games and On this device. A window at least
 *                50 em by 28 em shows the list and the chosen
 *                game side by side; a smaller one (the Steam
 *                Deck at its large font, a phone) shows the list,
 *                and a row opens the game on a page of its own.
 *
 *                The conditions, query strings, website
 *                addresses and answers are wbn_game_search.c.
 *********************************************************/

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <ctime>
#include <algorithm>
#include <thread>
#include <atomic>
#include <mutex>
#include <memory>
#include <vector>
#include <string>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "../../imgui_theme.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"
#include "imgui_dialog_utils.h"
#include "dialog_prefs_pump.h"
#include "imgui_star_rating.h"
#include "imgui_nav_outline.h"
#include "imgui_controller_prompt.h"
#include "dialog_footer.h"
#include "../imgui_steam_nav.h"
#include "../native_dialog.h"

extern "C" {
#include "../sdl3draw.h"
#include "../bg_game.h"
#include "../view3d_switch.h"
#include "../../gamefront.h"
#include "../../lang.h"
#include "../../../winbolonet/http.h"
#include "../../../winbolonet/winbolonet_client.h"
#include "../../../winbolonet/winbolonet_core.h"   /* winbolonetKeyIsValid — the key is pasted into a request path and a file name */
#include "../../../winbolonet/wbn_game_search.h"
#include "../../../bolo/public/wire_limits.h"  /* ROUND_LOG_MAX_BYTES, the phone download cap */
#include "../../../winbolonet/wbn_comments.h"
#include "cJSON.h"
#include "imgui_wbn_browser.h"
#include "imgui_keyboard.h"
#include "imgui_winbolonet.h"
#include "../input_gamepad.h"
}

/* The window size the browser asks for; a mobile window is the whole screen. */
#if !BOLO_MOBILE
static const int DIALOG_W = 1024;
static const int DIALOG_H = 768;
#endif

/* The most Watch and Save a copy hold in memory for one recording. A
 * computer takes 16 MiB, for the longer games WinBolo.net keeps; a phone or
 * the web build keeps the 4 MiB a game server sends a round log in. */
#if BOLO_MOBILE || defined(__EMSCRIPTEN__)
static const size_t BROWSER_DOWNLOAD_MAX_BYTES = ROUND_LOG_MAX_BYTES;
#else
static const size_t BROWSER_DOWNLOAD_MAX_BYTES = (size_t)16u * 1024u * 1024u;
#endif

namespace {

/* Games on a page of Find a game and My games. */
const int PAGE_SIZE = 25;

/* The "In the last" a new date condition starts with. */
const int DEFAULT_LAST_DAYS = 7;

/* The live recording gamefront.c writes beside the finished one; it is
 * rewritten at every lobby entry, so it is not listed. */
const char *const LIVE_RECORDING = "singleplayer-recording.wbv";
const char *const LAST_SP_RECORDING = "singleplayer.wbv";

enum View { VIEW_FIND = 0, VIEW_MINE, VIEW_DEVICE, VIEW_COUNT };

/* ---- Colours ---- */
const ImVec4 COL_TITLE    (0.93f, 0.76f, 0.30f, 1.0f);
const ImVec4 COL_TEXT     (0.92f, 0.93f, 0.95f, 1.0f);
const ImVec4 COL_DIM      (0.58f, 0.61f, 0.66f, 1.0f);
const ImVec4 COL_MATCH    (0.55f, 0.80f, 0.97f, 1.0f);
const ImVec4 COL_STAR     (0.98f, 0.78f, 0.25f, 1.0f);
const ImVec4 COL_REPLAY   (0.42f, 0.80f, 0.45f, 1.0f);
const ImVec4 COL_ERROR    (1.00f, 0.42f, 0.40f, 1.0f);
const ImVec4 COL_WARN     (0.98f, 0.78f, 0.35f, 1.0f);
const ImVec4 COL_OK       (0.45f, 0.85f, 0.50f, 1.0f);
const ImVec4 COL_BTN      (0.19f, 0.34f, 0.47f, 1.0f);   /* primary */
const ImVec4 COL_BTN_ON   (0.33f, 0.58f, 0.78f, 1.0f);   /* chosen view / order */
const ImVec4 COL_BTN_PLAIN(0.16f, 0.17f, 0.20f, 1.0f);
const ImVec4 COL_WATCH    (0.18f, 0.48f, 0.31f, 1.0f);
const ImVec4 COL_DANGER   (0.60f, 0.20f, 0.20f, 1.0f);
const ImVec4 COL_CHIP     (0.15f, 0.22f, 0.29f, 1.0f);
const ImVec4 COL_CHIP_EDGE(0.36f, 0.52f, 0.66f, 1.0f);
const ImVec4 COL_ROW_SEL  (0.17f, 0.31f, 0.44f, 1.0f);

struct LogComment {
    std::string username;
    std::string comment;
    int rating;
    std::string time_formatted;
};

/* A game in a list: the entry and, once fetched, its comments. */
struct GameRow {
    WbnGameEntry g;
    int  order;            /* its place in the server's answer */
    bool detailLoaded;
    std::vector<LogComment> comments;
};

/* Find a game and My games, each its own list and paging. */
struct ListState {
    std::vector<GameRow> rows;
    int  page = 1;
    int  totalPages = 0;
    int  total = 0;
    int  maxResults = WBN_GS_MAX_RESULTS;
    bool hasNext = false;
    bool capped = false;
    bool fetched = false;
    bool loading = false;
    /* Counts each time rows is replaced or emptied, so what is worked out
     * from the rows (Who else played) is redone only then. */
    unsigned rowsGen = 0;
    /* The answer when it was not a page of games. */
    bool hasError = false;
    wbnGsResultKind errKind = WBN_GS_RESULT_OK;
    int  httpStatus = 0;
    std::string errMsg;
    std::vector<WbnGsParamError> errors;
    std::vector<std::string> warnings;
    /* SDL_GetTicks when a 429 or 503 wait ends; 0 when not waiting. */
    Uint64 retryAt = 0;
    int  selected = -1;
    /* The heading the games on the page are sorted by, kept from page to
     * page. */
    wbnGsColumn column = WBN_GS_COL_NONE;
    bool columnDesc = false;
    /* "In the last N days": games that ended before this are left out of
     * the answer being waited for. 0 for none. */
    int64_t endedAfter = 0;
};

/* A recording on this device. */
struct DeviceFile {
    std::string path;
    std::string name;
    std::string key;       /* a WinBolo.net download's key, else "" */
    bool        download;  /* in <prefs>/wbn_logs, where earlier versions kept downloads */
    Uint64      size;
    SDL_Time    modified;
};

/* What a file picker answered. SDL calls back when the player has chosen,
 * which can be after the dialog that opened the picker has closed, and on
 * some platforms from another thread. The state is therefore shared: the
 * callback holds one reference and the dialog the other, so whichever ends
 * last frees it and the callback never writes into a dialog that is gone.
 * done is set last, after path and ok. */
struct PickerState {
    char path[FILENAME_MAX] = {};
    int  ok = 0;
    std::atomic<int> done{0};
};

/* The callback of both pickers. userdata is a heap std::shared_ptr to the
 * picker's PickerState, freed here. */
void pickerCallback(void *userdata, const char *const *filelist, int) {
    std::shared_ptr<PickerState> *ref = (std::shared_ptr<PickerState> *)userdata;
    PickerState *st = ref->get();
    if (filelist && filelist[0]) {
        SDL_strlcpy(st->path, filelist[0], sizeof(st->path));
        st->ok = 1;
    }
    st->done = 1;
    delete ref;
}

/* One player in Who else played: the name and how many of the page's games
 * they are in. */
struct WhoCount {
    std::string name;
    int games;
};

/* Reads the comments of a logs/<key> answer. */
std::vector<LogComment> parseComments(const cJSON *obj) {
    std::vector<LogComment> out;
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(obj, "comments");
    const cJSON *co = nullptr;
    if (!cJSON_IsArray(arr)) return out;
    cJSON_ArrayForEach(co, arr) {
        LogComment lc;
        const cJSON *cv;
        cv = cJSON_GetObjectItemCaseSensitive(co, "username");
        if (cJSON_IsString(cv) && cv->valuestring) lc.username = cv->valuestring;
        cv = cJSON_GetObjectItemCaseSensitive(co, "comment");
        if (cJSON_IsString(cv) && cv->valuestring) lc.comment = cv->valuestring;
        cv = cJSON_GetObjectItemCaseSensitive(co, "rating");
        lc.rating = cJSON_IsNumber(cv) ? cv->valueint : 0;
        cv = cJSON_GetObjectItemCaseSensitive(co, "time_formatted");
        if (cJSON_IsString(cv) && cv->valuestring) lc.time_formatted = cv->valuestring;
        out.push_back(lc);
    }
    return out;
}

/* ---- Text ---- */

const langid s_monthIds[12] = {
    STR_DLGWBN_MON_1, STR_DLGWBN_MON_2, STR_DLGWBN_MON_3, STR_DLGWBN_MON_4,
    STR_DLGWBN_MON_5, STR_DLGWBN_MON_6, STR_DLGWBN_MON_7, STR_DLGWBN_MON_8,
    STR_DLGWBN_MON_9, STR_DLGWBN_MON_10, STR_DLGWBN_MON_11, STR_DLGWBN_MON_12,
};

std::string dayText(int y, int m, int d) {
    char buf[64];
    const char *mon = (m >= 1 && m <= 12) ? langGetText(s_monthIds[m - 1]) : "?";
    SDL_snprintf(buf, sizeof(buf), "%02d %s %04d", d, mon, y);
    return buf;
}

/* "14 Nov 2026  20:41", in UTC. */
std::string whenText(int64_t t) {
    if (t <= 0) return langGetText(STR_UNKNOWN);
    int y, m, d, hh, mm;
    wbnGsUtcParts(t, &y, &m, &d, &hh, &mm);
    char buf[80];
    SDL_snprintf(buf, sizeof(buf), "%s  %02d:%02d", dayText(y, m, d).c_str(), hh, mm);
    return buf;
}

std::string minutesText(int seconds) {
    MessageArgs args = {};
    int mins = (seconds + 30) / 60;
    if (mins >= 60) {
        args.number = mins / 60;
        args.number2 = mins % 60;
        return langGetTextFmt(STR_DLGWBN_LEN_HMIN, &args);
    }
    args.number = mins;
    return langGetTextFmt(STR_DLGWBN_LEN_MIN, &args);
}

/* The length the website shows, or one worked out from the server's time
 * for a log that has none. */
std::string lengthText(const WbnGameEntry &g) {
    if (g.lengthDisplay[0] != '\0') return g.lengthDisplay;
    if (g.gameLengthSeconds > 0) return minutesText(g.gameLengthSeconds);
    return "";
}

std::string sizeText(int64_t bytes) {
    char buf[32];
    if (bytes >= 1024 * 1024) {
        SDL_snprintf(buf, sizeof(buf), "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    } else {
        SDL_snprintf(buf, sizeof(buf), "%d KB", (int)((bytes + 1023) / 1024));
    }
    return buf;
}

std::string fmt1(langid id, int number) {
    MessageArgs args = {};
    args.number = number;
    return langGetTextFmt(id, &args);
}

std::string fmtS(langid id, const char *s) {
    MessageArgs args = {};
    SDL_strlcpy(args.string1, s ? s : "", sizeof(args.string1));
    return langGetTextFmt(id, &args);
}

/* "3 h ago". */
std::string agoText(int64_t t) {
    if (t <= 0) return langGetText(STR_UNKNOWN);
    int n = 0;
    switch (wbnGsAgo(t, (int64_t)time(nullptr), &n)) {
    case WBN_GS_AGO_MINUTES: return fmt1(STR_DLGWBN_AGO_MIN_FMT, n);
    case WBN_GS_AGO_HOURS:   return fmt1(STR_DLGWBN_AGO_HOURS_FMT, n);
    case WBN_GS_AGO_DAYS:    return n == 1 ? std::string(langGetText(STR_DLGWBN_AGO_DAY)) : fmt1(STR_DLGWBN_AGO_DAYS_FMT, n);
    case WBN_GS_AGO_MONTHS:  return fmt1(STR_DLGWBN_AGO_MONTHS_FMT, n);
    case WBN_GS_AGO_YEARS:   return fmt1(STR_DLGWBN_AGO_YEARS_FMT, n);
    default:                 return langGetText(STR_DLGWBN_AGO_JUST_NOW);
    }
}

/* "31 Dec 2026  19:38 (UTC-5)": this device's time and its zone, as the
 * zone was on that day. In UTC when the device has no zone to give. */
std::string localWhenText(int64_t t) {
    if (t <= 0) return langGetText(STR_UNKNOWN);
    SDL_DateTime dt;
    if (!SDL_TimeToDateTime((SDL_Time)SDL_SECONDS_TO_NS(t), &dt, true) || dt.utc_offset == 0) {
        return whenText(t) + " UTC";
    }
    int off = dt.utc_offset < 0 ? -dt.utc_offset : dt.utc_offset;
    char zone[24], buf[112];
    if (off % 3600 >= 60) {
        SDL_snprintf(zone, sizeof(zone), "UTC%c%d:%02d", dt.utc_offset < 0 ? '-' : '+', off / 3600, off % 3600 / 60);
    } else {
        SDL_snprintf(zone, sizeof(zone), "UTC%c%d", dt.utc_offset < 0 ? '-' : '+', off / 3600);
    }
    SDL_snprintf(buf, sizeof(buf), "%s  %02d:%02d (%s)", dayText(dt.year, dt.month, dt.day).c_str(),
                 dt.hour, dt.minute, zone);
    return buf;
}

const char *sortLabel(wbnGsSort s) {
    switch (s) {
    case WBN_GS_SORT_OLDEST:  return langGetText(STR_DLGWBN_SORT_OLDEST);
    case WBN_GS_SORT_LONGEST: return langGetText(STR_DLGWBN_SORT_LONGEST);
    case WBN_GS_SORT_RATED:   return langGetText(STR_DLGWBN_SORT_RATED);
    default:                  return langGetText(STR_DLGWBN_SORT_NEWEST);
    }
}

const char *fieldLabel(wbnGsField f) {
    switch (f) {
    case WBN_GS_FIELD_MAP:     return langGetText(STR_DLGWBN_F_MAP);
    case WBN_GS_FIELD_PLAYERS: return langGetText(STR_DLGWBN_F_PLAYERS);
    case WBN_GS_FIELD_COUNT:   return langGetText(STR_DLGWBN_F_COUNT);
    case WBN_GS_FIELD_ACCOUNTS: return langGetText(STR_DLGWBN_F_ACCOUNTS);
    case WBN_GS_FIELD_DATE:    return langGetText(STR_DLGWBN_F_DATE);
    case WBN_GS_FIELD_TYPE:    return langGetText(STR_DLGWBN_F_TYPE);
    case WBN_GS_FIELD_REPLAY:  return langGetText(STR_DLGWBN_F_REPLAY);
    case WBN_GS_FIELD_LENGTH:  return langGetText(STR_DLGWBN_F_LENGTH);
    default:                   return langGetText(STR_DLGWBN_F_RATING);
    }
}

/* The comparison buttons of the condition editor. */
const char *opLabel(wbnGsParam p) {
    switch (p) {
    case WBN_GS_MAP:         return langGetText(STR_DLGWBN_OP_MAP_IS);
    case WBN_GS_MAP_LIKE:    return langGetText(STR_DLGWBN_OP_MAP_LIKE);
    case WBN_GS_PLAYERS:     return langGetText(STR_DLGWBN_OP_PLAYERS_ALL);
    case WBN_GS_PLAYERS_ANY: return langGetText(STR_DLGWBN_OP_PLAYERS_ANY);
    case WBN_GS_PLAYERS_NOT: return langGetText(STR_DLGWBN_OP_PLAYERS_NOT);
    case WBN_GS_COUNT:
    case WBN_GS_ACCOUNTS:    return langGetText(STR_DLGWBN_OP_EXACTLY);
    case WBN_GS_DATE:        return langGetText(STR_DLGWBN_OP_ON);
    case WBN_GS_DATE_FROM:   return langGetText(STR_DLGWBN_OP_ON_AFTER);
    case WBN_GS_DATE_TO:     return langGetText(STR_DLGWBN_OP_ON_BEFORE);
    case WBN_GS_TYPE:        return langGetText(STR_DLGWBN_OP_IS);
    case WBN_GS_TYPE_NOT:    return langGetText(STR_DLGWBN_OP_IS_NOT);
    case WBN_GS_COUNT_MAX:
    case WBN_GS_ACCOUNTS_MAX:
    case WBN_GS_LENGTH_MAX:  return langGetText(STR_DLGWBN_OP_AT_MOST);
    default:                 return langGetText(STR_DLGWBN_OP_AT_LEAST);
    }
}

/* The words of a chip before its value: "Map is", "Rating at least". */
const char *chipPrefix(const WbnGsConditions &c, wbnGsParam p) {
    if (p == WBN_GS_DATE_FROM && c.slot[p].lastDays > 0) return langGetText(STR_DLGWBN_CHIP_DATE_LAST);
    switch (p) {
    case WBN_GS_MAP:         return langGetText(STR_DLGWBN_CHIP_MAP);
    case WBN_GS_MAP_LIKE:    return langGetText(STR_DLGWBN_CHIP_MAP_LIKE);
    case WBN_GS_PLAYERS:     return langGetText(STR_DLGWBN_CHIP_PLAYERS);
    case WBN_GS_PLAYERS_ANY: return langGetText(STR_DLGWBN_CHIP_PLAYERS_ANY);
    case WBN_GS_PLAYERS_NOT: return langGetText(STR_DLGWBN_CHIP_PLAYERS_NOT);
    case WBN_GS_COUNT:       return langGetText(STR_DLGWBN_CHIP_COUNT);
    case WBN_GS_COUNT_MIN:   return langGetText(STR_DLGWBN_CHIP_COUNT_MIN);
    case WBN_GS_COUNT_MAX:   return langGetText(STR_DLGWBN_CHIP_COUNT_MAX);
    case WBN_GS_ACCOUNTS:    return langGetText(STR_DLGWBN_CHIP_ACCOUNTS);
    case WBN_GS_ACCOUNTS_MIN: return langGetText(STR_DLGWBN_CHIP_ACCOUNTS_MIN);
    case WBN_GS_ACCOUNTS_MAX: return langGetText(STR_DLGWBN_CHIP_ACCOUNTS_MAX);
    case WBN_GS_DATE:        return langGetText(STR_DLGWBN_CHIP_DATE);
    case WBN_GS_DATE_FROM:   return langGetText(STR_DLGWBN_CHIP_DATE_FROM);
    case WBN_GS_DATE_TO:     return langGetText(STR_DLGWBN_CHIP_DATE_TO);
    case WBN_GS_TYPE:        return langGetText(STR_DLGWBN_CHIP_TYPE);
    case WBN_GS_TYPE_NOT:    return langGetText(STR_DLGWBN_CHIP_TYPE_NOT);
    case WBN_GS_REPLAY:      return langGetText(STR_DLGWBN_CHIP_REPLAY);
    case WBN_GS_LENGTH_MIN:  return langGetText(STR_DLGWBN_CHIP_LENGTH_MIN);
    case WBN_GS_LENGTH_MAX:  return langGetText(STR_DLGWBN_CHIP_LENGTH_MAX);
    default:                 return langGetText(STR_DLGWBN_CHIP_RATING);
    }
}

const char *typeLabel(unsigned bit) {
    switch (bit) {
    case WBN_GS_TYPE_OPEN:       return langGetText(STR_DLGWBN_TYPE_OPEN);
    case WBN_GS_TYPE_TOURNAMENT: return langGetText(STR_DLGWBN_TYPE_TOURNAMENT);
    case WBN_GS_TYPE_STRICT:     return langGetText(STR_DLGWBN_TYPE_STRICT);
    default:                     return langGetText(STR_DLGWBN_TYPE_SCRIPTED);
    }
}

const unsigned s_typeBits[4] = {
    WBN_GS_TYPE_OPEN, WBN_GS_TYPE_TOURNAMENT, WBN_GS_TYPE_STRICT, WBN_GS_TYPE_SCRIPTED,
};

/* The value of a chip, in words. */
std::string chipValue(const WbnGsConditions &c, wbnGsParam p) {
    char buf[512];
    const WbnGsSlot &s = c.slot[p];
    switch (p) {
    case WBN_GS_TYPE:
    case WBN_GS_TYPE_NOT: {
        std::string out;
        for (unsigned bit : s_typeBits) {
            if (s.types & bit) {
                if (!out.empty()) out += ", ";
                out += typeLabel(bit);
            }
        }
        return out;
    }
    case WBN_GS_REPLAY:
        return langGetText(s.number ? STR_DLGWBN_YES_LOWER : STR_DLGWBN_NO_LOWER);
    case WBN_GS_DATE:
    case WBN_GS_DATE_FROM:
    case WBN_GS_DATE_TO:
        if (p == WBN_GS_DATE_FROM && s.lastDays == 1) return langGetText(STR_DLGWBN_LAST_24_HOURS);
        if (p == WBN_GS_DATE_FROM && s.lastDays > 1) return fmt1(STR_DLGWBN_LAST_DAYS_FMT, s.lastDays);
        return dayText(s.year, s.month, s.day);
    case WBN_GS_LENGTH_MIN:
    case WBN_GS_LENGTH_MAX:
        return minutesText(s.number * 60);
    default:
        wbnGsChipValue(&c, p, buf, sizeof(buf));
        return buf;
    }
}

/* ---- Drawing ---- */

ImU32 col32(const ImVec4 &c) { return ImGui::GetColorU32(c); }

/* Text drawn twice a pixel apart: there is no bold face in the dialog font. */
void drawBold(ImDrawList *dl, ImVec2 pos, ImU32 col, const char *text, const char *end = nullptr) {
    dl->AddText(pos, col, text, end);
    dl->AddText(ImVec2(pos.x + 1.0f, pos.y), col, text, end);
}

float boldWidth(const char *text) {
    return ImGui::CalcTextSize(text).x + 1.0f;
}

void drawStar(ImDrawList *dl, ImVec2 c, float r, ImU32 col) {
    ImVec2 pts[10];
    for (int i = 0; i < 10; i++) {
        float a = -SDL_PI_F / 2.0f + (float)i * SDL_PI_F / 5.0f;
        float rr = (i % 2 == 0) ? r : r * 0.45f;
        pts[i] = ImVec2(c.x + SDL_cosf(a) * rr, c.y + SDL_sinf(a) * rr);
    }
    /* Not convex: a fan from the centre, one triangle per point. */
    for (int i = 0; i < 10; i++) {
        dl->AddTriangleFilled(c, pts[i], pts[(i + 1) % 10], col);
    }
}

void drawReplayMark(ImDrawList *dl, ImVec2 c, float r, ImU32 col) {
    dl->AddCircle(c, r, col, 0, 1.6f);
    dl->AddTriangleFilled(ImVec2(c.x - r * 0.32f, c.y - r * 0.48f),
                          ImVec2(c.x - r * 0.32f, c.y + r * 0.48f),
                          ImVec2(c.x + r * 0.55f, c.y), col);
}

/* A controller button for the hint line: a coloured disc with its letter. */
float drawPadButton(ImDrawList *dl, ImVec2 pos, float h, const char *letter, ImU32 bg) {
    ImVec2 sz = ImGui::CalcTextSize(letter);
    float w = SDL_max(h, sz.x + h * 0.6f);
    if (w <= h + 0.5f) {
        dl->AddCircleFilled(ImVec2(pos.x + h * 0.5f, pos.y + h * 0.5f), h * 0.5f, bg);
    } else {
        dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), bg, h * 0.25f);
    }
    dl->AddText(ImVec2(pos.x + (w - sz.x) * 0.5f, pos.y + (h - sz.y) * 0.5f),
                IM_COL32(255, 255, 255, 255), letter);
    return w;
}

} /* namespace */

/* ======================================================================== */

namespace {

class Browser {
public:
    Browser(SDL_Window *w, SDL_Renderer *r) : window(w), renderer(r) {}
    WbnBrowserResult run();

private:
    SDL_Window   *window;
    SDL_Renderer *renderer;
    WbnBrowserResult finalResult = {};
    bool running = true;
    bool httpOk = false;
    float s = 1.0f;          /* the dialog's scale */
    float E = 18.0f;         /* one em: the font size */
    float btnH = 32.0f;      /* a button's height */
    bool touch = false;      /* touch targets of at least 44 pt */
    bool wide = true;        /* list and game side by side */
    float panelW = 0, panelH = 0;

    View view = VIEW_FIND;
    ListState lists[2];      /* VIEW_FIND and VIEW_MINE */
    WbnGsConditions cond;
    wbnGsSort sort = WBN_GS_SORT_NEWEST;
    bool gamePageOpen = false;   /* narrow: a row's game on its own page */
    bool showWhoElse = false;    /* the "Who else played" side of the game */
    bool showCommentForm = false;
    int  selectAfterLoad = 0;    /* 1 the first row, 2 the last, after a page loads */
    bool focusList = false;      /* put the controller on the list's chosen row */
    std::string pageFocusKey;    /* the game page whose first button has had the focus */
    bool refocusName = false;    /* the player name box takes the keys again */
    std::string notice;          /* a short line under the list ("Link copied.") */
    Uint64 noticeUntil = 0;
    bool backRequested = false;
    bool rowFocused = false;     /* the keyboard is on a list row this frame */
    float rowsLeft = 0, rowsRight = 0;   /* the list's rows on the screen */

    /* ---- The list request: one at a time, the newest waiting ---- */
    struct ListRequest {
        int view;
        int page;
        std::string path;
        char token[256];
        unsigned seq;
    };
    std::thread listThread;
    std::mutex  listMtx;
    std::atomic<bool> listBusy{false};
    std::atomic<bool> listDone{false};
    volatile int listCancel = 0;
    WbnGsResult listResult = {};
    int listResultView = 0;
    unsigned listResultSeq = 0;
    unsigned listSeq[2] = {0, 0};
    /* One waiting request for each list, so asking for My games and Find
     * a game together runs both, one after the other. */
    bool pendingValid[2] = {false, false};
    ListRequest pending[2];
    std::atomic<int> runningView{-1};

    /* ---- Game details (logs/<key>) ---- */
    std::thread detailThread;
    std::mutex  detailMtx;
    std::atomic<bool> detailBusy{false};
    std::atomic<bool> detailDone{false};
    volatile int detailCancel = 0;
    char detailKey[33] = {};
    bool detailOk = false;
    std::vector<LogComment> detailComments;

    /* ---- Download ---- */
    std::thread downloadThread;
    std::mutex  downloadMtx;
    std::atomic<bool> downloading{false};
    std::atomic<bool> downloadDone{false};
    volatile int downloadCancel = 0;
    std::atomic<long long> bytesNow{0};
    std::atomic<long long> bytesTotal{0};
    char downloadingKey[33] = {};
    /* A download is held in memory and written nowhere: Watch hands the
     * bytes to the Log Viewer, and Save a copy writes them where the
     * player chose. */
    struct {
        char key[33];
        uint8_t *memoryData;
        size_t memorySize;
        bool success;
        bool cancelled;
    } doneDownload = {};
    std::string downloadSaveTo;     /* Save a copy: where, after the download */
    char failedKey[33] = {};        /* the game whose download failed */

    /* ---- Map name suggestions (maps/search) ---- */
    std::thread suggestThread;
    std::mutex  suggestMtx;
    std::atomic<bool> suggestBusy{false};
    volatile int suggestCancel = 0;
    std::vector<std::string> suggestions;
    std::string suggestFor;          /* the text the suggestions are for */
    std::string suggestWanted;       /* the text typed */
    Uint64 suggestTypedAt = 0;

    /* ---- Comment post ---- */
    WbnCommentPost *commentPost = nullptr;
    char commentText[512] = {};
    int  commentRating = 0;
    std::string commentError;
    bool commentPosted = false;

    /* ---- Condition editor ---- */
    bool editorOpenRequest = false;
    bool editorOpen = false;
    wbnGsField editField = WBN_GS_FIELD_MAP;
    wbnGsParam editParam = WBN_GS_MAP;
    WbnGsSlot edit = {};
    char nameInput[WBN_GS_NAME_LEN] = {};
    char mapInput[WBN_GS_TEXT_LEN] = {};

    /* ---- Sort popup ---- */
    bool sortPopupRequest = false;

    /* ---- Who else played: counted once for each page of rows ---- */
    std::vector<WhoCount> whoCounts;
    const ListState *whoList = nullptr;
    unsigned whoGen = 0;

    /* ---- On this device ---- */
    std::vector<DeviceFile> files;
    bool filesScanned = false;
    char fileFilter[64] = {};
    int  fileSelected = -1;
    bool deleteRequest = false;
    /* What the confirmation deletes, copied when it opens so a rescan
     * cannot change it: one recording, or every recording shown. */
    std::vector<DeviceFile> deleteTargets;
    bool deleteIsAll = false;
    std::string deleteFilter;      /* the Name contains text, for Delete all */
    /* The Open File and Save a copy pickers; null when none is open. */
    std::shared_ptr<PickerState> fileDlg;
    std::shared_ptr<PickerState> saveDlg;
    WbnGameEntry saveEntry = {};

    /* ---- Steps ---- */
    void startList(int v, int page);
    void runListRequest(const ListRequest &req);
    void takeListResult();
    void startDetail(const char *key);
    void takeDetailResult();
    void startDownload(const WbnGameEntry &g, const std::string &saveTo);
    void takeDownloadResult();
    void startSuggest(const std::string &text);
    void watch(const WbnGameEntry &g);
    void saveCopy(const WbnGameEntry &g);
    void scanFiles();
    std::vector<int> shownFiles() const;
    void deleteFile(const DeviceFile &f);
    void requestDeleteAll();
    void searchAgain();
    void chooseSort(wbnGsSort order);
    void setNotice(const std::string &text);
    std::string gameLink(const WbnGameEntry &g) const;
    void pasteSearchLink();

    /* ---- Drawing ---- */
    void layoutMetrics();
    bool button(const char *label, ImVec2 size, const ImVec4 *colour = nullptr, bool on = false);
    /* The trash can, rasterised at the device pixels it covers. A row's
     * Delete and the text buttons can want different sizes in one frame,
     * so a few are kept; they go with the dialog. */
    struct TrashIcon { int px; SDL_Texture *tex; };
    std::vector<TrashIcon> trashIcons;
    SDL_Texture *trashTexture(int px);
    void destroyTrashIcons();
    float trashPx() const;
    void drawTrash(ImVec2 centre, float drawPx, ImU32 tint);
    bool trashButton(const char *id, const char *label, ImVec2 size, const ImVec4 *colour);
    float trashButtonWidth(const char *label) const;
    void drawHeader();
    void drawConditions();
    void drawSortRow();
    int  drawChip(int index, wbnGsParam p, bool error);
    void drawList(ListState &L, float height, float width);
    struct ListColumns { float left[WBN_GS_COL_COUNT]; float right; };
    ListColumns listColumns(float left, float right) const;
    void drawColumnHeadings(ListState &L, float height);
    void sortRows(ListState &L);
    bool drawGameRow(const GameRow &row, int index, bool selected, float width);
    void drawPager(ListState &L, bool compact);
    void drawListStates(ListState &L);
    void drawDetails(GameRow &row, bool page);
    void drawWhoElse(ListState &L);
    void drawActions(GameRow &row, bool column);
    void drawCommentForm(GameRow &row);
    void drawDevice();
    void drawFooter();
    void drawHints(bool gamePage);
    void drawEditor();
    wbnGsField firstFreeField() const;
    int  stepper(int value, int lo, int hi, int step);
    void drawSortPopup();
    void drawDeleteConfirm();
    void openEditor(wbnGsField f, int param);
    void handleKeys(ListState *L);
    ListState *currentList() { return view == VIEW_DEVICE ? nullptr : &lists[view]; }
    bool signedIn() const;
};

bool Browser::signedIn() const {
    char tok[256], exp[256];
    gameFrontGetWinbolonetToken(tok, exp);
    return tok[0] != '\0';
}

void Browser::setNotice(const std::string &text) {
    notice = text;
    noticeUntil = SDL_GetTicks() + 4000;
}

/* ---------------------------------------------------------------- requests */

void Browser::startList(int v, int page) {
    if (!httpOk || v == VIEW_DEVICE) return;
    if (page < 1) page = 1;
    ListState &L = lists[v];
    ListRequest req;
    req.view = v;
    req.page = page;
    req.token[0] = '\0';
    req.seq = ++listSeq[v];
    if (v == VIEW_FIND) {
        /* WBN_GS_QUERY_MAX holds the longest search there can be, so this
         * does not fail. */
        char path[WBN_GS_QUERY_MAX + 16];
        int64_t now = (int64_t)time(nullptr);
        wbnGsSlotResolveLastDays(&cond.slot[WBN_GS_DATE_FROM], now);
        L.endedAfter = wbnGsEndedAfter(&cond, now);
        if (!wbnGsSearchPath(&cond, sort, page, PAGE_SIZE, path, sizeof(path))) return;
        req.path = path;
    } else {
        char expiry[256];
        gameFrontGetWinbolonetToken(req.token, expiry);
        if (req.token[0] == '\0') return;
    }
    L.loading = true;
    L.page = page;
    if (listBusy || listDone) {
        /* This one goes when the running one ends. A running request for
         * the same list is no longer wanted: it is stopped, and its answer
         * is dropped by its seq. listDone: a request has ended and its
         * answer has not been taken yet; starting another now would clear
         * that flag and lose the answer, which may be the other list's.
         * takeListResult takes it next frame and then starts this one. */
        if (runningView == v) listCancel = 1;
        pending[v] = req;
        pendingValid[v] = true;
        return;
    }
    runListRequest(req);
}

void Browser::runListRequest(const ListRequest &req) {
    if (listThread.joinable()) listThread.join();
    listCancel = 0;
    listBusy = true;
    listDone = false;
    runningView = req.view;
    listThread = std::thread([this, req]() {
        char *response = nullptr;
        int status;
        int retryAfter = -1;
        if (req.view == VIEW_MINE) {
            /* logs/mine is the player's own list and needs the token. */
            status = winbolonetFetchMyLogs(req.token, req.page, PAGE_SIZE,
                                           &response, &listCancel);
        } else {
            /* games/search takes no token or signature: the answer is the
             * same for everybody. */
            status = wbn_api_get_public_cancellable(req.path.c_str(), &response,
                                                    &listCancel, &retryAfter);
        }
        WbnGsResult res;
        wbnGsParseResponse(status, response, retryAfter, &res);
        free(response);
        {
            std::lock_guard<std::mutex> lock(listMtx);
            wbnGsResultFree(&listResult);
            listResult = res;
            listResultView = req.view;
            listResultSeq = req.seq;
        }
        listDone = true;
        listBusy = false;
    });
}

void Browser::takeListResult() {
    if (!listDone) return;
    listDone = false;
    WbnGsResult res;
    int v;
    unsigned seq;
    {
        std::lock_guard<std::mutex> lock(listMtx);
        res = listResult;
        SDL_memset(&listResult, 0, sizeof(listResult));
        v = listResultView;
        seq = listResultSeq;
    }
    /* The list on screen first. */
    int next = -1;
    if (view <= VIEW_MINE && pendingValid[view]) next = view;
    else if (pendingValid[VIEW_FIND]) next = VIEW_FIND;
    else if (pendingValid[VIEW_MINE]) next = VIEW_MINE;
    if (next >= 0) {
        pendingValid[next] = false;
        runListRequest(pending[next]);
    } else {
        runningView = -1;
    }
    if (v < 0 || v > VIEW_MINE || seq != listSeq[v] ||
        res.kind == WBN_GS_RESULT_CANCELLED) {
        wbnGsResultFree(&res);
        return;
    }
    ListState &L = lists[v];
    L.loading = false;
    L.fetched = true;
    L.warnings.clear();
    if (res.kind == WBN_GS_RESULT_OK) {
        std::string selKey;
        if (L.selected >= 0 && L.selected < (int)L.rows.size()) selKey = L.rows[L.selected].g.key;
        wbnGsKeepEndedAfter(&res, L.endedAfter);
        L.rows.clear();
        L.rowsGen++;
        for (int i = 0; i < res.numGames; i++) {
            GameRow row;
            row.g = res.games[i];
            row.order = i;
            row.detailLoaded = false;
            L.rows.push_back(row);
        }
        L.page = res.page;
        L.total = res.total;
        L.totalPages = res.totalPages;
        L.hasNext = res.hasNext;
        L.capped = res.totalCapped;
        L.maxResults = res.maxResults > 0 ? res.maxResults : WBN_GS_MAX_RESULTS;
        L.hasError = false;
        L.errors.clear();
        L.retryAt = 0;
        for (int i = 0; i < res.numWarnings; i++) L.warnings.push_back(res.warnings[i]);
        L.selected = -1;
        sortRows(L);
        if (selectAfterLoad == 1 && !L.rows.empty()) L.selected = 0;
        else if (selectAfterLoad == 2 && !L.rows.empty()) L.selected = (int)L.rows.size() - 1;
        else if (!selKey.empty()) {
            for (int i = 0; i < (int)L.rows.size(); i++) {
                if (selKey == L.rows[i].g.key) L.selected = i;
            }
        }
        /* A controller starts on the first game, so A opens it. */
        if (L.selected < 0 && (wide || uiShouldUseControllerMode()) && !L.rows.empty()) L.selected = 0;
        if (selectAfterLoad == 0 && gamePageOpen && L.selected < 0) gamePageOpen = false;
        selectAfterLoad = 0;
        focusList = true;
    } else {
        /* The failed search replaces the list: rows from the search
         * before would read as answers to this one. */
        L.hasError = true;
        L.rows.clear();
        L.rowsGen++;
        L.selected = -1;
        L.total = 0;
        L.totalPages = 0;
        L.hasNext = false;
        L.capped = false;
        gamePageOpen = false;
        L.errKind = res.kind;
        L.httpStatus = res.httpStatus;
        L.errMsg = res.error;
        L.errors.assign(res.errors, res.errors + res.numErrors);
        L.retryAt = (res.kind == WBN_GS_RESULT_RATE_LIMITED || res.kind == WBN_GS_RESULT_UNAVAILABLE)
                        ? SDL_GetTicks() + (Uint64)res.retryAfter * 1000 : 0;
        selectAfterLoad = 0;
    }
    wbnGsResultFree(&res);
}

void Browser::startDetail(const char *key) {
    if (detailBusy || !httpOk) return;
    if (detailThread.joinable()) detailThread.join();
    detailCancel = 0;
    detailBusy = true;
    detailDone = false;
    std::string k = key;
    detailThread = std::thread([this, k]() {
        char path[128];
        SDL_snprintf(path, sizeof(path), "logs/%s", k.c_str());
        char *response = nullptr;
        int status = wbn_api_get_cancellable(path, &response, &detailCancel);
        std::vector<LogComment> comments;
        bool ok = false;
        if (status == 200 && response) {
            cJSON *json = cJSON_Parse(response);
            if (json) {
                comments = parseComments(json);
                ok = true;
                cJSON_Delete(json);
            }
        }
        free(response);
        {
            std::lock_guard<std::mutex> lock(detailMtx);
            SDL_strlcpy(detailKey, k.c_str(), sizeof(detailKey));
            detailOk = ok;
            detailComments = std::move(comments);
        }
        detailDone = true;
        detailBusy = false;
    });
}

void Browser::takeDetailResult() {
    if (!detailDone) return;
    detailDone = false;
    std::lock_guard<std::mutex> lock(detailMtx);
    for (ListState &L : lists) {
        for (GameRow &row : L.rows) {
            if (strcmp(row.g.key, detailKey) == 0) {
                /* A failed fetch is marked loaded too, so it is not asked
                 * for again every frame; the comments are left empty. */
                row.detailLoaded = true;
                if (detailOk) row.comments = detailComments;
            }
        }
    }
}

void Browser::startDownload(const WbnGameEntry &g, const std::string &saveTo) {
    /* downloadDone: the last one finished but its bytes have not been
     * taken yet; they would be lost under a new download's. */
    if (downloading || downloadDone || !httpOk) return;
    if (downloadThread.joinable()) downloadThread.join();
    downloadCancel = 0;
    SDL_strlcpy(downloadingKey, g.key, sizeof(downloadingKey));
    failedKey[0] = '\0';
    downloadSaveTo = saveTo;
    downloading = true;
    /* The size the list gave, so the bar means something before curl has
     * the real one. */
    bytesNow = 0;
    bytesTotal = (long long)g.logSize;
    std::string key = g.key;
    downloadThread = std::thread([this, key]() {
        WbnProgressFn progress = [](void *user, int64_t now, int64_t total) {
            Browser *b = (Browser *)user;
            b->bytesNow = (long long)now;
            if (total > 0) b->bytesTotal = (long long)total;
        };
        char apiPath[128];
        SDL_snprintf(apiPath, sizeof(apiPath), "logs/%s/download", key.c_str());
        uint8_t *data = nullptr;
        size_t dataSize = 0;
        int status = wbn_api_download_to_memory_progress(apiPath, &data, &dataSize,
                                                         BROWSER_DOWNLOAD_MAX_BYTES,
                                                         progress, this,
                                                         &downloadCancel);
        bool success = (status == 200 && data && dataSize > 0);
        if (!success) {
            free(data);
            data = nullptr;
            dataSize = 0;
        }
        {
            std::lock_guard<std::mutex> lock(downloadMtx);
            SDL_strlcpy(doneDownload.key, key.c_str(), sizeof(doneDownload.key));
            doneDownload.memoryData = data;
            doneDownload.memorySize = dataSize;
            doneDownload.success = success;
            doneDownload.cancelled = (status == -2);
        }
        downloadDone = true;
        downloading = false;
    });
}

void Browser::takeDownloadResult() {
    if (!downloadDone) return;
    std::lock_guard<std::mutex> lock(downloadMtx);
    downloadDone = false;
    if (!doneDownload.success) {
        if (!doneDownload.cancelled) SDL_strlcpy(failedKey, doneDownload.key, sizeof(failedKey));
        downloadSaveTo.clear();
        return;
    }
    if (!downloadSaveTo.empty()) {
        /* Save a copy: the bytes go where the player chose, and nowhere
         * else. */
        bool ok = SDL_SaveFile(downloadSaveTo.c_str(), doneDownload.memoryData,
                               doneDownload.memorySize);
        setNotice(langGetText(ok ? STR_DLGWBN_SAVED : STR_DLGWBN_SAVE_FAILED));
        downloadSaveTo.clear();
        free(doneDownload.memoryData);
        doneDownload.memoryData = nullptr;
        doneDownload.memorySize = 0;
        return;
    }
    if (running) {
        finalResult.action = WBN_BROWSER_PLAY_MEMORY;
        finalResult.memoryData = doneDownload.memoryData;
        finalResult.memorySize = doneDownload.memorySize;
        running = false;
    } else {
        free(doneDownload.memoryData);
    }
    doneDownload.memoryData = nullptr; /* the caller's now, or freed */
    doneDownload.memorySize = 0;
}

void Browser::watch(const WbnGameEntry &g) {
    if (!g.logAvailable || downloading) return;
    startDownload(g, "");
}

void Browser::saveCopy(const WbnGameEntry &g) {
#if BOLO_MOBILE
    (void)g;
#else
    if (!g.logAvailable || downloading) return;
    saveEntry = g;
    static const SDL_DialogFileFilter filters[] = {
        { "WinBolo", "wbv" },
    };
    saveDlg = std::make_shared<PickerState>();
    /* The map and the day, as a name the player can find again. */
    int y, m, d;
    wbnGsDateFromUnix(wbnGameEntryTime(&g), &y, &m, &d);
    char name[160];
    SDL_snprintf(name, sizeof(name), "%s %04d-%02d-%02d.wbv",
                 g.map[0] ? g.map : g.key, y, m, d);
    for (char *p = name; *p; p++) {
        if (strchr("\\/:*?\"<>|", *p)) *p = '_';
    }
    SDL_ShowSaveFileDialog(pickerCallback, new std::shared_ptr<PickerState>(saveDlg),
                           window, filters, 1, name);
#endif
}

void Browser::startSuggest(const std::string &text) {
    if (suggestBusy || !httpOk) return;
    if (suggestThread.joinable()) suggestThread.join();
    suggestCancel = 0;
    suggestBusy = true;
    suggestFor = text;
    char path[256] = "maps/search?name=";
    wbnGsEncodeAppend(path, sizeof(path), text.c_str());
    std::string p = path;
    suggestThread = std::thread([this, p]() {
        char *response = nullptr;
        int status = wbn_api_get_cancellable(p.c_str(), &response, &suggestCancel);
        std::vector<std::string> names;
        if (status == 200 && response) {
            cJSON *json = cJSON_Parse(response);
            const cJSON *results = json ? cJSON_GetObjectItemCaseSensitive(json, "results") : nullptr;
            const cJSON *it = nullptr;
            if (cJSON_IsArray(results)) {
                cJSON_ArrayForEach(it, results) {
                    const cJSON *nm = cJSON_GetObjectItemCaseSensitive(it, "name");
                    if (!cJSON_IsString(nm) || !nm->valuestring) continue;
                    std::string n = nm->valuestring;
                    /* A file name: the games carry the map's name. */
                    if (n.size() > 4 && SDL_strcasecmp(n.c_str() + n.size() - 4, ".map") == 0)
                        n.resize(n.size() - 4);
                    if (n.empty() || SDL_utf8strlen(n.c_str()) > WBN_GS_MAP_MAX_CHARS) continue;
                    if (std::find(names.begin(), names.end(), n) == names.end()) names.push_back(n);
                    if (names.size() >= 6) break;
                }
            }
            cJSON_Delete(json);
        }
        free(response);
        {
            std::lock_guard<std::mutex> lock(suggestMtx);
            suggestions = names;
        }
        suggestBusy = false;
    });
}

void Browser::searchAgain() {
    lists[VIEW_FIND].selected = -1;
    gamePageOpen = false;
    showWhoElse = false;
    startList(VIEW_FIND, 1);
}

/* One of the server's orders. It takes the place of a heading's. */
void Browser::chooseSort(wbnGsSort order) {
    ListState &L = lists[VIEW_FIND];
    if (L.column != WBN_GS_COL_NONE) {
        L.column = WBN_GS_COL_NONE;
        L.columnDesc = false;
        sortRows(L);
    }
    if (sort != order) {
        sort = order;
        searchAgain();
    }
}

std::string Browser::gameLink(const WbnGameEntry &g) const {
    /* The website's page of a game is its key under /gamelog/; the search
     * answer carries no website addresses. */
    return std::string("https://www.winbolo.net/gamelog/") + g.key;
}

void Browser::pasteSearchLink() {
    char *clip = SDL_GetClipboardText();
    WbnGsConditions read = cond;
    wbnGsSort readSort = sort;
    int skipped = 0;
    int n = 0;
    bool looksLikeSearch = clip && (strstr(clip, "games/search") || strchr(clip, '='));
    if (looksLikeSearch) n = wbnGsParseQuery(clip, &read, &readSort, &skipped);
    SDL_free(clip);
    if (!looksLikeSearch || (n == 0 && skipped > 0)) {
        setNotice(langGetText(STR_DLGWBN_PASTE_NONE));
        return;
    }
    if (n == 0) {
        /* Only an order: the conditions go, as in the link. */
        wbnGsInit(&read);
    }
    cond = read;
    sort = readSort;
    view = VIEW_FIND;
    if (skipped > 0) setNotice(fmt1(STR_DLGWBN_PASTE_SKIPPED, skipped));
    else setNotice(langGetText(STR_DLGWBN_PASTE_DONE));
    searchAgain();
}

/* ---------------------------------------------------------------- files */

void Browser::scanFiles() {
    files.clear();
    filesScanned = true;
    fileSelected = -1;
    const char *prefPath = SDL_GetPrefPath("WinBolo", "WinBolo");
    if (!prefPath) return;
    std::string base = prefPath;
    SDL_free((void *)prefPath);
    struct Dir { std::string path; bool download; } dirs[2] = {
        { base + "wbn_logs/", true },
        { base, false },
    };
    for (const Dir &d : dirs) {
        int count = 0;
        char **names = SDL_GlobDirectory(d.path.c_str(), "*.wbv", SDL_GLOB_CASEINSENSITIVE, &count);
        if (!names) continue;
        for (int i = 0; i < count; i++) {
            if (strchr(names[i], '/') || strchr(names[i], '\\')) continue;
            if (!d.download && strcmp(names[i], LIVE_RECORDING) == 0) continue;
            DeviceFile f;
            f.path = d.path + names[i];
            SDL_PathInfo info;
            if (!SDL_GetPathInfo(f.path.c_str(), &info) || info.type != SDL_PATHTYPE_FILE ||
                info.size == 0) {
                continue;
            }
            f.size = info.size;
            f.modified = info.modify_time;
            f.download = d.download;
            f.name = names[i];
            if (!d.download && strcmp(names[i], LAST_SP_RECORDING) == 0) {
                f.name = langGetText(STR_IOSREC_LAST_ROUND);
            }
            if (d.download) {
                std::string key = f.name.substr(0, f.name.size() - 4);
                if (winbolonetKeyIsValid(key.c_str())) f.key = key;
                f.name = fmtS(STR_DLGWBN_DEV_GAME, key.substr(0, 8).c_str());
                /* The map and time saved beside the download. */
                std::string side = d.path + key + ".json";
                size_t len = 0;
                void *text = SDL_LoadFile(side.c_str(), &len);
                if (text) {
                    cJSON *o = cJSON_Parse((const char *)text);
                    const cJSON *map = o ? cJSON_GetObjectItemCaseSensitive(o, "map") : nullptr;
                    const cJSON *end = o ? cJSON_GetObjectItemCaseSensitive(o, "end_time") : nullptr;
                    if (cJSON_IsString(map) && map->valuestring && map->valuestring[0]) {
                        f.name = map->valuestring;
                        if (cJSON_IsNumber(end) && end->valuedouble > 0) {
                            f.name += "  \xc2\xb7  " + whenText((int64_t)end->valuedouble);
                        }
                    }
                    cJSON_Delete(o);
                    SDL_free(text);
                }
            }
            files.push_back(f);
        }
        SDL_free(names);
    }
    std::sort(files.begin(), files.end(), [](const DeviceFile &a, const DeviceFile &b) {
        return a.modified > b.modified;
    });
}

/* The rows the Name contains box leaves, as indexes into files. */
std::vector<int> Browser::shownFiles() const {
    std::vector<int> out;
    for (int i = 0; i < (int)files.size(); i++) {
        if (fileFilter[0] && !SDL_strcasestr(files[i].name.c_str(), fileFilter)) continue;
        out.push_back(i);
    }
    return out;
}

/* Deletes a recording. One in wbn_logs takes the .json beside it, which an
 * earlier version wrote with the game's map and time. The prefs folder's
 * .json files are settings, not sidecars, so they are left alone there. */
void Browser::deleteFile(const DeviceFile &f) {
    SDL_RemovePath(f.path.c_str());
    if (f.download && f.path.size() > 4) {
        std::string side = f.path.substr(0, f.path.size() - 4) + ".json";
        SDL_PathInfo info;
        if (SDL_GetPathInfo(side.c_str(), &info) && info.type == SDL_PATHTYPE_FILE) {
            SDL_RemovePath(side.c_str());
        }
    }
}

/* ---------------------------------------------------------------- layout */

void Browser::layoutMetrics() {
    E = ImGui::GetFontSize();
    touch = BOLO_MOBILE || uiModeIsSteamDeck() || uiModeIsTablet();
    /* 44 pt on the touch screens; a desktop button keeps the frame's own
     * height, a little more than 1.75 em. */
    btnH = touch ? SDL_max(44.0f * s, ImGui::GetFrameHeight())
                 : SDL_max(1.75f * E, ImGui::GetFrameHeight());
    wide = wbnGsWideLayout(panelW / E, panelH / E);
}

bool Browser::button(const char *label, ImVec2 size, const ImVec4 *colour, bool on) {
    int pushed = 0;
    if (on) {
        ImGui::PushStyleColor(ImGuiCol_Button, COL_BTN_ON);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, COL_BTN_ON);
        pushed = 2;
    } else if (colour) {
        ImVec4 h = *colour;
        h.x += 0.07f; h.y += 0.07f; h.z += 0.07f;
        ImGui::PushStyleColor(ImGuiCol_Button, *colour);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, h);
        pushed = 2;
    }
    if (size.y <= 0.0f) size.y = btnH;
    bool pressed = ImGui::Button(label, size);
    imguiHandOnHover();
    ImGui::PopStyleColor(pushed);
    return pressed;
}

/* The trash can as a white mask `px` device pixels square, made on first
 * use. Drawn at exactly that many pixels, so the renderer never scales it
 * and its edges stay sharp. */
SDL_Texture *Browser::trashTexture(int px) {
    for (const TrashIcon &t : trashIcons) {
        if (t.px == px) return t.tex;
    }
    SDL_Texture *tex = nullptr;
    /* The game runs from its own folder; the Log Viewer may not, so the
     * folder it was started from is tried next, as the stars are. */
    static const char *const TRASH_SVG = "data/ui/trash.svg";
    SDL_Surface *surf = imguiRasterizeSvgSurface(TRASH_SVG, px, true);
    const char *base = SDL_GetBasePath();
    if (!surf && base) {
        char full[FILENAME_MAX];
        SDL_snprintf(full, sizeof(full), "%s%s", base, TRASH_SVG);
        surf = imguiRasterizeSvgSurface(full, px, true);
    }
    if (surf) {
        tex = SDL_CreateTextureFromSurface(renderer, surf);
        SDL_DestroySurface(surf);
    }
    /* Kept when the load failed too, so a missing file is not read again
     * every frame. */
    trashIcons.push_back(TrashIcon{px, tex});
    return tex;
}

void Browser::destroyTrashIcons() {
    for (TrashIcon &t : trashIcons) {
        if (t.tex) SDL_DestroyTexture(t.tex);
    }
    trashIcons.clear();
}

/* The icon's size beside a word: a little over the text's height. */
float Browser::trashPx() const {
    return E * 1.1f;
}

/* The trash can as a `drawPx` square centred on `centre`, its size and
 * corner on whole device pixels. */
void Browser::drawTrash(ImVec2 centre, float drawPx, ImU32 tint) {
    float k = ImGui::GetIO().DisplayFramebufferScale.x;
    if (k <= 0.0f) k = 1.0f;
    int px = (int)std::floor(0.5f + drawPx * k);
    if (px < 4) px = 4;
    if (px > 256) px = 256;
    SDL_Texture *tex = trashTexture(px);
    if (!tex) return;
    const float sz = (float)px / k;
    const ImVec2 p0(std::floor(0.5f + (centre.x - sz * 0.5f) * k) / k,
                    std::floor(0.5f + (centre.y - sz * 0.5f) * k) / k);
    ImGui::GetWindowDrawList()->AddImage((ImTextureID)tex, p0, ImVec2(p0.x + sz, p0.y + sz),
                                         ImVec2(0, 0), ImVec2(1, 1), tint);
}

/* A button that deletes: the trash can and then `label`, or the trash can
 * alone when `label` is null. `id` names the button for ImGui; the icon and
 * the word are drawn over it, centred together, in the text colour, so they
 * fade with the button when it is disabled. */
bool Browser::trashButton(const char *id, const char *label, ImVec2 size, const ImVec4 *colour) {
    bool pressed = button(id, size, colour);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
    const float midY = (a.y + b.y) * 0.5f;
    if (!label) {
        drawTrash(ImVec2((a.x + b.x) * 0.5f, midY), E * 1.3f, col);
        return pressed;
    }
    const float icon = trashPx(), gap = E * 0.4f;
    const ImVec2 ts = ImGui::CalcTextSize(label);
    float x = (a.x + b.x - (icon + gap + ts.x)) * 0.5f;
    if (x < a.x + E * 0.3f) x = a.x + E * 0.3f;
    drawTrash(ImVec2(x + icon * 0.5f, midY), icon, col);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(a, b, true);
    dl->AddText(ImVec2(x + icon + gap, std::floor(0.5f + midY - ts.y * 0.5f)), col, label);
    dl->PopClipRect();
    return pressed;
}

/* The width trashButton needs to show `label` with the icon before it. */
float Browser::trashButtonWidth(const char *label) const {
    return trashPx() + E * 0.4f + ImGui::CalcTextSize(label).x + E * 1.2f;
}

/* ---------------------------------------------------------------- header */

void Browser::drawHeader() {
    const char *title = langGetText(STR_DLGWBN_GAMELOGS);
    bool showTitle = wide || panelH / E >= 24.0f;
    float y0 = ImGui::GetCursorPosY();
    if (showTitle) {
        ImGui::SetCursorPosY(y0 + (btnH - ImGui::GetFontSize() * 1.25f) * 0.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, COL_TITLE);
        ImGui::SetWindowFontScale(1.25f);
        ImGui::TextUnformatted(title);
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopStyleColor();
        ImGui::SameLine(0, E * 1.2f);
        ImGui::SetCursorPosY(y0);
    }
    static const langid viewIds[VIEW_COUNT] = {
        STR_DLGWBN_VIEW_FIND, STR_DLGWBN_VIEW_MINE, STR_DLGWBN_VIEW_DEVICE,
    };
    /* Each SameLine goes back to the title's text line, so the buttons
     * are put back on the top of the row. */
    for (int v = 0; v < VIEW_COUNT; v++) {
        if (v > 0) {
            ImGui::SameLine();
            ImGui::SetCursorPosY(y0);
        }
        const char *lbl = langGetText(viewIds[v]);
        float w = ImGui::CalcTextSize(lbl).x + E * 1.2f;
        if (button(lbl, ImVec2(w, btnH), &COL_BTN_PLAIN, view == v)) {
#if BOLO_MOBILE
            if (v == VIEW_DEVICE) {
                /* The phone's recordings screen lists and plays them. */
                if (running) {
                    finalResult.action = WBN_BROWSER_OPEN_LOCAL;
                    running = false;
                }
                continue;
            }
#endif
            view = (View)v;
            gamePageOpen = false;
            showCommentForm = false;
            if (v == VIEW_MINE && !lists[VIEW_MINE].fetched && !lists[VIEW_MINE].loading &&
                signedIn()) {
                startList(VIEW_MINE, 1);
            }
            if (v == VIEW_DEVICE && !filesScanned) scanFiles();
        }
    }
    /* On a narrow window the order is up here, as on the phone. */
    if (!wide && view == VIEW_FIND && !showTitle) {
        std::string lbl = fmtS(STR_DLGWBN_SORT_FMT, sortLabel(sort));
        ImGui::SameLine();
        ImGui::SetCursorPosY(y0);
        if (button(lbl.c_str(), ImVec2(ImGui::CalcTextSize(lbl.c_str()).x + E * 1.2f, btnH),
                   &COL_BTN_PLAIN)) {
            sortPopupRequest = true;
        }
    }
    /* The close X, as tall as the buttons. */
    ImGui::SameLine();
    ImGui::SetCursorPosY(y0);
    float xW = btnH;
    float right = ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - xW;
    if (ImGui::GetCursorPosX() < right) ImGui::SetCursorPosX(right);
    ImGui::PushID("close");
    if (ImGui::InvisibleButton("##x", ImVec2(xW, btnH))) running = false;
    imguiHandOnHover();
    {
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        if (ImGui::IsItemHovered()) dl->AddRectFilled(a, b, col32(COL_BTN_PLAIN), E * 0.3f);
        ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        float r = E * 0.38f;
        dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), col32(COL_TEXT), 2.0f);
        dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), col32(COL_TEXT), 2.0f);
    }
    ImGui::PopID();
    ImGui::Separator();
}

/* A condition as a pill: the body opens it in the editor, the cross
 * removes it. Returns 1 for the body, 2 for the cross. */
int Browser::drawChip(int index, wbnGsParam p, bool error) {
    std::string prefix = chipPrefix(cond, p);
    std::string value = chipValue(cond, p);
    float h = touch ? btnH : SDL_max(ImGui::GetFrameHeight(), 1.6f * E);
    float padX = E * 0.6f;
    float xW = h * 0.9f;
    float prefixW = ImGui::CalcTextSize(prefix.c_str()).x;
    float spaceW = ImGui::CalcTextSize(" ").x;
    float valueW = value.empty() ? 0.0f : boldWidth(value.c_str());
    float bodyW = padX + prefixW + (value.empty() ? 0.0f : spaceW + valueW);
    float maxW = ImGui::GetContentRegionAvail().x - xW;
    if (bodyW > maxW && maxW > E * 6) bodyW = maxW;

    int result = 0;
    ImGui::PushID(index);
    ImVec2 start = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##chip", ImVec2(bodyW, h))) result = 1;
    imguiHandOnHover();
    bool bodyHover = ImGui::IsItemHovered();
    bool bodyFocus = ImGui::IsItemFocused();
    ImGui::SameLine(0, 0);
    if (ImGui::InvisibleButton("##x", ImVec2(xW, h))) result = 2;
    imguiHandOnHover();
    imguiHelpTooltip(langGetText(STR_DLGWBN_CHIP_REMOVE_TIP));
    bool xHover = ImGui::IsItemHovered();
    bool xFocus = ImGui::IsItemFocused();
    ImGui::PopID();
    /* Delete removes the condition the keyboard is on. */
    if ((bodyFocus || xFocus) && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) result = 2;

    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 end(start.x + bodyW + xW, start.y + h);
    ImVec4 bg = COL_CHIP;
    if (bodyHover || xHover) { bg.x += 0.05f; bg.y += 0.05f; bg.z += 0.05f; }
    dl->AddRectFilled(start, end, col32(bg), h * 0.5f);
    dl->AddRect(start, end, col32(error ? COL_ERROR : COL_CHIP_EDGE), h * 0.5f, 0, error ? 2.0f : 1.0f);
    float ty = start.y + (h - E) * 0.5f;
    dl->PushClipRect(start, ImVec2(start.x + bodyW, end.y), true);
    dl->AddText(ImVec2(start.x + padX, ty), col32(COL_DIM), prefix.c_str());
    if (!value.empty()) {
        drawBold(dl, ImVec2(start.x + padX + prefixW + spaceW, ty), col32(COL_TEXT), value.c_str());
    }
    dl->PopClipRect();
    ImVec2 xc(start.x + bodyW + xW * 0.45f, start.y + h * 0.5f);
    float r = E * 0.27f;
    ImU32 xcol = col32(xHover ? COL_ERROR : COL_TEXT);
    dl->AddLine(ImVec2(xc.x - r, xc.y - r), ImVec2(xc.x + r, xc.y + r), xcol, 1.8f);
    dl->AddLine(ImVec2(xc.x - r, xc.y + r), ImVec2(xc.x + r, xc.y - r), xcol, 1.8f);
    return result;
}

void Browser::drawConditions() {
    ListState &L = lists[VIEW_FIND];
    float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
    if (wide) {
        float h = touch ? btnH : SDL_max(ImGui::GetFrameHeight(), 1.6f * E);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (h - E) * 0.5f);
        ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_GAMES_WHERE));
        ImGui::SameLine();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - (h - E) * 0.5f);
    }
    wbnGsParam order[WBN_GS_PARAM_COUNT];
    int n = wbnGsOrdered(&cond, order);
    int removeParam = -1;
    for (int i = 0; i < n; i++) {
        wbnGsParam p = order[i];
        bool error = false;
        if (L.hasError && L.errKind == WBN_GS_RESULT_BAD_REQUEST) {
            for (const WbnGsParamError &pe : L.errors) {
                if (strcmp(pe.parameter, wbnGsParamName(p)) == 0) error = true;
            }
        }
        /* Wrap before a chip that would run past the edge. */
        std::string pre = chipPrefix(cond, p);
        std::string val = chipValue(cond, p);
        float w = E * 0.6f + ImGui::CalcTextSize(pre.c_str()).x + E * 0.4f +
                  boldWidth(val.c_str()) + btnH;
        if (i > 0 || wide) {
            ImGui::SameLine();
            if (ImGui::GetCursorScreenPos().x + w > right) ImGui::NewLine();
        }
        int r = drawChip(i, p, error);
        if (r == 1) openEditor(wbnGsParamField(p), p);
        if (r == 2) removeParam = p;
    }
    /* + Add condition, and Clear all. */
    const char *addLbl = langGetText(wide ? STR_DLGWBN_ADD_CONDITION : STR_DLGWBN_ADD_SHORT);
    std::string add = std::string("+ ") + addLbl;
    float addW = ImGui::CalcTextSize(add.c_str()).x + E * 1.2f;
    float chipH = touch ? btnH : SDL_max(ImGui::GetFrameHeight(), 1.6f * E);
    if (n > 0 || wide) {
        ImGui::SameLine();
        if (ImGui::GetCursorScreenPos().x + addW > right) ImGui::NewLine();
    }
    bool full = wbnGsCount(&cond) >= WBN_GS_MAX_CONDITIONS;
    if (full) ImGui::BeginDisabled();
    if (button(add.c_str(), ImVec2(addW, chipH), &COL_BTN)) openEditor(firstFreeField(), -1);
    if (full) ImGui::EndDisabled();
    if (full) imguiHelpTooltip(langGetText(STR_DLGWBN_MAX_CONDITIONS));
    /* The Interesting preset. Lit while it is the search; pressing it then
     * clears it. */
    {
        bool on = wbnGsIsInteresting(&cond);
        const char *lbl = langGetText(STR_DLGWBN_PRESET_INTERESTING);
        float w = ImGui::CalcTextSize(lbl).x + E * 1.2f;
        ImGui::SameLine();
        if (ImGui::GetCursorScreenPos().x + w > right) ImGui::NewLine();
        if (button(lbl, ImVec2(w, chipH), &COL_BTN_PLAIN, on)) {
            if (on) wbnGsInit(&cond);
            else wbnGsPresetInteresting(&cond, (int64_t)time(nullptr));
            searchAgain();
        }
        imguiHelpTooltip(langGetText(STR_DLGWBN_PRESET_INTERESTING_TIP));
    }
    if (n > 0 && wide) {
        const char *clr = langGetText(STR_DLGWBN_CLEAR_ALL);
        float cw = ImGui::CalcTextSize(clr).x + E * 1.2f;
        ImGui::SameLine();
        if (ImGui::GetCursorScreenPos().x + cw > right) ImGui::NewLine();
        if (button(clr, ImVec2(cw, chipH), &COL_BTN_PLAIN)) {
            wbnGsInit(&cond);
            searchAgain();
        }
    }
    if (removeParam >= 0) {
        wbnGsRemove(&cond, (wbnGsParam)removeParam);
        searchAgain();
    }
}

void Browser::drawSortRow() {
    ListState &L = lists[VIEW_FIND];
    float h = touch ? btnH : SDL_max(ImGui::GetFrameHeight(), 1.5f * E);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (h - E) * 0.5f);
    ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_SORT));
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - (h - E) * 0.5f);
    for (int i = 0; i < WBN_GS_SORT_COUNT; i++) {
        if (i > 0) ImGui::SameLine();
        const char *lbl = sortLabel((wbnGsSort)i);
        ImGui::PushID(i);
        if (button(lbl, ImVec2(ImGui::CalcTextSize(lbl).x + E, h), &COL_BTN_PLAIN, sort == i)) {
            chooseSort((wbnGsSort)i);
        }
        ImGui::PopID();
    }
    /* "137 games · 26–50 shown" at the right. */
    std::string info;
    if (L.fetched && !L.hasError) {
        info = fmt1(L.total == 1 ? STR_DLGWBN_GAMES_ONE : STR_DLGWBN_GAMES_FMT, L.total);
        if (!L.rows.empty()) {
            MessageArgs a = {};
            a.number = (L.page - 1) * PAGE_SIZE + 1;
            a.number2 = (L.page - 1) * PAGE_SIZE + (int)L.rows.size();
            info += "  \xc2\xb7  ";
            info += langGetTextFmt(STR_DLGWBN_SHOWN_FMT, &a);
        }
    }
    float iw = ImGui::CalcTextSize(info.c_str()).x;
    ImGui::SameLine();
    float x = ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - iw;
    if (ImGui::GetCursorPosX() < x) ImGui::SetCursorPosX(x);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (h - E) * 0.5f);
    ImGui::TextColored(COL_DIM, "%s", info.c_str());
}

/* ---------------------------------------------------------------- list */

bool Browser::drawGameRow(const GameRow &row, int index, bool selected, float width) {
    const WbnGameEntry &g = row.g;
    const float lineH = ImGui::GetTextLineHeight();
    const float padY = E * 0.3f;
    float rowH = lineH * 2.0f + padY * 2.0f + E * 0.15f;
    if (touch && rowH < 44.0f * s) rowH = 44.0f * s;
    ImGui::PushID(index);
    ImGui::PushStyleColor(ImGuiCol_Header, COL_ROW_SEL);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.20f, 0.23f, 0.28f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, COL_ROW_SEL);
    bool clicked = ImGui::Selectable("##row", selected, ImGuiSelectableFlags_None, ImVec2(width, rowH));
    ImGui::PopStyleColor(3);
    imguiHandOnHover();
    bool tipDue = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
    ImGui::PopID();

    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, b.y), col32(ImVec4(1, 1, 1, 0.06f)));
    const ListColumns cols = listColumns(a.x, b.x);
    float x0 = a.x + E * 0.4f;
    float y1 = a.y + padY;
    float y2 = y1 + lineH + E * 0.15f;
    dl->PushClipRect(a, b, true);

    /* The map's column. Line 1: replay mark, map, type. */
    float markR = E * 0.42f;
    if (g.logAvailable) drawReplayMark(dl, ImVec2(x0 + markR, y1 + lineH * 0.5f), markR, col32(COL_REPLAY));
    const float textX = x0 + markR * 2.0f + E * 0.4f;
    const float textEnd = cols.left[WBN_GS_COL_PLAYERS] - E * 0.5f;
    float x = textX;
    dl->PushClipRect(ImVec2(x, a.y), ImVec2(textEnd, b.y), true);
    drawBold(dl, ImVec2(x, y1), col32(COL_TEXT), g.map);
    x += boldWidth(g.map) + E * 0.6f;
    dl->AddText(ImVec2(x, y1), col32(COL_DIM), g.gameType);

    /* Line 2: players, the matched ones picked out, then the guests. Names
     * that do not fit end in an ellipsis, and the guest count is shown only
     * when it fits whole. */
    float px = textX;
    std::string guestText = (g.numNames > 0 && g.guests > 0) ? fmt1(STR_DLGWBN_GUESTS_FMT, g.guests) : std::string();
    float guestW = guestText.empty() ? 0.0f : E * 0.6f + ImGui::CalcTextSize(guestText.c_str()).x;
    const float ellW = ImGui::CalcTextSize("\xe2\x80\xa6").x;
    bool cut = false;
    for (int i = 0; i < g.numNames; i++) {
        const char *nm = g.players[i];
        bool m = wbnGameEntryMatched(&g, nm);
        float nw = m ? boldWidth(nm) : ImGui::CalcTextSize(nm).x;
        bool last = (i + 1 == g.numNames);
        float need = nw + (last ? guestW : ellW + ImGui::CalcTextSize(", ").x);
        if (px + need > textEnd && !(last && px + nw <= textEnd)) {
            dl->AddText(ImVec2(px, y2), col32(COL_DIM), "\xe2\x80\xa6");
            cut = true;
            break;
        }
        if (m) {
            drawBold(dl, ImVec2(px, y2), col32(COL_MATCH), nm);
            px += boldWidth(nm);
        } else {
            dl->AddText(ImVec2(px, y2), col32(COL_TEXT), nm);
            px += ImGui::CalcTextSize(nm).x;
        }
        if (i + 1 < g.numNames) {
            dl->AddText(ImVec2(px, y2), col32(COL_DIM), ",");
            px += ImGui::CalcTextSize(", ").x;
        }
    }
    if (!guestText.empty() && !cut && px + guestW <= textEnd) {
        dl->AddText(ImVec2(px + E * 0.6f, y2), col32(COL_DIM), guestText.c_str());
    }
    dl->PopClipRect();

    /* How many played. */
    int played = wbnGameEntryPlayers(&g);
    if (played > 0) {
        char num[16];
        SDL_snprintf(num, sizeof(num), "%d", played);
        dl->AddText(ImVec2(cols.left[WBN_GS_COL_PLAYERS], y1), col32(COL_TEXT), num);
    }

    /* The length, and the rating of a rated game under it. */
    float lx = cols.left[WBN_GS_COL_LENGTH];
    dl->PushClipRect(ImVec2(lx, a.y), ImVec2(cols.left[WBN_GS_COL_ENDED] - E * 0.3f, b.y), true);
    dl->AddText(ImVec2(lx, y1), col32(COL_TEXT), lengthText(g).c_str());
    if (g.numRatings > 0) {
        char rating[16];
        SDL_snprintf(rating, sizeof(rating), "%.1f", g.rating);
        drawStar(dl, ImVec2(lx + E * 0.4f, y2 + lineH * 0.5f), E * 0.42f, col32(COL_STAR));
        dl->AddText(ImVec2(lx + E * 1.0f, y2), col32(COL_DIM), rating);
    }
    dl->PopClipRect();

    /* How long ago it ended. The date and time are in its tooltip. */
    float ex = cols.left[WBN_GS_COL_ENDED];
    int64_t ended = wbnGameEntryTime(&g);
    dl->AddText(ImVec2(ex, y1), col32(ended > 0 ? COL_TEXT : COL_DIM), agoText(ended).c_str());
    if (tipDue && ended > 0 && ImGui::GetIO().MousePos.x >= ex) {
        ImGui::SetTooltip("%s", localWhenText(ended).c_str());
    }
    dl->PopClipRect();
    return clicked;
}

/* Where each column of the list starts, in a row from left to right. */
Browser::ListColumns Browser::listColumns(float left, float right) const {
    const float pad = E * 1.3f;   /* the gap, with room for the arrow */
    auto wide1 = [&](langid id, float least) {
        return SDL_max(least, ImGui::CalcTextSize(langGetText(id)).x + pad);
    };
    ListColumns c;
    c.right = right;
    /* The widest ages, in the language that is set. */
    float ago = SDL_max(ImGui::CalcTextSize(fmt1(STR_DLGWBN_AGO_DAYS_FMT, 29).c_str()).x,
                        SDL_max(ImGui::CalcTextSize(fmt1(STR_DLGWBN_AGO_MIN_FMT, 59).c_str()).x,
                                ImGui::CalcTextSize(langGetText(STR_DLGWBN_AGO_JUST_NOW)).x));
    c.left[WBN_GS_COL_ENDED] = right - wide1(STR_DLGWBN_COL_PLAYED, ago + E * 0.6f);
    c.left[WBN_GS_COL_LENGTH] = c.left[WBN_GS_COL_ENDED] -
        wide1(STR_DLGWBN_F_LENGTH, ImGui::CalcTextSize("10 h 00 min").x + E * 0.6f);
    c.left[WBN_GS_COL_PLAYERS] = c.left[WBN_GS_COL_LENGTH] - wide1(STR_DLGWBN_F_PLAYERS, E * 3.0f);
    c.left[WBN_GS_COL_MAP] = left;
    return c;
}

/* Puts the loaded rows in the order of the chosen column, or back in the
 * server's. The chosen game stays chosen. */
void Browser::sortRows(ListState &L) {
    std::string selKey;
    if (L.selected >= 0 && L.selected < (int)L.rows.size()) selKey = L.rows[L.selected].g.key;
    std::sort(L.rows.begin(), L.rows.end(), [&L](const GameRow &a, const GameRow &b) {
        int r = wbnGsCompareGames(&a.g, &b.g, L.column, L.columnDesc);
        return r != 0 ? r < 0 : a.order < b.order;
    });
    if (selKey.empty()) return;
    for (int i = 0; i < (int)L.rows.size(); i++) {
        if (selKey == L.rows[i].g.key) L.selected = i;
    }
}

/* The headings over the list. Pressing one sorts the games on the page. */
void Browser::drawColumnHeadings(ListState &L, float height) {
    static const struct { wbnGsColumn col; langid label; } heads[] = {
        { WBN_GS_COL_MAP,     STR_DLGWBN_F_MAP },
        { WBN_GS_COL_PLAYERS, STR_DLGWBN_F_PLAYERS },
        { WBN_GS_COL_LENGTH,  STR_DLGWBN_F_LENGTH },
        { WBN_GS_COL_ENDED,   STR_DLGWBN_COL_PLAYED },
    };
    const int n = (int)SDL_arraysize(heads);
    ImVec2 start = ImGui::GetCursorScreenPos();
    const ListColumns cols = listColumns(rowsLeft, rowsRight);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < n; i++) {
        float x = cols.left[heads[i].col] - (i > 0 ? E * 0.3f : 0.0f);
        float end = i + 1 < n ? cols.left[heads[i + 1].col] - E * 0.3f : cols.right;
        if (end - x < 1.0f) continue;
        ImGui::SetCursorScreenPos(ImVec2(x, start.y));
        ImGui::PushID(i);
        bool pressed = ImGui::InvisibleButton("##head", ImVec2(end - x, height));
        ImGui::PopID();
        imguiHandOnHover();
        bool lit = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        imguiHelpTooltip(langGetText(STR_DLGWBN_COL_TIP));
        bool on = L.column == heads[i].col;
        if (lit) dl->AddRectFilled(ImVec2(x, start.y), ImVec2(end, start.y + height), col32(COL_BTN_PLAIN), E * 0.2f);
        const char *lbl = langGetText(heads[i].label);
        float tx = x + (i > 0 ? E * 0.3f : E * 0.4f);
        ImU32 tint = col32(on || lit ? COL_TEXT : COL_DIM);
        dl->PushClipRect(ImVec2(x, start.y), ImVec2(end, start.y + height), true);
        dl->AddText(ImVec2(tx, start.y + (height - E) * 0.5f), tint, lbl);
        if (on) {
            ImVec2 c(tx + ImGui::CalcTextSize(lbl).x + E * 0.55f, start.y + height * 0.5f);
            float r = E * 0.26f, up = L.columnDesc ? 1.0f : -1.0f;
            /* ImGui wants the corners clockwise. */
            ImVec2 l(c.x - r, c.y - up * r * 0.7f), q(c.x + r, c.y - up * r * 0.7f), tip(c.x, c.y + up * r * 0.9f);
            if (L.columnDesc) dl->AddTriangleFilled(l, q, tip, tint);
            else dl->AddTriangleFilled(l, tip, q, tint);
        }
        dl->PopClipRect();
        if (pressed) {
            wbnGsColumnPressed(heads[i].col, &L.column, &L.columnDesc);
            sortRows(L);
        }
    }
    ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + height));
    ImGui::Dummy(ImVec2(0, 0));
}

void Browser::drawList(ListState &L, float height, float width) {
    if (!L.rows.empty()) {
        float headH = touch ? btnH : SDL_max(ImGui::GetFrameHeight(), 1.5f * E);
        float top = ImGui::GetCursorPosY();
        if (rowsRight <= rowsLeft) {
            /* No rows drawn yet: the list box without its scroll bar. */
            rowsLeft = ImGui::GetCursorScreenPos().x + ImGui::GetStyle().WindowPadding.x;
            rowsRight = ImGui::GetCursorScreenPos().x +
                        (width > 0 ? width : ImGui::GetContentRegionAvail().x) - ImGui::GetStyle().WindowPadding.x;
        }
        drawColumnHeadings(L, headH);
        height -= ImGui::GetCursorPosY() - top;
    }
    ImGui::BeginChild("##ListBox", ImVec2(width, height), ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
    bool dim = L.loading;
    if (dim) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.45f);
    float rowW = ImGui::GetContentRegionAvail().x;
    /* The headings over the list line up with the rows of the frame before,
     * which a scroll bar makes narrower. */
    rowsLeft = ImGui::GetCursorScreenPos().x;
    rowsRight = rowsLeft + rowW;
    rowFocused = false;
    pageFocusKey.clear();   /* the next game page opened takes the focus again */
    for (int i = 0; i < (int)L.rows.size(); i++) {
        bool sel = (L.selected == i);
        if (sel && focusList && !dim) {
            /* After a page loads, the controller is put on the chosen row. */
            ImGui::SetKeyboardFocusHere();
            ImGui::SetScrollHereY(0.5f);
            focusList = false;
        }
        bool clicked = drawGameRow(L.rows[i], i, sel, rowW);
        if (ImGui::IsItemFocused()) rowFocused = true;
        if (dim) continue;
        if (clicked) {
            L.selected = i;
            showCommentForm = false;
            commentError.clear();
            commentPosted = false;
            if (!wide) {
                gamePageOpen = true;
                showWhoElse = false;
            }
        } else if (wide && ImGui::IsItemFocused() && L.selected != i &&
                   !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            /* The keys and the D-pad choose as they move. */
            L.selected = i;
            showCommentForm = false;
        }
    }
    if (focusList && L.rows.empty()) focusList = false;
    if (dim) ImGui::PopStyleVar();
    /* Right stick scrolls the list. */
    float sdx, sdy;
    if (inputGamepadGetScrollDirection(&sdx, &sdy)) {
        ImGui::SetScrollY(ImGui::GetScrollY() + sdy * ImGui::GetTextLineHeight());
    }
    ImGui::EndChild();
}

void Browser::drawListStates(ListState &L) {
    /* Drawn over the list box, centred. */
    ImVec2 boxMin = ImGui::GetItemRectMin(), boxMax = ImGui::GetItemRectMax();
    auto centreText = [&](const char *t, const ImVec4 &c) {
        float w = ImGui::CalcTextSize(t).x;
        float avail = boxMax.x - boxMin.x;
        if (w < avail) ImGui::SetCursorScreenPos(ImVec2(boxMin.x + (avail - w) * 0.5f, ImGui::GetCursorScreenPos().y));
        else ImGui::SetCursorScreenPos(ImVec2(boxMin.x + E, ImGui::GetCursorScreenPos().y));
        ImGui::PushTextWrapPos(boxMax.x - E);
        ImGui::TextColored(c, "%s", t);
        ImGui::PopTextWrapPos();
    };
    auto centreButtons = [&](std::vector<std::pair<std::string, int>> &btns) -> int {
        float total = 0;
        for (auto &bt : btns) total += ImGui::CalcTextSize(bt.first.c_str()).x + E * 1.4f + ImGui::GetStyle().ItemSpacing.x;
        float avail = boxMax.x - boxMin.x;
        ImGui::SetCursorScreenPos(ImVec2(boxMin.x + SDL_max(E, (avail - total) * 0.5f), ImGui::GetCursorScreenPos().y));
        int hit = -1;
        for (size_t i = 0; i < btns.size(); i++) {
            if (i > 0) ImGui::SameLine();
            ImGui::PushID((int)i);
            if (button(btns[i].first.c_str(), ImVec2(ImGui::CalcTextSize(btns[i].first.c_str()).x + E * 1.4f, btnH),
                       i == 0 ? &COL_BTN : &COL_BTN_PLAIN)) {
                hit = btns[i].second;
            }
            ImGui::PopID();
        }
        return hit;
    };

    ImVec2 saved = ImGui::GetCursorScreenPos();
    float midY = (boxMin.y + boxMax.y) * 0.5f;

    if (L.loading) {
        /* Spinner over the dimmed rows, with Cancel. */
        float r = E * 1.0f;
        ImVec2 c((boxMin.x + boxMax.x) * 0.5f, midY - E * 2.2f);
        imguiDrawSpinningShield(ImGui::GetWindowDrawList(), c, r * 0.8f, r,
                                (float)ImGui::GetTime() * 3.0f, col32(COL_MATCH), true);
        ImGui::SetCursorScreenPos(ImVec2(boxMin.x, midY - E * 0.8f));
        centreText(langGetText(STR_DLGWBN_SEARCHING), COL_TEXT);
        std::vector<std::pair<std::string, int>> btns = { { langGetText(STR_CANCEL), 1 } };
        ImGui::SetCursorScreenPos(ImVec2(boxMin.x, ImGui::GetCursorScreenPos().y + E * 0.3f));
        if (centreButtons(btns) == 1) {
            if (runningView == view) listCancel = 1;
            if (view <= VIEW_MINE) pendingValid[view] = false;
            L.loading = false;
            listSeq[view]++;   /* its answer is not wanted */
        }
        ImGui::SetCursorScreenPos(saved);
        return;
    }

    if (L.hasError) {
        ImGui::SetCursorScreenPos(ImVec2(boxMin.x, midY - E * 3.0f));
        std::string head, detail;
        bool canRetry = true;
        switch (L.errKind) {
        case WBN_GS_RESULT_BAD_REQUEST:
            head = langGetText(STR_DLGWBN_ERR_BAD);
            break;
        case WBN_GS_RESULT_RATE_LIMITED: {
            Uint64 now = SDL_GetTicks();
            int left = L.retryAt > now ? (int)((L.retryAt - now + 999) / 1000) : 0;
            head = langGetText(STR_DLGWBN_ERR_BUSY);
            detail = fmt1(STR_DLGWBN_ERR_WAIT_FMT, left);
            canRetry = left == 0;
            break;
        }
        case WBN_GS_RESULT_UNAVAILABLE: {
            Uint64 now = SDL_GetTicks();
            int left = L.retryAt > now ? (int)((L.retryAt - now + 999) / 1000) : 0;
            head = langGetText(STR_DLGWBN_ERR_UNAVAILABLE);
            if (left > 0) detail = fmt1(STR_DLGWBN_ERR_WAIT_FMT, left);
            canRetry = left == 0;
            break;
        }
        case WBN_GS_RESULT_NETWORK:
            head = langGetText(STR_DLGWBN_ERR_NOREACH);
            break;
        default:
            head = langGetText(STR_DLGWBN_ERR_NOREACH);
            break;
        }
        centreText(head.c_str(), COL_ERROR);
        if (L.errKind == WBN_GS_RESULT_BAD_REQUEST) {
            /* Each problem the server named, as it worded it. */
            for (const WbnGsParamError &pe : L.errors) centreText(pe.message, COL_TEXT);
            if (L.errors.empty() && !L.errMsg.empty()) centreText(L.errMsg.c_str(), COL_TEXT);
        } else {
            /* A busy or switched-off server says what the heading says,
             * so its own words are shown only for other failures. */
            bool own = !L.errMsg.empty() && L.errKind != WBN_GS_RESULT_RATE_LIMITED &&
                       L.errKind != WBN_GS_RESULT_UNAVAILABLE;
            std::string line = own ? L.errMsg : langGetText(STR_DLGWBN_ERR_KEPT);
            if (L.httpStatus > 0) line += "  " + fmt1(STR_DLGWBN_ERR_HTTP_FMT, L.httpStatus);
            centreText(line.c_str(), COL_DIM);
            if (own) centreText(langGetText(STR_DLGWBN_ERR_KEPT), COL_DIM);
        }
        if (!detail.empty()) centreText(detail.c_str(), COL_WARN);
        ImGui::SetCursorScreenPos(ImVec2(boxMin.x, ImGui::GetCursorScreenPos().y + E * 0.4f));
        std::vector<std::pair<std::string, int>> btns;
        if (L.errKind != WBN_GS_RESULT_BAD_REQUEST) btns.push_back({ langGetText(STR_DLGWBN_TRY_AGAIN), 1 });
#if !BOLO_MOBILE
        btns.push_back({ langGetText(STR_DLGWBN_DEVICE_GAMES), 2 });
#endif
        if (!canRetry && !btns.empty() && btns[0].second == 1) ImGui::BeginDisabled();
        int hit = btns.empty() ? -1 : centreButtons(btns);
        if (!canRetry && !btns.empty() && btns[0].second == 1) ImGui::EndDisabled();
        if (hit == 1) startList(view, L.page);
        if (hit == 2) {
            view = VIEW_DEVICE;
            if (!filesScanned) scanFiles();
        }
        ImGui::SetCursorScreenPos(saved);
        return;
    }

    if (L.fetched && L.rows.empty()) {
        ImGui::SetCursorScreenPos(ImVec2(boxMin.x, midY - E * 2.0f));
        if (view == VIEW_MINE) {
            centreText(langGetText(STR_DLGWBN_MYGAMES_NONE), COL_TEXT);
        } else if (L.page > 1 && L.total > 0) {
            /* Past the last page. */
            centreText(langGetText(STR_DLGWBN_PAST_END), COL_TEXT);
            std::vector<std::pair<std::string, int>> btns = { { langGetText(STR_DLGWBN_FIRST), 1 } };
            ImGui::SetCursorScreenPos(ImVec2(boxMin.x, ImGui::GetCursorScreenPos().y + E * 0.4f));
            if (centreButtons(btns) == 1) startList(VIEW_FIND, 1);
        } else {
            int n = wbnGsCount(&cond);
            centreText(langGetText(n > 0 ? STR_DLGWBN_NONE_MATCH : STR_DLGWBN_NONE_AT_ALL), COL_TEXT);
            if (cond.slot[WBN_GS_RATING_MIN].set) centreText(langGetText(STR_DLGWBN_RATED_ONLY), COL_DIM);
            if (n > 0) {
                std::vector<std::pair<std::string, int>> btns;
                int last = wbnGsLastAdded(&cond);
                std::string chip = std::string(chipPrefix(cond, (wbnGsParam)last)) + " " + chipValue(cond, (wbnGsParam)last);
                btns.push_back({ fmtS(STR_DLGWBN_REMOVE_FMT, chip.c_str()), 1 });
                if (n > 1) btns.push_back({ langGetText(STR_DLGWBN_CLEAR_ALL), 2 });
                ImGui::SetCursorScreenPos(ImVec2(boxMin.x, ImGui::GetCursorScreenPos().y + E * 0.4f));
                int hit = centreButtons(btns);
                if (hit == 1) { wbnGsRemove(&cond, (wbnGsParam)last); searchAgain(); }
                if (hit == 2) { wbnGsInit(&cond); searchAgain(); }
            }
        }
    }
    ImGui::SetCursorScreenPos(saved);
}

void Browser::drawPager(ListState &L, bool compact) {
    if (!L.fetched || (L.hasError && !L.loading)) return;
    bool busy = L.loading;
    int pages = L.totalPages;
    bool first = L.page <= 1;
    bool last = !L.hasNext;
    const char *lFirst = compact ? "\xc2\xab" : langGetText(STR_DLGWBN_FIRST);
    const char *lPrev  = compact ? "\xe2\x80\xb9" : langGetText(STR_DLGWBN_PREVIOUS);
    const char *lNext  = compact ? "\xe2\x80\xba" : langGetText(STR_DLGWBN_NEXTPAGE);
    const char *lLast  = compact ? "\xc2\xbb" : langGetText(STR_DLGWBN_LAST);
    auto w = [&](const char *t) { return compact ? SDL_max(btnH * 1.3f, ImGui::CalcTextSize(t).x + E) : ImGui::CalcTextSize(t).x + E * 1.2f; };

    MessageArgs a = {};
    a.number = L.page;
    a.number2 = SDL_max(pages, L.page);
    std::string mid = langGetTextFmt(STR_DLGWBN_PAGE_OF, &a);
    if (!compact && L.fetched) {
        mid += "  \xc2\xb7  ";
        mid += fmt1(L.total == 1 ? STR_DLGWBN_GAMES_ONE : STR_DLGWBN_GAMES_FMT, L.total);
    }
    float midW = ImGui::CalcTextSize(mid.c_str()).x + E * 1.6f;
    float total = w(lFirst) + w(lPrev) + midW + w(lNext) + w(lLast) + ImGui::GetStyle().ItemSpacing.x * 4;
    float avail = ImGui::GetContentRegionAvail().x;
    if (avail > total) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - total) * 0.5f);

    int go = 0;
    if (first || busy) ImGui::BeginDisabled();
    if (button(lFirst, ImVec2(w(lFirst), btnH), &COL_BTN)) go = 1;
    ImGui::SameLine();
    if (button(lPrev, ImVec2(w(lPrev), btnH), &COL_BTN)) go = L.page - 1;
    if (first || busy) ImGui::EndDisabled();
    ImGui::SameLine();
    float ty = ImGui::GetCursorPosY();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + E * 0.8f);
    ImGui::SetCursorPosY(ty + (btnH - E) * 0.5f);
    ImGui::TextUnformatted(mid.c_str());
    ImGui::SameLine(0, E * 0.8f);
    ImGui::SetCursorPosY(ty);
    if (last || busy) ImGui::BeginDisabled();
    if (button(lNext, ImVec2(w(lNext), btnH), &COL_BTN)) go = L.page + 1;
    ImGui::SameLine();
    bool noLast = pages <= L.page;
    if (noLast) ImGui::BeginDisabled();
    if (button(lLast, ImVec2(w(lLast), btnH), &COL_BTN)) go = pages;
    if (noLast) ImGui::EndDisabled();
    if (last || busy) ImGui::EndDisabled();
    if (go > 0) startList(view, go);
}

/* ---------------------------------------------------------------- details */

void Browser::drawDetails(GameRow &row, bool page) {
    const WbnGameEntry &g = row.g;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (!page) {
        ImGui::PushStyleColor(ImGuiCol_Text, COL_TITLE);
        ImGui::SetWindowFontScale(1.2f);
        ImGui::TextWrapped("%s", g.map);
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopStyleColor();
    }
    if (g.gameType[0]) ImGui::TextUnformatted(fmtS(STR_DLGWBN_GAME_TYPE_FMT, g.gameType).c_str());
    {
        std::string line = localWhenText(wbnGameEntryTime(&g));
        std::string len = lengthText(g);
        if (!len.empty()) line += "  \xc2\xb7  " + len;
        ImGui::TextUnformatted(line.c_str());
        if (g.lengthKind[0] == 's') imguiHelpTooltip(langGetText(STR_DLGWBN_LEN_SERVER_TIP));
    }
    if (g.numRatings > 0) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        drawStar(dl, ImVec2(p.x + E * 0.45f, p.y + E * 0.55f), E * 0.45f, col32(COL_STAR));
        ImGui::SetCursorScreenPos(ImVec2(p.x + E * 1.1f, p.y));
        char rb[16];
        SDL_snprintf(rb, sizeof(rb), "%.1f", g.rating);
        ImGui::TextUnformatted(fmtS(STR_DLGWBN_OUT_OF_10, rb).c_str());
        ImGui::SameLine();
        ImGui::TextColored(COL_DIM, "%s", fmt1(g.numRatings == 1 ? STR_DLGWBN_RATINGS_ONE : STR_DLGWBN_RATINGS_FMT, g.numRatings).c_str());
    } else {
        ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_NOT_RATED));
    }
    {
        std::string line = fmt1(g.numDownloads == 1 ? STR_DLGWBN_DOWNLOADS_ONE : STR_DLGWBN_DOWNLOADS_N, g.numDownloads);
        if (g.logAvailable && g.logSize > 0) line += "  \xc2\xb7  " + sizeText(g.logSize);
        if (g.version[0]) line += "  \xc2\xb7  WinBolo " + std::string(g.version);
        ImGui::TextColored(COL_DIM, "%s", line.c_str());
    }
    ImGui::Separator();
    ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_PLAYERS_HEAD));
    if (g.numNames > 0) {
        float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        /* Name and comma as one item, so a line never starts with a
         * comma; the comma stays plain when the name is picked out. */
        const float commaW = ImGui::CalcTextSize(",").x;
        for (int i = 0; i < g.numNames; i++) {
            const char *nm = g.players[i];
            bool comma = (i + 1 < g.numNames);
            bool m = wbnGameEntryMatched(&g, nm);
            float nw = (m ? boldWidth(nm) : ImGui::CalcTextSize(nm).x);
            float w = nw + (comma ? commaW : 0.0f);
            if (i > 0) {
                ImGui::SameLine(0.0f, ImGui::CalcTextSize(" ").x);
                if (ImGui::GetCursorScreenPos().x + w > right) ImGui::NewLine();
            }
            ImVec2 p = ImGui::GetCursorScreenPos();
            if (m) {
                drawBold(dl, p, col32(COL_MATCH), nm);
            } else {
                dl->AddText(p, col32(COL_TEXT), nm);
            }
            if (comma) dl->AddText(ImVec2(p.x + nw, p.y), col32(COL_DIM), ",");
            ImGui::Dummy(ImVec2(w, ImGui::GetTextLineHeight()));
        }
        if (g.guests > 0) ImGui::TextColored(COL_DIM, "%s", fmt1(STR_DLGWBN_AND_GUESTS_FMT, g.guests).c_str());
    } else if (wbnGameEntryPlayers(&g) > 0) {
        int played = wbnGameEntryPlayers(&g);
        ImGui::TextColored(COL_DIM, "%s", fmt1(played == 1 ? STR_DLGWBN_PLAYERS_ONE : STR_DLGWBN_PLAYERS_FMT, played).c_str());
    }
    ImGui::Separator();
    if (row.detailLoaded) {
        if (!row.comments.empty()) {
            ImGui::TextColored(COL_DIM, "%s", fmt1(STR_DLGWBN_COMMENTS_N, (int)row.comments.size()).c_str());
            for (const LogComment &c : row.comments) {
                ImGui::TextColored(COL_MATCH, "%s", c.username.c_str());
                if (c.rating > 0) {
                    ImGui::SameLine();
                    imguiStarRating((float)c.rating);
                }
                if (!c.time_formatted.empty()) {
                    ImGui::SameLine();
                    ImGui::TextColored(COL_DIM, "\xc2\xb7 %s", c.time_formatted.c_str());
                }
                ImGui::Indent(E * 0.5f);
                ImGui::TextWrapped("%s", c.comment.c_str());
                ImGui::Unindent(E * 0.5f);
            }
        } else {
            ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_NOCOMMENTS));
        }
    } else {
        ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_LOADINGDETAIL));
    }
    if (showCommentForm) drawCommentForm(row);
}

void Browser::drawCommentForm(GameRow &row) {
    ImGui::Separator();
    if (!signedIn()) {
        imguiWinbolonetDrawSection(false);
        return;
    }
    float cw = ImGui::GetContentRegionAvail().x;
    ImGui::SetNextItemWidth(E * 6);
    ImGui::Combo(langGetText(STR_DLGWBN_COL_RATING), &commentRating,
                 "-\0 1\0 2\0 3\0 4\0 5\0 6\0 7\0 8\0 9\0 10\0");
    ImGui::SetNextItemWidth(cw);
    ImGui::InputTextWithHint("##cmtText", langGetText(STR_DLGWBN_HINT_COMMENT), commentText, sizeof(commentText));
    bool canPost = commentText[0] != '\0' && commentPost == nullptr;
    if (!canPost) ImGui::BeginDisabled();
    if (button(langGetText(STR_DLGWBN_POST), ImVec2(cw, btnH), &COL_BTN)) {
        char tok[256], exp[256];
        gameFrontGetWinbolonetToken(tok, exp);
        commentError.clear();
        commentPosted = false;
        commentPost = wbn_comments_post_start(row.g.key, tok, commentText, commentRating);
    }
    if (!canPost) ImGui::EndDisabled();
    if (!commentError.empty()) ImGui::TextColored(COL_ERROR, "%s", commentError.c_str());
    if (commentPosted) ImGui::TextColored(COL_OK, "%s", langGetText(STR_DLGWBN_POSTED));
}

/* Who else played: built from the players of the games on this page,
 * because the search has no list of its own for it. */
void Browser::drawWhoElse(ListState &L) {
    /* Counted when the list or its page of rows changes, not every frame. */
    if (whoList != &L || whoGen != L.rowsGen) {
        whoList = &L;
        whoGen = L.rowsGen;
        whoCounts.clear();
        for (const GameRow &row : L.rows) {
            for (int i = 0; i < row.g.numNames; i++) {
                const char *nm = row.g.players[i];
                bool found = false;
                for (WhoCount &c : whoCounts) {
                    if (SDL_strcasecmp(c.name.c_str(), nm) == 0) { c.games++; found = true; break; }
                }
                if (!found) whoCounts.push_back({ nm, 1 });
            }
        }
        std::sort(whoCounts.begin(), whoCounts.end(), [](const WhoCount &a, const WhoCount &b) {
            if (a.games != b.games) return a.games > b.games;
            return SDL_strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
        });
    }
    const std::vector<WhoCount> &counts = whoCounts;
    ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_WHO_ON_PAGE));
    if (counts.empty()) {
        ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_WHO_NONE));
        return;
    }
    WbnGsSlot &all = cond.slot[WBN_GS_PLAYERS];
    float avail = ImGui::GetContentRegionAvail().x;
    int addIndex = -1;
    for (int i = 0; i < (int)counts.size(); i++) {
        const WhoCount &c = counts[i];
        bool inSearch = false;
        for (int k = 0; k < all.numNames; k++) {
            if (SDL_strcasecmp(all.names[k], c.name.c_str()) == 0) inSearch = true;
        }
        ImGui::PushID(i);
        float y = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY(y + (btnH - E) * 0.5f);
        if (inSearch) ImGui::TextColored(COL_MATCH, "%s", c.name.c_str());
        else ImGui::TextUnformatted(c.name.c_str());
        std::string n = fmt1(c.games == 1 ? STR_DLGWBN_GAMES_ONE : STR_DLGWBN_GAMES_FMT, c.games);
        ImGui::SameLine(avail - btnH - E * 0.6f - ImGui::CalcTextSize(n.c_str()).x);
        ImGui::TextColored(COL_DIM, "%s", n.c_str());
        ImGui::SameLine(avail - btnH);
        ImGui::SetCursorPosY(y);
        bool cannot = inSearch || all.numNames >= WBN_GS_MAX_NAMES ||
                      (!all.set && wbnGsCount(&cond) >= WBN_GS_MAX_CONDITIONS);
        if (cannot) ImGui::BeginDisabled();
        if (button("+", ImVec2(btnH, btnH), &COL_BTN)) addIndex = i;
        if (cannot) ImGui::EndDisabled();
        imguiHelpTooltip(langGetText(STR_DLGWBN_WHO_ADD_TIP));
        ImGui::PopID();
    }
    if (addIndex >= 0 && wbnGsAddName(&all, counts[addIndex].name.c_str())) {
        if (!all.set) wbnGsMarkSet(&cond, WBN_GS_PLAYERS);
        view = VIEW_FIND;
        searchAgain();
    }
}

void Browser::drawActions(GameRow &row, bool column) {
    const WbnGameEntry &g = row.g;
    float fullW = ImGui::GetContentRegionAvail().x;
    bool thisDownloading = downloading && strcmp(downloadingKey, g.key) == 0;
    /* On a game page a controller starts on its first button (Watch when
     * there is a replay), once for each game shown. */
    bool focusFirst = column && uiShouldUseControllerMode() && pageFocusKey != g.key;
    if (focusFirst) pageFocusKey = g.key;
    if (!g.logAvailable) {
        ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_NOLOG));
    } else if (thisDownloading) {
        long long now = bytesNow.load(), total = bytesTotal.load();
        float cancelW = ImGui::CalcTextSize(langGetText(STR_CANCEL)).x + E * 1.4f;
        float barW = fullW - cancelW - ImGui::GetStyle().ItemSpacing.x;
        if (total > 0) {
            float p = SDL_clamp((float)((double)now / (double)total), 0.0f, 1.0f);
            char overlay[96];
            SDL_snprintf(overlay, sizeof(overlay), "%s %.0f%%", langGetText(STR_DLGWBN_DOWNLOADING), p * 100.0f);
            ImGui::ProgressBar(p, ImVec2(barW, btnH), overlay);
        } else {
            ImGui::ProgressBar(-1.0f * (float)ImGui::GetTime(), ImVec2(barW, btnH), langGetText(STR_DLGWBN_DOWNLOADING));
        }
        ImGui::SameLine();
        if (button(langGetText(STR_CANCEL), ImVec2(cancelW, btnH), &COL_BTN_PLAIN)) downloadCancel = 1;
    } else if (strcmp(failedKey, g.key) == 0) {
        /* In place of Watch, so it is seen where the player pressed. */
        ImVec2 p = ImGui::GetCursorScreenPos();
        const char *retry = langGetText(STR_DLGWBN_TRY_AGAIN);
        float rw = ImGui::CalcTextSize(retry).x + E * 1.4f;
        ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + fullW, p.y + btnH + E * 0.4f),
                                                 col32(ImVec4(0.35f, 0.12f, 0.12f, 1.0f)), E * 0.25f);
        ImGui::SetCursorScreenPos(ImVec2(p.x + E * 0.5f, p.y + (btnH + E * 0.4f - E) * 0.5f));
        ImGui::TextColored(COL_ERROR, "%s", langGetText(STR_DLGWBN_DL_FAILED));
        ImGui::SameLine(fullW - rw - E * 0.2f);
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, p.y + E * 0.2f));
        if (button(retry, ImVec2(rw, btnH), &COL_BTN)) watch(g);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + btnH + E * 0.4f + ImGui::GetStyle().ItemSpacing.y));
    } else {
        std::string lbl = std::string("\xe2\x96\xb6  ") + langGetText(STR_DLGWBN_WATCH);
        /* Read once: pressing Watch starts a download. */
        bool busy = downloading;
        if (busy) ImGui::BeginDisabled();
        if (focusFirst) {
            ImGui::SetKeyboardFocusHere();
            focusFirst = false;
        }
        if (button(lbl.c_str(), ImVec2(fullW, btnH * (touch ? 1.0f : 1.1f)), &COL_WATCH)) watch(g);
        if (busy) ImGui::EndDisabled();
    }

    /* Save a copy, Website, Copy link: a row under Watch, or a column on
     * the game page. */
    std::vector<std::pair<const char *, int>> btns;
#if !BOLO_MOBILE
    if (g.logAvailable && !uiModeIsSteamDeck()) btns.push_back({ langGetText(STR_DLGWBN_SAVE_COPY), 1 });
#endif
    btns.push_back({ langGetText(STR_DLGWBN_WEBSITE), 2 });
    btns.push_back({ langGetText(STR_DLGWBN_COPY_LINK), 3 });
    if (column) btns.push_back({ langGetText(STR_DLGWBN_ADD_COMMENT), 4 });
    float sp = ImGui::GetStyle().ItemSpacing.x;
    float bw = column ? fullW : (fullW - sp * (float)(btns.size() - 1)) / (float)btns.size();
    for (size_t i = 0; i < btns.size(); i++) {
        if (i > 0 && !column) ImGui::SameLine();
        ImGui::PushID((int)i + 100);
        bool busy = btns[i].second == 1 && downloading;
        if (busy) ImGui::BeginDisabled();
        if (focusFirst) {
            ImGui::SetKeyboardFocusHere();
            focusFirst = false;
        }
        if (button(btns[i].first, ImVec2(bw, btnH), btns[i].second == 4 ? &COL_BTN_PLAIN : &COL_BTN, btns[i].second == 4 && showCommentForm)) {
            switch (btns[i].second) {
            case 1: saveCopy(g); break;
            case 2: imguiOpenUrl(gameLink(g).c_str()); break;
            case 3:
                SDL_SetClipboardText(gameLink(g).c_str());
                setNotice(langGetText(STR_DLGWBN_LINK_COPIED));
                break;
            case 4: showCommentForm = !showCommentForm; break;
            }
        }
        if (busy) ImGui::EndDisabled();
        ImGui::PopID();
    }
    if (!column) {
        if (button(langGetText(STR_DLGWBN_ADD_COMMENT), ImVec2(fullW, btnH), &COL_BTN_PLAIN, showCommentForm)) {
            showCommentForm = !showCommentForm;
        }
    }
}

/* ---------------------------------------------------------------- device */

void Browser::drawDevice() {
    if (!filesScanned) scanFiles();
    float rowH = touch ? SDL_max(44.0f * s, E * 2.8f) : E * 2.8f;
#if !BOLO_MOBILE
    bool canOpen = !uiModeIsSteamDeck();
#else
    bool canOpen = false;
#endif
    /* The name box, Open file and Refresh. */
    float y = ImGui::GetCursorPosY();
    ImGui::SetNextItemWidth(SDL_min(E * 18.0f, ImGui::GetContentRegionAvail().x * 0.5f));
    ImGui::SetCursorPosY(y + (btnH - ImGui::GetFrameHeight()) * 0.5f);
    ImGui::InputTextWithHint("##filter", langGetText(STR_DLGWBN_NAME_CONTAINS), fileFilter, sizeof(fileFilter));
    if (canOpen) {
        ImGui::SameLine();
        ImGui::SetCursorPosY(y);
        const char *lbl = langGetText(STR_DLGWBN_OPENFILE);
        if (button(lbl, ImVec2(ImGui::CalcTextSize(lbl).x + E * 1.2f, btnH), &COL_BTN)) {
            static const SDL_DialogFileFilter filters[] = { { "WinBolo", "wbv" } };
            fileDlg = std::make_shared<PickerState>();
            nativeDialogShowOpenFile(pickerCallback, new std::shared_ptr<PickerState>(fileDlg),
                                     window, filters, 1, NULL, false);
        }
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(y);
    {
        const char *lbl = langGetText(STR_DLGWBN_REFRESH);
        if (button(lbl, ImVec2(ImGui::CalcTextSize(lbl).x + E * 1.2f, btnH), &COL_BTN_PLAIN)) scanFiles();
    }

    float actionsH = btnH + ImGui::GetStyle().ItemSpacing.y * 2;
    float listH = ImGui::GetContentRegionAvail().y - actionsH;
    if (listH < rowH * 2) listH = rowH * 2;
    ImGui::BeginChild("##Files", ImVec2(0, listH), ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
    std::vector<int> shown = shownFiles();
    /* Each row's Delete is the trash can alone, the word in its tooltip:
     * a button about as wide as two and a half em, and never narrower than
     * the 44 pt a finger needs. */
    const char *delLbl = langGetText(STR_DLGWBN_DELETE);
    float delW = touch ? SDL_max(44.0f * s, E * 2.6f) : E * 2.6f;
    float gap = ImGui::GetStyle().ItemSpacing.x;
    float rowW = ImGui::GetContentRegionAvail().x - delW - gap;
    for (int i : shown) {
        const DeviceFile &f = files[i];
        ImGui::PushID(i);
        ImGui::PushStyleColor(ImGuiCol_Header, COL_ROW_SEL);
        bool clicked = ImGui::Selectable("##f", fileSelected == i, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(rowW, rowH));
        ImGui::PopStyleColor();
        imguiHandOnHover();
        if (clicked) {
            fileSelected = i;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                finalResult.action = WBN_BROWSER_PLAY_FILE;
                SDL_strlcpy(finalResult.filePath, f.path.c_str(), sizeof(finalResult.filePath));
                running = false;
            }
        } else if (ImGui::IsItemFocused() && fileSelected != i && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            fileSelected = i;
        }
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x + gap + delW, b.y), col32(ImVec4(1, 1, 1, 0.06f)));
        float x0 = a.x + E * 0.5f, x1 = b.x - E * 0.5f;
        float y1 = a.y + E * 0.3f, y2 = y1 + ImGui::GetTextLineHeight() + E * 0.15f;
        std::string when = whenText((int64_t)(f.modified / SDL_NS_PER_SECOND));
        float ww = ImGui::CalcTextSize(when.c_str()).x;
        dl->PushClipRect(a, ImVec2(x1 - ww - E, b.y), true);
        drawBold(dl, ImVec2(x0, y1), col32(COL_TEXT), f.name.c_str());
        dl->PopClipRect();
        dl->AddText(ImVec2(x1 - ww, y1), col32(COL_TEXT), when.c_str());
        const char *src = langGetText(f.download ? STR_DLGWBN_DEV_DOWNLOADED : STR_DLGWBN_DEV_RECORDED);
        dl->AddText(ImVec2(x0, y2), col32(COL_DIM), src);
        std::string sz = sizeText((int64_t)f.size);
        dl->AddText(ImVec2(x1 - ImGui::CalcTextSize(sz.c_str()).x, y2), col32(COL_DIM), sz.c_str());
        /* The row's own Delete, as tall as the row. */
        ImGui::SameLine(0, gap);
        bool del = trashButton("##del", nullptr, ImVec2(delW, rowH), &COL_BTN_PLAIN);
        ImGui::SetItemTooltip("%s", delLbl);
        if (del) {
            fileSelected = i;
            deleteTargets.assign(1, f);
            deleteIsAll = false;
            deleteRequest = true;
        }
        ImGui::PopID();
    }
    if (shown.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(COL_DIM, "%s", langGetText(files.empty() ? STR_DLGWBN_DEV_NONE : STR_DLGWBN_DEV_NONE_MATCH));
    }
    ImGui::EndChild();

    bool has = fileSelected >= 0 && fileSelected < (int)files.size();
    if (!has) ImGui::BeginDisabled();
    std::string watchLbl = std::string("\xe2\x96\xb6  ") + langGetText(STR_DLGWBN_WATCH);
    float bw = E * 9;
    if (button(watchLbl.c_str(), ImVec2(bw, btnH), &COL_WATCH) && has) {
        finalResult.action = WBN_BROWSER_PLAY_FILE;
        SDL_strlcpy(finalResult.filePath, files[fileSelected].path.c_str(), sizeof(finalResult.filePath));
        running = false;
    }
    if (!has) ImGui::EndDisabled();
    /* Delete all: what the name box leaves, and the label says so when it
     * leaves out some. */
    ImGui::SameLine();
    /* One recording shown: "Delete all", with no count, so the label never
     * reads "Delete all 1"; the confirmation names that recording. */
    std::string allLbl = shown.size() <= 1 ? std::string(langGetText(STR_DLGWBN_HINT_DELETE_ALL))
                       : fmt1(fileFilter[0] ? STR_DLGWBN_DELETE_SHOWN_FMT : STR_DLGWBN_DELETE_ALL_FMT,
                              (int)shown.size());
    if (shown.empty()) ImGui::BeginDisabled();
    if (trashButton("##delall", allLbl.c_str(), ImVec2(SDL_max(bw, trashButtonWidth(allLbl.c_str())), btnH),
                    &COL_DANGER)) {
        requestDeleteAll();
    }
    if (shown.empty()) ImGui::EndDisabled();
}

/* Delete all, from its button or X on the pad: every recording shown. */
void Browser::requestDeleteAll() {
    std::vector<int> shown = shownFiles();
    if (shown.empty()) return;
    deleteTargets.clear();
    for (int i : shown) deleteTargets.push_back(files[i]);
    deleteIsAll = true;
    deleteFilter = fileFilter;
    deleteRequest = true;
}

void Browser::drawDeleteConfirm() {
    if (deleteRequest) {
        ImGui::OpenPopup("##DelConfirm");
        deleteRequest = false;
    }
    ImVec2 c = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(c, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(SDL_min(E * 28.0f, panelW), 0));
    if (!ImGui::BeginPopupModal("##DelConfirm", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) return;
    bool has = !deleteTargets.empty();
    /* One recording, from its row or the only one shown, is named. */
    bool one = deleteTargets.size() == 1;
    ImGui::PushStyleColor(ImGuiCol_Text, COL_TITLE);
    ImGui::TextUnformatted(langGetText(one || !has ? STR_DLGWBN_DELETE_TITLE : STR_DLGWBN_DELETE_ALL_TITLE));
    ImGui::PopStyleColor();
    if (one) {
        ImGui::TextWrapped("%s", fmtS(STR_DLGWBN_DELETE_BODY, deleteTargets[0].name.c_str()).c_str());
    } else if (has) {
        MessageArgs args = {};
        args.number = (int)deleteTargets.size();
        SDL_strlcpy(args.string1, deleteFilter.c_str(), sizeof(args.string1));
        std::string body = langGetTextFmt(deleteFilter.empty() ? STR_DLGWBN_DELETE_ALL_BODY
                                                               : STR_DLGWBN_DELETE_SHOWN_BODY, &args);
        ImGui::TextWrapped("%s", body.c_str());
    }
    ImGui::Spacing();
    float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    bool close = false;
    if (button(langGetText(STR_CANCEL), ImVec2(bw, btnH), &COL_BTN_PLAIN)) close = true;
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (trashButton("##delok", langGetText(STR_DLGWBN_DELETE), ImVec2(bw, btnH), &COL_DANGER) && has) {
        for (const DeviceFile &f : deleteTargets) deleteFile(f);
        scanFiles();
        close = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) close = true;
    if (close) {
        deleteTargets.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

/* ---------------------------------------------------------------- editor */

/* Add condition starts on the first field not yet in the search. */
wbnGsField Browser::firstFreeField() const {
    for (int f = 0; f < WBN_GS_FIELD_COUNT_OF; f++) {
        if (!wbnGsFieldInUse(&cond, (wbnGsField)f)) return (wbnGsField)f;
    }
    return WBN_GS_FIELD_MAP;
}

void Browser::openEditor(wbnGsField f, int param) {
    editorOpenRequest = true;
    editField = f;
    wbnGsParam ps[3];
    int n = wbnGsFieldParams(f, ps);
    if (param < 0) {
        /* The first of the field's comparisons already in the search, or
         * the field's first. */
        param = ps[0];
        for (int i = 0; i < n; i++) {
            if (cond.slot[ps[i]].set) { param = ps[i]; break; }
        }
        /* A new date condition starts as "In the last". */
        if (f == WBN_GS_FIELD_DATE && !cond.slot[param].set) param = WBN_GS_DATE_FROM;
    }
    editParam = (wbnGsParam)param;
    if (cond.slot[param].set) {
        edit = cond.slot[param];
    } else {
        SDL_memset(&edit, 0, sizeof(edit));
        /* Starting values a player is likely to want. */
        switch (f) {
        case WBN_GS_FIELD_COUNT:  edit.number = 4; break;
        case WBN_GS_FIELD_ACCOUNTS: edit.number = 4; break;
        case WBN_GS_FIELD_LENGTH: edit.number = 30; break;
        case WBN_GS_FIELD_RATING: edit.number = 7; break;
        case WBN_GS_FIELD_REPLAY: edit.number = 1; break;
        case WBN_GS_FIELD_TYPE:   edit.types = WBN_GS_TYPE_OPEN; break;
        case WBN_GS_FIELD_DATE:
            wbnGsDateFromUnix((int64_t)time(nullptr), &edit.year, &edit.month, &edit.day);
            if (param == WBN_GS_DATE_FROM) edit.lastDays = DEFAULT_LAST_DAYS;
            break;
        default: break;
        }
    }
    SDL_strlcpy(mapInput, edit.text, sizeof(mapInput));
    nameInput[0] = '\0';
    {
        /* The suggest thread writes the list under this lock. */
        std::lock_guard<std::mutex> lock(suggestMtx);
        suggestions.clear();
    }
    suggestFor.clear();
    suggestWanted.clear();
}

/* A number with - and + buttons, kept between lo and hi. */
int Browser::stepper(int value, int lo, int hi, int step) {
    const bool atLo = value <= lo, atHi = value >= hi;
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
    if (atLo) ImGui::BeginDisabled();
    bool minus = button("-", ImVec2(btnH * 1.3f, btnH), &COL_BTN);
    if (atLo) ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(E * 5.0f);
    float y = ImGui::GetCursorPosY();
    ImGui::SetCursorPosY(y + (btnH - ImGui::GetFrameHeight()) * 0.5f);
    ImGui::InputInt("##num", &value, 0, 0);
    ImGui::SameLine();
    ImGui::SetCursorPosY(y);
    if (atHi) ImGui::BeginDisabled();
    bool plus = button("+", ImVec2(btnH * 1.3f, btnH), &COL_BTN);
    if (atHi) ImGui::EndDisabled();
    ImGui::PopItemFlag();
    if (minus) value -= step;
    if (plus) value += step;
    return SDL_clamp(value, lo, hi);
}

void Browser::drawEditor() {
    if (editorOpenRequest) {
        ImGui::OpenPopup("##AddCondition");
        editorOpenRequest = false;
        editorOpen = true;
    }
    bool full = !wide || BOLO_MOBILE;
    if (full) {
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetMainViewport()->Pos.x + (ImGui::GetMainViewport()->Size.x - panelW) * 0.5f,
                                       ImGui::GetMainViewport()->Pos.y + (ImGui::GetMainViewport()->Size.y - panelH) * 0.5f));
        ImGui::SetNextWindowSize(ImVec2(panelW, panelH));
    } else {
        ImVec2 c = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(c, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(SDL_min(E * 42.0f, panelW), SDL_min(E * 31.0f, panelH)));
    }
    if (!ImGui::BeginPopupModal("##AddCondition", nullptr,
                                ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        editorOpen = false;
        return;
    }
    bool close = false;
    bool existing = cond.slot[editParam].set;
    ImGui::PushStyleColor(ImGuiCol_Text, COL_TITLE);
    ImGui::SetWindowFontScale(1.15f);
    ImGui::TextUnformatted(langGetText(existing ? STR_DLGWBN_EDIT_TITLE_CHANGE : STR_DLGWBN_EDIT_TITLE));
    ImGui::SetWindowFontScale(1.0f);
    ImGui::PopStyleColor();
    ImGui::Separator();

    float footH = btnH + ImGui::GetStyle().ItemSpacing.y * 2 + 1;
    float bodyH = ImGui::GetContentRegionAvail().y - footH;
    float leftW = SDL_min(E * 12.0f, ImGui::GetContentRegionAvail().x * 0.36f);

    /* Fields, a tick beside each one in the search. */
    ImGui::BeginChild("##Fields", ImVec2(leftW, bodyH), ImGuiChildFlags_NavFlattened);
    for (int f = 0; f < WBN_GS_FIELD_COUNT_OF; f++) {
        bool inUse = wbnGsFieldInUse(&cond, (wbnGsField)f);
        ImGui::PushID(f);
        float w = ImGui::GetContentRegionAvail().x;
        if (button("##field", ImVec2(w, btnH), &COL_BTN_PLAIN, editField == f) && editField != f) {
            openEditor((wbnGsField)f, -1);
            editorOpenRequest = false;
        }
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddText(ImVec2(a.x + E * 0.6f, a.y + (btnH - E) * 0.5f), col32(COL_TEXT), fieldLabel((wbnGsField)f));
        if (inUse) {
            ImVec2 c(b.x - E * 0.9f, (a.y + b.y) * 0.5f);
            dl->AddLine(ImVec2(c.x - E * 0.3f, c.y), ImVec2(c.x - E * 0.05f, c.y + E * 0.25f), col32(COL_MATCH), 2.0f);
            dl->AddLine(ImVec2(c.x - E * 0.05f, c.y + E * 0.25f), ImVec2(c.x + E * 0.35f, c.y - E * 0.3f), col32(COL_MATCH), 2.0f);
        }
        ImGui::PopID();
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_TICK_NOTE));
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
    ImGui::SameLine();

    /* The field's editor. */
    ImGui::BeginChild("##FieldEdit", ImVec2(0, bodyH), ImGuiChildFlags_NavFlattened);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(fieldLabel(editField));
    wbnGsParam ps[3];
    int np = wbnGsFieldParams(editField, ps);
    const bool lastMode = editParam == WBN_GS_DATE_FROM && edit.lastDays > 0;
    if (editField == WBN_GS_FIELD_DATE) {
        /* "In the last" is date_from too, counted back from now. */
        const char *lbl = langGetText(STR_DLGWBN_OP_LAST);
        if (button(lbl, ImVec2(ImGui::CalcTextSize(lbl).x + E * 1.2f, btnH), &COL_BTN_PLAIN, lastMode) && !lastMode) {
            editParam = WBN_GS_DATE_FROM;
            edit.lastDays = cond.slot[WBN_GS_DATE_FROM].lastDays > 0 ? cond.slot[WBN_GS_DATE_FROM].lastDays
                                                                     : DEFAULT_LAST_DAYS;
        }
        ImGui::SameLine();
    }
    if (editField != WBN_GS_FIELD_REPLAY && np > 0) {
        for (int i = 0; i < np; i++) {
            if (i > 0) ImGui::SameLine();
            const char *lbl = opLabel(ps[i]);
            ImGui::PushID(i);
            if (button(lbl, ImVec2(ImGui::CalcTextSize(lbl).x + E * 1.2f, btnH), &COL_BTN_PLAIN, editParam == ps[i] && !lastMode) &&
                (editParam != ps[i] || lastMode)) {
                editParam = ps[i];
                /* That comparison's own condition when it has one; else
                 * the value carries over. */
                if (cond.slot[editParam].set) {
                    edit = cond.slot[editParam];
                    SDL_strlcpy(mapInput, edit.text, sizeof(mapInput));
                }
                edit.lastDays = 0;
                if (editParam == WBN_GS_TYPE && (edit.types & (edit.types - 1))) {
                    /* Is takes one type. */
                    for (unsigned bit : s_typeBits) {
                        if (edit.types & bit) { edit.types = bit; break; }
                    }
                }
            }
            ImGui::PopID();
        }
    }
    ImGui::Spacing();

    float cw = ImGui::GetContentRegionAvail().x;
    switch (editField) {
    case WBN_GS_FIELD_MAP: {
        ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_MAP_NAME));
        ImGui::SetNextItemWidth(cw);
        ImGui::InputText("##map", mapInput, WBN_GS_MAP_MAX_CHARS * 4 < (int)sizeof(mapInput) ? WBN_GS_MAP_MAX_CHARS * 4 : sizeof(mapInput));
        SDL_strlcpy(edit.text, mapInput, sizeof(edit.text));
        /* Map names from the map collection, asked for once the typing
         * stops. */
        std::string typed = mapInput;
        if (typed != suggestWanted) {
            suggestWanted = typed;
            suggestTypedAt = SDL_GetTicks();
        }
        if (SDL_utf8strlen(typed.c_str()) >= 2 && typed != suggestFor && !suggestBusy &&
            SDL_GetTicks() - suggestTypedAt > 400) {
            startSuggest(typed);
        }
        std::vector<std::string> sug;
        {
            std::lock_guard<std::mutex> lock(suggestMtx);
            sug = suggestions;
        }
        ImGui::PushID("suggestions");
        for (size_t i = 0; i < sug.size(); i++) {
            if (SDL_strcasecmp(sug[i].c_str(), mapInput) == 0) continue;
            ImGui::PushID((int)i);
            if (ImGui::Selectable(sug[i].c_str(), false, 0, ImVec2(cw, SDL_max(E * 1.6f, touch ? 44.0f * s : 0.0f)))) {
                SDL_strlcpy(mapInput, sug[i].c_str(), sizeof(mapInput));
                SDL_strlcpy(edit.text, mapInput, sizeof(edit.text));
                suggestWanted = suggestFor = mapInput;
            }
            ImGui::PopID();
        }
        ImGui::PopID();
        ImGui::TextColored(COL_DIM, "%s", langGetText(editParam == WBN_GS_MAP ? STR_DLGWBN_NOTE_MAP_IS : STR_DLGWBN_NOTE_MAP_LIKE));
        break;
    }
    case WBN_GS_FIELD_PLAYERS: {
        ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_PLAYER_NAME));
        const char *addLbl = langGetText(STR_DLGWBN_ADD_NAME);
        float aw = ImGui::CalcTextSize(addLbl).x + E * 1.6f;
        ImGui::SetNextItemWidth(cw - aw - ImGui::GetStyle().ItemSpacing.x);
        /* Enter adds the name and leaves the box; it is given the keys back
         * so the next name can be typed straight away. */
        if (refocusName) {
            ImGui::SetKeyboardFocusHere();
            refocusName = false;
        }
        bool enter = ImGui::InputText("##name", nameInput, sizeof(nameInput), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        bool full = edit.numNames >= WBN_GS_MAX_NAMES;
        if (full) ImGui::BeginDisabled();
        if ((button(addLbl, ImVec2(aw, 0), &COL_BTN) || enter) && !full) {
            if (wbnGsAddName(&edit, nameInput)) nameInput[0] = '\0';
            if (enter) refocusName = true;
        }
        if (full) ImGui::EndDisabled();
        if (edit.numNames > 0) {
            ImGui::TextColored(COL_DIM, "%s", opLabel(editParam));
            int removeAt = -1;
            float right = ImGui::GetCursorScreenPos().x + cw;
            for (int i = 0; i < edit.numNames; i++) {
                std::string lbl = std::string(edit.names[i]) + "  \xc3\x97";
                float w = ImGui::CalcTextSize(lbl.c_str()).x + E * 1.2f;
                if (i > 0) {
                    ImGui::SameLine();
                    if (ImGui::GetCursorScreenPos().x + w > right) ImGui::NewLine();
                }
                ImGui::PushID(i + 200);
                if (button(lbl.c_str(), ImVec2(w, touch ? btnH : E * 1.6f), &COL_CHIP)) removeAt = i;
                if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) removeAt = i;
                ImGui::PopID();
            }
            if (removeAt >= 0) wbnGsRemoveName(&edit, removeAt);
        }
        ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_NOTE_PLAYERS));
        break;
    }
    case WBN_GS_FIELD_COUNT:
    case WBN_GS_FIELD_ACCOUNTS:
    case WBN_GS_FIELD_LENGTH:
    case WBN_GS_FIELD_RATING: {
        int lo = 0, hi = WBN_GS_COUNT_LIMIT, step = 1;
        langid unit = STR_DLGWBN_UNIT_PLAYERS, note = STR_DLGWBN_NOTE_COUNT;
        if (editField == WBN_GS_FIELD_ACCOUNTS) note = STR_DLGWBN_NOTE_ACCOUNTS;
        if (editField == WBN_GS_FIELD_LENGTH) { hi = WBN_GS_LENGTH_LIMIT; step = 5; unit = STR_DLGWBN_UNIT_MINUTES; note = STR_DLGWBN_NOTE_LENGTH; }
        if (editField == WBN_GS_FIELD_RATING) { lo = WBN_GS_RATING_LOW; hi = WBN_GS_RATING_HIGH; unit = STR_DLGWBN_UNIT_RATING; note = STR_DLGWBN_NOTE_RATING; }
        ImGui::TextColored(COL_DIM, "%s", langGetText(unit));
        edit.number = stepper(edit.number, lo, hi, step);
        ImGui::TextColored(COL_DIM, "%s", langGetText(note));
        break;
    }
    case WBN_GS_FIELD_DATE: {
        if (editParam == WBN_GS_DATE_FROM && edit.lastDays > 0) {
            ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_UNIT_DAYS));
            edit.lastDays = stepper(edit.lastDays, 1, WBN_GS_LAST_DAYS_LIMIT, 1);
            /* One press for each of the first seven. */
            float right = ImGui::GetCursorScreenPos().x + cw;
            for (int d = 1; d <= 7; d++) {
                char lbl[8];
                SDL_snprintf(lbl, sizeof(lbl), "%d", d);
                if (d > 1) {
                    ImGui::SameLine();
                    if (ImGui::GetCursorScreenPos().x + btnH * 1.2f > right) ImGui::NewLine();
                }
                ImGui::PushID(d + 600);
                if (button(lbl, ImVec2(btnH * 1.2f, btnH), &COL_BTN_PLAIN, edit.lastDays == d)) edit.lastDays = d;
                ImGui::PopID();
            }
            wbnGsSlotResolveLastDays(&edit, (int64_t)time(nullptr));
            ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_NOTE_LAST));
            break;
        }
        static const langid partIds[3] = { STR_DLGWBN_YEAR, STR_DLGWBN_MONTH, STR_DLGWBN_DAY };
        for (int unit = 0; unit < 3; unit++) {
            ImGui::PushID(unit + 300);
            float y = ImGui::GetCursorPosY();
            ImGui::SetCursorPosY(y + (btnH - E) * 0.5f);
            ImGui::TextColored(COL_DIM, "%s", langGetText(partIds[unit]));
            ImGui::SameLine(E * 5.0f);
            ImGui::SetCursorPosY(y);
            ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);
            int ny = edit.year, nm = edit.month, nd = edit.day;
            if (button("-", ImVec2(btnH * 1.3f, btnH), &COL_BTN)) {
                wbnGsDateStep(&ny, &nm, &nd, unit, -1);
                if (wbnGsDateValid(ny, nm, nd)) { edit.year = ny; edit.month = nm; edit.day = nd; }
            }
            ImGui::SameLine();
            char val[32];
            if (unit == 0) SDL_snprintf(val, sizeof(val), "%04d", edit.year);
            else if (unit == 1) SDL_snprintf(val, sizeof(val), "%s", langGetText(s_monthIds[SDL_clamp(edit.month, 1, 12) - 1]));
            else SDL_snprintf(val, sizeof(val), "%02d", edit.day);
            float vw = E * 4.0f;
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(vw, btnH));
            ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + (vw - ImGui::CalcTextSize(val).x) * 0.5f, p.y + (btnH - E) * 0.5f),
                                                col32(COL_TEXT), val);
            ImGui::SameLine();
            ny = edit.year; nm = edit.month; nd = edit.day;
            if (button("+", ImVec2(btnH * 1.3f, btnH), &COL_BTN)) {
                wbnGsDateStep(&ny, &nm, &nd, unit, 1);
                if (wbnGsDateValid(ny, nm, nd)) { edit.year = ny; edit.month = nm; edit.day = nd; }
            }
            ImGui::PopItemFlag();
            ImGui::PopID();
        }
        static const langid quickIds[3] = { STR_DLGWBN_TODAY, STR_DLGWBN_7DAYS, STR_DLGWBN_30DAYS };
        static const int quickDays[3] = { 0, 7, 30 };
        for (int i = 0; i < 3; i++) {
            if (i > 0) ImGui::SameLine();
            ImGui::PushID(i + 400);
            const char *lbl = langGetText(quickIds[i]);
            if (button(lbl, ImVec2(ImGui::CalcTextSize(lbl).x + E * 1.2f, btnH), &COL_BTN_PLAIN)) {
                wbnGsDateFromUnix((int64_t)time(nullptr), &edit.year, &edit.month, &edit.day);
                wbnGsDateAddDays(&edit.year, &edit.month, &edit.day, -quickDays[i]);
            }
            ImGui::PopID();
        }
        ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_NOTE_DATE));
        break;
    }
    case WBN_GS_FIELD_TYPE: {
        for (int i = 0; i < 4; i++) {
            unsigned bit = s_typeBits[i];
            if (i > 0) ImGui::SameLine();
            ImGui::PushID(i + 500);
            const char *lbl = typeLabel(bit);
            bool on = (edit.types & bit) != 0;
            if (button(lbl, ImVec2(ImGui::CalcTextSize(lbl).x + E * 1.2f, btnH), &COL_BTN_PLAIN, on)) {
                if (editParam == WBN_GS_TYPE) edit.types = bit;
                else edit.types ^= bit;
            }
            ImGui::PopID();
        }
        if (editParam == WBN_GS_TYPE_NOT) ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_NOTE_TYPE_NOT));
        break;
    }
    case WBN_GS_FIELD_REPLAY: {
        if (button(langGetText(STR_YES), ImVec2(E * 6, btnH), &COL_BTN_PLAIN, edit.number == 1)) edit.number = 1;
        ImGui::SameLine();
        if (button(langGetText(STR_NO), ImVec2(E * 6, btnH), &COL_BTN_PLAIN, edit.number == 0)) edit.number = 0;
        break;
    }
    default:
        break;
    }
    ImGui::PopTextWrapPos();
    ImGui::EndChild();

    /* Cancel, Remove condition, Apply. */
    ImGui::Separator();
    bool valid = wbnGsSlotValid(editParam, &edit);
    bool roomForNew = existing || wbnGsCount(&cond) < WBN_GS_MAX_CONDITIONS;
    const char *cancel = langGetText(STR_CANCEL);
    const char *remove = langGetText(STR_DLGWBN_REMOVE_CONDITION);
    const char *apply = langGetText(STR_DLGWBN_APPLY);
    float aw = ImGui::CalcTextSize(apply).x + E * 2.4f;
    float rw = ImGui::CalcTextSize(remove).x + E * 1.4f;
    if (button(cancel, ImVec2(ImGui::CalcTextSize(cancel).x + E * 2.0f, btnH), &COL_BTN_PLAIN)) close = true;
    float right = ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
    if (existing) {
        ImGui::SameLine(right - aw - rw - ImGui::GetStyle().ItemSpacing.x);
        if (button(remove, ImVec2(rw, btnH), &COL_DANGER)) {
            wbnGsRemove(&cond, editParam);
            searchAgain();
            close = true;
        }
    }
    ImGui::SameLine(right - aw);
    if (!valid || !roomForNew) ImGui::BeginDisabled();
    if (button(apply, ImVec2(aw, btnH), &COL_WATCH)) {
        int seq = cond.slot[editParam].seq;
        cond.slot[editParam] = edit;
        if (existing) {
            /* It keeps its place among the chips. */
            cond.slot[editParam].set = true;
            cond.slot[editParam].seq = seq;
        } else {
            wbnGsMarkSet(&cond, editParam);
        }
        searchAgain();
        close = true;
    }
    if (!valid || !roomForNew) ImGui::EndDisabled();
    if (!roomForNew) imguiHelpTooltip(langGetText(STR_DLGWBN_MAX_CONDITIONS));
    if (!ImGui::GetIO().WantTextInput &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
        close = true;
    }
    if (close) {
        ImGui::CloseCurrentPopup();
        editorOpen = false;
        suggestCancel = 1;
    }
    ImGui::EndPopup();
}

void Browser::drawSortPopup() {
    if (sortPopupRequest) {
        ImGui::OpenPopup("##Sort");
        sortPopupRequest = false;
    }
    ImVec2 c = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(c, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    /* A narrow window has no footer, so the search link buttons are here,
     * in a second column beside the orders. */
    bool links = !wide && view == VIEW_FIND;
    ImGui::SetNextWindowSize(ImVec2(SDL_min(E * (links ? 36.0f : 20.0f), panelW), 0));
    if (!ImGui::BeginPopupModal("##Sort", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) return;
    ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_SORT));
    bool close = false;
    float colW = links ? (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f : -1.0f;
    float top = ImGui::GetCursorPosY();
    if (links) ImGui::BeginGroup();
    for (int i = 0; i < WBN_GS_SORT_COUNT; i++) {
        ImGui::PushID(i);
        if (button(sortLabel((wbnGsSort)i), ImVec2(colW, btnH), &COL_BTN_PLAIN, sort == i)) {
            chooseSort((wbnGsSort)i);
            close = true;
        }
        if (sort == i) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
    }
    if (links) {
        ImGui::EndGroup();
        ImGui::SameLine();
        ImGui::SetCursorPosY(top);
        ImGui::BeginGroup();
        char url[WBN_GS_QUERY_MAX + 64];
        bool okUrl = wbnGsWebsiteUrl(&cond, sort, url, sizeof(url));
        if (button(langGetText(STR_DLGWBN_COPY_SEARCH), ImVec2(colW, btnH), &COL_BTN_PLAIN) && okUrl) {
            SDL_SetClipboardText(url);
            setNotice(langGetText(STR_DLGWBN_LINK_COPIED));
            close = true;
        }
        if (button(langGetText(STR_DLGWBN_OPEN_SEARCH), ImVec2(colW, btnH), &COL_BTN_PLAIN) && okUrl) {
            imguiOpenUrl(url);
            close = true;
        }
        if (button(langGetText(STR_DLGWBN_PASTE_SEARCH), ImVec2(colW, btnH), &COL_BTN_PLAIN)) {
            pasteSearchLink();
            close = true;
        }
        ImGui::EndGroup();
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) close = true;
    if (close) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

/* ---------------------------------------------------------------- footer */

void Browser::drawFooter() {
    float y = ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - btnH;
    if (ImGui::GetCursorPosY() < y) ImGui::SetCursorPosY(y);
    if (view == VIEW_FIND) {
        const char *copy = langGetText(STR_DLGWBN_COPY_SEARCH);
        const char *open = langGetText(STR_DLGWBN_OPEN_SEARCH);
        const char *paste = langGetText(STR_DLGWBN_PASTE_SEARCH);
        char url[WBN_GS_QUERY_MAX + 64];
        bool okUrl = wbnGsWebsiteUrl(&cond, sort, url, sizeof(url));
        if (button(copy, ImVec2(ImGui::CalcTextSize(copy).x + E * 1.2f, btnH), &COL_BTN_PLAIN) && okUrl) {
            SDL_SetClipboardText(url);
            setNotice(langGetText(STR_DLGWBN_LINK_COPIED));
        }
        ImGui::SameLine();
        if (button(open, ImVec2(ImGui::CalcTextSize(open).x + E * 1.2f, btnH), &COL_BTN_PLAIN) && okUrl) {
            imguiOpenUrl(url);
        }
        ImGui::SameLine();
        if (button(paste, ImVec2(ImGui::CalcTextSize(paste).x + E * 1.2f, btnH), &COL_BTN_PLAIN)) {
            pasteSearchLink();
        }
    }
    if (!notice.empty() && SDL_GetTicks() < noticeUntil) {
        ImGui::SameLine(0, E);
        ImGui::SetCursorPosY(y + (btnH - E) * 0.5f);
        ImGui::TextColored(COL_OK, "%s", notice.c_str());
    }
    const char *close = langGetText(STR_CLOSE);
    float cw = ImGui::CalcTextSize(close).x + E * 1.6f;
    ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - cw);
    ImGui::SetCursorPosY(y);
    if (button(close, ImVec2(cw, btnH), &COL_BTN)) running = false;
}

void Browser::drawHints(bool gamePage) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    float h = E * 1.1f;
    ImVec2 p = ImGui::GetCursorScreenPos();
    struct Hint { const char *pad; ImU32 col; langid text; };
    const ImU32 green = IM_COL32(52, 168, 83, 255), red = IM_COL32(205, 60, 60, 255);
    const ImU32 yellow = IM_COL32(214, 168, 30, 255), blue = IM_COL32(60, 110, 210, 255);
    const ImU32 grey = IM_COL32(90, 94, 102, 255);
    std::vector<Hint> hints;
    if (gamePage) {
        hints = { { "A", green, STR_DLGWBN_HINT_PRESS }, { "L1 R1", grey, STR_DLGWBN_HINT_PREVNEXT },
                  { "B", red, STR_DLGWBN_HINT_BACKLIST } };
    } else if (view == VIEW_FIND) {
        hints = { { "A", green, STR_DLGWBN_HINT_OPEN }, { "Y", yellow, STR_DLGWBN_HINT_ADD },
                  { "X", blue, STR_DLGWBN_HINT_SORT }, { "L1 R1", grey, STR_DLGWBN_HINT_PAGE },
                  { "B", red, STR_DLGWBN_HINT_CLOSE } };
    } else if (view == VIEW_DEVICE) {
        /* On this device has no pages; X deletes every recording shown. */
        hints = { { "A", green, STR_DLGWBN_HINT_PRESS }, { "X", blue, STR_DLGWBN_HINT_DELETE_ALL },
                  { "B", red, STR_DLGWBN_HINT_CLOSE } };
    } else {
        hints = { { "A", green, STR_DLGWBN_HINT_PRESS }, { "L1 R1", grey, STR_DLGWBN_HINT_PAGE },
                  { "B", red, STR_DLGWBN_HINT_CLOSE } };
    }
    float x = p.x;
    for (const Hint &hint : hints) {
        x += drawPadButton(dl, ImVec2(x, p.y), h, hint.pad, hint.col) + E * 0.35f;
        const char *t = langGetText(hint.text);
        dl->AddText(ImVec2(x, p.y + (h - E) * 0.5f), col32(COL_DIM), t);
        x += ImGui::CalcTextSize(t).x + E * 1.2f;
    }
    ImGui::Dummy(ImVec2(x - p.x, h));
}

/* ---------------------------------------------------------------- keys */

void Browser::handleKeys(ListState *L) {
    ImGuiIO &io = ImGui::GetIO();
    if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) return;
    bool typing = io.WantTextInput;
    int pageShift = 0;
    if (!typing) {
        if (ImGui::IsKeyPressed(ImGuiKey_PageDown, false)) pageShift = 1;
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp, false)) pageShift = -1;
    }
    /* L1/R1: pages of the list, or the games either side on a game page.
     * Under Steam Input they arrive as the menu tab shift. */
    int shoulder = (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) ? 1 : 0) -
                   (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) ? 1 : 0);
    if (shoulder == 0) shoulder = imguiSteamNavConsumeMenuTabShift();
    if (L && gamePageOpen && shoulder != 0) {
        int next = L->selected + shoulder;
        if (next >= 0 && next < (int)L->rows.size()) {
            L->selected = next;
            showCommentForm = false;
        } else if (next < 0 && L->page > 1 && !L->loading) {
            selectAfterLoad = 2;
            startList(view, L->page - 1);
        } else if (next >= (int)L->rows.size() && L->hasNext && !L->loading) {
            selectAfterLoad = 1;
            startList(view, L->page + 1);
        }
        shoulder = 0;
    }
    if (shoulder != 0) pageShift = shoulder;
    if (L && pageShift != 0 && !L->loading) {
        int target = L->page + pageShift;
        if (target >= 1 && (pageShift < 0 || L->hasNext)) startList(view, target);
    }
    if (typing) return;
    /* Ctrl+F and Y: add a condition. X: the order. */
    if (view == VIEW_FIND) {
        if ((io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) {
            if (wbnGsCount(&cond) < WBN_GS_MAX_CONDITIONS) openEditor(firstFreeField(), -1);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false)) sortPopupRequest = true;
    }
    /* X on this device: Delete all, which asks first. */
    if (view == VIEW_DEVICE && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false)) requestDeleteAll();
    /* Enter on a row: Watch that game. Enter on a button presses the
     * button, and A on the pad opens the row, as ImGui does. */
    if (L && wide && rowFocused && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                    ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
        if (L->selected >= 0 && L->selected < (int)L->rows.size()) {
            watch(L->rows[L->selected].g);
        }
    }
}

/* ---------------------------------------------------------------- run */

WbnBrowserResult Browser::run() {
    finalResult.action = WBN_BROWSER_CLOSE;
    if (!window || !renderer) return finalResult;

    int savedLogW = 0, savedLogH = 0;
    SDL_RendererLogicalPresentation savedLogMode = SDL_LOGICAL_PRESENTATION_DISABLED;
    dialogSaveLogicalPresentation(renderer, &savedLogW, &savedLogH, &savedLogMode);

    int screenW, screenH;
    SDL_GetWindowSize(window, &screenW, &screenH);
    if (screenW <= 0 || screenH <= 0) { screenW = 1024; screenH = 768; }
    s = dialogComputeScale(screenW, screenH);

#if !BOLO_MOBILE
    /* A window that already has room is left at its size and place; the
     * standalone Log Viewer's is usually larger. On the Deck the window is
     * the screen. */
    if (!uiModeIsSteamDeck() && (screenW < DIALOG_W || screenH < DIALOG_H)) {
        dialogSetWindowSize(window, DIALOG_W, DIALOG_H);
    }
    dialogSetWindowTitle(window, langGetText(STR_DLGWBN_GAMELOGS));
    SDL_SetWindowResizable(window, true);
#endif
    dialogRestorePosition(window);
    SDL_ShowWindow(window);
    SDL_RaiseWindow(window);

    /* Own ImGui context: CreateContext only makes itself current when none
     * is, so from the Log Viewer it is switched to explicitly. */
    IMGUI_CHECKVERSION();
    ImGuiContext *dlgCtx = ImGui::CreateContext();
    ImGui::SetCurrentContext(dlgCtx);
    imguiRegisterPlatformOpenUrl();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigNavCursorVisibleAlways = true;
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    imguiApplyBoloTheme();
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);
    dialogApplyScaling(s);
    ImGui::GetStyle().FrameRounding = SDL_max(ImGui::GetStyle().FrameRounding, 4.0f * s);
    imguiStarRatingLoadIcons(renderer);

    httpOk = httpCreate();
    wbnGsInit(&cond);

    BgGame *bg = bgGameGetShared();
    bool hasBg = (bg != nullptr);
    Uint64 lastTickTime = SDL_GetTicks();

    /* Signed in it opens on My games, as before; otherwise Find a game,
     * newest first (what Recent was). */
    if (httpOk) {
        if (signedIn()) {
            view = VIEW_MINE;
            startList(VIEW_MINE, 1);
        }
        startList(VIEW_FIND, 1);
    }

    while (running) {
        Uint64 frameCapStart = dialogFrameCapBegin();
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            /* The 2D/3D switch, as in a game; the background game follows
               the setting it changes. */
            sdl3ImguiView3dSwitchEvent(&ev);
            ImGui_ImplSDL3_ProcessEvent(&ev);
            /* B goes back from a game page to the list, before it is taken
             * as closing the dialog. */
            if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                ev.gbutton.button == SDL_GAMEPAD_BUTTON_EAST && gamePageOpen &&
                !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) &&
                !ImGui::GetIO().WantTextInput) {
                backRequested = true;
                continue;
            }
            dialogHandleGamepadCancelEvent(window, &ev);
            if (dialogHandleDevicePresetEvent(window, &ev)) continue;
            dialogHandleWindowMoveResize(window, &ev);
            if (dialogHandleQuitEvent(window, &ev)) running = false;
        }

        takeListResult();
        takeDetailResult();
        takeDownloadResult();
        if (fileDlg && fileDlg->done) {
            if (fileDlg->ok) {
                finalResult.action = WBN_BROWSER_PLAY_FILE;
                SDL_strlcpy(finalResult.filePath, fileDlg->path, sizeof(finalResult.filePath));
                running = false;
            }
            fileDlg.reset();
        }
        if (saveDlg && saveDlg->done) {
            if (saveDlg->ok) {
                std::string dest = saveDlg->path;
                if (dest.size() < 4 || SDL_strcasecmp(dest.c_str() + dest.size() - 4, ".wbv") != 0) dest += ".wbv";
                startDownload(saveEntry, dest);
            }
            saveDlg.reset();
        }
        if (commentPost && wbn_comments_post_done(commentPost)) {
            char msg[256];
            int status = wbn_comments_post_result(commentPost, msg, sizeof(msg));
            wbn_comments_post_free(commentPost);
            commentPost = nullptr;
            if (status == 200 || status == 201) {
                commentPosted = true;
                commentError.clear();
                commentText[0] = '\0';
                commentRating = 0;
                ListState *L = currentList();
                if (L && L->selected >= 0 && L->selected < (int)L->rows.size()) {
                    L->rows[L->selected].detailLoaded = false;
                }
            } else {
                commentError = msg[0] ? msg : langGetText(STR_DLGWBN_COMMENT_FAILED);
            }
        }
        /* A 429 or 503 wait that has run out searches again by itself. */
        for (int v = 0; v < 2; v++) {
            ListState &L = lists[v];
            if (L.hasError && L.retryAt > 0 && SDL_GetTicks() >= L.retryAt && !L.loading &&
                L.errKind == WBN_GS_RESULT_RATE_LIMITED) {
                L.retryAt = 0;
                startList(v, L.page);
            }
        }
        /* The chosen game's comments, one fetch at a time. */
        {
            ListState *L = currentList();
            if (L && L->selected >= 0 && L->selected < (int)L->rows.size() &&
                !L->rows[L->selected].detailLoaded && !detailBusy && !detailDone) {
                startDetail(L->rows[L->selected].g.key);
            }
        }

        if (hasBg && !bg->paused) bgGameTickFixed(bg, &lastTickTime);
        else if (hasBg) lastTickTime = SDL_GetTicks();

        int winW, winH;
        SDL_GetWindowSize(window, &winW, &winH);
        dialogApplyLogicalPresentation(renderer);

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        dialogResetTextInputArea(window);
        dialogOverrideFramebufferScale(renderer);
        ImGui::NewFrame();
        imguiSteamNavActivateMenuSet();
        imguiSteamNavFeedCurrentContext();
        controllerDialogsRenderMenu();

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2((float)winW, (float)winH));
        ImGui::SetNextWindowBgAlpha(0.0f);
        ImGui::Begin("##WbnBrowserBg", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBringToFrontOnFocus);

#if BOLO_MOBILE
        const DialogSafeInsets safe = dialogGetSafeInsets(window);
        const float mX = (float)winW * DIALOG_EDGE_MARGIN_FRAC;
        const float mY = (float)winH * DIALOG_EDGE_MARGIN_FRAC;
        const float edgeL = SDL_max(safe.left, mX);
        const float edgeR = SDL_max(safe.right, mX);
        const float edgeT = SDL_max(safe.top, mY);
        const float edgeB = SDL_max(safe.bottom, mY);
        panelW = (float)winW - edgeL - edgeR;
        panelH = (float)winH - edgeT - edgeB;
        const float panelX = edgeL;
        const float panelY = edgeT;
#else
        /* A margin of 2 em where there is room, less on a small window. */
        float margin = SDL_min(ImGui::GetFontSize() * 2.0f, SDL_min((float)winW, (float)winH) * 0.03f);
        if (uiModeIsSteamDeck()) margin = ImGui::GetFontSize() * 0.4f;
        panelW = (float)winW - margin * 2.0f;
        panelH = (float)winH - margin * 2.0f;
        const float panelX = ((float)winW - panelW) * 0.5f;
        const float panelY = ((float)winH - panelH) * 0.5f;
#endif
        ImGui::SetNextWindowPos(ImVec2(panelX, panelY));
        ImGui::SetNextWindowSize(ImVec2(panelW, panelH));
        ImGui::SetNextWindowBgAlpha(0.94f);
        ImGui::Begin("##WbnBrowser", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        layoutMetrics();

        ListState *L = currentList();
        rowFocused = false;
        if (L && (L->selected >= (int)L->rows.size())) L->selected = -1;
        if (gamePageOpen && (!L || L->selected < 0 || wide)) gamePageOpen = false;
        bool deckHints = uiModeIsSteamDeck();
        float hintH = deckHints ? E * 1.1f + ImGui::GetStyle().ItemSpacing.y : 0.0f;

        if (backRequested) {
            backRequested = false;
            gamePageOpen = false;
            showCommentForm = false;
            focusList = true;
        }
        if (WBUI::CancelKeyPressed() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
            if (gamePageOpen) {
                gamePageOpen = false;
                showCommentForm = false;
                focusList = true;
            } else {
                running = false;
            }
        }

        if (gamePageOpen && L) {
            /* ---- The game on its own page ---- */
            GameRow &row = L->rows[L->selected];
            const char *back = langGetText(STR_BACK);
            std::string backLbl = std::string("\xe2\x97\x80  ") + back;
            if (button(backLbl.c_str(), ImVec2(ImGui::CalcTextSize(backLbl.c_str()).x + E * 1.2f, btnH), &COL_BTN_PLAIN)) {
                gamePageOpen = false;
                focusList = true;
            }
            ImGui::SameLine(0, E);
            float y = ImGui::GetCursorPosY();
            ImGui::SetCursorPosY(y + (btnH - E * 1.25f) * 0.5f);
            ImGui::PushStyleColor(ImGuiCol_Text, COL_TITLE);
            ImGui::SetWindowFontScale(1.25f);
            ImGui::TextUnformatted(row.g.map);
            ImGui::SetWindowFontScale(1.0f);
            ImGui::PopStyleColor();
            if (view == VIEW_FIND || L->total > 0) {
                MessageArgs a = {};
                a.number = (L->page - 1) * PAGE_SIZE + L->selected + 1;
                a.number2 = L->total;
                std::string pos = langGetTextFmt(STR_DLGWBN_GAME_N_OF, &a);
                ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - ImGui::CalcTextSize(pos.c_str()).x);
                ImGui::SetCursorPosY(y + (btnH - E) * 0.5f);
                ImGui::TextColored(COL_DIM, "%s", pos.c_str());
            }
            ImGui::SetCursorPosY(y + btnH + ImGui::GetStyle().ItemSpacing.y);
            ImGui::Separator();
            float bodyH = ImGui::GetContentRegionAvail().y - hintH;
            float actW = SDL_min(E * 15.0f, ImGui::GetContentRegionAvail().x * 0.42f);
            float infoW = ImGui::GetContentRegionAvail().x - actW - ImGui::GetStyle().ItemSpacing.x;
            ImGui::BeginChild("##GameInfo", ImVec2(infoW, bodyH), ImGuiChildFlags_NavFlattened);
            float sdx, sdy;
            if (inputGamepadGetScrollDirection(&sdx, &sdy)) ImGui::SetScrollY(ImGui::GetScrollY() + sdy * ImGui::GetTextLineHeight());
            drawDetails(row, true);
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("##GameActions", ImVec2(actW, bodyH), ImGuiChildFlags_NavFlattened);
            drawActions(row, true);
            ImGui::EndChild();
            if (deckHints) drawHints(true);
        } else {
            drawHeader();
            if (view == VIEW_FIND) {
                drawConditions();
                if (wide) drawSortRow();
                for (const std::string &w : lists[VIEW_FIND].warnings) ImGui::TextColored(COL_WARN, "%s", w.c_str());
            } else if (view == VIEW_MINE && signedIn()) {
                ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_MINE_NOTE));
            }

            if (view == VIEW_DEVICE) {
                /* A narrow window has no footer row, only the hints. */
                float footer = (wide ? btnH + ImGui::GetStyle().ItemSpacing.y * 2 : 0.0f) + hintH;
                ImGui::BeginChild("##Device", ImVec2(0, ImGui::GetContentRegionAvail().y - footer), ImGuiChildFlags_NavFlattened);
                drawDevice();
                ImGui::EndChild();
            } else if (view == VIEW_MINE && !signedIn()) {
                /* Signed out: the sign-in prompt in place of the list. */
                ImGui::Dummy(ImVec2(0, E * 2.0f));
                const char *msg = langGetText(STR_DLGWBN_MINE_SIGNIN);
                float avail = ImGui::GetContentRegionAvail().x;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + SDL_max(0.0f, (avail - ImGui::CalcTextSize(msg).x) * 0.5f));
                ImGui::TextUnformatted(msg);
                const char *btn = langGetText(STR_DLGWBN_SIGN_IN_BTN);
                float bw = ImGui::CalcTextSize(btn).x + E * 2.0f;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + SDL_max(0.0f, (avail - bw) * 0.5f));
                if (button(btn, ImVec2(bw, btnH), &COL_BTN)) imguiWinbolonetOpenLoginPopup();
                imguiWinbolonetRenderLoginPopup();
            } else if (L) {
                float footer = btnH + ImGui::GetStyle().ItemSpacing.y * 2 + hintH;
                float pagerH = btnH + ImGui::GetStyle().ItemSpacing.y;
                float cappedH = (L->capped ? ImGui::GetTextLineHeightWithSpacing() * (wide ? 1.0f : 2.0f) : 0.0f);
                float bodyH = ImGui::GetContentRegionAvail().y - footer;
                if (!wide) bodyH += footer - hintH - ImGui::GetStyle().ItemSpacing.y;
                float listH = bodyH - pagerH - cappedH;
                if (wide) {
                    float bodyW = ImGui::GetContentRegionAvail().x;
                    float leftW = (bodyW - ImGui::GetStyle().ItemSpacing.x) * 0.58f;
                    ImGui::BeginGroup();
                    drawList(*L, listH, leftW);
                    drawListStates(*L);
                    if (L->capped) {
                        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + leftW);
                        ImGui::TextColored(COL_WARN, "%s", fmt1(STR_DLGWBN_CAPPED_FMT, L->maxResults).c_str());
                        ImGui::PopTextWrapPos();
                    }
                    ImGui::PushID("pager");
                    ImGui::BeginChild("##PagerRow", ImVec2(leftW, btnH), ImGuiChildFlags_NavFlattened);
                    drawPager(*L, false);
                    ImGui::EndChild();
                    ImGui::PopID();
                    ImGui::EndGroup();
                    ImGui::SameLine();
                    ImGui::BeginChild("##DetailCol", ImVec2(0, bodyH), ImGuiChildFlags_Borders | ImGuiChildFlags_NavFlattened);
                    if (L->selected >= 0) {
                        GameRow &row = L->rows[L->selected];
                        const char *t1 = langGetText(STR_DLGWBN_THIS_GAME);
                        const char *t2 = langGetText(STR_DLGWBN_WHO_ELSE);
                        if (button(t1, ImVec2(ImGui::CalcTextSize(t1).x + E * 1.2f, 0), &COL_BTN_PLAIN, !showWhoElse)) showWhoElse = false;
                        ImGui::SameLine();
                        if (button(t2, ImVec2(ImGui::CalcTextSize(t2).x + E * 1.2f, 0), &COL_BTN_PLAIN, showWhoElse)) showWhoElse = true;
                        float actionsH = btnH * 3.0f + ImGui::GetStyle().ItemSpacing.y * 4 + E * 0.4f;
                        ImGui::BeginChild("##DetailScroll", ImVec2(0, ImGui::GetContentRegionAvail().y - actionsH), ImGuiChildFlags_NavFlattened);
                        float sdx, sdy;
                        if (inputGamepadGetScrollDirection(&sdx, &sdy)) ImGui::SetScrollY(ImGui::GetScrollY() + sdy * ImGui::GetTextLineHeight());
                        if (showWhoElse) drawWhoElse(*L);
                        else drawDetails(row, false);
                        ImGui::EndChild();
                        drawActions(row, false);
                    } else if (!L->rows.empty()) {
                        ImGui::TextColored(COL_DIM, "%s", langGetText(STR_DLGWBN_SELECTPROMPT));
                    }
                    ImGui::EndChild();
                } else {
                    drawList(*L, listH, 0);
                    drawListStates(*L);
                    if (L->capped) {
                        ImGui::PushTextWrapPos(0.0f);
                        ImGui::TextColored(COL_WARN, "%s", fmt1(STR_DLGWBN_CAPPED_FMT, L->maxResults).c_str());
                        ImGui::PopTextWrapPos();
                    }
                    /* Sort, the pager and Who else played on one row. */
                    float rowY = ImGui::GetCursorPosY();
                    if (view == VIEW_FIND && panelH / E >= 24.0f) {
                        std::string lbl = fmtS(STR_DLGWBN_SORT_FMT, sortLabel(sort));
                        if (button(lbl.c_str(), ImVec2(ImGui::CalcTextSize(lbl.c_str()).x + E * 1.2f, btnH), &COL_BTN_PLAIN)) sortPopupRequest = true;
                        ImGui::SameLine();
                    } else if (L->fetched) {
                        ImGui::SetCursorPosY(rowY + (btnH - E) * 0.5f);
                        ImGui::TextColored(COL_DIM, "%s", fmt1(L->total == 1 ? STR_DLGWBN_GAMES_ONE : STR_DLGWBN_GAMES_FMT, L->total).c_str());
                        ImGui::SameLine();
                        ImGui::SetCursorPosY(rowY);
                    }
                    const char *who = langGetText(STR_DLGWBN_WHO_ELSE);
                    float whoW = ImGui::CalcTextSize(who).x + E * 1.2f;
                    float pagerW = ImGui::GetContentRegionAvail().x - whoW - ImGui::GetStyle().ItemSpacing.x;
                    ImGui::BeginChild("##PagerRow", ImVec2(pagerW, btnH), ImGuiChildFlags_NavFlattened);
                    drawPager(*L, true);
                    ImGui::EndChild();
                    ImGui::SameLine();
                    if (button(who, ImVec2(whoW, btnH), &COL_BTN_PLAIN)) ImGui::OpenPopup("##WhoElse");
                    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
                    ImGui::SetNextWindowSize(ImVec2(SDL_min(E * 26.0f, panelW), panelH * 0.85f));
                    if (ImGui::BeginPopupModal("##WhoElse", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize)) {
                        ImGui::BeginChild("##WhoList", ImVec2(0, ImGui::GetContentRegionAvail().y - btnH - ImGui::GetStyle().ItemSpacing.y * 2), ImGuiChildFlags_NavFlattened);
                        drawWhoElse(*L);
                        ImGui::EndChild();
                        bool closeWho = button(langGetText(STR_CLOSE), ImVec2(-1, btnH), &COL_BTN);
                        if (closeWho || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) ||
                            view != VIEW_FIND || L->loading) {
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndPopup();
                    }
                }
            }
            if (deckHints && !wide) {
                float y = ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - E * 1.1f;
                ImGui::SetCursorPosY(SDL_max(ImGui::GetCursorPosY(), y));
                drawHints(false);
            }
            /* A narrow window closes with the X, and its search link
             * buttons are in the Sort window. */
            if (wide) drawFooter();
        }

        /* A narrow window has no footer line for "Link copied." and the
         * like, so it floats over the bottom of the window. */
        if (!wide && !notice.empty() && SDL_GetTicks() < noticeUntil) {
            ImDrawList *fg = ImGui::GetForegroundDrawList();
            ImVec2 ts = ImGui::CalcTextSize(notice.c_str());
            ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
            ImVec2 a(wp.x + (ws.x - ts.x) * 0.5f - E * 0.8f, wp.y + ws.y - btnH * 2.2f);
            ImVec2 b(a.x + ts.x + E * 1.6f, a.y + ts.y + E * 0.9f);
            fg->AddRectFilled(a, b, col32(ImVec4(0.10f, 0.12f, 0.15f, 0.95f)), E * 0.4f);
            fg->AddRect(a, b, col32(COL_OK), E * 0.4f);
            fg->AddText(ImVec2(a.x + E * 0.8f, a.y + E * 0.45f), col32(COL_OK), notice.c_str());
        }

        handleKeys(L);
        drawEditor();
        drawSortPopup();
        drawDeleteConfirm();

        ImGui::End(); /* ##WbnBrowser */
        ImGui::End(); /* ##WbnBrowserBg */

        sdl3ImguiView3dSwitchNotice();
        dialogDrawNavOutline();
        keyboardUpdate();
        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 30, 30, 30, 255);
        SDL_RenderClear(renderer);
        if (hasBg) bgGameRenderWithOverlay(bg, renderer, winW, winH);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
        if (dialogPumpPrefsMovedWindow(window)) {
            dialogSetWindowSize(window, DIALOG_W, DIALOG_H);
            s = dialogRebuildForWindow(window);
            ImGui::GetStyle().FrameRounding = SDL_max(ImGui::GetStyle().FrameRounding, 4.0f * s);
        }
        dialogFrameCapEnd(frameCapStart);
    }

    imguiStarRatingDestroyIcons();
    destroyTrashIcons();

    /* Every worker is stopped and joined before curl is shut down:
     * httpDestroy is not safe while a thread is inside a transfer. */
    listCancel = detailCancel = downloadCancel = suggestCancel = 1;
    pendingValid[0] = pendingValid[1] = false;
    if (downloadThread.joinable()) downloadThread.join();
    if (detailThread.joinable()) detailThread.join();
    if (listThread.joinable()) listThread.join();
    if (suggestThread.joinable()) suggestThread.join();
    wbnGsResultFree(&listResult);
    /* Waits for a post still in flight; a POST cannot be cancelled. */
    wbn_comments_post_free(commentPost);
    commentPost = nullptr;
    /* A download that finished after the dialog was closed, or while it
     * was closing, and so was never taken. */
    if (doneDownload.memoryData) {
        free(doneDownload.memoryData);
        doneDownload.memoryData = nullptr;
    }
    /* Bytes handed over and then replaced by another choice in the same
     * frame (a file double-clicked as the download finished). */
    if (finalResult.action != WBN_BROWSER_PLAY_MEMORY && finalResult.memoryData) {
        free(finalResult.memoryData);
        finalResult.memoryData = nullptr;
        finalResult.memorySize = 0;
    }
    if (httpOk) httpDestroy();

    dialogDismissKeyboard(window);
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    dialogRestoreLogicalPresentation(renderer, savedLogW, savedLogH, savedLogMode);
#if !BOLO_MOBILE
    SDL_SetWindowResizable(window, true);
#endif
    SDL_FlushEvent(SDL_EVENT_QUIT);
    return finalResult;
}

} /* namespace */

extern "C" WbnBrowserResult imguiWbnBrowserShow(struct SDL_Window *window,
                                                struct SDL_Renderer *renderer) {
    Browser *b = new Browser(window, renderer);
    WbnBrowserResult r = b->run();
    delete b;
    return r;
}
