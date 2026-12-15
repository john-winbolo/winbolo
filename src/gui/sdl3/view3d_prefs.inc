/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          view3d_prefs
 * Filename:      view3d_prefs.inc
 * Purpose:
 *   The 3D view's settings (gamefront.h): their values as
 *   they stand until changed, and their reading from and
 *   writing to the preferences' WINDOW section, under the
 *   same keys on the desktop and the web. Included once by
 *   the front end of each build, gamefront.c or the web's
 *   gamefront_wasm.c, after gamefront.h and view3d_detail.h:
 *   it defines the settings, so no other file includes it.
 *   gameFrontView3dPrefsRead and gameFrontView3dPrefsWrite
 *   are called where that file reads and writes the rest of
 *   the WINDOW section.
 *********************************************************/

/* The quality with its Custom values (view3d_detail.h) where the 3D view
   is drawn: the desktop's 3D build and the web. Elsewhere the quality is
   kept as the number alone. */
#if defined(WINBOLO_SCENE3D) || defined(__EMSCRIPTEN__)
#define VIEW3D_PREFS_DETAIL 1
#else
#define VIEW3D_PREFS_DETAIL 0
#endif

bool  gameFrontView3d = FALSE;
float gameFrontView3dSlide = 0.0f;
float gameFrontView3dZoom = 1.0f;
int   gameFrontView3dOpen = VIEW3D_OPEN_TOP_DOWN;
bool  gameFrontView3dTiles = FALSE;
int   gameFrontView3d2dView = VIEW3D_2D_VIEW_CLASSIC;
int   gameFrontView3dQuality = 1;
#if VIEW3D_PREFS_DETAIL
/* The 3D view's Custom values, and whether they have been made. */
static bool  gameFrontView3dCustomSet = FALSE;
/* Whether a 3D quality has been chosen (View3dQuality.chosen): one never
   chosen is not written to the preferences. */
static bool  gameFrontView3dQualityChosen = FALSE;
static Scene3dDetail gameFrontView3dCustom;
#endif
bool  gameFrontView3dTankMotion = TRUE;
bool  gameFrontView3dHudArmour = TRUE;
bool  gameFrontView3dHudArrows = TRUE;
bool  gameFrontView3dHudBuilder = TRUE;
bool  gameFrontView3dHudBaseStock = TRUE;
bool  gameFrontView3dHudPillArmour = TRUE;
bool  gameFrontView3dHudBaseBeams = TRUE;
bool  gameFrontView3dGrid = TRUE;
bool  gameFrontView3dShake = TRUE;
bool  gameFrontView3dWind = TRUE;
bool  gameFrontView3dTopDown = FALSE;
int   gameFrontView3dCamHeading = VIEW3D_CAM_HEADING_FOLLOW;
bool  gameFrontView3dHullFollows = TRUE;
float gameFrontView3dTopAngle = VIEW3D_TOP_ANGLE_MAX;
float gameFrontView3dTurnTime = VIEW3D_TURN_TIME_DEFAULT;
bool  gameFrontView3dClouds = TRUE;
bool  gameFrontView3dCloudsOverhead = TRUE;
bool  gameFrontView3dTankSmoke = TRUE;
bool  gameFrontView3dTankFlags = TRUE;
int   gameFrontView3dSightDim = VIEW3D_SIGHT_DIM_DEFAULT;
int   gameFrontView3dSightBlur = 0;
bool  gameFrontView3dSightLine = FALSE;
int   gameFrontView3dFocusBlur = VIEW3D_FOCUS_BUILT_IN;
int   gameFrontView3dFocusStrength = VIEW3D_FOCUS_STRENGTH_DEFAULT;
float gameFrontView3dInsetSize = 160.0f;
float gameFrontView3dInsetZoom = 0.5f;
float gameFrontView3dInsetX = -1.0f;
float gameFrontView3dInsetY = -1.0f;
bool  gameFrontView3dHintShown = FALSE;

#if defined(WINBOLO_SCENE3D)
/* The last automatic quality check (auto_quality.h). */
AutoQualityLast gameFrontView3dCheck;
#endif

#if VIEW3D_PREFS_DETAIL

void gameFrontView3dQualityGet(View3dQuality *q) {
  if (q == NULL) return;
  q->choice = gameFrontView3dQuality;
  q->chosen = gameFrontView3dQualityChosen;
  q->customSet = gameFrontView3dCustomSet;
  if (gameFrontView3dCustomSet) {
    q->custom = gameFrontView3dCustom;
  } else {
    scene3dDetailPreset(SCENE3D_PRESET_MEDIUM, &q->custom);
  }
}

