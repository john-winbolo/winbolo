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
 *Name:          skin_check
 *Filename:      skin_check.c
 *Purpose:
 *  Reports what a skin supplies, what falls back to the
 *  game's own, and what the game refuses or never reads,
 *  so a skin's author need not read the game's log.
 *
 *    SkinCheck <skin folder or .wsf/.zip>... [--json]
 *              [--strict] [--quiet]
 *
 *  Exit status: 0 the skin is usable; 1 the game refuses or
 *  ignores part of it (with --strict, also anything changed
 *  on the way in); 2 it cannot be read. With several skins,
 *  the worst of them. Reads only: no network, nothing
 *  written, no window.
 *********************************************************/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "cJSON.h"
#include "skin_check.h"

static void usage(FILE *f) {
  fprintf(f,
          "usage: SkinCheck <skin folder or .wsf/.zip>... [--json] "
          "[--strict] [--quiet]\n"
          "  --json    the same facts as JSON\n"
          "  --strict  fail on warnings as well as problems\n"
          "  --quiet   only warnings, problems and the summary\n"
          "exit: 0 usable, 1 problems (or warnings with --strict), 2 cannot "
          "be read\n");
}

int main(int argc, char **argv) {
  bool json = false, strict = false, quiet = false;
  int i, worst = 0, skins = 0;
  cJSON *all = NULL;

  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--json") == 0) {
      json = true;
    } else if (strcmp(argv[i], "--strict") == 0) {
      strict = true;
    } else if (strcmp(argv[i], "--quiet") == 0) {
      quiet = true;
    } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
      usage(stdout);
      return 0;
    } else if (argv[i][0] == '-' && argv[i][1] == '-') {
      fprintf(stderr, "SkinCheck: unknown option %s\n", argv[i]);
      usage(stderr);
      return 2;
    } else {
      skins++;
    }
  }
  if (skins == 0) {
    usage(stderr);
    return 2;
  }
  if (json) all = cJSON_CreateArray();

  for (i = 1; i < argc; i++) {
    SkinCheckReport r;
    int code;
    if (argv[i][0] == '-' && argv[i][1] == '-') continue;
    skinCheckRun(argv[i], &r);
    code = skinCheckExitCode(&r, strict);
    if (code > worst) worst = code;
    if (json) {
      char *text = skinCheckJson(&r);
      cJSON *one = text ? cJSON_Parse(text) : NULL;
      if (one) cJSON_AddItemToArray(all, one);
      free(text);
    } else {
      if (skins < 0) printf("\n");
      skins = -1;
      skinCheckPrintText(stdout, &r, quiet);
    }
    skinCheckFree(&r);
  }
  if (json) {
    cJSON *root = cJSON_CreateObject();
    char *text;
    cJSON_AddItemToObject(root, "skins", all);
    cJSON_AddNumberToObject(root, "exit", worst);
    text = cJSON_Print(root);
    if (text) {
      printf("%s\n", text);
      free(text);
    }
    cJSON_Delete(root);
  }
  return worst;
}
