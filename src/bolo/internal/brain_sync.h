/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 *Name:          Brain sync
 *Filename:      brain_sync.h
 *Purpose:
 *  Lets a Bot Host run exactly the brain code its server
 *  runs. The server lists, for each brain it may assign,
 *  every file its own brain loader reads (a manifest: the
 *  path, size and hash of each file and a version hash of
 *  the whole brain). The Bot Host keeps one cache folder per
 *  brain version, bothost_cache/<brain>/<version>/, and
 *  downloads only the files it does not already hold in
 *  some version folder of that brain.
 *
 *  Which files a brain is made of: the files the server's
 *  own loader reads. Without brain debug mode a brain that
 *  ships opt/init.lua runs from opt/, so it is every file
 *  under opt/ plus the files at the top of the brain folder
 *  (data such as shield_stamp_cache.bin that the brain opens
 *  from there), less the top-level .lua files that opt/
 *  holds its own copy of. Any other brain, or any brain in
 *  debug mode, is every file under its folder. Names that
 *  open with a dot are left out, as are files and folders
 *  the path check refuses, and the files a brain writes
 *  into its own folder while it runs
 *  (brainSyncIsRuntimePath) and the test scripts it ships
 *  (brainSyncIsTestPath).
 *
 *  Paths in a manifest use '/' and are relative to the brain
 *  folder. brainSyncPathSafe refuses anything that could
 *  name a place outside the folder: an absolute path, a
 *  drive letter, "..", a backslash, and the Windows device
 *  names.
 *
 *  A text brain file (.lua, .txt, .json, .bat, .sh) is read with each
 *  CR that comes just before a LF taken out, so a copy with
 *  CRLF line endings (a Windows checkout) is the same file
 *  as one with LF. Every size, hash and SHA-256 of a brain
 *  file is of these bytes (brainSyncLoadFile), and they are
 *  the bytes a server sends. A lone CR stays. Other files,
 *  such as a .map, are read as they are.
 *
 *  The hashes are 64-bit FNV-1a. They find changed and
 *  damaged files; they are not a defence against a server
 *  that lies, which the host trusts anyway since it runs the
 *  server's code. The second form of the manifest (v2) also
 *  carries each file's SHA-256, so a host can take a file
 *  from its own install of the brain, or from any version
 *  folder, only when it is the same file to the byte.
 *********************************************************/

#ifndef BRAIN_SYNC_H
#define BRAIN_SYNC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "brain_list.h"   /* BRAIN_LIST_MAX, BRAIN_LIST_NAME_LEN */

#define BRAIN_SYNC_MAX_BRAINS      BRAIN_LIST_MAX
#define BRAIN_SYNC_MAX_FILES       1024        /* per brain */
#define BRAIN_SYNC_PATH_MAX        160         /* relative path, NUL included */
#define BRAIN_SYNC_FILE_MAX_BYTES  (64u * 1024u * 1024u)
#define BRAIN_SYNC_TOTAL_MAX_BYTES (512u * 1024u * 1024u)
/* The largest encoded manifest a reader accepts. */
#define BRAIN_SYNC_MANIFEST_MAX    (2u * 1024u * 1024u)
/* Files go to the host in pieces of this many raw bytes, each compressed on
 * its own, so the server never compresses a whole large file in one tick. */
#define BRAIN_SYNC_CHUNK_BYTES     (128u * 1024u)

#define BRAIN_SYNC_SHA_LEN 32

typedef struct {
    char     path[BRAIN_SYNC_PATH_MAX];  /* relative, '/' separated */
    uint32_t size;
    uint64_t hash;
    uint8_t  sha[BRAIN_SYNC_SHA_LEN];    /* SHA-256; zero from a v1 list */
    int64_t  mtime;    /* local only: lets a rescan skip a file it hashed */
    uint64_t rawSize;  /* local only: the size on disk, for the same skip */
} BrainSyncFile;

typedef struct {
    char           name[BRAIN_LIST_NAME_LEN];
    uint64_t       version;    /* hash over every file's path, size, hash */
    uint32_t       totalBytes;
    int            fileCount;
    BrainSyncFile *files;      /* fileCount entries, sorted by path */
    char           dir[512];   /* local only: the folder the files are in */
} BrainSyncBrain;

