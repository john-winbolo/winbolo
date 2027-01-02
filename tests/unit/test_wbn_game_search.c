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

/*
 * The WinBolo.net game search (wbn_game_search.c): the query string of
 * every parameter, names holding a comma, a website address read back into
 * conditions, the answers the API documents (a page, a page past the end,
 * a capped total, a 400 with several bad parameters, 429 and 503), the
 * two player counts (everyone who played, and those with an account), and
 * the date, chip and layout rules the Game Logs dialog uses.
 *
 * The answers are the examples of docs/game-search-api.md in the website's
 * repository.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/winbolonet/wbn_game_search.h"
#include "test_harness.h"

#define TAG "wbn_game_search"

static int expectStr(const char *what, const char *got, const char *want) {
  if (strcmp(got, want) != 0) {
    fprintf(stderr, TAG ": %s:\n  got  %s\n  want %s\n", what, got, want);
    return 1;
  }
  return 0;
}

static int expectInt(const char *what, long long got, long long want) {
  if (got != want) {
    fprintf(stderr, TAG ": %s: got %lld, want %lld\n", what, got, want);
    return 1;
  }
  return 0;
}

static int expectTrue(const char *what, bool cond) {
  if (!cond) {
    fprintf(stderr, TAG ": %s: not true\n", what);
    return 1;
  }
  return 0;
}

static void setText(WbnGsConditions *c, wbnGsParam p, const char *text) {
  strcpy(c->slot[p].text, text);
  wbnGsMarkSet(c, p);
}

static void setNumber(WbnGsConditions *c, wbnGsParam p, int n) {
  c->slot[p].number = n;
  wbnGsMarkSet(c, p);
}

static void setDate(WbnGsConditions *c, wbnGsParam p, int y, int m, int d) {
  c->slot[p].year = y;
  c->slot[p].month = m;
  c->slot[p].day = d;
  wbnGsMarkSet(c, p);
}

static void setNames(WbnGsConditions *c, wbnGsParam p, const char *const *names, int n) {
  for (int i = 0; i < n; i++) wbnGsAddName(&c->slot[p], names[i]);
  wbnGsMarkSet(c, p);
}

/* Every parameter turns into the query string the API documents. */
int run_wbn_game_search_query_params(void) {
  int fails = 0;
  char q[4096];
  WbnGsConditions c;

  /* No condition: the order, page and limit only. */
  wbnGsInit(&c);
  wbnGsBuildQuery(&c, WBN_GS_SORT_NEWEST, 1, 25, false, q, sizeof(q));
  fails += expectStr("no conditions", q, "sort=newest&page=1&limit=25");

  /* The doc's first example: a map name with spaces, three players and a
   * count. */
  wbnGsInit(&c);
  setText(&c, WBN_GS_MAP, "Chew Toy 3");
  {
    const char *names[] = { "Kestrel", "Dunmore", "pillhawk" };
    setNames(&c, WBN_GS_PLAYERS, names, 3);
  }
  setNumber(&c, WBN_GS_COUNT, 5);
  wbnGsBuildQuery(&c, WBN_GS_SORT_NEWEST, 1, 20, false, q, sizeof(q));
  fails += expectStr("doc example 1", q,
                     "map=Chew%20Toy%203&players=Kestrel,Dunmore,pillhawk&count=5"
                     "&sort=newest&page=1&limit=20");

  /* The doc's second example. */
  wbnGsInit(&c);
  c.slot[WBN_GS_TYPE_NOT].types = WBN_GS_TYPE_OPEN | WBN_GS_TYPE_SCRIPTED;
  wbnGsMarkSet(&c, WBN_GS_TYPE_NOT);
  setNumber(&c, WBN_GS_REPLAY, 1);
  setDate(&c, WBN_GS_DATE_FROM, 2026, 1, 1);
  setDate(&c, WBN_GS_DATE_TO, 2026, 6, 30);
  setNumber(&c, WBN_GS_LENGTH_MIN, 30);
  wbnGsBuildQuery(&c, WBN_GS_SORT_LONGEST, 2, 50, false, q, sizeof(q));
  fails += expectStr("doc example 2", q,
                     "date_from=2026-01-01&date_to=2026-06-30&type_not=open,scripted"
                     "&replay=yes&length_min=30&sort=longest&page=2&limit=50");

  /* Each of the others on its own. */
  struct { wbnGsParam p; const char *want; } one[] = {
    { WBN_GS_MAP_LIKE,   "map_like=Harbour" },
    { WBN_GS_COUNT_MIN,  "count_min=4" },
    { WBN_GS_COUNT_MAX,  "count_max=4" },
    { WBN_GS_ACCOUNTS,     "accounts=4" },
    { WBN_GS_ACCOUNTS_MIN, "accounts_min=4" },
    { WBN_GS_ACCOUNTS_MAX, "accounts_max=4" },
    { WBN_GS_DATE,       "date=2026-11-14" },
    { WBN_GS_TYPE,       "type=strict" },
    { WBN_GS_REPLAY,     "replay=no" },
    { WBN_GS_LENGTH_MAX, "length_max=90" },
    { WBN_GS_RATING_MIN, "rating_min=7" },
  };
  for (size_t i = 0; i < sizeof(one) / sizeof(one[0]); i++) {
    wbnGsInit(&c);
    switch (one[i].p) {
    case WBN_GS_MAP_LIKE: setText(&c, one[i].p, "Harbour"); break;
    case WBN_GS_DATE: setDate(&c, one[i].p, 2026, 11, 14); break;
    case WBN_GS_TYPE:
      c.slot[one[i].p].types = WBN_GS_TYPE_STRICT;
      wbnGsMarkSet(&c, one[i].p);
      break;
    case WBN_GS_REPLAY: setNumber(&c, one[i].p, 0); break;
    case WBN_GS_LENGTH_MAX: setNumber(&c, one[i].p, 90); break;
    case WBN_GS_RATING_MIN: setNumber(&c, one[i].p, 7); break;
    default: setNumber(&c, one[i].p, 4); break;
    }
    wbnGsBuildQuery(&c, WBN_GS_SORT_NEWEST, 1, 25, true, q, sizeof(q));
    fails += expectStr(wbnGsParamName(one[i].p), q, one[i].want);
  }

  /* players_any and players_not, and an "&" and a non-ASCII letter in a
   * name. */
  wbnGsInit(&c);
  {
    const char *any[] = { "Moss", "Quill" };
    const char *not_[] = { "R&D", "Zo\xc3\xab" };
    setNames(&c, WBN_GS_PLAYERS_ANY, any, 2);
    setNames(&c, WBN_GS_PLAYERS_NOT, not_, 2);
  }
  wbnGsBuildQuery(&c, WBN_GS_SORT_RATED, 3, 25, false, q, sizeof(q));
  fails += expectStr("players_any and players_not", q,
                     "players_any=Moss,Quill&players_not=R%26D,Zo%C3%AB"
                     "&sort=rated&page=3&limit=25");

  /* The website's address leaves out page and limit, and newest. */
  wbnGsInit(&c);
  setText(&c, WBN_GS_MAP, "Harbour Nine");
  wbnGsWebsiteUrl(&c, WBN_GS_SORT_NEWEST, q, sizeof(q));
  fails += expectStr("website newest", q,
                     "https://www.winbolo.net/games/search?map=Harbour%20Nine");
  wbnGsWebsiteUrl(&c, WBN_GS_SORT_OLDEST, q, sizeof(q));
  fails += expectStr("website oldest", q,
                     "https://www.winbolo.net/games/search?map=Harbour%20Nine&sort=oldest");
  wbnGsInit(&c);
  wbnGsWebsiteUrl(&c, WBN_GS_SORT_NEWEST, q, sizeof(q));
  fails += expectStr("website empty", q, "https://www.winbolo.net/games/search");

  /* The API path. */
  wbnGsInit(&c);
  setNumber(&c, WBN_GS_RATING_MIN, 9);
  wbnGsSearchPath(&c, WBN_GS_SORT_NEWEST, 1, 25, q, sizeof(q));
  fails += expectStr("search path", q,
                     "games/search?rating_min=9&sort=newest&page=1&limit=25");

  /* A buffer too small says so. */
  fails += expectTrue("too small",
                      !wbnGsBuildQuery(&c, WBN_GS_SORT_NEWEST, 1, 25, false, q, 10));
  return fails;
}