void gameFrontView3dQualityPut(const View3dQuality *q) {
  if (q == NULL) return;
  gameFrontView3dQuality = q->choice;
  gameFrontView3dQualityChosen = q->chosen;
  gameFrontView3dCustomSet = q->customSet;
  gameFrontView3dCustom = q->custom;
}

void gameFrontView3dDetailInEffect(Scene3dDetail *out) {
  View3dQuality q;
  gameFrontView3dQualityGet(&q);
  view3dQualityInEffect(&q, gameFrontView3dTankMotion, gameFrontView3dShake,
                        out);
}
#endif

/* The dim and blurs the active skin recommends; the view draws the player's
   own. */
void gameFrontView3dSkinValues(View3dSkinValues *out) {
  SkinInfo info;
  bool have = false;
  SkinSource *src;
  SDL_memset(out, 0, sizeof(*out));
  skinSourceLock();
  src = skinGetActiveSource();
  if (src != NULL) {
    skinSourceReadIni(src, &info);
    have = true;
  }
  skinSourceUnlock();
  if (!have) {
    return;
  }
  if (SKIN_NUMBER_SET(info.scene3d.sightDim)) {
    out->sightDim = (int)SDL_lroundf(info.scene3d.sightDim * 100.0f);
    out->named |= VIEW3D_SKIN_SIGHT_DIM;
  }
  if (SKIN_NUMBER_SET(info.scene3d.sightBlur)) {
    out->sightBlur = (int)SDL_lroundf(info.scene3d.sightBlur * 100.0f);
    out->named |= VIEW3D_SKIN_SIGHT_BLUR;
  }
  if (info.scene3d.focusBlur >= 0 &&
      info.scene3d.focusBlur < VIEW3D_FOCUS_KINDS) {
    out->focusBlur = (int)info.scene3d.focusBlur;
    out->named |= VIEW3D_SKIN_FOCUS_BLUR;
  }
  if (SKIN_NUMBER_SET(info.scene3d.focusBlurStrength)) {
    out->focusStrength =
        (int)SDL_lroundf(info.scene3d.focusBlurStrength * 100.0f);
    out->named |= VIEW3D_SKIN_FOCUS_STRENGTH;
  }
}

static void view3dPrefsIntToStr(int val, char *buf, int bufSize) {
  snprintf(buf, bufSize, "%d", val);
}

/* Reads every 3D view setting from the WINDOW section, each kept to its own
   range. */