typedef struct {
    int            brainCount;
    bool           debugMode;  /* the server loads brains in debug mode */
    bool           haveSha;    /* each file's sha is set (not a v1 list) */
    bool           noCode;     /* the server sends no brain file: a host
                                * runs only the brains of its own
                                * install (-bothost-code official).
                                * Not part of the version hash. */
    uint64_t       version;    /* hash over every brain's name and version */
    BrainSyncBrain brains[BRAIN_SYNC_MAX_BRAINS];
} BrainSyncManifest;

/* 64-bit FNV-1a over len bytes, carrying on from h (start from
 * BRAIN_SYNC_HASH_SEED). */
#define BRAIN_SYNC_HASH_SEED 0xcbf29ce484222325ull
uint64_t brainSyncHash(uint64_t h, const void *data, size_t len);

/* True when path names a text brain file: its name ends in .lua, .txt,
 * .json, .bat or .sh (any case). Its line endings are made LF before it is
 * hashed or sent. cmake/brain_shipped_table.cmake uses the same list. */
bool brainSyncIsTextPath(const char *path);

/* Make the line endings of len bytes LF, in place: every run of CRs that a
 * LF comes after is taken out, so CR LF (and CR CR LF) become LF. A CR with
 * no LF after it stays. Returns the new length. A second pass changes
 * nothing, so a file the host stored with these bytes reads back as the
 * same file. */
size_t brainSyncNormalizeText(void *data, size_t len);

/* SDL_LoadFile, with the line endings made LF when brainSyncIsTextPath(path).
 * *len gets the length after that. The caller frees the result with
 * SDL_free. Every brain file that is hashed, checked or sent is read with
 * this. */
void *brainSyncLoadFile(const char *path, size_t *len);

/* True when rel is a safe relative path: 1..BRAIN_SYNC_PATH_MAX-1 bytes of
 * printable ASCII, '/' separated, no empty, "." or ".." part, no part that
 * opens with a dot or ends with a dot or a space, no backslash or colon, and
 * no Windows device name (CON, NUL, COM1 and so on, with or without an
 * extension). */
bool brainSyncPathSafe(const char *rel);

/* True when rel (a brain-relative '/' path) is a file that a brain writes
 * into its own folder while it runs, and so is not part of the brain. The
 * brain list leaves it out, on the server and on the Bot Host, so a brain
 * that writes a log during a lobby does not make a new generation. The
 * list is short and exact, so it cannot drop a real brain file:
 *   - any path inside a folder named fs_events (event files that the
 *     debug brain appends to);
 *   - a file whose name ends in .log or .jsonl (any case): print2, logger,
 *     metrics and the profiling logs, when they are written to ".".
 * Files a brain writes once and ships, such as shield_stamp_cache.bin and
 * los_stamp_cache.lua, are brain files and stay in the list. */
bool brainSyncIsRuntimePath(const char *rel);

/* True when rel (a brain-relative '/' path) is a test script that a brain
 * ships for its own tests, which the game never loads: a file named
 * test_*.lua (any case), or any path inside a folder named tests. The brain
 * list leaves it out, so a brain with hundreds of tests (GoalHunter's opt/
 * holds a copy of each) stays well under the listing caps. */
bool brainSyncIsTestPath(const char *rel);

/* brainSyncIsRuntimePath or brainSyncIsTestPath: the files the brain list,
 * and the shipped-file check, leave out. Such a name is dropped as a folder
 * is read, before it counts toward the BRAIN_SYNC_MAX_FILES entries a
 * folder may have. */
bool brainSyncIsLeftOutPath(const char *rel);

/* The number of brain list warnings printed so far in this process. A
 * warning about one folder or file ("too many entries", "cannot read", ...)
 * prints once per process, not on every rescan of the brain folders. */
unsigned brainSyncWarningsPrinted(void);

/* True when name is one safe path part (a brain name or a version folder). */
bool brainSyncNameSafe(const char *name);

/* The version as 16 lower-case hex digits and a NUL. */
void brainSyncVersionHex(uint64_t version, char out[17]);

/* Fill b from the brain folder dir. prev, when not NULL, is the last list
 * made for the same brain: a file whose size and change time are the same
 * keeps its hash without being read again. False when the folder has too
 * many files or bytes, or a file cannot be read. */