/* A list with a name holding a comma goes as name[]= entries. */
int run_wbn_game_search_query_comma_names(void) {
  int fails = 0;
  char q[1024];
  WbnGsConditions c;
  wbnGsInit(&c);
  {
    const char *names[] = { "Smith, J", "Dunmore" };
    setNames(&c, WBN_GS_PLAYERS, names, 2);
  }
  wbnGsBuildQuery(&c, WBN_GS_SORT_NEWEST, 1, 25, true, q, sizeof(q));
  fails += expectStr("comma name", q, "players[]=Smith%2C%20J&players[]=Dunmore");

  /* It reads back as the same two names. */
  WbnGsConditions back;
  wbnGsInit(&back);
  int skipped = -1;
  int n = wbnGsParseQuery(q, &back, NULL, &skipped);
  fails += expectInt("comma name read", n, 1);
  fails += expectInt("comma name skipped", skipped, 0);
  fails += expectInt("comma name count", back.slot[WBN_GS_PLAYERS].numNames, 2);
  fails += expectStr("comma name 0", back.slot[WBN_GS_PLAYERS].names[0], "Smith, J");
  fails += expectStr("comma name 1", back.slot[WBN_GS_PLAYERS].names[1], "Dunmore");

  /* The doc's own spelling, with the comma left as it is. */
  wbnGsInit(&back);
  n = wbnGsParseQuery("players[]=Smith,%20J&players[]=Dunmore", &back, NULL, &skipped);
  fails += expectInt("doc spelling", n, 1);
  fails += expectStr("doc spelling 0", back.slot[WBN_GS_PLAYERS].names[0], "Smith, J");

  /* Without a comma the list stays comma-separated, also for players_not. */
  wbnGsInit(&c);
  {
    const char *names[] = { "A", "B" };
    setNames(&c, WBN_GS_PLAYERS_NOT, names, 2);
  }
  wbnGsBuildQuery(&c, WBN_GS_SORT_NEWEST, 1, 25, true, q, sizeof(q));
  fails += expectStr("plain list", q, "players_not=A,B");

  /* A name is not added twice, nor a seventh. */
  WbnGsSlot s;
  memset(&s, 0, sizeof(s));
  fails += expectTrue("add 1", wbnGsAddName(&s, " Moss "));
  fails += expectStr("trimmed", s.names[0], "Moss");
  fails += expectTrue("dup", !wbnGsAddName(&s, "moss"));
  for (int i = 0; i < 5; i++) {
    char nm[8];
    snprintf(nm, sizeof(nm), "P%d", i);
    wbnGsAddName(&s, nm);
  }
  fails += expectInt("six", s.numNames, 6);
  fails += expectTrue("seventh", !wbnGsAddName(&s, "Extra"));
  wbnGsRemoveName(&s, 0);
  fails += expectInt("removed", s.numNames, 5);
  fails += expectStr("shifted", s.names[0], "P0");
  return fails;
}

/* Conditions -> website address -> conditions gives the same search, and
 * the website's own addresses read into conditions. */
int run_wbn_game_search_address_round_trip(void) {
  int fails = 0;
  char url[4096];
  WbnGsConditions c, back;

  wbnGsInit(&c);
  setText(&c, WBN_GS_MAP, "Harbour Nine");
  {
    const char *names[] = { "Moss", "Quill" };
    setNames(&c, WBN_GS_PLAYERS, names, 2);
  }
  setNumber(&c, WBN_GS_REPLAY, 1);
  setNumber(&c, WBN_GS_COUNT_MIN, 3);
  setDate(&c, WBN_GS_DATE_FROM, 2026, 10, 1);
  c.slot[WBN_GS_TYPE].types = WBN_GS_TYPE_TOURNAMENT;
  wbnGsMarkSet(&c, WBN_GS_TYPE);
  setNumber(&c, WBN_GS_LENGTH_MAX, 120);
  setNumber(&c, WBN_GS_RATING_MIN, 6);
  fails += expectInt("eight conditions", wbnGsCount(&c), 8);

  wbnGsWebsiteUrl(&c, WBN_GS_SORT_RATED, url, sizeof(url));
  wbnGsInit(&back);
  wbnGsSort sort = WBN_GS_SORT_NEWEST;
  int skipped = -1;
  int n = wbnGsParseQuery(url, &back, &sort, &skipped);
  fails += expectInt("read", n, 8);
  fails += expectInt("skipped", skipped, 0);
  fails += expectInt("sort", sort, WBN_GS_SORT_RATED);
  fails += expectTrue("same search", wbnGsSame(&c, &back));

  /* The doc's first example with '+' for spaces, pasted with a space in
   * front. */
  wbnGsInit(&back);
  n = wbnGsParseQuery("  https://wbn.winbolo.net/api/v1/games/search?map=Chew+Toy+3"
                      "&players=Kestrel,Dunmore,pillhawk&count=5",
                      &back, &sort, &skipped);
  fails += expectInt("doc 1 read", n, 3);
  fails += expectStr("doc 1 map", back.slot[WBN_GS_MAP].text, "Chew Toy 3");
  fails += expectInt("doc 1 names", back.slot[WBN_GS_PLAYERS].numNames, 3);
  fails += expectStr("doc 1 third", back.slot[WBN_GS_PLAYERS].names[2], "pillhawk");
  fails += expectInt("doc 1 count", back.slot[WBN_GS_COUNT].number, 5);
  fails += expectInt("doc 1 sort", sort, WBN_GS_SORT_NEWEST);

  /* The doc's second example: page and limit are not conditions. */
  wbnGsInit(&back);
  n = wbnGsParseQuery("/api/v1/games/search?type_not=open,scripted&replay=yes"
                      "&date_from=2026-01-01&date_to=2026-06-30&length_min=30"
                      "&sort=longest&limit=50&page=2",
                      &back, &sort, &skipped);
  fails += expectInt("doc 2 read", n, 5);
  fails += expectInt("doc 2 skipped", skipped, 0);
  fails += expectInt("doc 2 types", back.slot[WBN_GS_TYPE_NOT].types,
                     WBN_GS_TYPE_OPEN | WBN_GS_TYPE_SCRIPTED);
  fails += expectInt("doc 2 to day", back.slot[WBN_GS_DATE_TO].day, 30);
  fails += expectInt("doc 2 sort", sort, WBN_GS_SORT_LONGEST);

  /* What the server would refuse is skipped: the old names, a bad count,
   * an empty value, a bad date, a type it does not have. The rest loads. */
  wbnGsInit(&back);
  n = wbnGsParseQuery("?player=Moss&count=five&map=&date=2026-02-30&type=duel"
                      "&rating_min=8&from=1&map_like=Harb",
                      &back, &sort, &skipped);
  fails += expectInt("bad read", n, 2);
  fails += expectInt("bad skipped", skipped, 6);
  fails += expectTrue("bad rating", back.slot[WBN_GS_RATING_MIN].set);
  fails += expectTrue("bad like", back.slot[WBN_GS_MAP_LIKE].set);

  /* Nothing a search has leaves the conditions as they were. */
  wbnGsInit(&back);
  setNumber(&back, WBN_GS_COUNT, 2);
  n = wbnGsParseQuery("https://www.winbolo.net/maps", &back, &sort, &skipped);
  fails += expectInt("nothing read", n, 0);
  fails += expectTrue("kept", back.slot[WBN_GS_COUNT].set);

  /* A value given twice is refused by the server, and skipped here. */
  wbnGsInit(&back);
  n = wbnGsParseQuery("count[]=4&count[]=5&count_max=9", &back, &sort, &skipped);
  fails += expectInt("twice read", n, 1);
  fails += expectInt("twice skipped", skipped, 1);

  /* Removing the last condition added, and the order of the chips. */
  wbnGsInit(&c);
  setNumber(&c, WBN_GS_RATING_MIN, 9);
  setText(&c, WBN_GS_MAP, "Harbour Nine");
  wbnGsParam order[WBN_GS_PARAM_COUNT];
  fails += expectInt("ordered n", wbnGsOrdered(&c, order), 2);
  fails += expectInt("ordered 0", order[0], WBN_GS_RATING_MIN);
  fails += expectInt("ordered 1", order[1], WBN_GS_MAP);
  fails += expectInt("last", wbnGsLastAdded(&c), WBN_GS_MAP);
  wbnGsRemove(&c, WBN_GS_MAP);
  fails += expectInt("last after remove", wbnGsLastAdded(&c), WBN_GS_RATING_MIN);
  return fails;
}

