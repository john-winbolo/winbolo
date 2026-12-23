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
 *Name:          Director File
 *Filename:      director_file.c
 *Purpose:
 *  See director_file.h.
 *********************************************************/

#include "director_file.h"
#include "../gui/sdl3/scene3d/scene3d_handover.h"  /* the change's own seconds */

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The most words a line is split into; a camera line has the most, nine,
 * and more where it follows a player whose name has spaces in it. */
#define DIR_WORDS_MAX 16
/* The longest line read; the rest of a longer one is a fault. */
#define DIR_TEXT_LINE_MAX 2048

static void dirShotDefaults(LvDirShot *s) {
  memset(s, 0, sizeof(*s));
  s->warmupMs = LV_DIR_DEFAULT_WARMUP;
  s->view = LV_DIR_VIEW_CLASSIC;
  snprintf(s->skin, sizeof(s->skin), "%s", LV_DIR_DEFAULT_SKIN);
  s->followSlot = 0;
  s->zoom = 0;
  s->quality = LV_DIR_DEFAULT_QUALITY;
  /* White text with a soft dark edge, which reads over bright ground and
     over black and white alike. */
  s->style.colour[0] = s->style.colour[1] = s->style.colour[2] = 255;
  s->style.size = 0.06f;
  s->style.fade = 0.3f;
  s->style.bold = true;
  s->style.outline = 0.07f;
  s->style.soft = 0.05f;
  s->style.outlineOpacity = 0.75f;
  s->style.band = false;
  s->style.bandOpacity = 0.5f;
}

void lvDirDefaults(LvDirector *d) {
  memset(d, 0, sizeof(*d));
  snprintf(d->out, sizeof(d->out), "%s", LV_DIR_DEFAULT_OUT);
  d->width = LV_DIR_DEFAULT_W;
  d->height = LV_DIR_DEFAULT_H;
  d->fitExact = false;
  d->rate = LV_DIR_DEFAULT_RATE;
  d->videoCrf = LV_DIR_DEFAULT_CRF;
  d->videoKeepFrames = true;
  snprintf(d->videoPreset, sizeof(d->videoPreset), "%s", LV_DIR_DEFAULT_PRESET);
  dirShotDefaults(&d->defaults);
}

static void dirFault(char *err, size_t errLen, int line, const char *fmt, ...) {
  char what[512];
  va_list ap;

  if (err == NULL || errLen == 0) return;
  va_start(ap, fmt);
  vsnprintf(what, sizeof(what), fmt, ap);
  va_end(ap);
  if (line > 0) {
    snprintf(err, errLen, "line %d: %s", line, what);
  } else {
    snprintf(err, errLen, "%s", what);
  }
}

/* A number of seconds or pixels, the whole word read. */
static bool dirNumber(const char *word, double *out) {
  char *end = NULL;
  double v;

  if (word == NULL || *word == '\0') return false;
  v = strtod(word, &end);
  if (end == word || *end != '\0' || !isfinite(v)) return false;
  *out = v;
  return true;
}

static bool dirWhole(const char *word, int *out) {
  char *end = NULL;
  long v;

  if (word == NULL || *word == '\0') return false;
  v = strtol(word, &end, 10);
  if (end == word || *end != '\0' || v < -1000000L || v > 1000000L) return false;
  *out = (int)v;
  return true;
}

/* Seconds, not negative, to whole entries in ms: the nearest entry. */
static bool dirSeconds(const char *word, uint32_t *ms) {
  double s;

  if (!dirNumber(word, &s) || s < 0.0 || s > 3600000.0) return false;
  *ms = (uint32_t)floor(s * LV_DIR_ENTRIES_A_SECOND + 0.5) * LV_DIR_TICK_MS;
  return true;
}

/* The rest of the line after the first `skip` words, trimmed, with one pair of
 * surrounding double quotes taken off. */
static bool dirRest(const char *line, int skip, char *out, size_t outLen) {
  const char *p = line;
  size_t n;
  int i;

  for (i = 0; i < skip; i++) {
    while (*p == ' ' || *p == '\t') p++;
    while (*p != '\0' && *p != ' ' && *p != '\t') p++;
  }
  while (*p == ' ' || *p == '\t') p++;
  n = strlen(p);
  while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
  if (n >= 2 && p[0] == '"' && p[n - 1] == '"') {
    p++;
    n -= 2;
  }
  if (n == 0 || n >= outLen) return false;
  memcpy(out, p, n);
  out[n] = '\0';
  return true;
}

static int dirSplit(char *copy, char **words) {
  int count = 0;
  char *p = copy;

  while (*p != '\0') {
    while (*p == ' ' || *p == '\t') *p++ = '\0';
    if (*p == '\0') break;
    if (count == DIR_WORDS_MAX) return DIR_WORDS_MAX + 1;
    words[count++] = p;
    while (*p != '\0' && *p != ' ' && *p != '\t') p++;
  }
  return count;
}

static bool dirNameOk(const char *name) {
  size_t i, n = strlen(name);

  if (n == 0 || n >= LV_DIR_NAME_MAX) return false;
  for (i = 0; i < n; i++) {
    unsigned char c = (unsigned char)name[i];
    if (!isalnum(c) && c != '-' && c != '_') return false;
  }
  return true;
}

static int dirHex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static bool dirBackdrop(char **words, int count, uint8_t rgb[3]) {
  int i;

  if (count == 2 && words[1][0] == '#' && strlen(words[1]) == 7) {
    for (i = 0; i < 3; i++) {
      int hi = dirHex(words[1][1 + i * 2]);
      int lo = dirHex(words[1][2 + i * 2]);
      if (hi < 0 || lo < 0) return false;
      rgb[i] = (uint8_t)(hi * 16 + lo);
    }
    return true;
  }
  if (count != 4) return false;
  for (i = 0; i < 3; i++) {
    int v;
    if (!dirWhole(words[1 + i], &v) || v < 0 || v > 255) return false;
    rgb[i] = (uint8_t)v;
  }
  return true;
}

/* A colour as one word, #RRGGBB. */
static bool dirHexColour(const char *word, uint8_t rgb[3]) {
  char *words[2];
  words[0] = NULL;
  words[1] = (char *)word;
  return word != NULL && word[0] == '#' && dirBackdrop(words, 2, rgb);
}

/* A share from lo to hi. */
static bool dirShare(const char *word, double lo, double hi, double *out) {
  return dirNumber(word, out) && *out >= lo && *out <= hi;
}

/* A time of a text or frame line as seconds from the shot's first picture:
 * +N is N from it, a plain number seconds of the recording (from a card's
 * start in a card), and "end" the shot's end when allowEnd. */
static bool dirShotTime(const char *word, const LvDirShot *s, bool allowEnd, double *out) {
  double v;

  if (allowEnd && strcmp(word, "end") == 0) {
    *out = (double)(s->toMs - s->fromMs) / 1000.0;
    return true;
  }
  if (word[0] == '+') {
    if (!dirNumber(word + 1, &v) || v < 0.0 || v > 3600000.0) return false;
    *out = v;
    return true;
  }
  if (!dirNumber(word, &v) || v < 0.0 || v > 3600000.0) return false;
  *out = (s->view == LV_DIR_VIEW_CARD) ? v : v - (double)s->fromMs / 1000.0;
  return true;
}

/* A line split into words where a word in double quotes may hold spaces, \n
 * (a line break), \" and \\; for text and image lines. */
#define DIR_TOKENS_MAX 32
typedef struct DirTokens {
  int   count;
  char *word[DIR_TOKENS_MAX];
  char  buf[DIR_TEXT_LINE_MAX + DIR_TOKENS_MAX];
} DirTokens;

static bool dirTokenise(const char *line, DirTokens *t, const char **why) {
  const char *p = line;
  size_t o = 0;

  t->count = 0;
  for (;;) {
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') return true;
    if (t->count == DIR_TOKENS_MAX) {
      *why = "too many words";
      return false;
    }
    t->word[t->count] = t->buf + o;
    if (*p == '"') {
      p++;
      while (*p != '"') {
        if (*p == '\0') {
          *why = "the words in double quotes have no closing \"";
          return false;
        }
        if (*p == '\\' && (p[1] == 'n' || p[1] == '"' || p[1] == '\\')) {
          t->buf[o++] = (p[1] == 'n') ? '\n' : p[1];
          p += 2;
        } else {
          t->buf[o++] = *p++;
        }
      }
      p++;
      if (*p != '\0' && *p != ' ' && *p != '\t') {
        *why = "a closing \" is followed by a space or the line's end";
        return false;
      }
    } else {
      while (*p != '\0' && *p != ' ' && *p != '\t') t->buf[o++] = *p++;
    }
    t->buf[o++] = '\0';
    t->count++;
  }
}