bool brainSyncCollectBrain(BrainSyncBrain *b, const char *name,
                           const char *dir, bool debugMode,
                           const BrainSyncBrain *prev);

/* Build the manifest for every brain in the catalogue (brainListScan).
 * prev, when not NULL, is the last manifest, for the hash reuse above. A
 * brain whose files cannot be listed is left out. */
void brainSyncBuildManifest(BrainSyncManifest *out, bool debugMode,
                            const BrainSyncManifest *prev);

/* Work out a brain's version and the manifest's version from the file
 * lists. brainSyncCollectBrain and the decoder call this; a test that fills
 * a manifest by hand calls it too. */
void brainSyncComputeVersions(BrainSyncManifest *m);

/* One file that differs between two manifests. */
typedef enum {
    BRAIN_SYNC_DIFF_ADDED,
    BRAIN_SYNC_DIFF_REMOVED,
    BRAIN_SYNC_DIFF_CHANGED
} BrainSyncDiffKind;

typedef struct {
    BrainSyncDiffKind kind;
    char     brain[BRAIN_LIST_NAME_LEN];
    char     path[BRAIN_SYNC_PATH_MAX];
    uint32_t oldSize, newSize;   /* 0 for the side the file is not on */
    uint64_t oldHash, newHash;
} BrainSyncDiff;

/* The files that differ from manifest a (the old one) to manifest b: added,
 * removed, or with another size or hash. A brain that is on one side only
 * counts as each of its files. Fills out with the first max of them (in
 * brain order, then path order) and returns how many there are in all, which
 * may be more than max. out may be NULL when max is 0. */
int brainSyncManifestDiff(const BrainSyncManifest *a,
                          const BrainSyncManifest *b,
                          BrainSyncDiff *out, int max);

/* "added", "removed" or "changed". */
const char *brainSyncDiffKindText(BrainSyncDiffKind k);

/* Free the file lists and zero the manifest. */
void brainSyncFree(BrainSyncManifest *m);

/* The brain with this name, or NULL. */
const BrainSyncBrain *brainSyncFindBrain(const BrainSyncManifest *m,
                                         const char *name);

/* Encode the manifest. Returns a malloc'd buffer the caller frees, with its
 * length in *outLen, or NULL.
 *
 * Wire form, big-endian:
 *   'B' 'S' 1  [flags 1: bit 0 debug mode]  [brainCount 1]  [version 8]
 *   per brain: [nameLen 1][name][version 8][fileCount 2]
 *     per file: [pathLen 1][path][size 4][hash 8] */
uint8_t *brainSyncManifestEncode(const BrainSyncManifest *m, size_t *outLen);

/* The v2 form, for a host that sent CTRL_BOT_HOST_SYNC_CAPS: 'B' 'S' 2,
 * then the same fields with [sha 32] after each file's hash, then a
 * trailer [shaCheck 8], the FNV-1a hash of every sha in order, so a
 * changed sha byte is found as a changed hash byte is. An older host
 * refuses this form (it takes only 'B' 'S' 1) and is never sent it. The
 * versions are the same as in the v1 form: the sha is not part of them. */
uint8_t *brainSyncManifestEncodeV2(const BrainSyncManifest *m, size_t *outLen);

/* Decode a manifest of either form. Every name and path must pass the
 * checks above, the counts and sizes must be in range, the files of a
 * brain must be in strictly rising path order, and each version must
 * match the one worked out from the lists. out->haveSha tells the v2 form.
 * On false *out is left empty. */
bool brainSyncManifestDecode(const uint8_t *buf, size_t len,
                             BrainSyncManifest *out);

/* ── Bot Host cache ────────────────────────────────────────────────────── */

/* "<root>/<brain>/<version hex>" into out. False when the brain name is not
 * safe or the path does not fit. */
bool brainSyncCacheDir(char *out, size_t outSz, const char *root,
                       const char *brain, uint64_t version);

/* "<root>/<brain>/<version hex>/<rel>" into out, with the same checks and a
 * path check on rel. */
bool brainSyncCacheFile(char *out, size_t outSz, const char *root,
                        const char *brain, uint64_t version, const char *rel);