/* accounts, accounts_min and accounts_max count players with an account;
 * count* counts everyone. Both go into the query and the website's
 * address together, and read back. */
int run_wbn_game_search_accounts(void) {
  int fails = 0;
  char q[4096];
  WbnGsConditions c, back;

  /* The doc's pairing: four accounts and one player without. */
  wbnGsInit(&c);
  setNumber(&c, WBN_GS_ACCOUNTS, 4);
  setNumber(&c, WBN_GS_COUNT, 5);
  wbnGsBuildQuery(&c, WBN_GS_SORT_NEWEST, 1, 25, false, q, sizeof(q));
  fails += expectStr("accounts and count", q, "count=5&accounts=4&sort=newest&page=1&limit=25");

  /* Four at once: a range for each of the two counts. */
  wbnGsInit(&c);
  setNumber(&c, WBN_GS_COUNT_MIN, 3);
  setNumber(&c, WBN_GS_COUNT_MAX, 8);
  setNumber(&c, WBN_GS_ACCOUNTS_MIN, 2);
  setNumber(&c, WBN_GS_ACCOUNTS_MAX, 0);
  wbnGsWebsiteUrl(&c, WBN_GS_SORT_LONGEST, q, sizeof(q));
  fails += expectStr("website accounts", q,
                     "https://www.winbolo.net/games/search?count_min=3&count_max=8"
                     "&accounts_min=2&accounts_max=0&sort=longest");

  /* The website's address reads back as the same search. */
  wbnGsInit(&back);
  wbnGsSort sort = WBN_GS_SORT_NEWEST;
  int skipped = -1;
  int n = wbnGsParseQuery(q, &back, &sort, &skipped);
  fails += expectInt("round trip read", n, 4);
  fails += expectInt("round trip skipped", skipped, 0);
  fails += expectInt("round trip sort", sort, WBN_GS_SORT_LONGEST);
  fails += expectTrue("round trip same", wbnGsSame(&c, &back));
  fails += expectTrue("round trip accounts_max set", back.slot[WBN_GS_ACCOUNTS_MAX].set);
  fails += expectInt("round trip accounts_max", back.slot[WBN_GS_ACCOUNTS_MAX].number, 0);

  /* The doc's pairing pasted from the website. */
  wbnGsInit(&back);
  n = wbnGsParseQuery("https://www.winbolo.net/games/search?accounts=4&count=5",
                      &back, &sort, &skipped);
  fails += expectInt("pasted read", n, 2);
  fails += expectInt("pasted accounts", back.slot[WBN_GS_ACCOUNTS].number, 4);
  fails += expectInt("pasted count", back.slot[WBN_GS_COUNT].number, 5);

  /* 0 to 64, as for count: 65 and a word are skipped. */
  wbnGsInit(&back);
  n = wbnGsParseQuery("accounts=65&accounts_min=four&accounts_max=64", &back, &sort, &skipped);
  fails += expectInt("range read", n, 1);
  fails += expectInt("range skipped", skipped, 2);
  fails += expectTrue("range 64", back.slot[WBN_GS_ACCOUNTS_MAX].set);

  /* Its own field in the dialog, with three comparisons. */
  wbnGsParam ps[3];
  fails += expectInt("accounts params", wbnGsFieldParams(WBN_GS_FIELD_ACCOUNTS, ps), 3);
  fails += expectInt("accounts 0", ps[0], WBN_GS_ACCOUNTS);
  fails += expectInt("accounts 2", ps[2], WBN_GS_ACCOUNTS_MAX);
  fails += expectInt("count params", wbnGsFieldParams(WBN_GS_FIELD_COUNT, ps), 3);
  fails += expectInt("count 2", ps[2], WBN_GS_COUNT_MAX);
  fails += expectInt("field of accounts_min", wbnGsParamField(WBN_GS_ACCOUNTS_MIN),
                     WBN_GS_FIELD_ACCOUNTS);
  wbnGsInit(&c);
  setNumber(&c, WBN_GS_ACCOUNTS_MIN, 2);
  fails += expectTrue("accounts in use", wbnGsFieldInUse(&c, WBN_GS_FIELD_ACCOUNTS));
  fails += expectTrue("count not in use", !wbnGsFieldInUse(&c, WBN_GS_FIELD_COUNT));
  char v[32];
  fails += expectTrue("accounts chip", wbnGsChipValue(&c, WBN_GS_ACCOUNTS_MIN, v, sizeof(v)));
  fails += expectStr("accounts chip text", v, "2");

  WbnGsSlot s;
  memset(&s, 0, sizeof(s));
  s.number = 65;
  fails += expectTrue("accounts 65", !wbnGsSlotValid(WBN_GS_ACCOUNTS, &s));
  s.number = 0;
  fails += expectTrue("accounts 0", wbnGsSlotValid(WBN_GS_ACCOUNTS_MAX, &s));
  return fails;
}

/* ---- Answers ---- */

/* The doc's answer to its second example, with the page and total of its
 * paging example. */
static const char *const s_pageJson =
  "{\n"
  "  \"games\": [\n"
  "    {\n"
  "      \"key\": \"5f0c2a9e4b7d4c1e9a3b6d8e2f1a0c47\",\n"
  "      \"map\": \"Chew Toy 3\",\n"
  "      \"game_type\": \"Strict Tournament\",\n"
  "      \"version\": \"2.0.3\",\n"
  "      \"players\": [\"Dunmore\", \"Kestrel\", \"pillhawk\", \"Ninevolt\", \"Vaux\"],\n"
  "      \"num_players\": 5,\n"
  "      \"start_time\": 1796538400,\n"
  "      \"end_time\": 1796540800,\n"
  "      \"game_length_seconds\": 2400,\n"
  "      \"play_length_seconds\": 2215,\n"
  "      \"log_available\": true,\n"
  "      \"log_size\": 123456,\n"
  "      \"log_size_formatted\": \"120K\",\n"
  "      \"rating\": 8.4,\n"
  "      \"num_ratings\": 5,\n"
  "      \"num_downloads\": 7,\n"
  "      \"map_id\": 412,\n"
  "      \"map_md5\": \"9b2f6c0d1e3a4b5c6d7e8f9a0b1c2d3e\",\n"
  "      \"game_type_key\": \"strict\",\n"
  "      \"total_players\": 5,\n"
  "      \"account_players\": 5,\n"
  "      \"guests\": 0,\n"
  "      \"matched_players\": [\"Dunmore\", \"Kestrel\", \"pillhawk\"],\n"
  "      \"length_seconds\": 2215,\n"
  "      \"length_kind\": \"play\",\n"
  "      \"length_display\": \"36 min\",\n"
  "      \"detail_path\": \"/api/v1/logs/5f0c2a9e4b7d4c1e9a3b6d8e2f1a0c47\",\n"
  "      \"download_path\": \"/api/v1/logs/5f0c2a9e4b7d4c1e9a3b6d8e2f1a0c47/download\"\n"
  "    },\n"
  "    {\n"
  "      \"key\": \"not-a-key\",\n"
  "      \"map\": \"Left out\"\n"
  "    },\n"
  "    {\n"
  "      \"key\": \"0123456789abcdef0123456789ABCDEF\",\n"
  "      \"map\": \"Harbour Nine\",\n"
  "      \"game_type\": \"Open\",\n"
  "      \"players\": [\"Moss\"],\n"
  "      \"num_players\": 3,\n"
  "      \"start_time\": 1796000000,\n"
  "      \"end_time\": 1796001000,\n"
  "      \"game_length_seconds\": 1000,\n"
  "      \"play_length_seconds\": null,\n"
  "      \"log_available\": false,\n"
  "      \"rating\": 0,\n"
  "      \"num_ratings\": 0,\n"
  "      \"map_id\": null,\n"
  "      \"map_md5\": null,\n"
  "      \"total_players\": 3,\n"
  "      \"account_players\": 1,\n"
  "      \"guests\": 2,\n"
  "      \"matched_players\": [],\n"
  "      \"length_seconds\": 1000,\n"
  "      \"length_kind\": \"server\",\n"
  "      \"length_display\": \"16 min\",\n"
  "      \"download_path\": null\n"
  "    }\n"
  "  ],\n"
  "  \"total\": 137,\n"
  "  \"total_capped\": false,\n"
  "  \"max_results\": 500,\n"
  "  \"page\": 2,\n"
  "  \"limit\": 20,\n"
  "  \"total_pages\": 7,\n"
  "  \"has_next\": true,\n"
  "  \"sort\": \"newest\",\n"
  "  \"warnings\": [\"There is no player called \xe2\x80\x9cKestral\xe2\x80\x9d.\"]\n"
  "}\n";