/* text FROM TO "WORDS" [OPTIONS], into s. False with err written. */
static bool dirText(const char *line, LvDirShot *s, int lineNo, char *err, size_t errLen) {
  static const char *const places[] = {"centre", "top", "bottom", "lower-left",
                                       "lower-centre", "lower-right", "top-left",
                                       "top-right"};
  DirTokens *tok;
  LvDirText txt;
  const char *why = NULL;
  double length = (double)(s->toMs - s->fromMs) / 1000.0;
  double v;
  int i, p;
  bool ok = false;

  tok = (DirTokens *)malloc(sizeof(DirTokens));
  if (tok == NULL) {
    dirFault(err, errLen, lineNo, "out of memory");
    return false;
  }
  memset(&txt, 0, sizeof(txt));
  txt.place = LV_DIR_PLACE_CENTRE;
  txt.align = LV_DIR_ALIGN_PLACE;
  txt.fade = -1.0f;
  txt.line = lineNo;
  if (!dirTokenise(line, tok, &why)) {
    dirFault(err, errLen, lineNo, "%s", why);
    goto done;
  }
  if (tok->count < 4 || !dirShotTime(tok->word[1], s, false, &txt.from) ||
      !dirShotTime(tok->word[2], s, true, &txt.to)) {
    dirFault(err, errLen, lineNo, "text takes FROM TO \"WORDS\": FROM and TO seconds of the "
                                  "recording, +seconds from the shot's start, or end for TO");
    goto done;
  }
  if (txt.to <= txt.from) {
    dirFault(err, errLen, lineNo, "a text's TO must be after its FROM");
    goto done;
  }
  if (txt.from >= length - 1e-9 || txt.to <= 1e-9) {
    dirFault(err, errLen, lineNo, "the text is not shown: its times are outside the shot "
                                  "(%.2f to %.2f s from its start; the shot is %.2f s long)",
             txt.from, txt.to, length);
    goto done;
  }
  if (tok->word[3][0] == '\0' || strlen(tok->word[3]) >= sizeof(txt.words)) {
    dirFault(err, errLen, lineNo, "a text's words are 1 to %d bytes", LV_DIR_TEXT_MAX - 1);
    goto done;
  }
  snprintf(txt.words, sizeof(txt.words), "%s", tok->word[3]);
  for (i = 4; i < tok->count; i++) {
    const char *w = tok->word[i];
    bool known = false;
    for (p = 0; p < 8; p++) {
      if (strcmp(w, places[p]) == 0 || (p == 0 && strcmp(w, "center") == 0) ||
          (p == 4 && strcmp(w, "lower-center") == 0)) {
        txt.place = p;
        known = true;
      }
    }
    if (known) continue;
    if (strcmp(w, "at") == 0) {
      double x, y;
      if (i + 2 >= tok->count || !dirShare(tok->word[i + 1], 0.0, 1.0, &x) ||
          !dirShare(tok->word[i + 2], 0.0, 1.0, &y)) {
        dirFault(err, errLen, lineNo, "at takes X and Y, shares of the picture, 0 to 1");
        goto done;
      }
      txt.place = LV_DIR_PLACE_AT;
      txt.x = (float)x;
      txt.y = (float)y;
      i += 2;
    } else if (strcmp(w, "align") == 0) {
      const char *a = (i + 1 < tok->count) ? tok->word[i + 1] : "";
      if (strcmp(a, "left") == 0) {
        txt.align = LV_DIR_ALIGN_LEFT;
      } else if (strcmp(a, "centre") == 0 || strcmp(a, "center") == 0) {
        txt.align = LV_DIR_ALIGN_CENTRE;
      } else if (strcmp(a, "right") == 0) {
        txt.align = LV_DIR_ALIGN_RIGHT;
      } else {
        dirFault(err, errLen, lineNo, "align takes left, centre or right");
        goto done;
      }
      i++;
    } else if (strcmp(w, "size") == 0) {
      if (i + 1 >= tok->count || !dirShare(tok->word[i + 1], LV_DIR_TEXT_SIZE_MIN - 1e-6,
                                           LV_DIR_TEXT_SIZE_MAX + 1e-6, &v)) {
        dirFault(err, errLen, lineNo, "a text's size is a share of the picture's height, "
                                      "%g to %g", (double)LV_DIR_TEXT_SIZE_MIN,
                 (double)LV_DIR_TEXT_SIZE_MAX);
        goto done;
      }
      txt.size = (float)v;
      i++;
    } else if (strcmp(w, "colour") == 0 || strcmp(w, "color") == 0) {
      if (i + 1 >= tok->count || !dirHexColour(tok->word[i + 1], txt.colour)) {
        dirFault(err, errLen, lineNo, "a text's colour is #RRGGBB");
        goto done;
      }
      txt.hasColour = true;
      i++;
    } else if (strcmp(w, "fade") == 0) {
      if (i + 1 >= tok->count || !dirShare(tok->word[i + 1], 0.0, 60.0, &v)) {
        dirFault(err, errLen, lineNo, "a text's fade is seconds, 0 to 60");
        goto done;
      }
      txt.fade = (float)v;
      i++;
    } else {
      dirFault(err, errLen, lineNo, "a text line does not take \"%s\" (a place, at X Y, "
                                    "align, size, colour or fade)", w);
      goto done;
    }
  }
  if (s->textCount == LV_DIR_TEXTS_MAX) {
    dirFault(err, errLen, lineNo, "a shot has at most %d text lines", LV_DIR_TEXTS_MAX);
    goto done;
  }
  s->text[s->textCount++] = txt;
  ok = true;
done:
  free(tok);
  return ok;
}

/* image PATH [fit|fill|size F] [at X Y], into s. False with err written. */
static bool dirImage(const char *line, LvDirShot *s, int lineNo, char *err, size_t errLen) {
  DirTokens *tok;
  LvDirImage img;
  const char *why = NULL;
  double v;
  int i;
  bool ok = false;

  tok = (DirTokens *)malloc(sizeof(DirTokens));
  if (tok == NULL) {
    dirFault(err, errLen, lineNo, "out of memory");
    return false;
  }
  memset(&img, 0, sizeof(img));
  img.fit = LV_DIR_IMAGE_FIT;
  img.x = img.y = 0.5f;
  img.line = lineNo;
  if (!dirTokenise(line, tok, &why)) {
    dirFault(err, errLen, lineNo, "%s", why);
    goto done;
  }
  if (tok->count < 2 || tok->word[1][0] == '\0' ||
      strlen(tok->word[1]) >= sizeof(img.path)) {
    dirFault(err, errLen, lineNo, "image needs a picture's path");
    goto done;
  }
  snprintf(img.path, sizeof(img.path), "%s", tok->word[1]);
  for (i = 2; i < tok->count; i++) {
    const char *w = tok->word[i];
    if (strcmp(w, "fit") == 0) {
      img.fit = LV_DIR_IMAGE_FIT;
    } else if (strcmp(w, "fill") == 0) {
      img.fit = LV_DIR_IMAGE_FILL;
    } else if (strcmp(w, "size") == 0) {
      if (i + 1 >= tok->count || !dirShare(tok->word[i + 1], 0.01, 4.0, &v)) {
        dirFault(err, errLen, lineNo, "an image's size is a share of the picture's height, "
                                      "0.01 to 4");
        goto done;
      }
      img.fit = LV_DIR_IMAGE_SIZE;
      img.size = (float)v;
      i++;
    } else if (strcmp(w, "at") == 0) {
      double x, y;
      if (i + 2 >= tok->count || !dirShare(tok->word[i + 1], -1.0, 2.0, &x) ||
          !dirShare(tok->word[i + 2], -1.0, 2.0, &y)) {
        dirFault(err, errLen, lineNo, "at takes X and Y, shares of the picture, -1 to 2");
        goto done;
      }
      img.x = (float)x;
      img.y = (float)y;
      i += 2;
    } else {
      dirFault(err, errLen, lineNo, "an image line does not take \"%s\" (fit, fill, size F "
                                    "or at X Y)", w);
      goto done;
    }
  }
  if (s->imageCount == LV_DIR_IMAGES_MAX) {
    dirFault(err, errLen, lineNo, "a shot has at most %d images", LV_DIR_IMAGES_MAX);
    goto done;
  }
  s->image[s->imageCount++] = img;
  ok = true;
done:
  free(tok);
  return ok;
}

/* frame TIME SCALE [X Y] [GLIDE], into s among the others in order of time.
 * False with err written. */
static bool dirFrameLine(char **words, int count, LvDirShot *s, int lineNo, char *err,
                         size_t errLen) {
  LvDirFrame f;
  double v;
  int i;

  memset(&f, 0, sizeof(f));
  f.x = f.y = 0.5f;
  f.glide = 1.0f;
  if (count < 3 || count > 6 || !dirShotTime(words[1], s, false, &f.t)) {
    dirFault(err, errLen, lineNo, "frame takes TIME SCALE [X Y] [GLIDE]: TIME seconds of the "
                                  "recording or +seconds from the shot's start");
    return false;
  }
  if (!dirShare(words[2], LV_DIR_FRAME_SCALE_MIN - 1e-6, LV_DIR_FRAME_SCALE_MAX + 1e-6, &v)) {
    dirFault(err, errLen, lineNo, "a frame's SCALE is a share of the frame's height, %g to %g",
             (double)LV_DIR_FRAME_SCALE_MIN, (double)LV_DIR_FRAME_SCALE_MAX);
    return false;
  }
  f.scale = (float)v;
  if (count >= 5) {
    double x, y;
    if (!dirShare(words[3], -1.0, 2.0, &x) || !dirShare(words[4], -1.0, 2.0, &y)) {
      dirFault(err, errLen, lineNo, "a frame's X and Y are shares of the frame, -1 to 2");
      return false;
    }
    f.x = (float)x;
    f.y = (float)y;
  }
  if (count == 4 || count == 6) {
    if (!dirShare(words[count - 1], 0.0, 3600.0, &v)) {
      dirFault(err, errLen, lineNo, "GLIDE is seconds, 0 or more");
      return false;
    }
    f.glide = (float)v;
  }
  if (s->frameCount == LV_DIR_FRAMES_MAX) {
    dirFault(err, errLen, lineNo, "a shot has at most %d frame lines", LV_DIR_FRAMES_MAX);
    return false;
  }
  for (i = s->frameCount; i > 0 && s->frame[i - 1].t > f.t; i--) {
    s->frame[i] = s->frame[i - 1];
  }
  s->frame[i] = f;
  if (s->frameCount == 0) s->frameLine = lineNo;
  s->frameCount++;
  return true;
}

/* textstyle KEY VALUE, into the style st. False with err written. */
static bool dirTextStyle(const char *line, char **words, int count, LvDirTextStyle *st,
                         int lineNo, char *err, size_t errLen) {
  const char *key = (count >= 2) ? words[1] : "";
  double v;

  if (count >= 3 && strcmp(key, "font") == 0) {
    if (count == 3 && strcmp(words[2], "default") == 0) {
      st->font[0] = '\0';
      return true;
    }
    if (dirRest(line, 2, st->font, sizeof(st->font))) return true;
    dirFault(err, errLen, lineNo, "textstyle font takes a font file's path or default");
    return false;
  }
  if (strcmp(key, "colour") == 0 || strcmp(key, "color") == 0 ||
      strcmp(key, "outlinecolour") == 0 || strcmp(key, "outlinecolor") == 0 ||
      strcmp(key, "bandcolour") == 0 || strcmp(key, "bandcolor") == 0) {
    uint8_t *dest = (key[0] == 'c') ? st->colour
                    : (key[0] == 'o') ? st->outlineColour : st->bandColour;
    if (!dirBackdrop(words + 1, count - 1, dest)) {
      dirFault(err, errLen, lineNo, "textstyle %s takes #RRGGBB or R G B, each 0 to 255", key);
      return false;
    }
    return true;
  }
  if (strcmp(key, "bold") == 0 || strcmp(key, "band") == 0) {
    bool *dest = (key[1] == 'o') ? &st->bold : &st->band;
    if (count == 3 && strcmp(words[2], "on") == 0) {
      *dest = true;
    } else if (count == 3 && strcmp(words[2], "off") == 0) {
      *dest = false;
    } else {
      dirFault(err, errLen, lineNo, "textstyle %s takes on or off", key);
      return false;
    }
    return true;
  }
  {
    static const struct {
      const char *key;
      double lo, hi;
    } nums[] = {
      {"size", LV_DIR_TEXT_SIZE_MIN, LV_DIR_TEXT_SIZE_MAX}, {"fade", 0.0, 60.0},
      {"outline", 0.0, 0.3}, {"soft", 0.0, 0.3}, {"outlineopacity", 0.0, 1.0},
      {"bandopacity", 0.0, 1.0},
    };
    int i;
    for (i = 0; i < (int)(sizeof(nums) / sizeof(nums[0])); i++) {
      if (strcmp(key, nums[i].key) != 0) continue;
      if (count != 3 || !dirShare(words[2], nums[i].lo - 1e-6, nums[i].hi + 1e-6, &v)) {
        dirFault(err, errLen, lineNo, "textstyle %s takes a number from %g to %g", key,
                 nums[i].lo, nums[i].hi);
        return false;
      }
      switch (i) {
      case 0: st->size = (float)v; break;
      case 1: st->fade = (float)v; break;
      case 2: st->outline = (float)v; break;
      case 3: st->soft = (float)v; break;
      case 4: st->outlineOpacity = (float)v; break;
      default: st->bandOpacity = (float)v; break;
      }
      return true;
    }
  }
  dirFault(err, errLen, lineNo, "textstyle takes font, colour, size, fade, bold, outline, "
                                "soft, outlinecolour, outlineopacity, band, bandcolour or "
                                "bandopacity, then its value");
  return false;
}