/* True when the file at path has this size and hash. */
bool brainSyncFileMatches(const char *path, uint32_t size, uint64_t hash);

/* True when the file at path is f: its size and hash, and its sha too
 * when useSha. */
bool brainSyncFileIs(const char *path, const BrainSyncFile *f, bool useSha);

/* True when data is f: its size, hash and sha. The check on every file a
 * host takes from a packed stream. */
bool brainSyncDataIs(const BrainSyncFile *f, const void *data, size_t len);

/* Write len bytes to path through a ".part" file and a rename, making the
 * folders on the way. The caller has checked the path. */
bool brainSyncWriteFile(const char *path, const void *data, size_t len);

/* What a host must do to hold every file of a manifest. */
typedef struct {
    int      haveCount;     /* files already in place */
    int      copyCount;     /* files copied from another version folder */
    int      needCount;     /* files to download */
    uint32_t needBytes;     /* their raw size */
    /* need[i] = (brain << 16) | file, for i < needCount. */
    uint32_t *need;
    /* brainSyncPlanPacked only. */
    int      installCount;  /* files the install has: read there or copied */
    /* The brain runs from the install folder as it is: no file of it is
     * copied or sent. */
    bool     inPlace[BRAIN_SYNC_MAX_BRAINS];
    /* The brain's stage folder holds files: brainSyncCommitStage it once
     * the files it needs are in. */
    bool     staged[BRAIN_SYNC_MAX_BRAINS];
    /* Per brain: files the install has, and files the cache has (held or
     * copied from another version folder). */
    int      installOf[BRAIN_SYNC_MAX_BRAINS];
    int      cacheOf[BRAIN_SYNC_MAX_BRAINS];
} BrainSyncPlan;

/* fn is called once for each file that brainSyncPlanCache,
 * brainSyncPlanPacked and brainSyncCommitStage read (and for each other
 * version folder a file is looked for in), so a caller that watches a
 * thread for a stop can tell this work, which may read and hash hundreds
 * of MB, from a thread that is stuck. NULL: nothing is called. Set it
 * before the thread that runs those functions starts; fn may run on that
 * thread. */
void brainSyncSetProgressFn(void (*fn)(void));

/* Check every file of every brain in m against the cache under root. A file
 * already in its version folder counts as held; a file with the same path,
 * size and hash in another version folder of the same brain is copied in;
 * everything else is listed to download. False only when a path is refused
 * or memory runs out. The caller frees plan->need. */
bool brainSyncPlanCache(const BrainSyncManifest *m, const char *root,
                        BrainSyncPlan *plan);

/* The stage folder tags: a host's place number of the server a transfer
 * comes from, 0 to BRAIN_SYNC_STAGE_TAGS - 1. */
#define BRAIN_SYNC_STAGE_TAGS 32

/* "<root>/<brain>/<version hex>.<tag>.tmp", the stage folder of one
 * transfer of a version: files are put together there and move into the
 * version folder only when every one is in and checked. Each transfer has
 * its own (tag), so two servers that send the same new version at once do
 * not remove each other's files. The cache list and the copy from another
 * version skip it (it is not 16 hex). False when tag is out of range or
 * the path does not fit. */
bool brainSyncStageDir(char *out, size_t outSz, const char *root,
                       const char *brain, uint64_t version, int tag);

/* The plan for a v2 manifest (m->haveSha). installRoot, when not NULL, is
 * the host's own brain folder (the release brains next to its program):
 * it is only read, never written.
 *
 * For each brain: when the manifest is not in debug mode and the brain in
 * installRoot gives the same file list (every path, size, hash and sha),
 * the brain runs from there (inPlace) and nothing is copied. Else each file
 * is held when its version folder has it; or it is copied into the stage
 * folder (tag's) from another version folder of the brain or from
 * installRoot, when the sha matches; or it is listed to download. The
 * brain's stage folders that no transfer running now uses are removed
 * first, of every version: the form without a tag, tag's own, and each
 * tag whose bit is not set in liveTags (the tags of the transfers running
 * now). False only when a path or tag is refused or memory runs out. The
 * caller frees plan->need. */