static void gameFrontView3dPrefsRead(void) {
  char buff[FILENAME_MAX];
  prefsGetString("WINDOW", "3D View", "No", buff, FILENAME_MAX);
  gameFrontView3d = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Slide", "0", buff, FILENAME_MAX);
  gameFrontView3dSlide = (float)atof(buff);
  if (!(gameFrontView3dSlide > 0.0f)) gameFrontView3dSlide = 0.0f;
  if (gameFrontView3dSlide > 1.0f) gameFrontView3dSlide = 1.0f;
  prefsGetString("WINDOW", "3D View Zoom", "1", buff, FILENAME_MAX);
  gameFrontView3dZoom = (float)atof(buff);
  if (!(gameFrontView3dZoom > 0.0f) || gameFrontView3dZoom > 100.0f) {
    gameFrontView3dZoom = 1.0f;
  }
  prefsGetString("WINDOW", "3D View Opens", "2", buff, FILENAME_MAX);
  gameFrontView3dOpen = atoi(buff);
  if (gameFrontView3dOpen < VIEW3D_OPEN_AS_LEFT ||
      gameFrontView3dOpen > VIEW3D_OPEN_TOP_DOWN) {
    gameFrontView3dOpen = VIEW3D_OPEN_TOP_DOWN;
  }
  prefsGetString("WINDOW", "3D View Classic Tiles", "No", buff, FILENAME_MAX);
  gameFrontView3dTiles = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View 2D View", "0", buff, FILENAME_MAX);
  gameFrontView3d2dView = atoi(buff);
  if (gameFrontView3d2dView < VIEW3D_2D_VIEW_CLASSIC ||
      gameFrontView3d2dView > VIEW3D_2D_VIEW_SKIN) {
    gameFrontView3d2dView = VIEW3D_2D_VIEW_CLASSIC;
  }
#if VIEW3D_PREFS_DETAIL
  {
    View3dQuality quality;
    view3dQualityRead(&quality);
    gameFrontView3dQualityPut(&quality);
#if defined(WINBOLO_SCENE3D)
    autoQualityLastRead(&gameFrontView3dCheck);
#endif
    gameFrontView3dWind = view3dWindRead();
  }
#else
  prefsGetString("WINDOW", "3D View Quality", "1", buff, FILENAME_MAX);
  gameFrontView3dQuality = atoi(buff);
  if (gameFrontView3dQuality < 0 || gameFrontView3dQuality > 4) {
    gameFrontView3dQuality = 1;
  }
#endif
  prefsGetString("WINDOW", "3D View Tank Motion", "Yes", buff, FILENAME_MAX);
  gameFrontView3dTankMotion = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Armour Bar", "Yes", buff, FILENAME_MAX);
  gameFrontView3dHudArmour = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Edge Arrows", "Yes", buff, FILENAME_MAX);
  gameFrontView3dHudArrows = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Builder Marker", "Yes", buff, FILENAME_MAX);
  gameFrontView3dHudBuilder = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Base Stock", "Yes", buff, FILENAME_MAX);
  gameFrontView3dHudBaseStock = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Pillbox Armour", "Yes", buff, FILENAME_MAX);
  gameFrontView3dHudPillArmour = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Base Beams", "Yes", buff, FILENAME_MAX);
  gameFrontView3dHudBaseBeams = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Grid", "Yes", buff, FILENAME_MAX);
  gameFrontView3dGrid = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Camera Shake", "Yes", buff, FILENAME_MAX);
  gameFrontView3dShake = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Top Down", "No", buff, FILENAME_MAX);
  gameFrontView3dTopDown = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Camera Heading", "0", buff, FILENAME_MAX);
  gameFrontView3dCamHeading = atoi(buff);
  if (gameFrontView3dCamHeading < 0 ||
      gameFrontView3dCamHeading >= VIEW3D_CAM_HEADING_COUNT) {
    gameFrontView3dCamHeading = VIEW3D_CAM_HEADING_FOLLOW;
  }
  prefsGetString("WINDOW", "3D View Hull Follows Travel", "Yes", buff,
                 FILENAME_MAX);
  gameFrontView3dHullFollows = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Top Angle", "90", buff, FILENAME_MAX);
  gameFrontView3dTopAngle = (float)atof(buff);
  if (!(gameFrontView3dTopAngle >= VIEW3D_TOP_ANGLE_MIN) ||
      gameFrontView3dTopAngle > VIEW3D_TOP_ANGLE_MAX) {
    gameFrontView3dTopAngle = VIEW3D_TOP_ANGLE_MAX;
  }
  prefsGetString("WINDOW", "3D View Turn Time", "0", buff, FILENAME_MAX);
  gameFrontView3dTurnTime = (float)atof(buff);
  if (!(gameFrontView3dTurnTime >= 0.0f) ||
      gameFrontView3dTurnTime > VIEW3D_TURN_TIME_MAX) {
    gameFrontView3dTurnTime = VIEW3D_TURN_TIME_DEFAULT;
  }
  prefsGetString("WINDOW", "3D View Clouds", "Yes", buff, FILENAME_MAX);
  gameFrontView3dClouds = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Clouds Overhead", "Yes", buff,
                 FILENAME_MAX);
  gameFrontView3dCloudsOverhead = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Smoke From Own Tank", "Yes", buff,
                 FILENAME_MAX);
  gameFrontView3dTankSmoke = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Flags On Tanks", "Yes", buff,
                 FILENAME_MAX);
  gameFrontView3dTankFlags = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Dim Out Of Sight", "100", buff,
                 FILENAME_MAX);
  gameFrontView3dSightDim = atoi(buff);
  if (gameFrontView3dSightDim < 0 || gameFrontView3dSightDim > 100) {
    gameFrontView3dSightDim = VIEW3D_SIGHT_DIM_DEFAULT;
  }
  prefsGetString("WINDOW", "3D View Blur Out Of Sight", "0", buff,
                 FILENAME_MAX);
  gameFrontView3dSightBlur = atoi(buff);
  if (gameFrontView3dSightBlur < 0 ||
      gameFrontView3dSightBlur > VIEW3D_SIGHT_BLUR_MAX) {
    gameFrontView3dSightBlur = 0;
  }
  prefsGetString("WINDOW", "3D View Line Round Sight", "No", buff,
                 FILENAME_MAX);
  gameFrontView3dSightLine = YESNO_TO_TRUEFALSE(buff[0]);
  prefsGetString("WINDOW", "3D View Focus Blur", "0", buff, FILENAME_MAX);
  gameFrontView3dFocusBlur = atoi(buff);
  if (gameFrontView3dFocusBlur < 0 ||
      gameFrontView3dFocusBlur >= VIEW3D_FOCUS_KINDS) {
    gameFrontView3dFocusBlur = VIEW3D_FOCUS_BUILT_IN;
  }
  prefsGetString("WINDOW", "3D View Focus Blur Strength", "100", buff,
                 FILENAME_MAX);
  gameFrontView3dFocusStrength = atoi(buff);
  if (gameFrontView3dFocusStrength < 0 ||
      gameFrontView3dFocusStrength > VIEW3D_FOCUS_STRENGTH_MAX) {
    gameFrontView3dFocusStrength = VIEW3D_FOCUS_STRENGTH_DEFAULT;
  }
  prefsGetString("WINDOW", "3D View Corner Map Size", "160", buff, FILENAME_MAX);
  gameFrontView3dInsetSize = (float)atof(buff);
  if (!(gameFrontView3dInsetSize > 0.0f)) gameFrontView3dInsetSize = 160.0f;
  prefsGetString("WINDOW", "3D View Corner Map Zoom", "0.5", buff, FILENAME_MAX);
  gameFrontView3dInsetZoom = (float)atof(buff);
  /* Held to the ends of the map's zoom steps (overview_camera.h: 0.5x to
     4x), which is all the wheel gives; one that is not a number reads as the
     default. */
  if (!(gameFrontView3dInsetZoom >= 0.5f)) {
    gameFrontView3dInsetZoom = 0.5f;
  } else if (gameFrontView3dInsetZoom > 4.0f) {
    gameFrontView3dInsetZoom = 4.0f;
  }
  prefsGetString("WINDOW", "3D View Corner Map X", "-1", buff, FILENAME_MAX);
  gameFrontView3dInsetX = (float)atof(buff);
  prefsGetString("WINDOW", "3D View Corner Map Y", "-1", buff, FILENAME_MAX);
  gameFrontView3dInsetY = (float)atof(buff);
  /* A place is a whole pixel from the scene's corner, kept inside the scene
     when drawn, or -1 for the corner it starts in until dragged. Anything
     else, a part of a pair included, reads as not placed. */
  if (!(gameFrontView3dInsetX >= 0.0f && gameFrontView3dInsetX <= 65535.0f &&
        gameFrontView3dInsetY >= 0.0f && gameFrontView3dInsetY <= 65535.0f)) {
    gameFrontView3dInsetX = -1.0f;
    gameFrontView3dInsetY = -1.0f;
  } else {
    gameFrontView3dInsetX = SDL_floorf(gameFrontView3dInsetX);
    gameFrontView3dInsetY = SDL_floorf(gameFrontView3dInsetY);
  }
  prefsGetString("WINDOW", "3D View Hint Shown", "No", buff, FILENAME_MAX);
  gameFrontView3dHintShown = YESNO_TO_TRUEFALSE(buff[0]);
}