/* fadein S [C] / fadeout S [C], into s. False with err written. */
static bool dirFade(char **words, int count, LvDirShot *s, int lineNo, char *err,
                    size_t errLen) {
  bool in = (strcmp(words[0], "fadein") == 0);
  uint8_t rgb[3] = {0, 0, 0};
  double v;

  if (count < 2 || !dirShare(words[1], 0.0, 3600.0, &v) ||
      (count > 2 && !dirBackdrop(words + 1, count - 1, rgb))) {
    dirFault(err, errLen, lineNo, "%s takes SECONDS, then a colour (#RRGGBB or R G B) if "
                                  "not black", words[0]);
    return false;
  }
  if (in) {
    s->fadeIn = v;
    memcpy(s->fadeInColour, rgb, 3);
  } else {
    s->fadeOut = v;
    memcpy(s->fadeOutColour, rgb, 3);
  }
  return true;
}

/* A camera line's TILT: chase, top or a number from 0 to 1, as the 3D
 * benchmark reads it. */
static bool dirTilt(const char *word) {
  double v;
  if (strcmp(word, "chase") == 0 || strcmp(word, "top") == 0) return true;
  return dirNumber(word, &v) && v >= 0.0 && v <= 1.0;
}

/* A camera line's TILT, which may also be below the chase angle: from -1
 * (lowest) to 0. A low TILT is put back in words as chase, which is what the
 * 3D benchmark's reader takes, and its depth, 0 to 1, goes in *low. */
static bool dirTiltLow(char **words, int at, float *low) {
  static char chase[] = "chase";
  double v;
  *low = 0.0f;
  if (dirTilt(words[at])) return true;
  if (!dirNumber(words[at], &v) || v < -1.0 || v > 0.0) return false;
  *low = (float)-v;
  words[at] = chase;
  return true;
}

/* The player's name of a "follow name" line from words[*at] on: one word, or
 * words in double quotes. *at is left on the word after it. False with err
 * written; key is the line's first word, for the fault. */
static bool dirNameWords(char **words, int count, int *at, char *name, size_t nameLen,
                         const char *key, int lineNo, char *err, size_t errLen) {
  name[0] = '\0';
  if (*at < count && words[*at][0] == '"') {
    size_t len = 0;
    bool closed = false;
    bool first = true;
    for (; *at < count && !closed; (*at)++) {
      const char *w = words[*at] + (first ? 1 : 0);
      size_t wl = strlen(w);
      if (wl > 0 && w[wl - 1] == '"') {
        wl--;
        closed = true;
      }
      if (len + wl + 2 > nameLen) {
        dirFault(err, errLen, lineNo, "the player's name is too long");
        return false;
      }
      /* Words are split on spaces, so a space is put back between two; a
         name's leading and trailing spaces are not kept. */
      if (len > 0 && wl > 0) name[len++] = ' ';
      first = false;
      memcpy(name + len, w, wl);
      len += wl;
      name[len] = '\0';
    }
    if (!closed || len == 0) {
      dirFault(err, errLen, lineNo, "the player's name has no closing \"");
      return false;
    }
  } else if (*at < count) {
    if (strlen(words[*at]) >= nameLen) {
      dirFault(err, errLen, lineNo, "the player's name is too long");
      return false;
    }
    snprintf(name, nameLen, "%s", words[*at]);
    (*at)++;
  } else {
    dirFault(err, errLen, lineNo, "%s TIME follow name needs a player's name", key);
    return false;
  }
  return true;
}

/* A camera line, checked as the 3D benchmark (bench3d_play.c) reads it, and
 * kept in s as the text that reader takes, with the name of a player
 * followed by name beside it. False with err written. */
static bool dirCamera(char **words, int count, LvDirShot *s, int lineNo,
                      char *err, size_t errLen) {
  const char *slotWord = NULL;
  char name[LV_DIR_PLAYER_MAX];
  char *dest;
  double v;
  float low = 0.0f, when;
  int at, i, slot, trackSlot = -1;
  size_t n;

  name[0] = '\0';
  if (count < 3 || !dirNumber(words[1], &v) || v < 0.0 || v > 3600000.0) {
    dirFault(err, errLen, lineNo, "camera starts with TIME, seconds of the recording");
    return false;
  }
  when = (float)v;
  if (strcmp(words[2], "track") == 0) {
    /* Kept as a look line at 0 0 with the track's FACING and the rest; the
       place comes from the tank as it is drawn. */
    if (count >= 4 && strcmp(words[3], "name") == 0) {
      at = 4;
      if (!dirNameWords(words, count, &at, name, sizeof(name), "camera", lineNo, err,
                        errLen)) {
        return false;
      }
      trackSlot = 0;
    } else if (count >= 4 && dirWhole(words[3], &slot) && slot >= 0 && slot <= 15) {
      trackSlot = slot;
      at = 4;
    } else {
      dirFault(err, errLen, lineNo,
               "camera TIME track takes a player's number, 0 to 15, or \"name\" and a name");
      return false;
    }
    if (at >= count || !dirNumber(words[at], &v)) {
      dirFault(err, errLen, lineNo, "camera TIME track takes FACING in degrees after the player");
      return false;
    }
    if (count - at - 1 < 2 || count - at - 1 > 3) {
      dirFault(err, errLen, lineNo, "after the subject a camera line takes TILT ZOOM [GLIDE]");
      return false;
    }
    if (!dirTiltLow(words, at + 1, &low)) {
      dirFault(err, errLen, lineNo, "TILT is chase, top or a number from -1 to 1");
      return false;
    }
    if (!dirNumber(words[at + 2], &v) || v < 0.2 || v > 16.0) {
      dirFault(err, errLen, lineNo, "ZOOM is a number from 0.2 to 16");
      return false;
    }
    if (at + 3 < count && (!dirNumber(words[at + 3], &v) || v < 0.0)) {
      dirFault(err, errLen, lineNo, "GLIDE is seconds, 0 or more");
      return false;
    }
    if (s->cameraCount == LV_DIR_CAMERAS_MAX) {
      dirFault(err, errLen, lineNo, "a shot has at most %d camera lines", LV_DIR_CAMERAS_MAX);
      return false;
    }
    dest = s->camera[s->cameraCount];
    n = (size_t)snprintf(dest, LV_DIR_LINE_MAX, "camera %s look 0 0", words[1]);
    for (i = at; i < count && n < LV_DIR_LINE_MAX; i++) {
      n += (size_t)snprintf(dest + n, LV_DIR_LINE_MAX - n, " %s", words[i]);
    }
    if (n >= LV_DIR_LINE_MAX) {
      dirFault(err, errLen, lineNo, "camera line too long");
      return false;
    }
    snprintf(s->cameraName[s->cameraCount], LV_DIR_PLAYER_MAX, "%s", name);
    s->cameraTrack[s->cameraCount] = true;
    s->cameraTrackSlot[s->cameraCount] = trackSlot;
    s->cameraLow[s->cameraCount] = low;
    s->cameraAt[s->cameraCount] = when;
    if (s->cameraCount == 0) s->cameraLine = lineNo;
    s->cameraCount++;
    return true;
  }
  if (strcmp(words[2], "follow") == 0 && count >= 4 && strcmp(words[3], "name") == 0) {
    at = 4;
    if (!dirNameWords(words, count, &at, name, sizeof(name), "camera", lineNo, err,
                      errLen)) {
      return false;
    }
    slotWord = "0";
  } else if (strcmp(words[2], "follow") == 0) {
    if (count < 4 || !dirWhole(words[3], &slot) || slot < 0 || slot > 15) {
      dirFault(err, errLen, lineNo,
               "camera TIME follow takes a player's number, 0 to 15, or \"name\" and a name");
      return false;
    }
    slotWord = words[3];
    at = 4;
  } else if (strcmp(words[2], "look") == 0) {
    double x, y;
    if (count < 6 || !dirNumber(words[3], &x) || !dirNumber(words[4], &y) ||
        !dirNumber(words[5], &v) || x < 0.0 || x > 256.0 || y < 0.0 || y > 256.0) {
      dirFault(err, errLen, lineNo,
               "camera TIME look takes X and Y in map squares, 0 to 256, and FACING in degrees");
      return false;
    }
    at = 6;
  } else {
    dirFault(err, errLen, lineNo,
             "camera takes TIME follow SLOT TILT ZOOM [GLIDE], TIME follow name NAME "
             "TILT ZOOM [GLIDE], TIME look X Y FACING TILT ZOOM [GLIDE] or TIME track "
             "SLOT FACING TILT ZOOM [GLIDE]");
    return false;
  }
  if (count - at < 2 || count - at > 3) {
    dirFault(err, errLen, lineNo, "after the subject a camera line takes TILT ZOOM [GLIDE]");
    return false;
  }
  if (!dirTiltLow(words, at, &low)) {
    dirFault(err, errLen, lineNo, "TILT is chase, top or a number from -1 to 1");
    return false;
  }
  if (!dirNumber(words[at + 1], &v) || v < 0.2 || v > 16.0) {
    dirFault(err, errLen, lineNo, "ZOOM is a number from 0.2 to 16");
    return false;
  }
  if (at + 2 < count && (!dirNumber(words[at + 2], &v) || v < 0.0)) {
    dirFault(err, errLen, lineNo, "GLIDE is seconds, 0 or more");
    return false;
  }
  if (s->cameraCount == LV_DIR_CAMERAS_MAX) {
    dirFault(err, errLen, lineNo, "a shot has at most %d camera lines", LV_DIR_CAMERAS_MAX);
    return false;
  }
  /* Kept as text, the words joined by one space each. */
  dest = s->camera[s->cameraCount];
  n = (size_t)snprintf(dest, LV_DIR_LINE_MAX, "camera %s %s", words[1], words[2]);
  if (slotWord != NULL) {
    if (n < LV_DIR_LINE_MAX) {
      n += (size_t)snprintf(dest + n, LV_DIR_LINE_MAX - n, " %s", slotWord);
    }
  } else {
    for (i = 3; i < 6 && n < LV_DIR_LINE_MAX; i++) {
      n += (size_t)snprintf(dest + n, LV_DIR_LINE_MAX - n, " %s", words[i]);
    }
  }
  for (i = at; i < count && n < LV_DIR_LINE_MAX; i++) {
    n += (size_t)snprintf(dest + n, LV_DIR_LINE_MAX - n, " %s", words[i]);
  }
  if (n >= LV_DIR_LINE_MAX) {
    dirFault(err, errLen, lineNo, "camera line too long");
    return false;
  }
  snprintf(s->cameraName[s->cameraCount], LV_DIR_PLAYER_MAX, "%s", name);
  s->cameraTrack[s->cameraCount] = false;
  s->cameraTrackSlot[s->cameraCount] = -1;
  s->cameraLow[s->cameraCount] = low;
  s->cameraAt[s->cameraCount] = when;
  if (s->cameraCount == 0) s->cameraLine = lineNo;
  s->cameraCount++;
  return true;
}

/* A mapcam line, kept in s among the others in order of time (a line at the
 * same time as one before it goes after it). False with err written. */