bool brainSyncPlanPacked(const BrainSyncManifest *m, const char *root,
                         const char *installRoot, int tag, uint32_t liveTags,
                         BrainSyncPlan *plan);

/* True when the brain br in the install folder installRoot (the release
 * brains next to the program, only read) gives the same file list as br:
 * every path, size, hash and SHA-256. br must come from a v2 manifest. */
/* brainSyncInstallMatches and brainSyncShippedCheck keep the last file
 * list of each install brain folder they checked (a few), and read a file
 * again only when its size or change time is another. The number of
 * install files read and hashed since the start or the last Forget, and
 * Forget, which drops the kept lists (for tests). */
unsigned brainSyncInstallFileReads(void);
void brainSyncInstallForget(void);

bool brainSyncInstallMatches(const char *installRoot,
                             const BrainSyncBrain *br);

/* One brain file a build shipped: "<brain>/<relative path>" and the
 * SHA-256 of its bytes as 64 lower-case hex digits. The build writes the
 * table (cmake/brain_shipped_table.cmake) with every shipped file of every
 * brain folder, *.md and dot files left out. */
typedef struct {
    const char *path;
    const char *sha256;
} BrainSyncShippedFile;

/* What brainSyncShippedCheck found. */
typedef enum {
    BRAIN_SYNC_SHIPPED_OK = 0,
    BRAIN_SYNC_SHIPPED_NOT_SHIPPED,  /* the table has no file of the brain */
    BRAIN_SYNC_SHIPPED_UNREADABLE,   /* the install's brain folder cannot be
                                      * listed */
    BRAIN_SYNC_SHIPPED_MISSING,      /* a shipped file is not on disk */
    BRAIN_SYNC_SHIPPED_CHANGED,      /* a file differs from the shipped one */
    BRAIN_SYNC_SHIPPED_EXTRA         /* a file on disk was not shipped */
} BrainSyncShippedResult;

/* Check the brain `name` in the install folder installRoot against the
 * table of shipped files (count entries). The files on disk are listed as
 * brainSyncCollectBrain lists them outside debug mode; the shipped files
 * are chosen from the table by the same rule (opt/ and the top-level files
 * that opt/ does not replace, when the table has opt/init.lua). Every file
 * must be on both lists with the same SHA-256. On a result other than OK,
 * file (when not NULL) gets the brain-relative path of the first file that
 * differs, or "" when no one file is to blame. */
BrainSyncShippedResult brainSyncShippedCheck(const BrainSyncShippedFile *table,
                                             int count,
                                             const char *installRoot,
                                             const char *name,
                                             char *file, size_t fileSz);

/* A short English phrase for a result ("changed since it shipped"). */
const char *brainSyncShippedResultText(BrainSyncShippedResult r);

/* Move a brain's stage folder (tag's) into its version folder: a rename
 * of the whole folder when there is no version folder yet, else a move of
 * each file the stage holds that the version folder does not already hold
 * right (another transfer of the version may have put it there first; a
 * file that is right is not replaced), then the stage folder is removed
 * (a folder that cannot be removed now stays for the next file list).
 * Then every file of br must be in the version folder with its size and
 * hash (and sha when useSha), stage folder or not: this reads and hashes
 * each file of br. False when a move fails (*badFile = -1) or a file is
 * missing or wrong (*badFile = its index in br->files). badFile may be
 * NULL. */
bool brainSyncCommitStage(const char *root, const BrainSyncBrain *br,
                          int tag, bool useSha, int *badFile);

/* Remove a folder and everything in it. A link or junction inside is not
 * followed (and stays, so the folder stays too). True when the path is gone
 * or was never there. */
bool brainSyncRemoveTree(const char *path);

/* Compress one chunk for the wire: [rawLen 4 BE][zlib stream]. Returns a
 * malloc'd buffer the caller frees, or NULL. */
uint8_t *brainSyncChunkPack(const uint8_t *raw, uint32_t rawLen,
                            uint32_t *outLen);

/* Inflate a packed chunk into dst, which holds dstCap bytes. Returns the raw
 * length, or -1 when the chunk is damaged or larger than dstCap. */
int64_t brainSyncChunkUnpack(const uint8_t *buf, uint32_t len,
                             uint8_t *dst, uint32_t dstCap);

#endif /* BRAIN_SYNC_H */