int run_wbn_game_search_parse_page(void) {
  int fails = 0;
  WbnGsResult r;
  wbnGsParseResponse(200, s_pageJson, -1, &r);
  fails += expectInt("kind", r.kind, WBN_GS_RESULT_OK);
  fails += expectInt("games (bad key left out)", r.numGames, 2);
  fails += expectInt("total", r.total, 137);
  fails += expectInt("total_pages", r.totalPages, 7);
  fails += expectInt("page", r.page, 2);
  fails += expectTrue("has_next", r.hasNext);
  fails += expectTrue("not capped", !r.totalCapped);
  fails += expectInt("max_results", r.maxResults, 500);
  fails += expectInt("warnings", r.numWarnings, 1);
  if (r.numGames == 2) {
    const WbnGameEntry *e = &r.games[0];
    /* The fields every log entry has. */
    fails += expectStr("key", e->key, "5f0c2a9e4b7d4c1e9a3b6d8e2f1a0c47");
    fails += expectStr("map", e->map, "Chew Toy 3");
    fails += expectStr("type", e->gameType, "Strict Tournament");
    fails += expectStr("version", e->version, "2.0.3");
    fails += expectInt("names", e->numNames, 5);
    fails += expectStr("name 4", e->players[4], "Vaux");
    fails += expectInt("num_players", e->numPlayers, 5);
    fails += expectInt("start", e->startTime, 1796538400LL);
    fails += expectInt("end", e->endTime, 1796540800LL);
    fails += expectInt("server length", e->gameLengthSeconds, 2400);
    fails += expectTrue("log", e->logAvailable);
    fails += expectInt("size", e->logSize, 123456);
    fails += expectStr("size text", e->logSizeFormatted, "120K");
    fails += expectInt("rating x10", (int)(e->rating * 10.0f + 0.5f), 84);
    fails += expectInt("ratings", e->numRatings, 5);
    fails += expectInt("downloads", e->numDownloads, 7);
    /* The fields games/search adds. */
    fails += expectInt("play length", e->playLengthSeconds, 2215);
    fails += expectInt("map_id", e->mapId, 412);
    fails += expectStr("md5", e->mapMd5, "9b2f6c0d1e3a4b5c6d7e8f9a0b1c2d3e");
    fails += expectStr("type key", e->gameTypeKey, "strict");
    fails += expectInt("total players", e->totalPlayers, 5);
    fails += expectInt("accounts", e->accountPlayers, 5);
    fails += expectInt("guests", e->guests, 0);
    fails += expectInt("matched", e->numMatched, 3);
    fails += expectTrue("matched any case", wbnGameEntryMatched(e, "KESTREL"));
    fails += expectTrue("not matched", !wbnGameEntryMatched(e, "Vaux"));
    fails += expectInt("length", e->lengthSeconds, 2215);
    fails += expectStr("length kind", e->lengthKind, "play");
    fails += expectStr("length display", e->lengthDisplay, "36 min");
    fails += expectStr("download path", e->downloadPath,
                       "/api/v1/logs/5f0c2a9e4b7d4c1e9a3b6d8e2f1a0c47/download");

    /* Nulls read as unknown. */
    e = &r.games[1];
    fails += expectStr("second map", e->map, "Harbour Nine");
    fails += expectInt("null play length", e->playLengthSeconds, -1);
    fails += expectInt("null map_id", e->mapId, 0);
    fails += expectStr("null md5", e->mapMd5, "");
    fails += expectStr("null download", e->downloadPath, "");
    fails += expectInt("second total", e->totalPlayers, 3);
    fails += expectInt("second accounts", e->accountPlayers, 1);
    fails += expectInt("second guests", e->guests, 2);
    fails += expectStr("server kind", e->lengthKind, "server");
  }
  wbnGsResultFree(&r);

  /* A logs/... list (logs/mine) pages the same way under "logs", and its
   * entries have no games/search fields. */
  wbnGsParseResponse(200,
                     "{\"logs\":[{\"key\":\"5f0c2a9e4b7d4c1e9a3b6d8e2f1a0c47\","
                     "\"map\":\"Old\",\"num_players\":2}],"
                     "\"total\":41,\"page\":1,\"limit\":25,\"total_pages\":2}",
                     -1, &r);
  fails += expectInt("logs kind", r.kind, WBN_GS_RESULT_OK);
  fails += expectInt("logs games", r.numGames, 1);
  fails += expectInt("logs pages", r.totalPages, 2);
  fails += expectTrue("logs has_next from pages", r.hasNext);
  if (r.numGames == 1) {
    fails += expectInt("logs guests unknown", r.games[0].guests, -1);
    fails += expectInt("logs total unknown", r.games[0].totalPlayers, -1);
    fails += expectInt("logs length unknown", r.games[0].lengthSeconds, -1);
  }
  wbnGsResultFree(&r);

  /* Not a page of games. */
  wbnGsParseResponse(200, "<html>", -1, &r);
  fails += expectInt("html", r.kind, WBN_GS_RESULT_PARSE_ERROR);
  wbnGsResultFree(&r);
  wbnGsParseResponse(-1, NULL, -1, &r);
  fails += expectInt("no answer", r.kind, WBN_GS_RESULT_NETWORK);
  wbnGsParseResponse(-2, NULL, -1, &r);
  fails += expectInt("cancelled", r.kind, WBN_GS_RESULT_CANCELLED);
  return fails;
}

/* The counts of a game: total_players is everyone who played and not
 * num_players (computer tanks included); guests is never below 0; a game
 * with no website addresses reads as any other. */