static bool dirMapCam(char **words, int count, LvDirShot *s, int lineNo,
                      char *err, size_t errLen) {
  LvDirMapCam cam;
  double v;
  int at, i;

  memset(&cam, 0, sizeof(cam));
  if (count < 3 || !dirNumber(words[1], &cam.t) || cam.t < 0.0 || cam.t > 3600000.0) {
    dirFault(err, errLen, lineNo, "mapcam starts with TIME, seconds of the recording");
    return false;
  }
  if (strcmp(words[2], "follow") == 0 && count >= 4 && strcmp(words[3], "name") == 0) {
    cam.kind = LV_DIR_MAPCAM_FOLLOW;
    at = 4;
    if (!dirNameWords(words, count, &at, cam.name, sizeof(cam.name), "mapcam", lineNo,
                      err, errLen)) {
      return false;
    }
  } else if (strcmp(words[2], "follow") == 0) {
    cam.kind = LV_DIR_MAPCAM_FOLLOW;
    if (count < 4 || !dirWhole(words[3], &cam.slot) || cam.slot < 0 || cam.slot > 15) {
      dirFault(err, errLen, lineNo,
               "mapcam TIME follow takes a player's number, 0 to 15, or \"name\" and a name");
      return false;
    }
    at = 4;
  } else if (strcmp(words[2], "look") == 0) {
    double x, y;
    cam.kind = LV_DIR_MAPCAM_LOOK;
    if (count < 5 || !dirNumber(words[3], &x) || !dirNumber(words[4], &y) ||
        x < 0.0 || x > 256.0 || y < 0.0 || y > 256.0) {
      dirFault(err, errLen, lineNo,
               "mapcam TIME look takes X and Y in map squares, 0 to 256");
      return false;
    }
    cam.x = (float)x;
    cam.y = (float)y;
    at = 5;
  } else if (strcmp(words[2], "land") == 0) {
    cam.kind = LV_DIR_MAPCAM_LAND;
    at = 3;
  } else {
    dirFault(err, errLen, lineNo,
             "mapcam takes TIME follow SLOT ZOOM [GLIDE], TIME follow name NAME ZOOM "
             "[GLIDE], TIME look X Y ZOOM [GLIDE] or TIME land [GLIDE]");
    return false;
  }
  if (cam.kind == LV_DIR_MAPCAM_LAND) {
    if (count - at > 1) {
      dirFault(err, errLen, lineNo, "mapcam TIME land takes only [GLIDE] after it");
      return false;
    }
  } else {
    if (count - at < 1 || count - at > 2) {
      dirFault(err, errLen, lineNo, "after the subject a mapcam line takes ZOOM [GLIDE]");
      return false;
    }
    if (!dirNumber(words[at], &v) || v < LV_DIR_MAP_ZOOM_MIN - 1e-6 ||
        v > LV_DIR_MAP_ZOOM_MAX + 1e-6) {
      dirFault(err, errLen, lineNo, "the map's ZOOM is a number from %g to %g",
               (double)LV_DIR_MAP_ZOOM_MIN, (double)LV_DIR_MAP_ZOOM_MAX);
      return false;
    }
    cam.zoom = (float)v;
    at++;
  }
  cam.glide = 1.0f;
  if (at < count) {
    if (!dirNumber(words[at], &v) || v < 0.0 || v > 3600.0) {
      dirFault(err, errLen, lineNo, "GLIDE is seconds, 0 or more");
      return false;
    }
    cam.glide = (float)v;
  }
  if (s->mapCamCount == LV_DIR_MAPCAMS_MAX) {
    dirFault(err, errLen, lineNo, "a shot has at most %d mapcam lines", LV_DIR_MAPCAMS_MAX);
    return false;
  }
  /* In order of time, as the camera lines are. */
  for (i = s->mapCamCount; i > 0 && s->mapCam[i - 1].t > cam.t; i--) {
    s->mapCam[i] = s->mapCam[i - 1];
  }
  s->mapCam[i] = cam;
  if (s->mapCamCount == 0) s->mapCamLine = lineNo;
  s->mapCamCount++;
  return true;
}

/* A change line, after the shot's others. False with err written. */
static bool dirChange(char **words, int count, LvDirShot *s, int lineNo,
                      char *err, size_t errLen) {
  LvDirChange c;

  memset(&c, 0, sizeof(c));
  if (count < 3 || count > 4 || !dirNumber(words[1], &c.t) || c.t < 0.0 ||
      c.t > 3600000.0) {
    dirFault(err, errLen, lineNo, "change takes TIME, seconds of the recording, then 3d or "
                                  "map, then [SECONDS]");
    return false;
  }
  if (strcmp(words[2], "3d") == 0) {
    c.to = LV_DIR_VIEW_3D;
  } else if (strcmp(words[2], "map") == 0) {
    c.to = LV_DIR_VIEW_MAP;
  } else {
    dirFault(err, errLen, lineNo, "a change goes to 3d or map, not \"%s\"", words[2]);
    return false;
  }
  c.seconds = (double)(SCENE3D_HANDOVER_TURN_S + SCENE3D_HANDOVER_FADE_S);
  if (count == 4 && (!dirNumber(words[3], &c.seconds) || c.seconds < 0.0 ||
                     c.seconds > LV_DIR_CHANGE_MAX_S)) {
    dirFault(err, errLen, lineNo, "a change's SECONDS is a number from 0 to %g",
             LV_DIR_CHANGE_MAX_S);
    return false;
  }
  if (s->changeCount == LV_DIR_CHANGES_MAX) {
    dirFault(err, errLen, lineNo, "a shot has at most %d changes", LV_DIR_CHANGES_MAX);
    return false;
  }
  c.line = lineNo;
  s->change[s->changeCount++] = c;
  return true;
}

/* Whether the pattern's {...} tokens are all known, and which it has. */
static bool dirPatternOk(const char *pattern, bool *hasShot, bool *hasFrame) {
  const char *p = pattern;

  *hasShot = false;
  *hasFrame = false;
  while ((p = strchr(p, '{')) != NULL) {
    if (strncmp(p, "{shot}", 6) == 0) {
      *hasShot = true;
      p += 6;
    } else if (strncmp(p, "{frame}", 7) == 0) {
      *hasFrame = true;
      p += 7;
    } else {
      return false;
    }
  }
  return true;
}

/* A line of a shot's settings, for the shot s (the defaults before the first
 * shot line). 1 read, 0 not such a line, -1 a fault already written. */
static int dirShotSetting(char *line, char **words, int count, LvDirShot *s,
                          bool inShot, int lineNo, char *err, size_t errLen) {
  const char *key = words[0];

  if (inShot && s->view == LV_DIR_VIEW_CARD) {
    static const char *const notCard[] = {"view", "skin", "skin3d", "follow", "zoom",
                                          "warmup", "quality", "camera", "mapcam",
                                          "change", "mapground", "frame", "own", "own3d",
                                          "mines", "hud", "panel"};
    size_t i;
    for (i = 0; i < sizeof(notCard) / sizeof(notCard[0]); i++) {
      if (strcmp(key, notCard[i]) == 0) {
        dirFault(err, errLen, lineNo, "a card has no recording or view: %s is for shots", key);
        return -1;
      }
    }
  }
  if (strcmp(key, "textstyle") == 0) {
    return dirTextStyle(line, words, count, &s->style, lineNo, err, errLen) ? 1 : -1;
  }
  if (strcmp(key, "fadein") == 0 || strcmp(key, "fadeout") == 0) {
    return dirFade(words, count, s, lineNo, err, errLen) ? 1 : -1;
  }
  if (strcmp(key, "frame") == 0 || strcmp(key, "crossfade") == 0) {
    double v;
    if (!inShot) {
      dirFault(err, errLen, lineNo, "%s lines belong to a shot: put them after its shot line",
               key);
      return -1;
    }
    if (key[0] == 'f') return dirFrameLine(words, count, s, lineNo, err, errLen) ? 1 : -1;
    if (count != 2 || !dirShare(words[1], 0.0, 3600.0, &v)) {
      dirFault(err, errLen, lineNo, "crossfade takes SECONDS, 0 for a cut");
      return -1;
    }
    s->crossFade = v;
    s->crossLine = lineNo;
    return 1;
  }
  if (strcmp(key, "backdrop") == 0 && inShot) {
    if (!dirBackdrop(words, count, s->backdrop)) {
      dirFault(err, errLen, lineNo, "backdrop takes R G B, each 0 to 255, or #RRGGBB");
      return -1;
    }
    s->hasBackdrop = true;
    return 1;
  }

  if (strcmp(key, "view") == 0) {
    if (count == 2 && strcmp(words[1], "card") == 0) {
      dirFault(err, errLen, lineNo, "a card is started by its own line: card NAME SECONDS");
      return -1;
    }
    if (count != 2) {
      dirFault(err, errLen, lineNo, "view takes one word: classic, map or 3d");
      return -1;
    }
    if (strcmp(words[1], "classic") == 0) {
      s->view = LV_DIR_VIEW_CLASSIC;
    } else if (strcmp(words[1], "map") == 0) {
      s->view = LV_DIR_VIEW_MAP;
    } else if (strcmp(words[1], "3d") == 0) {
      s->view = LV_DIR_VIEW_3D;
    } else {
      dirFault(err, errLen, lineNo, "unknown view \"%s\" (classic, map or 3d)",
               words[1]);
      return -1;
    }
    return 1;
  }
  if (strcmp(key, "skin") == 0 || strcmp(key, "skin3d") == 0) {
    char *dest = (key[4] == '3') ? s->skin3d : s->skin;
    if (count < 2 || !dirRest(line, 1, dest, LV_DIR_PATH_MAX)) {
      dirFault(err, errLen, lineNo, "%s needs a skin's name or a path", key);
      return -1;
    }
    if (inShot && dest == s->skin) s->skinOwn = true;
    return 1;
  }
  if (strcmp(key, "follow") == 0) {
    int slot;
    if (count >= 3 && strcmp(words[1], "name") == 0) {
      if (!dirRest(line, 2, s->followName, sizeof(s->followName))) {
        dirFault(err, errLen, lineNo, "follow name needs a player's name");
        return -1;
      }
      return 1;
    }
    if (count != 2 || !dirWhole(words[1], &slot) || slot < 0 || slot > 15) {
      dirFault(err, errLen, lineNo,
               "follow takes a player's number, 0 to 15, or \"name\" and a name");
      return -1;
    }
    s->followSlot = slot;
    s->followName[0] = '\0';
    return 1;
  }
  if (strcmp(key, "zoom") == 0) {
    int zoom;
    if (count == 2 && strcmp(words[1], "auto") == 0) {
      s->zoom = 0;
      return 1;
    }
    if (count != 2 || !dirWhole(words[1], &zoom) || zoom < 1 ||
        zoom > LV_DIR_ZOOM_MAX) {
      dirFault(err, errLen, lineNo, "zoom takes auto or a whole number 1 to %d",
               LV_DIR_ZOOM_MAX);
      return -1;
    }
    s->zoom = zoom;
    return 1;
  }
  if (strcmp(key, "warmup") == 0) {
    uint32_t ms;
    if (count != 2 || !dirSeconds(words[1], &ms) || ms > 600000u) {
      dirFault(err, errLen, lineNo, "warmup takes seconds, 0 to 600");
      return -1;
    }
    s->warmupMs = ms;
    return 1;
  }
  if (strcmp(key, "quality") == 0) {
    static const char *const names[] = {"low", "medium", "high", "ultra"};
    int q;
    for (q = 0; count == 2 && q < 4; q++) {
      if (strcmp(words[1], names[q]) == 0) {
        s->quality = q;
        return 1;
      }
    }
    dirFault(err, errLen, lineNo, "quality takes low, medium, high or ultra");
    return -1;
  }
  if (strcmp(key, "camera") == 0) {
    if (!inShot) {
      dirFault(err, errLen, lineNo, "camera lines belong to a shot: put them after its shot line");
      return -1;
    }
    return dirCamera(words, count, s, lineNo, err, errLen) ? 1 : -1;
  }
  if (strcmp(key, "mapcam") == 0 || strcmp(key, "change") == 0) {
    if (!inShot) {
      dirFault(err, errLen, lineNo, "%s lines belong to a shot: put them after its shot line",
               key);
      return -1;
    }
    if (key[0] == 'm') return dirMapCam(words, count, s, lineNo, err, errLen) ? 1 : -1;
    return dirChange(words, count, s, lineNo, err, errLen) ? 1 : -1;
  }
  if (strcmp(key, "mapground") == 0) {
    if (count == 2 && strcmp(words[1], "full") == 0) {
      s->ground = LV_DIR_GROUND_FULL;
    } else if (count == 2 && strcmp(words[1], "simple") == 0) {
      s->ground = LV_DIR_GROUND_SIMPLE;
    } else {
      dirFault(err, errLen, lineNo, "mapground takes full or simple");
      return -1;
    }
    return 1;
  }
  if (strcmp(key, "own") == 0) {
    int slot;
    if (count >= 3 && strcmp(words[1], "name") == 0) {
      if (!dirRest(line, 2, s->ownName, sizeof(s->ownName))) {
        dirFault(err, errLen, lineNo, "own name needs a player's name");
        return -1;
      }
      s->own = LV_DIR_OWN_NAME;
      return 1;
    }
    if (count == 2 && strcmp(words[1], "follow") == 0) {
      s->own = LV_DIR_OWN_FOLLOW;
      return 1;
    }
    if (count != 2 || !dirWhole(words[1], &slot) || slot < 0 || slot > 15) {
      dirFault(err, errLen, lineNo,
               "own takes follow, a player's number, 0 to 15, or \"name\" and a name");
      return -1;
    }
    s->own = LV_DIR_OWN_SLOT;
    s->ownSlot = slot;
    return 1;
  }
  if (strcmp(key, "own3d") == 0) {
    int slot;
    if (count != 2 || !dirWhole(words[1], &slot) || slot < 0 || slot > 15) {
      dirFault(err, errLen, lineNo, "own3d takes a player's number, 0 to 15");
      return -1;
    }
    s->own3d = slot + 1;
    return 1;
  }
  if (strcmp(key, "mines") == 0) {
    if (count == 2 && strcmp(words[1], "shown") == 0) {
      s->minesHidden = false;
    } else if (count == 2 && strcmp(words[1], "hidden") == 0) {
      s->minesHidden = true;
    } else {
      dirFault(err, errLen, lineNo, "mines takes shown or hidden");
      return -1;
    }
    return 1;
  }
  if (strcmp(key, "hud") == 0) {
    if (!inShot) {
      dirFault(err, errLen, lineNo, "hud lines belong to a shot: put them after its shot line");
      return -1;
    }
    if (count == 2 && strcmp(words[1], "on") == 0) {
      s->hud = true;
    } else if (count == 2 && strcmp(words[1], "off") == 0) {
      s->hud = false;
    } else {
      dirFault(err, errLen, lineNo, "hud takes on or off");
      return -1;
    }
    s->hudLine = lineNo;
    return 1;
  }
  if (strcmp(key, "panel") == 0) {
    if (!inShot) {
      dirFault(err, errLen, lineNo,
               "panel lines belong to a shot: put them after its shot line");
      return -1;
    }
    if (count == 2 && strcmp(words[1], "on") == 0) {
      s->panel = true;
    } else if (count == 2 && strcmp(words[1], "off") == 0) {
      s->panel = false;
    } else {
      dirFault(err, errLen, lineNo, "panel takes on or off");
      return -1;
    }
    return 1;
  }
  return 0;
}

