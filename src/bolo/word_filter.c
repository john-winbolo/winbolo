/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * word_filter.c
 *
 * The offensive word filter. See word_filter.h for what it does and the
 * matching rules. libc only: the standalone Log Viewers compile this file
 * directly, and every other binary gets it from bolo_static.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "word_filter.h"

/* One row of the table: a folded term, the languages that switch it on
 * (bit 0: always on), and the languages that leave it shown because it is
 * an ordinary word in them. */
typedef struct {
  const char    *term;
  unsigned short langs;
  unsigned short exempt;
} WfTerm;

/* An interface language code and its bit in WfTerm.langs. */
typedef struct {
  const char    *code;
  unsigned short bit;
} WfLang;

#include "word_filter_data.inc"

/* Text up to this many bytes is worked on with stack buffers. A chat line
 * is at most PACKET_MAX_CHAT_MESSAGE (128) bytes and a name 64, so the heap
 * is only reached by a caller that hands over something much longer. */
#define WF_STACK_BYTES 256

/* One enabled flag for the process. Written by the UI thread when the
 * setting is read or changed, read by whichever thread adds a message. */
static volatile int sWordFilterEnabled = 1;

/* The languages in use: the always-on terms plus the interface language's.
 * Written and read like the flag above. */
static volatile unsigned int sWordFilterLangs = K_WORD_FILTER_ALWAYS;

/* Counts the changes to the two above (wordFilterGeneration). */
static volatile unsigned int sWordFilterGeneration = 1;

void wordFilterSetEnabled(int enabled) {
  sWordFilterEnabled = enabled ? 1 : 0;
  sWordFilterGeneration++;
}

unsigned int wordFilterGeneration(void) {
  return sWordFilterGeneration;
}

int wordFilterIsEnabled(void) {
  return sWordFilterEnabled;
}

void wordFilterSetLanguage(const char *code) {
  char primary[8];
  size_t n = 0;
  size_t i;
  unsigned int langs = K_WORD_FILTER_ALWAYS;

  /* The part before any '-', '_' or '.', in lower case: "pt-BR" is "pt". */
  while (code != NULL && code[n] != '\0' && code[n] != '-' && code[n] != '_' &&
         code[n] != '.' && n < sizeof(primary) - 1) {
    char ch = code[n];
    primary[n] = (ch >= 'A' && ch <= 'Z') ? (char)(ch + 32) : ch;
    n++;
  }
  primary[n] = '\0';
  for (i = 0; i < (size_t)K_WORD_FILTER_LANG_COUNT; i++) {
    if (strcmp(primary, kWordFilterLangs[i].code) == 0) {
      langs |= kWordFilterLangs[i].bit;
      break;
    }
  }
  sWordFilterLangs = langs;
  sWordFilterGeneration++;
}

size_t wordFilterTermCount(void) {
  return (size_t)K_WORD_FILTER_TERM_COUNT;
}

const char *wordFilterTermAt(size_t index) {
  if (index >= (size_t)K_WORD_FILTER_TERM_COUNT) {
    return NULL;
  }
  return kWordFilterTerms[index].term;
}

/* Case-folds one codepoint. tools/gen_word_filter.py folds the table with a
 * copy of this (fold_cp), and the two must stay the same: the unit test
 * word_filter_table_sorted_and_folded fails if they drift. */
unsigned int wordFilterFoldCp(unsigned int cp) {
  /* Fullwidth ASCII to ASCII, ideographic space to space. */
  if (cp >= 0xFF01 && cp <= 0xFF5E) {
    cp -= 0xFEE0;
  } else if (cp == 0x3000) {
    cp = 0x20;
  }
  if (cp >= 'A' && cp <= 'Z') return cp + 32;
  if (cp < 0xC0) return cp;
  /* Latin-1 */
  if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return cp + 32;
  /* Latin Extended-A */
  if (cp >= 0x100 && cp <= 0x12F) return (cp % 2 == 0) ? cp + 1 : cp;
  if (cp == 0x130) return 'i';
  if (cp >= 0x132 && cp <= 0x137) return (cp % 2 == 0) ? cp + 1 : cp;
  if (cp >= 0x139 && cp <= 0x148) return (cp % 2 == 1) ? cp + 1 : cp;
  if (cp >= 0x14A && cp <= 0x177) return (cp % 2 == 0) ? cp + 1 : cp;
  if (cp == 0x178) return 0xFF;
  if (cp >= 0x179 && cp <= 0x17E) return (cp % 2 == 1) ? cp + 1 : cp;
  /* Greek */
  if (cp >= 0x391 && cp <= 0x3AB && cp != 0x3A2) return cp + 32;
  /* Cyrillic */
  if (cp >= 0x400 && cp <= 0x40F) return cp + 80;
  if (cp >= 0x410 && cp <= 0x42F) return cp + 32;
  if ((cp >= 0x48A && cp <= 0x4BF) || (cp >= 0x4D0 && cp <= 0x52F)) {
    return (cp % 2 == 0) ? cp + 1 : cp;
  }
  return cp;
}

