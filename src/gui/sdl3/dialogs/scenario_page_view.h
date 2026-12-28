/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          Scenario page view
*Filename:      scenario_page_view.h
*Purpose:
*  Draws the page a script describes for itself
*  (scenario_page.h) in the ImGui window the caller has
*  open, at the width that is left in it. The Single Player
*  screen and the lobby draw the same page through this.
*
*  Nothing here keeps a setting's value or sends one: the
*  caller hands in the values that hold, and gets back the
*  ones the player changed this frame.
*
*  A page may name a panel, a part the game draws in code:
*
*    { type = "panel", name = "boss_list",
*      { type = "text", text = "Drawn by an older game." } }
*
*  The code registers it with scenarioPagePanelRegister. A
*  game that has no panel of that name draws the element's
*  children in its place.
*********************************************************/

#ifndef SCENARIO_PAGE_VIEW_H
#define SCENARIO_PAGE_VIEW_H

#include "scenario_page.h"
#include "scenario_page_eval.h"  /* SCN_PAGE_NAME_LEN */

typedef struct {
    char    id[SCN_SETTING_ID_LEN];
    int32_t value;
} ScnPageChange;

typedef struct ScnPageView {
    const ScnPage    *page;
    /* The script's file name, whose saved values the page reads. */
    const char       *file;
    /* Whether the script's saves are on this computer. False, and every
       save.<key> is a value that was never saved. */
    bool              localSaves;
    const ScnSetting *rows;
    int               numRows;
    const int32_t    *values;      /* values[i] is rows[i]'s */
    const bool       *locked;      /* the server's operator holds it; or NULL */
    bool              canEdit;

    /* What the player changed this frame. */
    ScnPageChange     changes[SCN_SETTINGS_MAX];
    int               numChanges;

    /* Whether bots can be added now. False, and a button that adds some is
       greyed out: on the Single Player screen, which has no lobby yet. */
    bool              canAddBots;
    /* What a button asked for this frame: addBots bots, 0 for none, in the
       brain mode addMode, on lobby team addTeam, 0 for any. */
    int               addBots;
    int               addTeam;
    char              addMode[SCN_PAGE_NAME_LEN];
} ScnPageView;

#ifdef __cplusplus
extern "C" {
#endif

/* Whether there is anything to draw. */
bool scenarioPageViewHas(const ScnPage *page);

/* Draws the page from the cursor down. s is the dialog's scale. */
void scenarioPageViewDraw(ScnPageView *v, float s);

/* The player set a setting to a value. For a panel; the page's own controls
   use it too. A value the setting already has, one the operator holds and
   one the setting cannot hold are all left alone. */
void scenarioPageViewChange(ScnPageView *v, const char *id, int32_t value);

/* A panel's draw function: from the cursor down, no wider than width. It may
   use ImGui, read v, and call scenarioPageViewChange. */
typedef void (*ScnPagePanelDraw)(ScnPageView *v, float width, float s);

/* Names a panel pages can use. name is kept and not copied; a literal is
   meant. A name registered twice is drawn by the later. */
void scenarioPagePanelRegister(const char *name, ScnPagePanelDraw draw);

/* How one value of a setting reads, into out: the number, On or Off for a
   bool setting, or the script's word for a choice setting, marked as the
   default when it is. */
void scenarioSettingText(const ScnSetting *st, int32_t v, char *out,
                         size_t outLen);

#ifdef __cplusplus
}
#endif

#endif /* SCENARIO_PAGE_VIEW_H */