int lvDirFitZoom(int w, int h) {
  int zx = w / LV_DIR_VIEW_W;
  int zy = h / LV_DIR_VIEW_H;
  int z = (zx < zy) ? zx : zy;

  if (z > LV_DIR_ZOOM_MAX) z = LV_DIR_ZOOM_MAX;
  return (z < 1) ? 0 : z;
}

int lvDirShotZoom(const LvDirector *d, const LvDirShot *s) {
  int z;

  if (s->zoom > 0) return s->zoom;
  z = lvDirFitZoom(d->width, d->height);
  return (z < 1) ? 1 : z;
}

const char *lvDirShotLog(const LvDirector *d, const LvDirShot *s) {
  if (s->view == LV_DIR_VIEW_CARD) return "";
  return (s->log[0] != '\0') ? s->log : d->log;
}

/* The checks no single line can make, once the whole file is read. */
static bool dirCheckWhole(LvDirector *d, char *err, size_t errLen) {
  bool hasShot, hasFrame, allNamed = true;
  int i, j;

  /* Every shot that is not a card needs a recording: its own or the file's. */
  for (i = 0; i < d->shotCount; i++) {
    if (d->shots[i].view != LV_DIR_VIEW_CARD && d->shots[i].log[0] == '\0') allNamed = false;
  }
  if (d->log[0] == '\0' && (d->shotCount == 0 || !allNamed)) {
    dirFault(err, errLen, 0, "the file names no recording: add a line \"log PATH\"");
    return false;
  }
  if (d->shotCount == 0) {
    dirFault(err, errLen, 0, "the file has no shot: add a line \"shot NAME FROM TO\"");
    return false;
  }
  if (d->sequence[0] != '\0' || d->video[0] != '\0') {
    const char *pattern = (d->sequence[0] != '\0') ? d->sequence : LV_DIR_DEFAULT_SEQUENCE;
    if (!dirPatternOk(pattern, &hasShot, &hasFrame) || hasShot || !hasFrame) {
      dirFault(err, errLen, 0, "sequence needs {frame} in it and no {shot}");
      return false;
    }
    if (d->fitExact) {
      dirFault(err, errLen, 0, "a sequence or a video needs fit centre: every picture the "
                               "file's size");
      return false;
    }
  }
  if (d->video[0] != '\0' && (d->width % 2 != 0 || d->height % 2 != 0)) {
    dirFault(err, errLen, 0, "a video needs an even width and height, not %dx%d", d->width,
             d->height);
    return false;
  }
  if (d->join[0] != '\0' && d->shotVideo[0] == '\0') {
    dirFault(err, errLen, 0, "join joins the shots' own videos: it needs a shotvideo line");
    return false;
  }
  if (d->shotVideo[0] != '\0') {
    /* Every shot's video the same size, rate and encoding, so the joined
       video can be put together without encoding it again. */
    if (d->hasOut || d->sequence[0] != '\0' || d->video[0] != '\0') {
      dirFault(err, errLen, 0, "shotvideo writes no picture files: leave out the out, "
                               "sequence and video lines");
      return false;
    }
    if (d->fitExact) {
      dirFault(err, errLen, 0, "shotvideo needs fit centre: every shot's video the file's "
                               "size");
      return false;
    }
    if (d->width % 2 != 0 || d->height % 2 != 0) {
      dirFault(err, errLen, 0, "a video needs an even width and height, not %dx%d",
               d->width, d->height);
      return false;
    }
    dirPatternOk(d->shotVideo, &hasShot, &hasFrame);
    if (!hasShot && d->shotCount > 1) {
      dirFault(err, errLen, 0, "shotvideo needs {shot} in it when there is more than one "
                               "shot");
      return false;
    }
  }
  for (i = 0; i < d->shotCount; i++) {
    const LvDirShot *s = &d->shots[i];
    if (s->frameCount > 0 && d->fitExact) {
      dirFault(err, errLen, s->frameLine, "frame lines need fit centre");
      return false;
    }
  }
  if (!lvDirCheckFades(d, NULL, err, errLen)) return false;
  if (!dirPatternOk(d->out, &hasShot, &hasFrame)) {
    dirFault(err, errLen, 0, "out: the only {...} parts are {shot} and {frame}");
    return false;
  }
  if (!hasFrame) {
    dirFault(err, errLen, 0, "out needs {frame} in it, for the picture's number");
    return false;
  }
  if (!hasShot && d->shotCount > 1) {
    dirFault(err, errLen, 0,
             "out needs {shot} in it when there is more than one shot");
    return false;
  }
  for (i = 0, j = 0; i < d->shotCount; i++) {
    if (d->shots[i].view == LV_DIR_VIEW_CLASSIC && d->shots[i].frameCount == 0) j++;
  }
  if (j > 0 && !d->fitExact && lvDirFitZoom(d->width, d->height) == 0) {
    dirFault(err, errLen, 0, "size %dx%d is smaller than the classic view (%dx%d)",
             d->width, d->height, LV_DIR_VIEW_W, LV_DIR_VIEW_H);
    return false;
  }
  for (i = 0; i < d->shotCount; i++) {
    const LvDirShot *s = &d->shots[i];
    for (j = 0; j < i; j++) {
      if (strcmp(d->shots[j].name, s->name) == 0) {
        dirFault(err, errLen, s->line, "a shot named \"%s\" is already on line %d",
                 s->name, d->shots[j].line);
        return false;
      }
    }
    if (s->cameraCount > 0 && s->view != LV_DIR_VIEW_3D && s->changeCount == 0) {
      dirFault(err, errLen, s->cameraLine,
               "camera lines are for a 3d shot (view 3d) or a shot with a change");
      return false;
    }
    if (s->mapCamCount > 0 && s->view == LV_DIR_VIEW_3D && s->changeCount == 0) {
      dirFault(err, errLen, s->mapCamLine,
               "mapcam lines are for a map shot (view map), a classic shot or a shot "
               "with a change");
      return false;
    }
    if (s->view == LV_DIR_VIEW_CLASSIC) {
      /* The classic view's place: a tank or a point, never the whole land. */
      for (j = 0; j < s->mapCamCount; j++) {
        if (s->mapCam[j].kind == LV_DIR_MAPCAM_LAND) {
          dirFault(err, errLen, s->mapCamLine,
                   "a classic shot takes mapcam follow and look lines; mapcam land is "
                   "for a map shot or a shot with a change");
          return false;
        }
      }
    }
    if (s->own3d > 0 && s->changeCount == 0) {
      dirFault(err, errLen, s->line,
               "shot %s: own3d is for a shot with a change; give a 3d shot an own line",
               s->name);
      return false;
    }
    if (s->changeCount > 0 && s->view == LV_DIR_VIEW_CLASSIC) {
      dirFault(err, errLen, s->change[0].line,
               "a change is for a map or 3d shot: give the shot view map or view 3d");
      return false;
    }
    if (s->hud && s->view != LV_DIR_VIEW_MAP && s->changeCount == 0) {
      dirFault(err, errLen, s->hudLine,
               "hud is for a map shot (view map) or a shot with a change");
      return false;
    }
    {
      /* Each change goes to the view the shot is not in, inside the shot, after
         the one before has ended. */
      int in = s->view;
      double free = (double)s->fromMs / 1000.0;
      for (j = 0; j < s->changeCount; j++) {
        const LvDirChange *c = &s->change[j];
        if (c->to == in) {
          dirFault(err, errLen, c->line, "the shot is in the %s view already at %g s",
                   in == LV_DIR_VIEW_3D ? "3d" : "map", c->t);
          return false;
        }
        if (c->t < (double)s->fromMs / 1000.0 - 1e-9 ||
            c->t >= (double)s->toMs / 1000.0) {
          dirFault(err, errLen, c->line, "a change starts between the shot's FROM and TO "
                                         "(%.2f to %.2f s)",
                   s->fromMs / 1000.0, s->toMs / 1000.0);
          return false;
        }
        if (c->t < free - 1e-9) {
          dirFault(err, errLen, c->line, "this change starts before the one before it "
                                         "has ended, at %g s", free);
          return false;
        }
        free = c->t + c->seconds;
        in = c->to;
      }
    }
    if (s->view == LV_DIR_VIEW_CLASSIC && s->zoom > 0 && !d->fitExact && s->frameCount == 0 &&
        (s->zoom * LV_DIR_VIEW_W > d->width || s->zoom * LV_DIR_VIEW_H > d->height)) {
      dirFault(err, errLen, s->line,
               "shot %s: zoom %d makes the view %dx%d, larger than size %dx%d",
               s->name, s->zoom, s->zoom * LV_DIR_VIEW_W, s->zoom * LV_DIR_VIEW_H,
               d->width, d->height);
      return false;
    }
  }
  return true;
}

