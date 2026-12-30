/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          Single Player modes
*Filename:      sp_modes.h
*Purpose:
*  The game types and scenarios the Single Player picker
*  offers, read from data/single_player.json, and what a
*  pick turns into: the map, the scripts the lobby applies,
*  and the bots with their teams.
*
*  Desktop only (WB_SP_PICKER). Files the web, iOS and
*  Android builds compile may include this header for the
*  switch and the declarations; they call nothing in it
*  unless WB_SP_PICKER is 1.
*********************************************************/

#ifndef SP_MODES_H
#define SP_MODES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !defined(__IPHONEOS__)
#define WB_SP_PICKER 1
#else
#define WB_SP_PICKER 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Where the file lives, beside the executable (as data/bot_names.json). */
#define SP_MODES_FILE "data/single_player.json"

#define SP_MODES_MAX          16
#define SP_GROUPS_MAX          8
#define SP_FACTS_MAX           6
#define SP_RULES_MAX           8
#define SP_BOT_SETTINGS_MAX    4
#define SP_SCRIPTS_MAX         4
#define SP_BOTS_MAX           15  /* MAX_BOT_SLOTS: every tank but the player's */
#define SP_BEATS_MAX           8
#define SP_SETTINGS_MAX       16  /* SCN_SETTINGS_MAX */

#define SP_ID_LEN             32
#define SP_LABEL_LEN          64
#define SP_LINE_LEN          256
#define SP_PARA_LEN          768
#define SP_PATH_LEN          256
#define SP_SCRIPT_LEN         64  /* LOBBY_SCENARIO_FILE_LEN */
#define SP_SETTING_ID_LEN     32  /* SCN_SETTING_ID_LEN */

/* Which side a bot setting's bots play on. */
typedef enum {
    SP_SIDE_ENEMY = 0,     /* against the player and the player's team */
    SP_SIDE_ALLY,          /* on the player's team */
    SP_SIDE_FREE_FOR_ALL   /* every tank for itself, the player's too */
} SpBotSide;

typedef struct {
    char      id[SP_ID_LEN];
    char      label[SP_LABEL_LEN];
    SpBotSide side;
    int       min;
    int       max;
    int       def;
} SpBotSetting;

typedef struct {
    char label[SP_ID_LEN];
    char value[SP_LABEL_LEN];
} SpFact;

/* One stretch of a mode's recording: from start to end, in seconds from the
   start of the round (end 0 or at or before start: the end of the
   recording), the view on the player named follow ("" leaves the view
   alone), the 2D clip's zoom for the stretch ("zoom" in the beat, 0 when
   not given: the recording's own), and the caption in big letters over the
   picture with the line of text under it. */
typedef struct {
    float start;
    float end;
    float zoom;
    char  follow[SP_LABEL_LEN];
    char  caption[SP_LABEL_LEN];
    char  text[SP_LINE_LEN];
} SpBeat;

typedef struct {
    char  id[SP_ID_LEN];
    char  group[SP_ID_LEN];
    char  name[SP_LABEL_LEN];
    char  summary[SP_LINE_LEN];
    SpFact facts[SP_FACTS_MAX];
    int   factCount;
    char  rules[SP_RULES_MAX][SP_PARA_LEN];
    int   ruleCount;
    char  howToWin[SP_PARA_LEN];   /* "" hides the How to win box */
    /* The map the game opens on, relative to the game's folder; "" is the
       map Single Player opens on with no map given (the built-in one). A
       scenario beside the map plays with it. */
    char  map[SP_PATH_LEN];
    /* Mods and scenarios from the mod folders, by file name, put on the
       lobby's script list in this order. */
    char  scripts[SP_SCRIPTS_MAX][SP_SCRIPT_LEN];
    int   scriptCount;
    SpBotSetting bots[SP_BOT_SETTINGS_MAX];
    int   botCount;
    int   maxTotal;                /* 0: no cap but SP_BOTS_MAX */
    char  botNote[SP_LINE_LEN];
    /* The recording the clip plays, and its beats, played in the order
       given and then from the first again. */
    char   recording[SP_PATH_LEN];
    SpBeat beats[SP_BEATS_MAX];
    int    beatCount;
    /* The 2D clip's zoom ("zoom" in the recording, 1 when not given): the
       Log Viewer's zoom step nearest it. A beat's own zoom wins over it. */
    float  zoom;
} SpMode;

typedef struct {
    char id[SP_ID_LEN];
    char label[SP_LABEL_LEN];
} SpGroup;

typedef struct {
    SpGroup groups[SP_GROUPS_MAX];
    int     groupCount;
    SpMode  modes[SP_MODES_MAX];
    int     modeCount;
} SpModeList;

/* Read the modes from a file. False when it is missing, does not parse or
   holds no usable mode; out then holds no modes. A mode with no id or name,
   or naming a group that is not listed, is skipped with a warning. */
bool spModesLoadFile(const char *path, SpModeList *out);
/* From SP_MODES_FILE beside the executable, then from the working folder. */
bool spModesLoadDefault(SpModeList *out);

/* The bot counts a mode opens with: each setting's default, kept within its
   min and max and the mode's total cap. */
void spModeBotDefaults(const SpMode *mode, int values[SP_BOT_SETTINGS_MAX]);
/* The most bots the mode allows in all. */
int  spModeBotCap(const SpMode *mode);
int  spModeBotTotal(const SpMode *mode, const int values[SP_BOT_SETTINGS_MAX]);
bool spModeBotCanAdd(const SpMode *mode, const int values[SP_BOT_SETTINGS_MAX],
                     int setting);
bool spModeBotCanRemove(const SpMode *mode,
                        const int values[SP_BOT_SETTINGS_MAX], int setting);
/* Bot counts by side. */
void spModeBotSides(const SpMode *mode, const int values[SP_BOT_SETTINGS_MAX],
                    int *enemies, int *allies, int *everyone);

/* The bots as teams: the player's team number (0 for none) and one team per
   bot, in the order they are made. Enemies are team 2, the player and allies
   team 1; in a free-for-all nobody has a team. Returns the bot count. */
int  spModeBotTeams(const SpMode *mode, const int values[SP_BOT_SETTINGS_MAX],
                    uint8_t *playerTeam, uint8_t teams[SP_BOTS_MAX]);

/* The [MENU] "Single Player Picker" preference: whether Single Player shows
   the picker before the lobby. On unless the player turned it off. */
bool spPickerEnabled(void);
void spPickerSetEnabled(bool on);

/* What the player chose on the page of a mode's script: the script's file
   name, as the lobby's list says it, and the value of each of its settings
   beside the one the script starts with. count 0: nothing to set. */
typedef struct {
    char file[SP_SCRIPT_LEN];
    int  count;
    struct {
        char    id[SP_SETTING_ID_LEN];
        int32_t value;
        int32_t def;
    } row[SP_SETTINGS_MAX];
} SpScriptSettings;

/* What the lobby does once it opens on a picked game: put the scripts on the
   list, set the settings chosen on the script's page, add the bots the Single Player start could not seat itself, and, for
   Play, start the round. Set by the start, read and cleared by the lobby. */
typedef struct {
    bool    active;
    bool    autoStart;
    int     scriptCount;
    char    scripts[SP_SCRIPTS_MAX][SP_SCRIPT_LEN];
    SpScriptSettings settings;
    int     botCount;
    uint8_t botTeams[SP_BOTS_MAX];
} SpLobbyPlan;

SpLobbyPlan *spLobbyPlan(void);
void         spLobbyPlanClear(void);

#ifdef __cplusplus
}
#endif

#endif /* SP_MODES_H */