int run_wbn_game_search_parse_counts(void) {
  int fails = 0;
  WbnGsResult r;
  wbnGsParseResponse(200,
                     "{\"games\":["
                     /* Two computer tanks: seven tanks at once, five players. */
                     "{\"key\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"map\":\"Bots\","
                     "\"players\":[\"Moss\",\"Quill\",\"Vaux\",\"Dunmore\"],"
                     "\"num_players\":7,\"total_players\":5,\"account_players\":4,"
                     "\"guests\":1,\"log_available\":true,"
                     "\"detail_path\":\"/api/v1/logs/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
                     "\"download_path\":\"/api/v1/logs/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/download\"},"
                     /* A guests below 0 reads as 0. */
                     "{\"key\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"map\":\"Odd\","
                     "\"total_players\":2,\"account_players\":3,\"guests\":-1},"
                     /* No guests: worked out from the other two, never below 0. */
                     "{\"key\":\"cccccccccccccccccccccccccccccccc\",\"map\":\"More\","
                     "\"total_players\":6,\"account_players\":4},"
                     "{\"key\":\"dddddddddddddddddddddddddddddddd\",\"map\":\"Fewer\","
                     "\"total_players\":1,\"account_players\":3}"
                     "],\"total\":4,\"page\":1,\"limit\":25,\"total_pages\":1,"
                     "\"has_next\":false}",
                     -1, &r);
  fails += expectInt("kind", r.kind, WBN_GS_RESULT_OK);
  fails += expectInt("games", r.numGames, 4);
  if (r.numGames == 4) {
    const WbnGameEntry *e = &r.games[0];
    fails += expectStr("no addresses map", e->map, "Bots");
    fails += expectInt("bots num_players", e->numPlayers, 7);
    fails += expectInt("bots total", e->totalPlayers, 5);
    fails += expectInt("bots accounts", e->accountPlayers, 4);
    fails += expectInt("bots guests", e->guests, 1);
    fails += expectTrue("no addresses log", e->logAvailable);
    fails += expectStr("no addresses download", e->downloadPath,
                       "/api/v1/logs/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/download");
    fails += expectInt("below 0", r.games[1].guests, 0);
    fails += expectInt("worked out", r.games[2].guests, 2);
    fails += expectInt("worked out not below 0", r.games[3].guests, 0);
  }
  wbnGsResultFree(&r);
  return fails;
}

/* A page past the last one is an empty list, not an error. */
int run_wbn_game_search_parse_empty_page(void) {
  int fails = 0;
  WbnGsResult r;
  wbnGsParseResponse(200,
                     "{\"games\":[],\"total\":137,\"total_capped\":false,"
                     "\"max_results\":500,\"page\":9,\"limit\":20,"
                     "\"total_pages\":7,\"has_next\":false,\"sort\":\"newest\","
                     "\"warnings\":[]}",
                     -1, &r);
  fails += expectInt("kind", r.kind, WBN_GS_RESULT_OK);
  fails += expectInt("games", r.numGames, 0);
  fails += expectTrue("no games array", r.games == NULL);
  fails += expectInt("page", r.page, 9);
  fails += expectInt("pages", r.totalPages, 7);
  fails += expectTrue("no next", !r.hasNext);
  wbnGsResultFree(&r);

  /* Nothing matches at all. */
  wbnGsParseResponse(200,
                     "{\"games\":[],\"total\":0,\"total_capped\":false,"
                     "\"page\":1,\"limit\":25,\"total_pages\":0,\"has_next\":false}",
                     -1, &r);
  fails += expectInt("none total", r.total, 0);
  fails += expectInt("none pages", r.totalPages, 0);
  wbnGsResultFree(&r);
  return fails;
}

/* More than 500 matches: total is 500 and total_capped is true. */
int run_wbn_game_search_parse_capped(void) {
  int fails = 0;
  WbnGsResult r;
  wbnGsParseResponse(200,
                     "{\"games\":[],\"total\":500,\"total_capped\":true,"
                     "\"max_results\":500,\"page\":20,\"limit\":25,"
                     "\"total_pages\":20,\"has_next\":false,\"sort\":\"oldest\"}",
                     -1, &r);
  fails += expectInt("kind", r.kind, WBN_GS_RESULT_OK);
  fails += expectTrue("capped", r.totalCapped);
  fails += expectInt("total", r.total, 500);
  fails += expectInt("pages", r.totalPages, 20);
  fails += expectStr("sort", r.sort, "oldest");
  wbnGsResultFree(&r);
  return fails;
}

/* A 400 lists each bad parameter with its message. */
int run_wbn_game_search_parse_400(void) {
  int fails = 0;
  WbnGsResult r;
  wbnGsParseResponse(400,
                     "{\n"
                     "  \"error\": \"Number of players must be a whole number from 0 to 64.\",\n"
                     "  \"errors\": [\n"
                     "    {\"parameter\": \"count\", \"message\": \"Number of players must be a whole number from 0 to 64.\", \"values\": [\"five\"]},\n"
                     "    {\"parameter\": \"player\", \"message\": \"This search has no parameter called \xe2\x80\x9cplayer\xe2\x80\x9d.\"},\n"
                     "    {\"parameter\": null, \"message\": \"A search can have at most 8 conditions.\"}\n"
                     "  ]\n"
                     "}\n",
                     -1, &r);
  fails += expectInt("kind", r.kind, WBN_GS_RESULT_BAD_REQUEST);
  fails += expectInt("status", r.httpStatus, 400);
  fails += expectStr("error", r.error,
                     "Number of players must be a whole number from 0 to 64.");
  fails += expectInt("errors", r.numErrors, 3);
  if (r.numErrors == 3) {
    fails += expectStr("param 0", r.errors[0].parameter, "count");
    fails += expectStr("param 1", r.errors[1].parameter, "player");
    fails += expectStr("message 1", r.errors[1].message,
                       "This search has no parameter called \xe2\x80\x9cplayer\xe2\x80\x9d.");
    fails += expectStr("param 2 (whole search)", r.errors[2].parameter, "");
  }
  fails += expectInt("no games", r.numGames, 0);
  wbnGsResultFree(&r);
  return fails;
}

/* 429 carries Retry-After. */
int run_wbn_game_search_parse_429(void) {
  int fails = 0;
  WbnGsResult r;
  wbnGsParseResponse(429,
                     "{\"error\":\"That is a lot of searches in a short time. "
                     "Wait a minute and try again.\"}",
                     37, &r);
  fails += expectInt("kind", r.kind, WBN_GS_RESULT_RATE_LIMITED);
  fails += expectInt("retry", r.retryAfter, 37);
  fails += expectTrue("message", strstr(r.error, "Wait a minute") != NULL);
  /* Without the header: a minute. */
  wbnGsParseResponse(429, NULL, -1, &r);
  fails += expectInt("retry default", r.retryAfter, 60);
  fails += expectStr("no message", r.error, "");
  return fails;
}

/* 503 means try again later. */
int run_wbn_game_search_parse_503(void) {
  int fails = 0;
  WbnGsResult r;
  wbnGsParseResponse(503,
                     "{\"error\":\"That search took too long. Narrow it and try again.\"}",
                     60, &r);
  fails += expectInt("kind", r.kind, WBN_GS_RESULT_UNAVAILABLE);
  fails += expectInt("retry", r.retryAfter, 60);
  fails += expectTrue("message", strstr(r.error, "took too long") != NULL);
  /* Another status is an error with its number. */
  wbnGsParseResponse(500, "{\"error\":\"Internal\"}", -1, &r);
  fails += expectInt("500", r.kind, WBN_GS_RESULT_HTTP_ERROR);
  fails += expectInt("500 status", r.httpStatus, 500);
  fails += expectInt("500 retry", r.retryAfter, 0);
  return fails;
}