bool lvDirParse(const char *text, size_t len, LvDirector *d,
                char *err, size_t errLen) {
  size_t pos = 0;
  int lineNo = 0;
  LvDirShot *current = NULL;   /* the shot being read; NULL before the first */

  if (err != NULL && errLen > 0) err[0] = '\0';
  lvDirDefaults(d);
  if (text == NULL) len = 0;

  while (pos < len) {
    char line[DIR_TEXT_LINE_MAX];
    char copy[DIR_TEXT_LINE_MAX];
    char *words[DIR_WORDS_MAX];
    size_t start = pos, n;
    int count, got;
    const char *p;

    while (pos < len && text[pos] != '\n') pos++;
    n = pos - start;
    if (pos < len) pos++;     /* the newline */
    lineNo++;
    if (n > 0 && text[start + n - 1] == '\r') n--;
    if (n >= sizeof(line)) {
      dirFault(err, errLen, lineNo, "line too long");
      return false;
    }
    memcpy(line, text + start, n);
    line[n] = '\0';
    if (memchr(line, '\0', n) != NULL) {
      dirFault(err, errLen, lineNo, "the line has a NUL in it");
      return false;
    }

    p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0' || *p == '#') continue;

    /* Text and image lines have words in quotes, read whole. */
    if ((strncmp(p, "text", 4) == 0 && (p[4] == ' ' || p[4] == '\t' || p[4] == '\0')) ||
        (strncmp(p, "image", 5) == 0 && (p[5] == ' ' || p[5] == '\t' || p[5] == '\0'))) {
      bool isText = (p[0] == 't');
      if (current == NULL) {
        dirFault(err, errLen, lineNo, "%s lines belong to a shot: put them after its shot "
                                      "or card line", isText ? "text" : "image");
        return false;
      }
      if (isText ? !dirText(p, current, lineNo, err, errLen)
                 : !dirImage(p, current, lineNo, err, errLen)) {
        return false;
      }
      continue;
    }

    memcpy(copy, line, n + 1);
    memset(words, 0, sizeof(words));
    count = dirSplit(copy, words);
    if (count == 0) continue;
    if (count > DIR_WORDS_MAX) {
      dirFault(err, errLen, lineNo, "too many words");
      return false;
    }

    if (strcmp(words[0], "shot") == 0) {
      LvDirShot *s;
      if (count != 4) {
        dirFault(err, errLen, lineNo, "shot takes NAME FROM TO");
        return false;
      }
      if (!dirNameOk(words[1])) {
        dirFault(err, errLen, lineNo,
                 "a shot's name is 1 to %d letters, digits, - and _",
                 LV_DIR_NAME_MAX - 1);
        return false;
      }
      if (d->shotCount == LV_DIR_SHOTS_MAX) {
        dirFault(err, errLen, lineNo, "at most %d shots", LV_DIR_SHOTS_MAX);
        return false;
      }
      s = &d->shots[d->shotCount];
      *s = d->defaults;
      s->cameraCount = 0;
      s->cameraLine = 0;
      snprintf(s->name, sizeof(s->name), "%s", words[1]);
      if (!dirSeconds(words[2], &s->fromMs) || !dirSeconds(words[3], &s->toMs)) {
        dirFault(err, errLen, lineNo, "FROM and TO are seconds, 0 or more");
        return false;
      }
      if (s->toMs <= s->fromMs) {
        dirFault(err, errLen, lineNo, "TO must be after FROM");
        return false;
      }
      s->line = lineNo;
      d->shotCount++;
      current = s;
      continue;
    }

    if (strcmp(words[0], "card") == 0) {
      LvDirShot *s;
      double secs;
      if (count != 3 || !dirNameOk(words[1]) || !dirNumber(words[2], &secs) ||
          secs < 0.02 - 1e-9 || secs > LV_DIR_CARD_MAX_S) {
        dirFault(err, errLen, lineNo, "card takes NAME (letters, digits, - and _) and "
                                      "SECONDS, 0.02 to %g", LV_DIR_CARD_MAX_S);
        return false;
      }
      if (d->shotCount == LV_DIR_SHOTS_MAX) {
        dirFault(err, errLen, lineNo, "at most %d shots", LV_DIR_SHOTS_MAX);
        return false;
      }
      s = &d->shots[d->shotCount];
      *s = d->defaults;
      s->cameraCount = 0;
      s->cameraLine = 0;
      s->view = LV_DIR_VIEW_CARD;
      s->skin3d[0] = '\0';
      s->followName[0] = '\0';
      snprintf(s->name, sizeof(s->name), "%s", words[1]);
      s->fromMs = 0;
      s->toMs = (uint32_t)floor(secs * 1000.0 + 0.5);
      s->line = lineNo;
      d->shotCount++;
      current = s;
      continue;
    }

    got = dirShotSetting(line, words, count,
                         (current != NULL) ? current : &d->defaults,
                         current != NULL, lineNo, err, errLen);
    if (got < 0) return false;
    if (got > 0) continue;

    /* A log line after a shot line is that shot's recording. */
    if (strcmp(words[0], "log") == 0 && current != NULL) {
      if (current->view == LV_DIR_VIEW_CARD) {
        dirFault(err, errLen, lineNo, "a card has no recording or view: log is for shots");
        return false;
      }
      if (count < 2 || !dirRest(line, 1, current->log, sizeof(current->log))) {
        dirFault(err, errLen, lineNo, "log needs the recording's path");
        return false;
      }
      continue;
    }

    /* The run's own settings: before the first shot only. */
    if (strcmp(words[0], "log") == 0 || strcmp(words[0], "out") == 0 ||
        strcmp(words[0], "size") == 0 || strcmp(words[0], "fit") == 0 ||
        strcmp(words[0], "backdrop") == 0 || strcmp(words[0], "rate") == 0 ||
        strcmp(words[0], "sequence") == 0 || strcmp(words[0], "video") == 0 ||
        strcmp(words[0], "videoquality") == 0 || strcmp(words[0], "videoframes") == 0 ||
        strcmp(words[0], "shotvideo") == 0 || strcmp(words[0], "join") == 0 ||
        strcmp(words[0], "videopreset") == 0 || strcmp(words[0], "ffmpeg") == 0) {
      if (current != NULL) {
        dirFault(err, errLen, lineNo,
                 "%s is for the whole run: put it before the first shot", words[0]);
        return false;
      }
    }
    if (strcmp(words[0], "log") == 0) {
      if (count < 2 || !dirRest(line, 1, d->log, sizeof(d->log))) {
        dirFault(err, errLen, lineNo, "log needs the recording's path");
        return false;
      }
    } else if (strcmp(words[0], "out") == 0) {
      bool hasShot, hasFrame;
      if (count < 2 || !dirRest(line, 1, d->out, sizeof(d->out))) {
        dirFault(err, errLen, lineNo, "out needs a file name pattern");
        return false;
      }
      if (!dirPatternOk(d->out, &hasShot, &hasFrame)) {
        dirFault(err, errLen, lineNo, "the only {...} parts are {shot} and {frame}");
        return false;
      }
      d->hasOut = true;
    } else if (strcmp(words[0], "sequence") == 0) {
      bool hasShot, hasFrame;
      if (count < 2 || !dirRest(line, 1, d->sequence, sizeof(d->sequence)) ||
          !dirPatternOk(d->sequence, &hasShot, &hasFrame) || hasShot || !hasFrame) {
        dirFault(err, errLen, lineNo, "sequence takes a file name pattern with {frame} in it "
                                      "and no {shot}");
        return false;
      }
    } else if (strcmp(words[0], "video") == 0) {
      if (count < 2 || !dirRest(line, 1, d->video, sizeof(d->video))) {
        dirFault(err, errLen, lineNo, "video needs the MP4 file's path");
        return false;
      }
    } else if (strcmp(words[0], "videoquality") == 0) {
      int crf;
      if (count != 2 || !dirWhole(words[1], &crf) || crf < 0 || crf > 51) {
        dirFault(err, errLen, lineNo, "videoquality takes ffmpeg's crf, 0 (best) to 51");
        return false;
      }
      d->videoCrf = crf;
    } else if (strcmp(words[0], "videoframes") == 0) {
      if (count == 2 && strcmp(words[1], "keep") == 0) {
        d->videoKeepFrames = true;
      } else if (count == 2 && strcmp(words[1], "delete") == 0) {
        d->videoKeepFrames = false;
      } else {
        dirFault(err, errLen, lineNo, "videoframes takes keep or delete");
        return false;
      }
    } else if (strcmp(words[0], "shotvideo") == 0) {
      bool hasShot, hasFrame;
      if (count < 2 || !dirRest(line, 1, d->shotVideo, sizeof(d->shotVideo)) ||
          !dirPatternOk(d->shotVideo, &hasShot, &hasFrame) || hasFrame) {
        dirFault(err, errLen, lineNo, "shotvideo takes a file name pattern with {shot} in "
                                      "it and no {frame}");
        return false;
      }
    } else if (strcmp(words[0], "join") == 0) {
      if (count < 2 || !dirRest(line, 1, d->join, sizeof(d->join))) {
        dirFault(err, errLen, lineNo, "join needs the joined video's path");
        return false;
      }
    } else if (strcmp(words[0], "videopreset") == 0) {
      if (count != 2 || !lvDirPresetOk(words[1])) {
        dirFault(err, errLen, lineNo, "videopreset takes one of libx264's presets, "
                                      "ultrafast to placebo");
        return false;
      }
      snprintf(d->videoPreset, sizeof(d->videoPreset), "%s", words[1]);
    } else if (strcmp(words[0], "ffmpeg") == 0) {
      /* The rest of the line as it is, its quotes kept for the words. */
      char buf[LV_DIR_PATH_MAX];
      const char *cmd[LV_DIR_COMMAND_WORDS_MAX];
      const char *r = p + 6;
      size_t rn;
      while (*r == ' ' || *r == '\t') r++;
      rn = strlen(r);
      while (rn > 0 && (r[rn - 1] == ' ' || r[rn - 1] == '\t')) rn--;
      if (rn < sizeof(d->ffmpeg)) {
        memcpy(d->ffmpeg, r, rn);
        d->ffmpeg[rn] = '\0';
      }
      if (count < 2 || rn >= sizeof(d->ffmpeg) ||
          lvDirCommandWords(d->ffmpeg, buf, sizeof(buf), cmd, LV_DIR_COMMAND_WORDS_MAX) < 1) {
        dirFault(err, errLen, lineNo, "ffmpeg takes the command that runs ffmpeg, at most %d "
                                      "words, a word with spaces in double quotes",
                 LV_DIR_COMMAND_WORDS_MAX - 1);
        return false;
      }
    } else if (strcmp(words[0], "size") == 0) {
      int w, h;
      if (count != 3 || !dirWhole(words[1], &w) || !dirWhole(words[2], &h) ||
          w < 1 || h < 1 || w > LV_DIR_SIZE_MAX || h > LV_DIR_SIZE_MAX) {
        dirFault(err, errLen, lineNo, "size takes a width and a height in pixels, 1 to %d",
                 LV_DIR_SIZE_MAX);
        return false;
      }
      d->width = w;
      d->height = h;
    } else if (strcmp(words[0], "fit") == 0) {
      if (count == 2 && strcmp(words[1], "exact") == 0) {
        d->fitExact = true;
      } else if (count == 2 && (strcmp(words[1], "centre") == 0 ||
                                strcmp(words[1], "center") == 0)) {
        d->fitExact = false;
      } else {
        dirFault(err, errLen, lineNo, "fit takes centre or exact");
        return false;
      }
    } else if (strcmp(words[0], "backdrop") == 0) {
      if (!dirBackdrop(words, count, d->backdrop)) {
        dirFault(err, errLen, lineNo, "backdrop takes R G B, each 0 to 255, or #RRGGBB");
        return false;
      }
    } else if (strcmp(words[0], "rate") == 0) {
      int rate;
      if (count != 2 || !dirWhole(words[1], &rate) || rate < 1 ||
          rate > LV_DIR_RATE_MAX) {
        dirFault(err, errLen, lineNo, "rate takes pictures a second, 1 to %d",
                 LV_DIR_RATE_MAX);
        return false;
      }
      d->rate = rate;
    } else {
      dirFault(err, errLen, lineNo, "unknown word \"%s\"", words[0]);
      return false;
    }
  }

  return dirCheckWhole(d, err, errLen);
}

