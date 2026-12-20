/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * wbvsummary's output files (write_outputs.h).
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include "write_outputs.h"

static char *joinPath(const char *dir, const char *name) {
  size_t dl = strlen(dir), nl = strlen(name);
  char *p = (char *)malloc(dl + nl + 2);
  if (p == NULL) return NULL;
  memcpy(p, dir, dl);
  p[dl] = '/';
  memcpy(p + dl + 1, name, nl + 1);
  return p;
}

/* Create a new file dir/.<name>.XXXXXX that no other file has, and write
   n bytes of p to it. Returns its path (malloc'd), or NULL with nothing
   left behind. A file of its own is what lets two runs share --out-dir:
   neither can write into the other's. */
static char *writeTemp(const char *dir, const char *name, const char *p, size_t n) {
  size_t nl = strlen(name);
  char *base = (char *)malloc(nl + 9);
  char *path;
  int fd, ok = 1;
  size_t done = 0;

  if (base == NULL) return NULL;
  base[0] = '.';
  memcpy(base + 1, name, nl);
  memcpy(base + 1 + nl, ".XXXXXX", 8);
  path = joinPath(dir, base);
  free(base);
  if (path == NULL) return NULL;
#ifdef _WIN32
  fd = -1;
  if (_mktemp_s(path, strlen(path) + 1) == 0) {
    fd = _open(path, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
  }
  if (fd < 0) {
    free(path);
    return NULL;
  }
  while (ok && done < n) {
    unsigned chunk = (n - done) > 0x40000000u ? 0x40000000u : (unsigned)(n - done);
    int w = _write(fd, p + done, chunk);
    if (w <= 0) ok = 0;
    else done += (size_t)w;
  }
  if (_close(fd) != 0) ok = 0;
#else
  fd = mkstemp(path);
  if (fd < 0) {
    free(path);
    return NULL;
  }
  {
    /* mkstemp makes it readable by its owner only; give it the mode a new
       file would have had. */
    mode_t mask = umask(0);
    umask(mask);
    if (fchmod(fd, (mode_t)0666 & ~mask) != 0) ok = 0;
  }
  while (ok && done < n) {
    ssize_t w = write(fd, p + done, n - done);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) ok = 0;
    else done += (size_t)w;
  }
  if (close(fd) != 0) ok = 0;
#endif
  if (!ok) {
    remove(path);
    free(path);
    return NULL;
  }
  return path;
}

/* rename, replacing an existing file on every platform. */
static int replaceFile(const char *from, const char *to) {
#ifdef _WIN32
  if (remove(to) != 0 && errno != ENOENT) return 0;
#endif
  return rename(from, to) == 0;
}

int wbvsummaryWriteOutputs(const char *dir, const LvSummaryOutput *out) {
  char *sumPath = joinPath(dir, "summary.json");
  char *trkPath = joinPath(dir, "tracks.json");
  char *sumTmp = NULL, *trkTmp = NULL;
  int ok = sumPath != NULL && trkPath != NULL;

  if (ok) ok = (sumTmp = writeTemp(dir, "summary.json", out->summary, out->summaryLen)) != NULL;
  if (ok && out->tracks != NULL) {
    ok = (trkTmp = writeTemp(dir, "tracks.json", out->tracks, out->tracksLen)) != NULL;
  }
  if (ok && trkTmp != NULL) {
    ok = replaceFile(trkTmp, trkPath);
    if (ok) {
      free(trkTmp);
      trkTmp = NULL;
    }
  } else if (ok) {
    /* No tracks this run: an older tracks.json would not match the summary. */
    if (remove(trkPath) != 0 && errno != ENOENT) ok = 0;
  }
  if (ok) {
    ok = replaceFile(sumTmp, sumPath);
    if (ok) {
      free(sumTmp);
      sumTmp = NULL;
    }
  }
  if (!ok) {
    /* Neither name is left holding a file, this run's or an older one,
       so what is there never pairs a summary with tracks it does not
       describe. */
    if (sumTmp != NULL) remove(sumTmp);
    if (trkTmp != NULL) remove(trkTmp);
    if (sumPath != NULL) remove(sumPath);
    if (trkPath != NULL) remove(trkPath);
  }
  free(sumTmp);
  free(trkTmp);
  free(sumPath);
  free(trkPath);
  return ok;
}