/* The date steppers and quick picks the condition editor uses. */
int run_wbn_game_search_dates(void) {
  int fails = 0;
  int y, m, d, hh, mm;

  /* 1796538400 is 2026-12-06 06:26:40 UTC. */
  wbnGsUtcParts(1796538400LL, &y, &m, &d, &hh, &mm);
  fails += expectInt("utc y", y, 2026);
  fails += expectInt("utc m", m, 12);
  fails += expectInt("utc d", d, 6);
  fails += expectInt("utc h", hh, 6);
  fails += expectInt("utc min", mm, 26);
  wbnGsDateFromUnix(0, &y, &m, &d);
  fails += expectInt("epoch", y * 10000 + m * 100 + d, 19700101);

  /* 7 and 30 days ago across a month and a year. */
  y = 2026; m = 1; d = 3;
  wbnGsDateAddDays(&y, &m, &d, -7);
  fails += expectInt("7 days ago", y * 10000 + m * 100 + d, 20251227);
  y = 2028; m = 3; d = 1;
  wbnGsDateAddDays(&y, &m, &d, -1);
  fails += expectInt("leap day", y * 10000 + m * 100 + d, 20280229);
  y = 2026; m = 3; d = 15;
  wbnGsDateAddDays(&y, &m, &d, -30);
  fails += expectInt("30 days ago", y * 10000 + m * 100 + d, 20260213);

  /* The steppers keep the day inside the month. */
  y = 2026; m = 1; d = 31;
  wbnGsDateStep(&y, &m, &d, 1, 1);
  fails += expectInt("month on", y * 10000 + m * 100 + d, 20260228);
  y = 2028; m = 2; d = 29;
  wbnGsDateStep(&y, &m, &d, 0, 1);
  fails += expectInt("year on", y * 10000 + m * 100 + d, 20290228);
  y = 2026; m = 12; d = 31;
  wbnGsDateStep(&y, &m, &d, 2, 1);
  fails += expectInt("day on", y * 10000 + m * 100 + d, 20270101);
  y = 2026; m = 1; d = 10;
  wbnGsDateStep(&y, &m, &d, 1, -1);
  fails += expectInt("month back", y * 10000 + m * 100 + d, 20251210);

  fails += expectTrue("valid", wbnGsDateValid(2028, 2, 29));
  fails += expectTrue("not valid", !wbnGsDateValid(2026, 2, 29));
  fails += expectInt("days", wbnGsDaysInMonth(2026, 4), 30);
  return fails;
}

/* The value part of each chip, and which fields are in use. */
int run_wbn_game_search_chips(void) {
  int fails = 0;
  char v[256];
  WbnGsConditions c;
  wbnGsInit(&c);
  setText(&c, WBN_GS_MAP, "Harbour Nine");
  {
    const char *names[] = { "Moss", "Quill" };
    setNames(&c, WBN_GS_PLAYERS, names, 2);
  }
  setDate(&c, WBN_GS_DATE_TO, 2026, 11, 4);
  setNumber(&c, WBN_GS_LENGTH_MIN, 30);
  setNumber(&c, WBN_GS_REPLAY, 1);

  fails += expectTrue("map", wbnGsChipValue(&c, WBN_GS_MAP, v, sizeof(v)));
  fails += expectStr("map text", v, "Harbour Nine");
  wbnGsChipValue(&c, WBN_GS_PLAYERS, v, sizeof(v));
  fails += expectStr("players text", v, "Moss, Quill");
  wbnGsChipValue(&c, WBN_GS_DATE_TO, v, sizeof(v));
  fails += expectStr("date text", v, "2026-11-04");
  wbnGsChipValue(&c, WBN_GS_LENGTH_MIN, v, sizeof(v));
  fails += expectStr("length text", v, "30");
  fails += expectTrue("replay is the dialog's", !wbnGsChipValue(&c, WBN_GS_REPLAY, v, sizeof(v)));

  fails += expectTrue("field map", wbnGsFieldInUse(&c, WBN_GS_FIELD_MAP));
  fails += expectTrue("field rating", !wbnGsFieldInUse(&c, WBN_GS_FIELD_RATING));
  wbnGsParam ps[3];
  fails += expectInt("players params", wbnGsFieldParams(WBN_GS_FIELD_PLAYERS, ps), 3);
  fails += expectInt("players 2", ps[2], WBN_GS_PLAYERS_NOT);
  fails += expectInt("rating params", wbnGsFieldParams(WBN_GS_FIELD_RATING, ps), 1);

  /* Values the server takes, and some it does not. */
  WbnGsSlot s;
  memset(&s, 0, sizeof(s));
  strcpy(s.text, "H");
  fails += expectTrue("map one letter", wbnGsSlotValid(WBN_GS_MAP, &s));
  fails += expectTrue("like one letter", !wbnGsSlotValid(WBN_GS_MAP_LIKE, &s));
  s.number = 65;
  fails += expectTrue("count 65", !wbnGsSlotValid(WBN_GS_COUNT, &s));
  s.number = 0;
  fails += expectTrue("rating 0", !wbnGsSlotValid(WBN_GS_RATING_MIN, &s));
  s.types = WBN_GS_TYPE_OPEN | WBN_GS_TYPE_STRICT;
  fails += expectTrue("two types for type", !wbnGsSlotValid(WBN_GS_TYPE, &s));
  fails += expectTrue("two types for type_not", wbnGsSlotValid(WBN_GS_TYPE_NOT, &s));
  s.types = WBN_GS_TYPE_ALL;
  fails += expectTrue("four types for type_not", !wbnGsSlotValid(WBN_GS_TYPE_NOT, &s));

  fails += expectStr("sort name", wbnGsSortName(WBN_GS_SORT_RATED), "rated");
  fails += expectInt("sort from name", wbnGsSortFromName("LONGEST"), WBN_GS_SORT_LONGEST);
  fails += expectInt("sort unknown", wbnGsSortFromName("best"), WBN_GS_SORT_NEWEST);
  fails += expectStr("type key", wbnGsTypeKey(WBN_GS_TYPE_STRICT), "strict");
  return fails;
}

/* The list beside the game from 50 em by 28 em. */
int run_wbn_game_search_layout(void) {
  int fails = 0;
  fails += expectTrue("desktop", wbnGsWideLayout(71.0f, 44.4f));
  fails += expectTrue("edge", wbnGsWideLayout(50.0f, 28.0f));
  fails += expectTrue("deck large font", !wbnGsWideLayout(47.4f, 29.6f));
  fails += expectTrue("phone", !wbnGsWideLayout(46.9f, 21.7f));
  fails += expectTrue("short", !wbnGsWideLayout(80.0f, 27.9f));
  return fails;
}

/* The longest search there can be fits WBN_GS_QUERY_MAX: eight conditions,
 * the three player lists full of 63-byte names that each hold a comma (so
 * they go as name[]= entries) with every byte one that is percent-encoded,
 * and both map conditions at their 63 bytes. */
int run_wbn_game_search_query_longest(void) {
  int fails = 0;
  WbnGsConditions c;
  static const char syms[WBN_GS_MAX_NAMES] = { '#', '$', '%', '&', '(', ')' };
  static const wbnGsParam lists[3] = { WBN_GS_PLAYERS, WBN_GS_PLAYERS_ANY, WBN_GS_PLAYERS_NOT };

  wbnGsInit(&c);
  for (int l = 0; l < 3; l++) {
    for (int i = 0; i < WBN_GS_MAX_NAMES; i++) {
      /* ",<sym>" then 30 two-byte letters and "!": 63 bytes. */
      char name[WBN_GS_NAME_LEN];
      size_t at = 0;
      name[at++] = ',';
      name[at++] = syms[i];
      for (int k = 0; k < 30; k++) { name[at++] = '\xC3'; name[at++] = '\xA9'; }
      name[at++] = '!';
      name[at] = '\0';
      fails += expectTrue("name added", wbnGsAddName(&c.slot[lists[l]], name));
    }
    wbnGsMarkSet(&c, lists[l]);
    fails += expectTrue("list valid", wbnGsSlotValid(lists[l], &c.slot[lists[l]]));
  }
  {
    /* 31 two-byte letters and "!": 32 characters in 63 bytes. */
    char map[WBN_GS_TEXT_LEN];
    size_t at = 0;
    for (int k = 0; k < 31; k++) { map[at++] = '\xC3'; map[at++] = '\xA9'; }
    map[at++] = '!';
    map[at] = '\0';
    setText(&c, WBN_GS_MAP, map);
    setText(&c, WBN_GS_MAP_LIKE, map);
    fails += expectTrue("map valid", wbnGsSlotValid(WBN_GS_MAP, &c.slot[WBN_GS_MAP]));
  }
  c.slot[WBN_GS_TYPE_NOT].types = WBN_GS_TYPE_TOURNAMENT | WBN_GS_TYPE_STRICT | WBN_GS_TYPE_SCRIPTED;
  wbnGsMarkSet(&c, WBN_GS_TYPE_NOT);
  setDate(&c, WBN_GS_DATE_FROM, 2026, 10, 1);
  setNumber(&c, WBN_GS_ACCOUNTS_MAX, 64);
  fails += expectInt("eight conditions", wbnGsCount(&c), WBN_GS_MAX_CONDITIONS);

  static char path[WBN_GS_QUERY_MAX + 16];
  static char url[WBN_GS_QUERY_MAX + 64];
  fails += expectTrue("path fits", wbnGsSearchPath(&c, WBN_GS_SORT_LONGEST, 1000000, 25, path, sizeof(path)));
  fails += expectTrue("query within the limit", strlen(path) < WBN_GS_QUERY_MAX);
  /* Longer than the 4096 the buffers once were. */
  fails += expectTrue("query past 4096", strlen(path) > 4096);
  fails += expectTrue("address fits", wbnGsWebsiteUrl(&c, WBN_GS_SORT_LONGEST, url, sizeof(url)));
  fails += expectTrue("same as itself", wbnGsSame(&c, &c));
  return fails;
}