int lvDirQualitySamples(int quality) {
  if (quality <= LV_DIR_QUALITY_LOW) return 2;
  if (quality >= LV_DIR_QUALITY_ULTRA) return 8;
  return 4;
}

uint64_t lvDirFrameMicros(int frame, int rate) {
  if (frame <= 0 || rate <= 0) return 0;
  return (uint64_t)frame * 1000000u / (uint64_t)rate;
}

bool lvDirRateExact(int rate) {
  return rate > 0 && (LV_DIR_ENTRIES_A_SECOND % rate) == 0;
}

int lvDirFrameCount(const LvDirShot *s, int rate) {
  uint64_t span;

  if (s == NULL || rate <= 0 || s->toMs <= s->fromMs) return 0;
  span = (uint64_t)(s->toMs - s->fromMs) * (uint64_t)rate;
  return (int)((span + 999u) / 1000u);
}

uint32_t lvDirFrameEntry(int frame, int rate) {
  uint64_t twice;

  if (frame <= 0 || rate <= 0) return 0;
  /* frame * 50 / rate, to the nearest whole entry, a half rounded up. */
  twice = (uint64_t)frame * LV_DIR_ENTRIES_A_SECOND * 2u + (uint64_t)rate;
  return (uint32_t)(twice / (2u * (uint64_t)rate));
}

bool lvDirShotHas3d(const LvDirShot *s) {
  return s != NULL && (s->view == LV_DIR_VIEW_3D || s->changeCount > 0);
}

bool lvDirNeedsGpu(const LvDirector *d, const bool *skip) {
  int i;

  if (d == NULL) return false;
  for (i = 0; i < d->shotCount; i++) {
    if (skip != NULL && skip[i]) continue;
    if (lvDirShotHas3d(&d->shots[i])) return true;
  }
  return false;
}

bool lvDirShotTwoSkins(const LvDirShot *s) {
  return s != NULL && s->changeCount > 0 && s->skinOwn && s->skin3d[0] != '\0';
}

/* 0 at 0, 1 at 1, level at both ends: the 3D camera's easing
 * (bench3d_play.c). */
static float dirEase(float u) {
  if (u <= 0.0f) return 0.0f;
  if (u >= 1.0f) return 1.0f;
  return u * u * (3.0f - 2.0f * u);
}

void lvDirMapCamAt(const LvDirShot *s, double t, int *from, int *to, float *share) {
  int at = 0, i;

  *from = -1;
  *to = -1;
  *share = 1.0f;
  if (s == NULL || s->mapCamCount < 1) return;
  for (i = 1; i < s->mapCamCount; i++) {
    if (s->mapCam[i].t <= t) at = i;
  }
  *to = at;
  *from = (at > 0) ? at - 1 : at;
  if (at > 0 && s->mapCam[at].glide > 0.0f) {
    *share = dirEase((float)((t - s->mapCam[at].t) / s->mapCam[at].glide));
  }
}

float lvDirMapZoomBlend(float a, float b, float share) {
  if (!(a > 0.0f) || !(b > 0.0f)) return (a > 0.0f) ? a : b;
  if (share <= 0.0f) return a;
  if (share >= 1.0f) return b;
  return a * powf(b / a, share);
}

float lvDirMapCentreShare(float a, float b, float share) {
  float z, span;

  if (share <= 0.0f) return 0.0f;
  if (share >= 1.0f) return 1.0f;
  if (!(a > 0.0f) || !(b > 0.0f)) return share;
  span = 1.0f / a - 1.0f / b;
  if (fabsf(span) < 1e-6f * (1.0f / a)) return share;
  z = lvDirMapZoomBlend(a, b, share);
  return (1.0f / a - 1.0f / z) / span;
}

float lvDirMapFitZoom(int w, int h, int squaresX, int squaresY) {
  float zx, zy;

  if (squaresX < 1) squaresX = 1;
  if (squaresY < 1) squaresY = 1;
  zx = (float)w / ((float)(squaresX + 1) * 16.0f);
  zy = (float)h / ((float)(squaresY + 1) * 16.0f);
  return (zx < zy) ? zx : zy;
}

double lvDirChangePlace(const LvDirShot *s, double t) {
  double place;
  int i;

  if (s == NULL) return 0.0;
  place = (s->view == LV_DIR_VIEW_MAP) ? 1.0 : 0.0;
  for (i = 0; i < s->changeCount; i++) {
    const LvDirChange *c = &s->change[i];
    double end = (c->to == LV_DIR_VIEW_MAP) ? 1.0 : 0.0;
    double u;
    if (t < c->t) break;
    if (!(c->seconds > 0.0) || t >= c->t + c->seconds) {
      place = end;
      continue;
    }
    u = (t - c->t) / c->seconds;
    place = (c->to == LV_DIR_VIEW_MAP) ? u : 1.0 - u;
    break;
  }
  return place;
}

float lvDirHudAlpha(const LvDirShot *s, double t, int rate) {
  double a;

  if (s == NULL || !s->hud) return 0.0f;
  a = lvDirChangePlace(s, t + ((rate > 0) ? 1.0 / (double)rate : 0.0));
  if (a < 0.0) a = 0.0;
  if (a > 1.0) a = 1.0;
  return (float)a;
}

double lvDir3dFrom(const LvDirShot *s) {
  double warmStart, from;
  int i;

  if (s == NULL) return 0.0;
  warmStart = (s->fromMs > s->warmupMs) ? (double)(s->fromMs - s->warmupMs) / 1000.0 : 0.0;
  if (s->view == LV_DIR_VIEW_3D) return warmStart;
  for (i = 0; i < s->changeCount; i++) {
    if (s->change[i].to == LV_DIR_VIEW_3D) {
      from = s->change[i].t - (double)s->warmupMs / 1000.0;
      return (from > warmStart) ? from : warmStart;
    }
  }
  return (double)s->toMs / 1000.0 + 1.0;
}

bool lvDirFramePath(const char *pattern, const char *shot, int frame,
                    char *out, size_t outLen) {
  size_t o = 0;
  const char *p = pattern;

  if (outLen == 0) return false;
  while (*p != '\0') {
    char piece[LV_DIR_PATH_MAX];
    size_t n;
    if (strncmp(p, "{shot}", 6) == 0) {
      snprintf(piece, sizeof(piece), "%s", shot);
      p += 6;
    } else if (strncmp(p, "{frame}", 7) == 0) {
      snprintf(piece, sizeof(piece), "%05d", frame);
      p += 7;
    } else {
      piece[0] = *p++;
      piece[1] = '\0';
    }
    n = strlen(piece);
    if (o + n >= outLen) {
      out[0] = '\0';
      return false;
    }
    memcpy(out + o, piece, n);
    o += n;
  }
  out[o] = '\0';
  return true;
}

bool lvDirShotDressed(const LvDirShot *s) {
  return s != NULL && (s->view == LV_DIR_VIEW_CARD || s->textCount > 0 ||
                       s->imageCount > 0 || s->frameCount > 0 || s->fadeIn > 0.0 ||
                       s->fadeOut > 0.0 || s->hasBackdrop);
}

int lvDirSecondsFrames(double s, int rate) {
  if (!(s > 0.0) || rate <= 0) return 0;
  return (int)floor(s * (double)rate + 0.5);
}

bool lvDirFadeAt(const LvDirShot *s, int frame, int frames, int rate, int *num, int *den,
                 const uint8_t **colour) {
  int in = lvDirSecondsFrames(s->fadeIn, rate);
  int out = lvDirSecondsFrames(s->fadeOut, rate);

  *num = 1;
  *den = 1;
  *colour = s->fadeInColour;
  if (frame < in) {
    *num = frame;
    *den = in;
    return true;
  }
  if (out > 0 && frame >= frames - out && frame < frames) {
    *num = frames - 1 - frame;
    *den = out;
    *colour = s->fadeOutColour;
    return true;
  }
  return false;
}

int lvDirCrossFrames(const LvDirector *d, const LvDirShot *s) {
  if (!(s->crossFade > 0.0)) return 0;
  return lvDirSecondsFrames(s->crossFade, d->rate);
}

/* The next shot after i not left out, -1 for none. */
static int dirNextDrawn(const LvDirector *d, const bool *skip, int i) {
  for (i++; i < d->shotCount; i++) {
    if (skip == NULL || !skip[i]) return i;
  }
  return -1;
}

int lvDirSequencePlan(const LvDirector *d, const bool *skip, int *start) {
  /* Summed wide and held to an int's most: shots may each be hours long. */
  long long at = 0;
  int i;

  for (i = 0; i < d->shotCount; i++) {
    int frames;
    if (skip != NULL && skip[i]) {
      start[i] = -1;
      continue;
    }
    start[i] = (at > INT_MAX) ? INT_MAX : (int)at;
    frames = lvDirFrameCount(&d->shots[i], d->rate);
    at += frames;
    if (dirNextDrawn(d, skip, i) >= 0) at -= lvDirCrossFrames(d, &d->shots[i]);
  }
  return (at > INT_MAX) ? INT_MAX : (int)at;
}