/* True for a codepoint (already folded) that is part of a word: a letter or
 * a digit in any script. Everything at or above U+0080 counts except the
 * punctuation, symbol and emoji blocks. An underscore is not part of a
 * word, so "bad_word" is two words. */
static int wfIsWord(uint32_t cp) {
  if (cp < 0x80) {
    return (cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9') ||
           (cp >= 'A' && cp <= 'Z');
  }
  if (cp <= 0xBF) return 0;                        /* Latin-1 punctuation */
  if (cp == 0xD7 || cp == 0xF7) return 0;          /* multiply, divide */
  if (cp >= 0x2000 && cp <= 0x2BFF) return 0;      /* punctuation, symbols */
  if (cp >= 0x3000 && cp <= 0x303F) return 0;      /* CJK punctuation */
  if (cp >= 0xFE30 && cp <= 0xFE4F) return 0;      /* CJK compatibility forms */
  if (cp >= 0xFF5F && cp <= 0xFF65) return 0;      /* halfwidth punctuation */
  if (cp == 0xFFFD) return 0;                      /* malformed input */
  if (cp >= 0x1F000 && cp <= 0x1FAFF) return 0;    /* emoji */
  return 1;
}

/* True for a codepoint of a script written without spaces between words
 * (Thai, Lao, Chinese, Japanese, Korean). A term may start or end against
 * such a character without a word boundary there. */
static int wfIsUnspaced(uint32_t cp) {
  if (cp < 0x0E00) return 0;
  if (cp <= 0x0EFF) return 1;                      /* Thai, Lao */
  if (cp >= 0x1100 && cp <= 0x11FF) return 1;      /* Hangul Jamo */
  if (cp >= 0x2E80 && cp <= 0x2FDF) return 1;      /* CJK radicals */
  if (cp >= 0x3040 && cp <= 0x318F) return 1;      /* kana, bopomofo, jamo */
  if (cp >= 0x31F0 && cp <= 0x31FF) return 1;      /* katakana extensions */
  if (cp >= 0x3400 && cp <= 0x4DBF) return 1;      /* CJK extension A */
  if (cp >= 0x4E00 && cp <= 0x9FFF) return 1;      /* CJK ideographs */
  if (cp >= 0xAC00 && cp <= 0xD7AF) return 1;      /* Hangul syllables */
  if (cp >= 0xF900 && cp <= 0xFAFF) return 1;      /* CJK compatibility */
  if (cp >= 0xFF66 && cp <= 0xFF9F) return 1;      /* halfwidth katakana */
  if (cp >= 0x20000 && cp <= 0x3FFFF) return 1;    /* CJK extensions B on */
  return 0;
}

/* True when a term may start (or end) between `inside`, the term's own edge
 * character, and `outside`, the character next to it in the text. A term
 * needs a word boundary there unless either character is from an unspaced
 * script or the term's edge is itself not a word character. */
static int wfEdgeOk(uint32_t inside, int hasOutside, uint32_t outside) {
  if (!hasOutside) return 1;
  if (!wfIsWord(inside) || wfIsUnspaced(inside)) return 1;
  if (!wfIsWord(outside) || wfIsUnspaced(outside)) return 1;
  return 0;
}

/* Decodes one codepoint of at most `left` bytes at s. Sets *used to the
 * bytes consumed (at least 1). A malformed sequence is one byte of U+FFFD,
 * so the result is never 0. */
static uint32_t wfDecode(const unsigned char *s, size_t left, size_t *used) {
  uint32_t cp;
  size_t extra;
  size_t i;

  if (s[0] < 0x80) {
    *used = 1;
    return s[0];
  } else if ((s[0] & 0xE0) == 0xC0) {
    cp = s[0] & 0x1F;
    extra = 1;
  } else if ((s[0] & 0xF0) == 0xE0) {
    cp = s[0] & 0x0F;
    extra = 2;
  } else if ((s[0] & 0xF8) == 0xF0) {
    cp = s[0] & 0x07;
    extra = 3;
  } else {
    *used = 1;
    return 0xFFFD;
  }
  if (extra >= left) {
    *used = 1;
    return 0xFFFD;
  }
  for (i = 1; i <= extra; i++) {
    if ((s[i] & 0xC0) != 0x80) {
      *used = 1;
      return 0xFFFD;
    }
    cp = (cp << 6) | (s[i] & 0x3F);
  }
  /* An overlong form: more bytes than the codepoint needs. It is malformed,
   * and the two-byte form of U+0000 (C0 80) would put a zero byte in the
   * folded text, which wfNarrow takes for the end of a term and then reads
   * past it. */
  if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) ||
      (extra == 3 && cp < 0x10000)) {
    *used = 1;
    return 0xFFFD;
  }
  *used = extra + 1;
  return cp;
}

