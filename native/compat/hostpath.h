/*
 * hostpath.h - Windows-style path -> host path (contract owned by WP-CRT, PLAN_1TO1.md 2.6/2.17).
 *
 * int ltc_resolve_path(const char *in, char *out, size_t n, int forWrite)
 *   - '\' separators become '/' (repeated separators collapse, a trailing one is kept).
 *   - Every component is looked up the way NTFS would find it: the exact name first, then a
 *     case-insensitive (ASCII) match in its directory, so "Game\ETC\cartlist.txt" yields
 *     "Game/Etc/CartList.txt" on case-sensitive and case-insensitive volumes alike (the
 *     directory is only scanned on case-sensitive volumes). Existing
 *     components come back with their on-disk spelling; symbolic links are not followed for the
 *     name (the K6 data root links stay links).
 *   - The first component that does not exist ends the lookup; it and the rest are copied as
 *     given. forWrite: the parent directories are resolved and a file that already exists under
 *     another case is reused (Windows overwrites "Player.txt" when "player.txt" is opened for
 *     writing); a new file keeps the requested spelling. Directories are never created.
 *   - "." and ".." are kept literally; drive letters are not interpreted.
 *   Returns 0 on success, -1 if in/out is NULL or the result does not fit in n bytes.
 *
 * In every image that links ltcompat, fopen(), remove() and rename() go through it as well
 * (hostpath.cpp defines them under the libc names), with MSVC semantics: remove() deletes files
 * only (EACCES for a directory), rename() fails with EEXIST when the target exists (MoveFile's
 * ERROR_ALREADY_EXISTS through the CRT's _dosmaperr). libc++'s fstreams open files inside
 * libc++.dylib and therefore need ltc_resolve_path explicitly (ButeMgr, WP-DATA).
 */
#ifndef LTCOMPAT_HOSTPATH_H
#define LTCOMPAT_HOSTPATH_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
int ltc_resolve_path(const char *in, char *out, size_t n, int forWrite);
#ifdef __cplusplus
}
#endif
#endif