bool lvDirCheckFades(const LvDirector *d, const bool *skip, char *err, size_t errLen) {
  int i, before = -1;

  for (i = 0; i < d->shotCount; i++) {
    const LvDirShot *s = &d->shots[i];
    int frames, in, out, cross, crossIn, next;
    if (skip != NULL && skip[i]) continue;
    frames = lvDirFrameCount(s, d->rate);
    in = lvDirSecondsFrames(s->fadeIn, d->rate);
    out = lvDirSecondsFrames(s->fadeOut, d->rate);
    cross = lvDirCrossFrames(d, s);
    crossIn = (before >= 0) ? lvDirCrossFrames(d, &d->shots[before]) : 0;
    next = dirNextDrawn(d, skip, i);
    if (s->crossFade > 0.0) {
      if (next < 0) {
        if (i + 1 == d->shotCount) {
          dirFault(err, errLen, s->crossLine, "the last shot has no shot to fade into");
        } else {
          dirFault(err, errLen, s->crossLine, "the shots after this cross-fade are all left "
                                              "out: it has no shot to fade into");
        }
        return false;
      }
      if (s->fadeOut > 0.0) {
        dirFault(err, errLen, s->crossLine, "a shot that cross-fades into the next has no "
                                            "fadeout");
        return false;
      }
      if (d->shots[next].fadeIn > 0.0) {
        if (next == i + 1) {
          dirFault(err, errLen, s->crossLine, "the shot after a cross-fade has no fadein "
                                              "(shot %s)", d->shots[next].name);
        } else {
          dirFault(err, errLen, s->crossLine, "the shot after a cross-fade has no fadein "
                                              "(shot %s, the next one drawn: the shots "
                                              "between are left out)", d->shots[next].name);
        }
        return false;
      }
    }
    if (in + out + cross + crossIn > frames) {
      dirFault(err, errLen, s->line, "shot %s is %d pictures long, too short for its fades "
                                     "and cross-fades (%d pictures)",
               s->name, frames, in + out + cross + crossIn);
      return false;
    }
    before = i;
  }
  return true;
}

bool lvDirSequenceAt(const LvDirector *d, const bool *skip, int k, LvDirBlend *blend) {
  int start[LV_DIR_SHOTS_MAX];
  int total = lvDirSequencePlan(d, skip, start);
  int i;

  blend->a = blend->b = -1;
  blend->fa = blend->fb = 0;
  blend->num = 0;
  blend->den = 1;
  if (k < 0 || k >= total) return false;
  for (i = 0; i < d->shotCount; i++) {
    int frames;
    if (start[i] < 0) continue;
    frames = lvDirFrameCount(&d->shots[i], d->rate);
    if (k >= start[i] && k < start[i] + frames) {
      if (blend->a < 0) {
        blend->a = i;
        blend->fa = k - start[i];
      } else {
        /* Inside the cross-fade from shot a into this one. */
        int cross = lvDirCrossFrames(d, &d->shots[blend->a]);
        blend->b = i;
        blend->fb = k - start[i];
        blend->num = blend->fb + 1;
        blend->den = cross + 1;
        break;
      }
    }
  }
  return blend->a >= 0;
}

float lvDirTextAlpha(const LvDirText *t, double at, float fade) {
  double a = 1.0;

  if (at < t->from || at >= t->to) return 0.0f;
  if (fade > 0.0f) {
    double in = (at - t->from) / fade;
    double out = (t->to - at) / fade;
    if (in < a) a = in;
    if (out < a) a = out;
  }
  if (a < 0.0) a = 0.0;
  return (float)a;
}

void lvDirTextPlace(const LvDirText *t, int w, int h, int bw, int bh, int *left, int *top,
                    int *align) {
  /* Each place: the point in the picture, which part of the block goes on
     it, and how the lines line up. */
  static const struct {
    float ax, ay, hx, hy;
    int align;
  } places[] = {
    {0.50f, 0.50f, 0.5f, 0.5f, LV_DIR_ALIGN_CENTRE},  /* centre */
    {0.50f, 0.07f, 0.5f, 0.0f, LV_DIR_ALIGN_CENTRE},  /* top */
    {0.50f, 0.93f, 0.5f, 1.0f, LV_DIR_ALIGN_CENTRE},  /* bottom */
    {0.06f, 0.80f, 0.0f, 0.5f, LV_DIR_ALIGN_LEFT},    /* lower-left */
    {0.50f, 0.80f, 0.5f, 0.5f, LV_DIR_ALIGN_CENTRE},  /* lower-centre */
    {0.94f, 0.80f, 1.0f, 0.5f, LV_DIR_ALIGN_RIGHT},   /* lower-right */
    {0.06f, 0.07f, 0.0f, 0.0f, LV_DIR_ALIGN_LEFT},    /* top-left */
    {0.94f, 0.07f, 1.0f, 0.0f, LV_DIR_ALIGN_RIGHT},   /* top-right */
  };
  float ax, ay, hx, hy;
  int a, l, tp;

  if (t->place >= 0 && t->place < LV_DIR_PLACE_AT) {
    ax = places[t->place].ax;
    ay = places[t->place].ay;
    hx = places[t->place].hx;
    hy = places[t->place].hy;
    a = places[t->place].align;
  } else {
    ax = t->x;
    ay = t->y;
    hx = hy = 0.5f;
    a = LV_DIR_ALIGN_CENTRE;
  }
  if (t->align != LV_DIR_ALIGN_PLACE) {
    a = t->align;
    hx = (a == LV_DIR_ALIGN_LEFT) ? 0.0f : (a == LV_DIR_ALIGN_RIGHT) ? 1.0f : 0.5f;
  }
  l = (int)floor((double)ax * w - (double)hx * bw + 0.5);
  tp = (int)floor((double)ay * h - (double)hy * bh + 0.5);
  /* Inside the picture where it fits, in the middle where it does not. */
  if (bw <= w) {
    if (l < 0) l = 0;
    if (l > w - bw) l = w - bw;
  } else {
    l = (w - bw) / 2;
  }
  if (bh <= h) {
    if (tp < 0) tp = 0;
    if (tp > h - bh) tp = h - bh;
  } else {
    tp = (h - bh) / 2;
  }
  *left = l;
  *top = tp;
  *align = a;
}

bool lvDirFrameAt(const LvDirShot *s, double t, float *scale, float *x, float *y) {
  const LvDirFrame *from, *to;
  float share = 1.0f;
  int at = 0, i;

  if (s == NULL || s->frameCount < 1) return false;
  for (i = 1; i < s->frameCount; i++) {
    if (s->frame[i].t <= t) at = i;
  }
  to = &s->frame[at];
  from = (at > 0) ? &s->frame[at - 1] : to;
  if (at > 0 && to->glide > 0.0f) share = dirEase((float)((t - to->t) / to->glide));
  /* The size changes by the same share each moment, as the map's zoom
     glides, so the window grows evenly; its middle moves evenly. */
  *scale = lvDirMapZoomBlend(from->scale, to->scale, share);
  *x = from->x + (to->x - from->x) * share;
  *y = from->y + (to->y - from->y) * share;
  return true;
}

float lvDirFrameMaxScale(const LvDirShot *s) {
  float most = 0.0f;
  int i;

  for (i = 0; s != NULL && i < s->frameCount; i++) {
    if (s->frame[i].scale > most) most = s->frame[i].scale;
  }
  return most;
}

int lvDirWindowZoom(const LvDirShot *s, int h) {
  double need;
  int z;

  if (s->zoom > 0) return s->zoom;
  need = (double)lvDirFrameMaxScale(s) * (double)h;
  z = (int)ceil(need / (double)LV_DIR_VIEW_H - 1e-6);
  if (z < 1) z = 1;
  if (z > LV_DIR_ZOOM_MAX) z = LV_DIR_ZOOM_MAX;
  return z;
}

int lvDirCommandWords(const char *command, char *buf, size_t bufLen, const char **words,
                      int max) {
  const char *p = command;
  size_t o = 0;
  int n = 0;

  if (command == NULL || buf == NULL || words == NULL || max < 2) return -1;
  for (;;) {
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') break;
    if (n == max - 1) return -1;
    words[n++] = buf + o;
    if (*p == '"') {
      p++;
      while (*p != '\0' && *p != '"') {
        if (o + 1 >= bufLen) return -1;
        buf[o++] = *p++;
      }
      if (*p != '"') return -1;
      p++;
      if (*p != '\0' && *p != ' ' && *p != '\t') return -1;
    } else {
      while (*p != '\0' && *p != ' ' && *p != '\t') {
        if (*p == '"' || o + 1 >= bufLen) return -1;
        buf[o++] = *p++;
      }
    }
    if (o + 1 > bufLen) return -1;
    buf[o++] = '\0';
  }
  words[n] = NULL;
  return n > 0 ? n : -1;
}

bool lvDirPresetOk(const char *name) {
  static const char *const presets[] = {"ultrafast", "superfast", "veryfast", "faster",
                                        "fast",      "medium",    "slow",     "slower",
                                        "veryslow",  "placebo"};
  size_t i;

  for (i = 0; name != NULL && i < sizeof(presets) / sizeof(presets[0]); i++) {
    if (strcmp(name, presets[i]) == 0) return true;
  }
  return false;
}

#define DIR_PATH_PARTS_MAX 128

/* A whole path's parts after its start (a drive such as "C:", or "" for a
 * path from /), with "." left out and ".." taking off the part before. -1
 * when the path is not whole or has too many parts. */
static int dirPathParts(const char *path, char *start, size_t startLen,
                        const char **part, size_t *partLen) {
  const char *p = path;
  int n = 0;

  if (path[0] == '/' || path[0] == '\\') {
    start[0] = '\0';
  } else if (isalpha((unsigned char)path[0]) && path[1] == ':' &&
             (path[2] == '/' || path[2] == '\\')) {
    if (startLen < 3) return -1;
    start[0] = (char)toupper((unsigned char)path[0]);
    start[1] = ':';
    start[2] = '\0';
    p += 2;
  } else {
    return -1;
  }
  while (*p != '\0') {
    const char *s;
    size_t len;
    while (*p == '/' || *p == '\\') p++;
    if (*p == '\0') break;
    s = p;
    while (*p != '\0' && *p != '/' && *p != '\\') p++;
    len = (size_t)(p - s);
    if (len == 1 && s[0] == '.') continue;
    if (len == 2 && s[0] == '.' && s[1] == '.') {
      if (n > 0) n--;
      continue;
    }
    if (n == DIR_PATH_PARTS_MAX) return -1;
    part[n] = s;
    partLen[n] = len;
    n++;
  }
  return n;
}

bool lvDirRelativePath(const char *from, const char *to, char *out, size_t outLen) {
  const char *fp[DIR_PATH_PARTS_MAX], *tp[DIR_PATH_PARTS_MAX];
  size_t fl[DIR_PATH_PARTS_MAX], tl[DIR_PATH_PARTS_MAX];
  char fs[4], ts[4];
  int fn, tn, same = 0, i;
  size_t o = 0;

  if (from == NULL || to == NULL || out == NULL || outLen == 0) return false;
  fn = dirPathParts(from, fs, sizeof(fs), fp, fl);
  tn = dirPathParts(to, ts, sizeof(ts), tp, tl);
  if (fn < 0 || tn < 1 || strcmp(fs, ts) != 0) return false;
  while (same < fn && same < tn - 1 && fl[same] == tl[same] &&
         memcmp(fp[same], tp[same], fl[same]) == 0) {
    same++;
  }
  for (i = same; i < fn; i++) {
    if (o + 3 >= outLen) return false;
    memcpy(out + o, "../", 3);
    o += 3;
  }
  for (i = same; i < tn; i++) {
    if (o + tl[i] + 1 >= outLen) return false;
    memcpy(out + o, tp[i], tl[i]);
    o += tl[i];
    if (i + 1 < tn) out[o++] = '/';
  }
  out[o] = '\0';
  return true;
}