/* Encodes cp as UTF-8 at out (room for 4 bytes). Returns the byte count. */
static size_t wfEncode(uint32_t cp, unsigned char *out) {
  if (cp < 0x80) {
    out[0] = (unsigned char)cp;
    return 1;
  }
  if (cp < 0x800) {
    out[0] = (unsigned char)(0xC0 | (cp >> 6));
    out[1] = (unsigned char)(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = (unsigned char)(0xE0 | (cp >> 12));
    out[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (unsigned char)(0x80 | (cp & 0x3F));
    return 3;
  }
  out[0] = (unsigned char)(0xF0 | (cp >> 18));
  out[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
  out[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
  out[3] = (unsigned char)(0x80 | (cp & 0x3F));
  return 4;
}

/* The text being filtered, decoded once. For character i (0..count-1):
 *   cp[i]     the folded codepoint
 *   src[i]    where its bytes start in the original text
 *   fold[i]   where its bytes start in `folded`, the folded text as UTF-8
 * src[count] and fold[count] are the two lengths. */
typedef struct {
  uint32_t      *cp;
  uint32_t      *src;
  uint32_t      *fold;
  unsigned char *folded;
  unsigned char *hide;     /* hide[i] != 0: character i is replaced */
  size_t         count;
} WfText;

/* Narrows [*lo, *hi), a run of table terms that all share their first
 * `depth` bytes, to the terms whose byte at `depth` is c. A term that ends
 * at `depth` has NUL there, which sorts before every other byte, so reading
 * the byte is always inside the string. */
static void wfNarrow(size_t *lo, size_t *hi, size_t depth, unsigned char c) {
  size_t a = *lo;
  size_t b = *hi;
  size_t first;

  while (a < b) {                       /* first term with byte >= c */
    size_t mid = a + (b - a) / 2;
    if ((unsigned char)kWordFilterTerms[mid].term[depth] < c) a = mid + 1;
    else b = mid;
  }
  first = a;
  b = *hi;
  while (a < b) {                       /* first term with byte > c */
    size_t mid = a + (b - a) / 2;
    if ((unsigned char)kWordFilterTerms[mid].term[depth] <= c) a = mid + 1;
    else b = mid;
  }
  *lo = first;
  *hi = a;
}

/* The longest table term that starts at character `start` and satisfies the
 * edge rules. Returns the index one past its last character, or `start`
 * when no term matches there. */
static size_t wfLongestAt(const WfText *t, size_t start, unsigned int langs) {
  size_t lo = 0;
  size_t hi = (size_t)K_WORD_FILTER_TERM_COUNT;
  size_t depth = 0;
  size_t best = start;
  size_t end;

  if (!wfEdgeOk(t->cp[start], start > 0, start > 0 ? t->cp[start - 1] : 0)) {
    return start;
  }
  for (end = start; end < t->count; end++) {
    size_t b;
    /* Feed this character's folded bytes. */
    for (b = t->fold[end]; b < t->fold[end + 1] && lo < hi; b++) {
      wfNarrow(&lo, &hi, depth, t->folded[b]);
      depth++;
    }
    if (lo >= hi) {
      break;
    }
    /* The shortest term left is first; it is a whole match if it ends here
     * and one of its languages is in use and none in use exempts it. */
    if (kWordFilterTerms[lo].term[depth] == '\0' &&
        (kWordFilterTerms[lo].langs & langs) != 0 &&
        (kWordFilterTerms[lo].exempt & langs) == 0 &&
        wfEdgeOk(t->cp[end], end + 1 < t->count,
                 end + 1 < t->count ? t->cp[end + 1] : 0)) {
      best = end + 1;
    }
  }
  return best;
}

int wordFilterMaskInPlace(char *text) {
  uint32_t      stackCp[WF_STACK_BYTES];
  uint32_t      stackSrc[WF_STACK_BYTES + 1];
  uint32_t      stackFold[WF_STACK_BYTES + 1];
  unsigned char stackFolded[WF_STACK_BYTES * 3 + 4];
  unsigned char stackHide[WF_STACK_BYTES];
  WfText t;
  void *heap = NULL;
  size_t len;
  size_t pos;
  size_t foldLen;
  size_t i;
  int changed = 0;
  unsigned int langs = sWordFilterLangs;

  if (text == NULL || text[0] == '\0') {
    return 0;
  }
  len = strlen(text);

  /* At most one character per byte. A folded character is never longer
   * than 3 bytes per byte of input (a malformed byte becomes U+FFFD). */
  if (len <= WF_STACK_BYTES) {
    t.cp = stackCp;
    t.src = stackSrc;
    t.fold = stackFold;
    t.folded = stackFolded;
    t.hide = stackHide;
  } else {
    size_t words = len * 3 + 2;               /* cp, src, fold */
    size_t bytes = words * sizeof(uint32_t) + (len * 3 + 4) + len;
    heap = malloc(bytes);
    if (heap == NULL) {
      /* Cannot filter: hide the whole line. Showing it unfiltered would
       * break the promise the setting makes. */
      memset(text, '*', len);
      return 1;
    }
    t.cp = (uint32_t *)heap;
    t.src = t.cp + len;
    t.fold = t.src + len + 1;
    t.folded = (unsigned char *)(t.fold + len + 1);
    t.hide = t.folded + (len * 3 + 4);
  }

  pos = 0;
  foldLen = 0;
  t.count = 0;
  while (pos < len) {
    size_t used;
    uint32_t cp = wordFilterFoldCp(
        wfDecode((const unsigned char *)text + pos, len - pos, &used));
    t.cp[t.count] = cp;
    t.src[t.count] = (uint32_t)pos;
    t.fold[t.count] = (uint32_t)foldLen;
    t.hide[t.count] = 0;
    foldLen += wfEncode(cp, t.folded + foldLen);
    pos += used;
    t.count++;
  }
  t.src[t.count] = (uint32_t)len;
  t.fold[t.count] = (uint32_t)foldLen;

  i = 0;
  while (i < t.count) {
    size_t end = wfLongestAt(&t, i, langs);
    if (end > i) {
      size_t k;
      for (k = i; k < end; k++) {
        t.hide[k] = 1;
      }
      changed = 1;
      i = end;
    } else {
      i++;
    }
  }

  if (changed) {
    /* Rewrite in place. Each character writes at most as many bytes as it
     * had, so the write position never passes the read position. */
    size_t out = 0;
    for (i = 0; i < t.count; i++) {
      size_t from = t.src[i];
      size_t n = t.src[i + 1] - from;
      if (t.hide[i] && t.cp[i] != ' ') {
        text[out++] = '*';
      } else {
        memmove(text + out, text + from, n);
        out += n;
      }
    }
    text[out] = '\0';
  }

  free(heap);
  return changed;
}

int wordFilterApplyInPlace(char *text) {
  if (!sWordFilterEnabled) {
    return 0;
  }
  return wordFilterMaskInPlace(text);
}

int wordFilterApply(const char *text, char *out, size_t outSize) {
  size_t len;

  if (out == NULL || outSize == 0) {
    return 0;
  }
  if (text == NULL) {
    out[0] = '\0';
    return 0;
  }
  len = strlen(text);
  if (len >= outSize) {
    /* Truncate at a character boundary: step back over continuation bytes. */
    len = outSize - 1;
    while (len > 0 && ((unsigned char)text[len] & 0xC0) == 0x80) {
      len--;
    }
  }
  memcpy(out, text, len);
  out[len] = '\0';
  return wordFilterApplyInPlace(out);
}