/* The answer is not trusted: numbers too large or too small for their
 * fields are moved inside them, and a games array longer than a page is
 * read only as far as a page goes. */
int run_wbn_game_search_parse_untrusted(void) {
  int fails = 0;
  WbnGsResult r;

  wbnGsParseResponse(200,
      "{\"games\":[{\"key\":\"0123456789abcdef0123456789abcdef\",\"map\":\"M\","
      "\"num_players\":1e300,\"start_time\":1e300,\"end_time\":-1e300,"
      "\"game_length_seconds\":-7,\"play_length_seconds\":-1e300,"
      "\"log_size\":1e300,\"rating\":99,\"num_ratings\":1e300,"
      "\"num_downloads\":-1e300,\"map_id\":-4,\"total_players\":-1e300,"
      "\"account_players\":1e300,\"guests\":-3,\"length_seconds\":1e300}],"
      "\"total\":-5,\"total_pages\":1e300,\"page\":-1e300,\"limit\":1e300,"
      "\"max_results\":-1}",
      -1, &r);
  fails += expectInt("kind", r.kind, WBN_GS_RESULT_OK);
  fails += expectInt("games", r.numGames, 1);
  fails += expectInt("total", r.total, 0);
  fails += expectInt("page", r.page, 1);
  fails += expectInt("max results", r.maxResults, 0);
  fails += expectTrue("pages in range", r.totalPages > 0 && r.totalPages <= 10000000);
  fails += expectTrue("limit in range", r.limit > 0 && r.limit <= 10000000);
  if (r.numGames == 1) {
    const WbnGameEntry *e = &r.games[0];
    fails += expectTrue("players in range", e->numPlayers > 0 && e->numPlayers <= 10000000);
    fails += expectTrue("start in range", e->startTime > 0 && e->startTime <= 253402300799LL);
    fails += expectInt("end", e->endTime, 0);
    fails += expectInt("game length", e->gameLengthSeconds, 0);
    fails += expectInt("play length", e->playLengthSeconds, -1);
    fails += expectTrue("size in range", e->logSize > 0 && e->logSize <= (1LL << 40));
    fails += expectTrue("rating at most 10", e->rating <= 10.0f && e->rating > 9.9f);
    fails += expectInt("downloads", e->numDownloads, 0);
    fails += expectInt("map id", e->mapId, 0);
    fails += expectInt("total players", e->totalPlayers, -1);
    fails += expectInt("guests", e->guests, 0);
    fails += expectTrue("length in range", e->lengthSeconds > 0 && e->lengthSeconds <= 10000000);
  }
  wbnGsResultFree(&r);

  /* 150 games in one answer: the first 100, a page's most, are read. */
  {
    size_t cap = 150 * 64 + 64;
    char *body = (char *)malloc(cap);
    size_t at = 0;
    at += (size_t)snprintf(body + at, cap - at, "{\"games\":[");
    for (int i = 0; i < 150; i++) {
      at += (size_t)snprintf(body + at, cap - at, "%s{\"key\":\"%032x\"}", i ? "," : "", i + 1);
    }
    snprintf(body + at, cap - at, "]}");
    wbnGsParseResponse(200, body, -1, &r);
    free(body);
    fails += expectInt("long kind", r.kind, WBN_GS_RESULT_OK);
    fails += expectInt("long games", r.numGames, WBN_GS_MAX_LIMIT);
    if (r.numGames == WBN_GS_MAX_LIMIT) {
      fails += expectStr("long last key", r.games[WBN_GS_MAX_LIMIT - 1].key,
                         "00000000000000000000000000000064");
    }
    wbnGsResultFree(&r);
  }

  /* An array of things that are not games lists nothing. */
  wbnGsParseResponse(200, "{\"games\":[1,2,3,null,\"x\",{}]}", -1, &r);
  fails += expectInt("junk kind", r.kind, WBN_GS_RESULT_OK);
  fails += expectInt("junk games", r.numGames, 0);
  wbnGsResultFree(&r);
  return fails;
}

/* A search "in the last N days" starts on the right UTC day, counted from
 * the moment it is asked, and says to the second which games are in it. */
int run_wbn_game_search_last_days(void) {
  int fails = 0;
  char q[4096];
  WbnGsConditions c;
  const int64_t now = 1798801200;  /* 1 January 2027, 11:00 UTC */

  wbnGsInit(&c);
  fails += expectInt("no condition", wbnGsEndedAfter(&c, now), 0);
  c.slot[WBN_GS_DATE_FROM].lastDays = 1;
  wbnGsSlotResolveLastDays(&c.slot[WBN_GS_DATE_FROM], now);
  wbnGsMarkSet(&c, WBN_GS_DATE_FROM);
  wbnGsBuildQuery(&c, WBN_GS_SORT_NEWEST, 1, 25, false, q, sizeof(q));
  fails += expectTrue("one day back", strstr(q, "date_from=2026-12-31") != NULL);
  fails += expectInt("ended after", wbnGsEndedAfter(&c, now), now - 86400);

  c.slot[WBN_GS_DATE_FROM].lastDays = 7;
  wbnGsSlotResolveLastDays(&c.slot[WBN_GS_DATE_FROM], now);
  fails += expectInt("seven back month", c.slot[WBN_GS_DATE_FROM].month, 12);
  fails += expectInt("seven back day", c.slot[WBN_GS_DATE_FROM].day, 25);

  /* How many days it can be. */
  c.slot[WBN_GS_DATE_FROM].lastDays = WBN_GS_LAST_DAYS_LIMIT;
  fails += expectTrue("the most", wbnGsSlotValid(WBN_GS_DATE_FROM, &c.slot[WBN_GS_DATE_FROM]));
  c.slot[WBN_GS_DATE_FROM].lastDays = WBN_GS_LAST_DAYS_LIMIT + 1;
  fails += expectTrue("too many", !wbnGsSlotValid(WBN_GS_DATE_FROM, &c.slot[WBN_GS_DATE_FROM]));
  c.slot[WBN_GS_DATE_FROM].lastDays = -1;
  fails += expectTrue("below none", !wbnGsSlotValid(WBN_GS_DATE_FROM, &c.slot[WBN_GS_DATE_FROM]));

  /* A fixed date is left alone. */
  wbnGsInit(&c);
  setDate(&c, WBN_GS_DATE_FROM, 2020, 2, 3);
  wbnGsSlotResolveLastDays(&c.slot[WBN_GS_DATE_FROM], now);
  fails += expectInt("fixed year", c.slot[WBN_GS_DATE_FROM].year, 2020);
  fails += expectInt("fixed has no end", wbnGsEndedAfter(&c, now), 0);
  return fails;
}

/* The Interesting preset: tournament and strict tournament, 2 or more
 * players, the last 24 hours, and nothing else. */
