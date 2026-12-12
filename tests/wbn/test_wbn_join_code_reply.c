/*
 * What the server reads out of a client/verify_join_code reply
 * (test_wbn_join_code_reply.c).
 *
 * winbolonetApplyVerifyJoinCodeResult reads the reply of a web player's join
 * code. The name in it is the player's own text for a guest, and the key is
 * what the slot's join, leave and team reports are sent under. This case
 * touches no network: it hands the reader reply bodies.
 *
 * What it pins:
 *   - a reply with a player_key hands the key out, with the name, the
 *     country and whether the code names an account;
 *   - a reply with no player_key, which is what WinBolo.net sent before
 *     guests, is accepted with an empty key;
 *   - a player_key too long for a slot's key is left out, not cut short;
 *   - a name longer than a player name holds is cut at the end of a whole
 *     character, never inside one;
 *   - a reply that is not 200 is refused.
 */

#include <stdio.h>
#include <string.h>

#include "wbn_test_harness.h"

#include "winbolonet_core.h"
#include "winbolonet_server.h"
#include "wire_limits.h"

/* winbolonet_core.c: the reader refuses every reply while it is false. */
extern bool winboloNetRunning;

#define JCR_KEY "fedcba9876543210fedcba9876543210"

/* 22 three-byte characters, 66 bytes: one byte past 21 whole characters
 * (63 bytes) is where a plain byte copy would cut. */
#define JCR_LONG_NAME \
  "\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6" \
  "\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6" \
  "\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6" \
  "\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6\xE6\x88\xA6"

static bool jcrRead(int status, const char *body, char *name, bool *loggedIn,
                    char *country, char *key) {
  char errorMsg[512];
  int userId = -1;
  errorMsg[0] = '\0';
  return winbolonetApplyVerifyJoinCodeResult(status, body, name, loggedIn,
                                             country, &userId, key, NULL,
                                             errorMsg);
}

bool wbnTestJoinCodeReply(void) {
  char name[PACKET_MAX_PLAYER_NAME];
  char country[3];
  char key[WINBOLONET_KEY_LEN];
  char body[512];
  bool loggedIn = FALSE;
  bool ok = TRUE;
  bool wasRunning = winboloNetRunning;

  winboloNetRunning = TRUE;

  /* A guest's reply with a key. */
  if (!jcrRead(200,
               "{\"ok\":true,\"player_name\":\"Guest4821\","
               "\"is_logged_in\":false,\"country_code\":\"AU\","
               "\"user_id\":null,\"player_key\":\"" JCR_KEY "\"}",
               name, &loggedIn, country, key)) {
    fprintf(stderr, "joinCodeReply: a guest reply with a key was refused\n");
    ok = FALSE;
  } else if (strcmp(name, "Guest4821") != 0 || loggedIn != FALSE ||
             strcmp(country, "AU") != 0 || strcmp(key, JCR_KEY) != 0) {
    fprintf(stderr,
            "joinCodeReply: guest reply read as name '%s' loggedIn %d "
            "country '%s' key '%s'\n", name, (int)loggedIn, country, key);
    ok = FALSE;
  }

  /* No player_key: accepted, with no key. */
  if (!jcrRead(200,
               "{\"ok\":true,\"player_name\":\"Webby\","
               "\"is_logged_in\":true,\"country_code\":\"NZ\",\"user_id\":7}",
               name, &loggedIn, country, key)) {
    fprintf(stderr, "joinCodeReply: a reply with no key was refused\n");
    ok = FALSE;
  } else if (strcmp(name, "Webby") != 0 || loggedIn != TRUE ||
             key[0] != '\0') {
    fprintf(stderr,
            "joinCodeReply: reply with no key read as name '%s' loggedIn %d "
            "key '%s'\n", name, (int)loggedIn, key);
    ok = FALSE;
  }

  /* A key one character too long: left out. */
  snprintf(body, sizeof(body),
           "{\"ok\":true,\"player_name\":\"Webby\",\"is_logged_in\":true,"
           "\"player_key\":\"%sX\"}", JCR_KEY);
  if (!jcrRead(200, body, name, &loggedIn, country, key)) {
    fprintf(stderr, "joinCodeReply: a reply with a long key was refused\n");
    ok = FALSE;
  } else if (key[0] != '\0') {
    fprintf(stderr,
            "joinCodeReply: a key too long for a slot came out as '%s', "
            "expected none\n", key);
    ok = FALSE;
  }

  /* A name of 66 bytes: 21 whole characters come out, 63 bytes. */
  snprintf(body, sizeof(body),
           "{\"ok\":true,\"player_name\":\"%s\",\"is_logged_in\":false}",
           JCR_LONG_NAME);
  if (!jcrRead(200, body, name, &loggedIn, country, key)) {
    fprintf(stderr, "joinCodeReply: a reply with a long name was refused\n");
    ok = FALSE;
  } else if (strlen(name) != 63 ||
             strncmp(name, JCR_LONG_NAME, 63) != 0) {
    fprintf(stderr,
            "joinCodeReply: a 66-byte name of 3-byte characters came out "
            "%d bytes long, expected 63 (21 whole characters)\n",
            (int)strlen(name));
    ok = FALSE;
  }

  /* A name of 21 characters and one more byte's worth cut inside: a 64-byte
   * name whose last character starts at byte 63 loses that character. */
  snprintf(body, sizeof(body),
           "{\"ok\":true,\"player_name\":\"ab%.60s\",\"is_logged_in\":false}",
           JCR_LONG_NAME);
  /* "ab" + 20 characters (60 bytes) = 62 bytes: fits whole. */
  if (!jcrRead(200, body, name, &loggedIn, country, key) ||
      strlen(name) != 62) {
    fprintf(stderr,
            "joinCodeReply: a 62-byte name came out %d bytes long\n",
            (int)strlen(name));
    ok = FALSE;
  }
  snprintf(body, sizeof(body),
           "{\"ok\":true,\"player_name\":\"ab%.63s\",\"is_logged_in\":false}",
           JCR_LONG_NAME);
  /* "ab" + 21 characters = 65 bytes: the last character would be cut after
   * its first byte, so it is left out: 62 bytes. */
  if (!jcrRead(200, body, name, &loggedIn, country, key) ||
      strlen(name) != 62) {
    fprintf(stderr,
            "joinCodeReply: a 65-byte name came out %d bytes long, expected "
            "62\n", (int)strlen(name));
    ok = FALSE;
  }

  /* Not 200: refused, and nothing handed out. */
  if (jcrRead(404, "{\"ok\":false,\"error\":\"unknown code\"}", name,
              &loggedIn, country, key)) {
    fprintf(stderr, "joinCodeReply: a 404 was accepted\n");
    ok = FALSE;
  } else if (name[0] != '\0' || key[0] != '\0') {
    fprintf(stderr,
            "joinCodeReply: a 404 handed out name '%s' key '%s'\n", name,
            key);
    ok = FALSE;
  }

  winboloNetRunning = wasRunning;
  return ok;
}