/* Writes every 3D view setting to the WINDOW section. */
static void gameFrontView3dPrefsWrite(void) {
  char buff[FILENAME_MAX];
  {
    bool view3d = gameFrontView3d;
    float slide = gameFrontView3dSlide;
#if defined(WINBOLO_SCENE3D) && defined(WINBOLO_DEBUG_SWITCHES)
    /* Debug pictures that changed the view save what they found. */
    sdl3ImguiDebugViewHeld(&view3d, &slide);
#endif
    prefsSetString("WINDOW", "3D View", TRUEFALSE_TO_STR(view3d));
    SDL_snprintf(buff, sizeof(buff), "%.2f", (double)slide);
    prefsSetString("WINDOW", "3D View Slide", buff);
  }
  SDL_snprintf(buff, sizeof(buff), "%.2f", (double)gameFrontView3dZoom);
  prefsSetString("WINDOW", "3D View Zoom", buff);
  view3dPrefsIntToStr(gameFrontView3dOpen, buff, sizeof(buff));
  prefsSetString("WINDOW", "3D View Opens", buff);
  prefsSetString("WINDOW", "3D View Classic Tiles",
                 TRUEFALSE_TO_STR(gameFrontView3dTiles));
  view3dPrefsIntToStr(gameFrontView3d2dView, buff, sizeof(buff));
  prefsSetString("WINDOW", "3D View 2D View", buff);
#if VIEW3D_PREFS_DETAIL
  {
    View3dQuality quality;
    gameFrontView3dQualityGet(&quality);
    view3dQualityWrite(&quality);
#if defined(WINBOLO_SCENE3D)
    autoQualityLastWrite(&gameFrontView3dCheck);
#endif
    view3dWindWrite(gameFrontView3dWind);
  }
#else
  view3dPrefsIntToStr(gameFrontView3dQuality, buff, sizeof(buff));
  prefsSetString("WINDOW", "3D View Quality", buff);
#endif
  prefsSetString("WINDOW", "3D View Tank Motion",
                 TRUEFALSE_TO_STR(gameFrontView3dTankMotion));
  prefsSetString("WINDOW", "3D View Armour Bar",
                 TRUEFALSE_TO_STR(gameFrontView3dHudArmour));
  prefsSetString("WINDOW", "3D View Edge Arrows",
                 TRUEFALSE_TO_STR(gameFrontView3dHudArrows));
  prefsSetString("WINDOW", "3D View Builder Marker",
                 TRUEFALSE_TO_STR(gameFrontView3dHudBuilder));
  prefsSetString("WINDOW", "3D View Base Stock",
                 TRUEFALSE_TO_STR(gameFrontView3dHudBaseStock));
  prefsSetString("WINDOW", "3D View Pillbox Armour",
                 TRUEFALSE_TO_STR(gameFrontView3dHudPillArmour));
  prefsSetString("WINDOW", "3D View Base Beams",
                 TRUEFALSE_TO_STR(gameFrontView3dHudBaseBeams));
  prefsSetString("WINDOW", "3D View Grid",
                 TRUEFALSE_TO_STR(gameFrontView3dGrid));
  prefsSetString("WINDOW", "3D View Camera Shake",
                 TRUEFALSE_TO_STR(gameFrontView3dShake));
  prefsSetString("WINDOW", "3D View Top Down",
                 TRUEFALSE_TO_STR(gameFrontView3dTopDown));
  view3dPrefsIntToStr(gameFrontView3dCamHeading, buff, sizeof(buff));
  prefsSetString("WINDOW", "3D View Camera Heading", buff);
  prefsSetString("WINDOW", "3D View Hull Follows Travel",
                 TRUEFALSE_TO_STR(gameFrontView3dHullFollows));
  SDL_snprintf(buff, sizeof(buff), "%.0f", (double)gameFrontView3dTopAngle);
  prefsSetString("WINDOW", "3D View Top Angle", buff);
  SDL_snprintf(buff, sizeof(buff), "%.2f", (double)gameFrontView3dTurnTime);
  prefsSetString("WINDOW", "3D View Turn Time", buff);
  prefsSetString("WINDOW", "3D View Clouds",
                 TRUEFALSE_TO_STR(gameFrontView3dClouds));
  prefsSetString("WINDOW", "3D View Clouds Overhead",
                 TRUEFALSE_TO_STR(gameFrontView3dCloudsOverhead));
  prefsSetString("WINDOW", "3D View Smoke From Own Tank",
                 TRUEFALSE_TO_STR(gameFrontView3dTankSmoke));
  prefsSetString("WINDOW", "3D View Flags On Tanks",
                 TRUEFALSE_TO_STR(gameFrontView3dTankFlags));
  view3dPrefsIntToStr(gameFrontView3dSightDim, buff, sizeof(buff));
  prefsSetString("WINDOW", "3D View Dim Out Of Sight", buff);
  view3dPrefsIntToStr(gameFrontView3dSightBlur, buff, sizeof(buff));
  prefsSetString("WINDOW", "3D View Blur Out Of Sight", buff);
  prefsSetString("WINDOW", "3D View Line Round Sight",
                 TRUEFALSE_TO_STR(gameFrontView3dSightLine));
  view3dPrefsIntToStr(gameFrontView3dFocusBlur, buff, sizeof(buff));
  prefsSetString("WINDOW", "3D View Focus Blur", buff);
  view3dPrefsIntToStr(gameFrontView3dFocusStrength, buff, sizeof(buff));
  prefsSetString("WINDOW", "3D View Focus Blur Strength", buff);
  SDL_snprintf(buff, sizeof(buff), "%.0f", (double)gameFrontView3dInsetSize);
  prefsSetString("WINDOW", "3D View Corner Map Size", buff);
  SDL_snprintf(buff, sizeof(buff), "%.2f", (double)gameFrontView3dInsetZoom);
  prefsSetString("WINDOW", "3D View Corner Map Zoom", buff);
  SDL_snprintf(buff, sizeof(buff), "%.0f", (double)gameFrontView3dInsetX);
  prefsSetString("WINDOW", "3D View Corner Map X", buff);
  SDL_snprintf(buff, sizeof(buff), "%.0f", (double)gameFrontView3dInsetY);
  prefsSetString("WINDOW", "3D View Corner Map Y", buff);
  prefsSetString("WINDOW", "3D View Hint Shown",
                 TRUEFALSE_TO_STR(gameFrontView3dHintShown));
}