int run_wbn_game_search_interesting(void) {
  int fails = 0;
  char q[4096];
  WbnGsConditions c;
  const int64_t now = 1798801200;

  wbnGsInit(&c);
  setText(&c, WBN_GS_MAP, "Chew");
  fails += expectTrue("another search", !wbnGsIsInteresting(&c));
  wbnGsPresetInteresting(&c, now);
  fails += expectInt("conditions", wbnGsCount(&c), 3);
  fails += expectTrue("is it", wbnGsIsInteresting(&c));
  wbnGsBuildQuery(&c, WBN_GS_SORT_NEWEST, 1, 25, false, q, sizeof(q));
  fails += expectTrue("players", strstr(q, "count_min=2") != NULL);
  fails += expectTrue("day", strstr(q, "date_from=2026-12-31") != NULL);
  fails += expectTrue("not open", strstr(q, "type_not=") != NULL && strstr(q, "open") != NULL);
  fails += expectTrue("not scripted", strstr(q, "scripted") != NULL);
  fails += expectTrue("no tournament in it", strstr(q, "tournament") == NULL);

  setText(&c, WBN_GS_MAP, "Chew");
  fails += expectTrue("one more condition", !wbnGsIsInteresting(&c));
  wbnGsRemove(&c, WBN_GS_MAP);
  fails += expectTrue("taken off again", wbnGsIsInteresting(&c));
  c.slot[WBN_GS_DATE_FROM].lastDays = 2;
  fails += expectTrue("two days", !wbnGsIsInteresting(&c));
  return fails;
}

static void timedPage(WbnGsResult *r, WbnGameEntry *g, int n, int page, bool more, const char *sort) {
  memset(r, 0, sizeof(*r));
  memset(g, 0, sizeof(*g) * (size_t)n);
  for (int i = 0; i < n; i++) g[i].endTime = 1000 - i * 100;
  r->kind = WBN_GS_RESULT_OK;
  r->games = g;
  r->numGames = n;
  r->page = page;
  r->limit = 4;
  r->hasNext = more;
  r->total = 40;
  r->totalPages = 10;
  snprintf(r->sort, sizeof(r->sort), "%s", sort);
}

/* Games from before the last N days go, with totals that match. */
int run_wbn_game_search_keep_ended(void) {
  int fails = 0;
  WbnGsResult r;
  WbnGameEntry g[4];

  timedPage(&r, g, 4, 1, false, "rated");
  r.total = 4;
  wbnGsKeepEndedAfter(&r, 800);
  fails += expectInt("only page games", r.numGames, 3);
  fails += expectInt("only page total", r.total, 3);

  timedPage(&r, g, 4, 3, true, wbnGsSortName(WBN_GS_SORT_NEWEST));
  wbnGsKeepEndedAfter(&r, 950);
  fails += expectInt("newest games", r.numGames, 1);
  fails += expectInt("newest total", r.total, 9);
  fails += expectInt("newest pages", r.totalPages, 3);
  fails += expectTrue("newest ends", !r.hasNext);

  timedPage(&r, g, 4, 1, true, wbnGsSortName(WBN_GS_SORT_LONGEST));
  wbnGsKeepEndedAfter(&r, 950);
  fails += expectInt("longest games", r.numGames, 1);
  fails += expectInt("longest total", r.total, 40);
  fails += expectTrue("longest goes on", r.hasNext);

  timedPage(&r, g, 4, 1, true, wbnGsSortName(WBN_GS_SORT_NEWEST));
  wbnGsKeepEndedAfter(&r, 0);
  fails += expectInt("no limit", r.numGames, 4);
  fails += expectInt("no limit total", r.total, 40);
  return fails;
}

/* The headings: what they compare, games with no value last both ways, and
 * the three presses. */
int run_wbn_game_search_columns(void) {
  int fails = 0;
  WbnGameEntry a, b;
  memset(&a, 0, sizeof(a));
  memset(&b, 0, sizeof(b));
  strcpy(a.map, "alpha");
  strcpy(b.map, "Beta");
  a.totalPlayers = 4;
  b.totalPlayers = -1;  /* a log: the most tanks at once */
  b.numPlayers = 6;
  a.lengthSeconds = -1;
  b.lengthSeconds = 60;
  a.startTime = 500;    /* still no end */
  b.endTime = 400;

  fails += expectTrue("map", wbnGsCompareGames(&a, &b, WBN_GS_COL_MAP, false) < 0);
  fails += expectTrue("map down", wbnGsCompareGames(&a, &b, WBN_GS_COL_MAP, true) > 0);
  fails += expectTrue("players", wbnGsCompareGames(&a, &b, WBN_GS_COL_PLAYERS, false) < 0);
  fails += expectTrue("players down", wbnGsCompareGames(&a, &b, WBN_GS_COL_PLAYERS, true) > 0);
  fails += expectTrue("no length", wbnGsCompareGames(&a, &b, WBN_GS_COL_LENGTH, false) > 0);
  fails += expectTrue("no length down", wbnGsCompareGames(&a, &b, WBN_GS_COL_LENGTH, true) > 0);
  a.gameLengthSeconds = 30;
  fails += expectTrue("game length", wbnGsCompareGames(&a, &b, WBN_GS_COL_LENGTH, false) < 0);
  fails += expectTrue("ended down", wbnGsCompareGames(&a, &b, WBN_GS_COL_ENDED, true) < 0);
  fails += expectInt("none", wbnGsCompareGames(&a, &b, WBN_GS_COL_NONE, true), 0);
  fails += expectInt("same", wbnGsCompareGames(&a, &a, WBN_GS_COL_PLAYERS, true), 0);

  wbnGsColumn col = WBN_GS_COL_NONE;
  bool desc = false;
  wbnGsColumnPressed(WBN_GS_COL_PLAYERS, &col, &desc);
  fails += expectTrue("most first", col == WBN_GS_COL_PLAYERS && desc);
  wbnGsColumnPressed(WBN_GS_COL_PLAYERS, &col, &desc);
  fails += expectTrue("fewest first", col == WBN_GS_COL_PLAYERS && !desc);
  wbnGsColumnPressed(WBN_GS_COL_PLAYERS, &col, &desc);
  fails += expectTrue("off", col == WBN_GS_COL_NONE);
  wbnGsColumnPressed(WBN_GS_COL_MAP, &col, &desc);
  fails += expectTrue("A to Z", col == WBN_GS_COL_MAP && !desc);
  wbnGsColumnPressed(WBN_GS_COL_LENGTH, &col, &desc);
  fails += expectTrue("another heading", col == WBN_GS_COL_LENGTH && desc);
  return fails;
}

/* How long ago: each unit's first second, and the one before it. */
int run_wbn_game_search_ago(void) {
  static const struct { int64_t age; wbnGsAgoUnit unit; int count; } cases[] = {
    { -500, WBN_GS_AGO_NOW, 0 },
    { 59, WBN_GS_AGO_NOW, 0 },
    { 60, WBN_GS_AGO_MINUTES, 1 },
    { 3599, WBN_GS_AGO_MINUTES, 59 },
    { 3600, WBN_GS_AGO_HOURS, 1 },
    { 86399, WBN_GS_AGO_HOURS, 23 },
    { 86400, WBN_GS_AGO_DAYS, 1 },
    { 30 * 86400 - 1, WBN_GS_AGO_DAYS, 29 },
    { 30 * 86400, WBN_GS_AGO_MONTHS, 1 },
    { 365 * 86400 - 1, WBN_GS_AGO_MONTHS, 12 },
    { 365 * 86400, WBN_GS_AGO_YEARS, 1 },
    { (int64_t)800 * 86400, WBN_GS_AGO_YEARS, 2 },
  };
  const int64_t now = 1798848460;
  int fails = 0;
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    int count = -1;
    fails += expectInt("unit", wbnGsAgo(now - cases[i].age, now, &count), cases[i].unit);
    fails += expectInt("count", count, cases[i].count);
  }
  return fails;
}
