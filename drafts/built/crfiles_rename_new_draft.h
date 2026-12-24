/*
 * crfiles_rename_new_draft.h - Carrottus Files: a rename that refuses an
 * existing target, atomically (card S130).
 *
 * DRAFT, not approved. Not built, not in any target.
 * Card S130 (DECISIONS.md, pile 2), its recommendation taken 2026-12-22;
 * where a volume refuses the no-replace flag, decided
 * 2026-12-22: a result code the caller branches on, never a link and an
 * unlink.
 *   Version 1: the first. Version 2, lens 1 (each platform's truth);
 *   3, lens 2 (failure and crash); 4, lens 3 (results, ABI, the whole);
 *   5, lens 4 (every existing caller, and the whole against the card).
 *   Findings: the workspace's prompts/owed_drafts_17_s130_record.md.
 * No version raise while carrottus' 0.7.0 is untagged (card X2): every
 * "Since 0.7.0" below is what CARROTTUS_VERSION reads when it is built,
 * 0.8.0 if v0.7.0 is tagged first; the build writes it.
 *
 * Written against include/crfiles.h and include/crcore.h as read on
 * 2026-12-22 (carrottus 0.7.0, untagged, commit 36987f1), the front end
 * (src/crfiles.c), src/files/crfilesshared.h, both backends
 * (src/files/backends/posix/crfilesposix.c, windows/crfileswindows.c),
 * CRFILES_TODO.md's S41 section and abi.txt; each platform's documentation
 * as listed under "Compared" below, and Linux's answers by a scratch
 * program on btrfs, tmpfs and ext4 (Linux 7.0.8, glibc 2.42; the record).
 *
 * Every declaration below is marked [ADDED], [CHANGED] or [REMOVED];
 * nothing unmarked changes. It compiles after today's crfiles.h: the
 * [ADDED] result is a macro here only so the file compiles (the form of
 * drafts/built/crnet_http_address_policy_draft.h); the [ADDED] function is
 * declared as it will be; text that changes without a declaration is a
 * comment marked [CHANGED]. Checked with
 *   clang -fsyntax-only -std=c11 -Wall -Wextra -Werror -pedantic -I include -x c
 *   clang -fsyntax-only -std=c++17 -Wall -Wextra -Werror -pedantic -I include -x c++
 * and the same with gcc and g++, after crfiles.h. crfiles.h and crcore.h
 * read no platform macro, so there is one macro set.
 *
 * ---------------------------------------------------------------------------
 * Why
 * ---------------------------------------------------------------------------
 *
 * A caller writing a file whole and putting it at a name where nothing
 * should be (a file that must not replace anything at its name) can today
 * only check the name with crfiles_path_get_info() and then
 * crfiles_path_replace(): a file another program makes between the two is
 * replaced and lost. Only the platform's own rename can refuse a target
 * atomically: renameat2(RENAME_NOREPLACE) on Linux and Android,
 * renamex_np(RENAME_EXCL) on Apple, MoveFileExW without
 * MOVEFILE_REPLACE_EXISTING on Windows. One call translates the three.
 *
 * Where a volume can't keep the rule (Linux's NFS client and a FUSE server
 * without RENAME2 refuse the flag; Apple's volumes without
 * VOL_CAP_INT_RENAME_EXCL), the call refuses with a code of its own and
 * renames nothing. Falling back in Carrottus (a check then a rename, or a
 * link then an unlink) would decide for the caller that a weaker rule will
 * do; what to do instead (refuse, or check and replace knowing
 * the window) is the caller's.
 *
 * ---------------------------------------------------------------------------
 * The call
 * ---------------------------------------------------------------------------
 */

#ifndef CARROTTUS_CRFILES_RENAME_NEW_DRAFT_H
#define CARROTTUS_CRFILES_RENAME_NEW_DRAFT_H

#include "crfiles.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * [ADDED] crcore.h, CR_RESULT, after
 * CR_RESULT_FILES_LIBRARY_OPTION_NOT_SUPPORTED:
 *
 *   CR_RESULT_FILES_NO_REPLACE_NOT_SUPPORTED = 1025, (doc below)
 *
 * Named for the failure, not the call (as FLUSH_LEVEL_ and LIBRARY_OPTION_
 * are), so crfiles_directory_rename() can return it too (Q1).
 * Why a new code (CONVENTIONS.md, "Codes": only for a failure a caller
 * branches on): the caller's next step differs from every other refusal's.
 * ALREADY_EXISTS says "choose another name";
 * this says "this volume can't promise no replace: choose a weaker way or
 * none". No existing code means it: FLUSH_LEVEL_NOT_SUPPORTED is about a
 * flush, LIBRARY_OPTION_NOT_SUPPORTED about the loader, and
 * API_SPECIFIC_FAILURE is no answer a caller can act on. 1025 is the next
 * free value of Files' range (1024 the last taken; no other draft in the
 * workspace reserves it, read 2026-12-22).
 *
 * [CHANGED] crcore.h, the CR_RESULT group's comment: "1001-1024 Carrottus
 * Files" becomes "1001-1025 Carrottus Files". cr_result_str() names it.
 */
/** The volume can't rename without replacing (Linux: EINVAL, the flag
 * refused, as NFS and a FUSE server without RENAME2 do; ENOSYS, a kernel
 * without renameat2; Apple: ENOTSUP, a volume without
 * VOL_CAP_INT_RENAME_EXCL). Nothing was renamed. Since 0.7.0 (card S130). */
#define CR_RESULT_FILES_NO_REPLACE_NOT_SUPPORTED ((CR_RESULT)1025)

/*
 * [CHANGED] crfiles.h, the file's @brief list: "replacing and removing a
 * file" becomes "replacing a file, renaming one to a free name, and
 * removing one".
 *
 * [CHANGED] crfiles.h, CRFILES_FLUSH_LEVEL's @brief: "How far
 * crfiles_file_flush(), crfiles_path_replace(), crfiles_path_rename_new()
 * and crfiles_directory_rename() push data before returning."; its NONE:
 * "Nothing is waited for (the three renames only)."
 * crfiles_directory_rename() takes NONE too and isn't named there,
 * so the comment is wrong today: it joins the list in the same edit.
 *
 * [CHANGED] crcore.h, CR_RESULT_FILES_DIFFERENT_VOLUME's comment: "Replace
 * across volumes" becomes "A rename or replace across volumes", and
 * CR_RESULT_FILES_IN_USE's "Replace target in use or read-only (Windows)"
 * becomes "Windows: another handle's share mode, a lock, a mapping, a
 * handle inside a directory, or a read-only file forbids it", what the
 * siblings already return it for (crfileswindows.c's table). The range
 * comment's wrong prefix `CR_RESULT_CRFILES_*` becomes
 * `CR_RESULT_FILES_*` in the same line (its stale GPU range left).
 */

/**
 * [ADDED] crfiles.h, after crfiles_path_replace().
 *
 * @brief Gives `source` the name `target` where nothing is at `target`,
 * atomically: if anything is there, or comes to be there before the rename
 * is made, nothing is replaced and the call refuses.
 *
 * The translation: "Why", above; MoveFileExW with neither
 * MOVEFILE_REPLACE_EXISTING nor MOVEFILE_COPY_ALLOWED. As
 * crfiles_path_replace(), both are on one volume, only the name moves (flush
 * the source with crfiles_file_flush() first), and anyone opening `target`
 * finds nothing or the whole file.
 *
 * What counts as something at `target`: any entry, of any kind (a file, a
 * directory, empty or not, a symbolic link, dangling or not, a junction);
 * `source`'s own name; a hard link to `source`'s file; and, on a volume that
 * treats two forms of a name as one, `source`'s own name in the other form
 * (another case; on APFS and HFS+ another Unicode normalization: Not
 * verified yet). Each is
 * CR_RESULT_FILES_ALREADY_EXISTS, both left as they were. A rename that
 * only changes the case or form of a name is crfiles_path_replace()'s.
 *
 * A trailing separator follows a link and asks for a directory, as the
 * platform's own calls read it: `source` "f/" for a file is
 * CR_RESULT_FILES_NOT_FOUND, "l/" for a link to a directory
 * CR_RESULT_FILES_NOT_A_FILE (its link is renamed only as "l"). Seen on
 * Linux; Not verified yet on Apple and Windows.
 *
 * What `source` may be: anything but a directory, which is
 * crfiles_directory_rename()'s (CR_RESULT_FILES_NOT_A_FILE). A symbolic
 * link, to a file, to a directory or dangling, and a junction, are renamed
 * themselves; what they point at is untouched (Linux, run; Windows'
 * MoveFileExW inferred, Not verified yet). `source`'s kind is read
 * before the rename, as nothing in the platforms renames "only a
 * non-directory": a source replaced by a directory between the two is
 * renamed as it then is. What no timing changes is that nothing at
 * `target` is replaced.
 *
 * Where the volume can't refuse a target atomically, the call returns
 * CR_RESULT_FILES_NO_REPLACE_NOT_SUPPORTED and renames nothing; Carrottus
 * makes no weaker attempt (no check then a rename, no link then an unlink).
 * Apple: a volume whose capabilities (getattrlist(), VOL_CAP_INT_RENAME_EXCL)
 * say it lacks the flag is refused so before the rename. Windows never
 * returns it: without MOVEFILE_REPLACE_EXISTING, refusing a target is
 * MoveFileExW's own rule. How atomic a refusal is on a volume a
 * user-space server keeps (FUSE on Linux and Android, WinFsp or a WebDAV
 * redirector on Windows) is that server's: Android's shared storage takes
 * the flag but its daemon renames on the volume beneath, so a file made
 * there, not through the shared storage, in the window can be replaced
 * (read from its source, Not verified yet on a device).
 *
 * `level` is how far the rename is pushed before returning: on Linux and
 * Apple, an fsync (F_FULLFSYNC for MEDIA on Apple) of `target`'s directory,
 * then of `source`'s where its path names another directory, each opened
 * for reading before the rename so that one that can't be opened refuses
 * with nothing changed: at DEVICE and MEDIA those directories must be
 * readable, which a rename at NONE doesn't ask (a directory of mode 0333
 * renames at NONE and is CR_RESULT_FILES_ACCESS_DENIED at DEVICE; seen on
 * Linux). On
 * Windows, MOVEFILE_WRITE_THROUGH, as crfiles_path_replace() passes it,
 * whose documented effect is on a move made as a copy; what it does for a
 * rename on one volume is Not verified yet. With NONE the rename is still
 * atomic, but a power loss shortly after can undo it.
 *
 * The one exception to "a failed call changes nothing": on Linux and Apple,
 * when the rename is made and the fsync after it fails, `target` already
 * names the file and `source` is gone, and the result is the fsync's
 * (CR_RESULT_FILES_FLUSH_LEVEL_NOT_SUPPORTED or
 * CR_RESULT_API_SPECIFIC_FAILURE), as crfiles_path_replace() says of its
 * own. Every other failure leaves both names as they were. API_SPECIFIC_FAILURE
 * alone doesn't say which: `source` still there means nothing was renamed.
 * Both directories' syncs are tried, `target`'s first, so a power loss
 * after the rename finds the file at `target`, or (on a volume that doesn't
 * journal the two directories together) at both names; never at neither.
 *
 * On Windows the move fails with CR_RESULT_FILES_IN_USE while `source` is
 * open without CRFILES_SHARE_DELETE, by this process or another; a mapping
 * with its handle closed doesn't stop a rename there (Not verified yet).
 *
 * Messages: every platform failure goes to the instance's message callback
 * with the platform's number, one per failure, whatever code it is
 * returned as (crcore.h, "Messages", M2): a native EEXIST, EINVAL or
 * ENOTSUP too. What Carrottus's own reading finds (something at `target`,
 * a directory at `source`, Apple's capability clear) sends none.
 *
 * Thread: may overlap any call on the same instance but
 * crfiles_instance_destroy(). Two calls given one free `target` at once,
 * where the volume keeps the refusal (above): one renames, the other
 * returns CR_RESULT_FILES_ALREADY_EXISTS.
 *
 * Since 0.7.0 (card S130).
 *
 * @param[in] instance The instance.
 * @param[in] source   What takes the name; anything but a directory.
 * @param[in] target   The name it takes, where nothing is.
 * @param[in] level    How far the rename is pushed.
 *
 * @retval CR_SUCCESS `target` names what `source` did; `source` is gone.
 * @retval CR_RESULT_FILES_INVALID_INSTANCE `instance` is NULL.
 * @retval CR_RESULT_FILES_NULL_PATH `source` or `target` is NULL or empty.
 * @retval CR_RESULT_DESC_INVALID_PARAMETERS `level` isn't an
 *         CRFILES_FLUSH_LEVEL.
 * @retval CR_RESULT_FILES_NOT_FOUND There is no `source`, or no parent of
 *         `target` (or a file is on the way to it).
 * @retval CR_RESULT_FILES_NOT_A_FILE `source` is a directory.
 * @retval CR_RESULT_FILES_ALREADY_EXISTS Something is at `target` (above).
 * @retval CR_RESULT_FILES_DIFFERENT_VOLUME They're on different volumes.
 * @retval CR_RESULT_FILES_NO_REPLACE_NOT_SUPPORTED The volume can't refuse
 *         a target atomically (above); nothing renamed.
 * @retval CR_RESULT_FILES_IN_USE Windows: see above.
 * @retval CR_RESULT_FILES_ACCESS_DENIED A directory on the way can't be
 *         searched, a directory the rename changes can't be written,
 *         (Linux, Apple; DEVICE and MEDIA) one of them can't be read, or
 *         the volume is read-only or the platform's permissions refuse it.
 * @retval CR_RESULT_OUT_OF_MEMORY A path's UTF-16 form couldn't be made
 *         (Windows), or the platform's ENOMEM; nothing renamed.
 * @retval CR_RESULT_FILES_FLUSH_LEVEL_NOT_SUPPORTED Only after the rename
 *         (the exception above): `target` already names the file, so a
 *         caller falling back to DEVICE (CRFILES_FLUSH_LEVEL_MEDIA) doesn't
 *         call again but flushes `target`'s directory otherwise (Q3).
 * @retval CR_RESULT_API_SPECIFIC_FAILURE The platform refused; (Linux,
 *         Apple; DEVICE and MEDIA) a parent's path past PATH_MAX,
 *         Carrottus's own limit, not sent; or the exception above.
 */
CR_RESULT crfiles_path_rename_new(
    crfiles_instance instance,
    const char *source,
    const char *target,
    CRFILES_FLUSH_LEVEL level);

#ifdef __cplusplus
}
#endif

#endif /* CARROTTUS_CRFILES_RENAME_NEW_DRAFT_H */

/*
 * ---------------------------------------------------------------------------
 * How it is built (no public text; the contract for the build)
 * ---------------------------------------------------------------------------
 *
 * Front end (src/crfiles.c), crfiles_path_replace()'s checks in its order:
 * instance NULL, CR_STALE, source, target, level; then the backend, through
 * crfiles_backend_path_rename_new() in crfilesshared.h (one more verb).
 *
 * POSIX (crfilesposix.c; Linux, Android, Apple), each step's failure
 * returning with nothing changed but the last:
 *   1. lstat(source): its errno by the file's table (ENOENT and ENOTDIR
 *      NOT_FOUND, EACCES ACCESS_DENIED...), sent; S_ISDIR NOT_A_FILE, not
 *      sent.
 *   2. lstat(target): 0 is ALREADY_EXISTS, not sent. ENOENT goes on (a
 *      missing parent is then the rename's ENOENT); any other errno by the
 *      table, sent. Why a check before the rename, which S130 forbids as
 *      the rule: this one only refuses. The rename after it still refuses
 *      atomically whatever comes to be at `target` after the lstat; the
 *      lstat makes the refusal the same on every volume where the native
 *      call would not see a target (a case alias on a case-folding APFS
 *      volume, whose RENAME_EXCL answer Apple doesn't document), and costs
 *      one lstat.
 *   3. level != NONE: the two parents' paths (on the stack, PATH_MAX, the
 *      split crfiles_posix_flush_parent() makes today; a path past it is
 *      Carrottus's own limit, API_SPECIFIC_FAILURE, not sent) opened O_RDONLY |
 *      O_DIRECTORY | O_CLOEXEC: target's, then source's where its text
 *      differs (two paths naming one directory are synced twice, which is
 *      harmless). An open's errno by the table, sent.
 *   4. Apple only: getattrlist(target's parent, ATTR_VOL_CAPABILITIES):
 *      VOL_CAP_INT_RENAME_EXCL valid and clear is NO_REPLACE_NOT_SUPPORTED;
 *      valid and set, not valid (the volume doesn't say), or getattrlist
 *      failing (its errno sent) goes on to the rename, which decides. Why:
 *      "Compared", Apple; reading a
 *      capability can't race a target.
 *   5. renameat2(AT_FDCWD, source, AT_FDCWD, target, RENAME_NOREPLACE)
 *      (Linux, Android), renamex_np(source, target, RENAME_EXCL) (Apple).
 *      EEXIST and ENOTEMPTY ALREADY_EXISTS; Linux EINVAL and ENOSYS,
 *      Apple ENOTSUP, NO_REPLACE_NOT_SUPPORTED; EXDEV DIFFERENT_VOLUME; the
 *      rest by the table; each sent (M2). Linux's EINVAL also
 *      means "a directory into itself" (seen on all three volumes): step 1
 *      refused a directory source, so here it is the flag's refusal but in
 *      the race step 1 states.
 *   6. fsync each opened directory (crfiles_posix_sync(), F_FULLFSYNC for
 *      MEDIA on Apple), target's first, then source's whatever the first
 *      gave (a removal not made durable could bring the source back), one
 *      message per failure, the first failure the result (the stated
 *      exception). Every opened descriptor closed on every path. Step 3
 *      splits a path with trailing separators stripped first ("x/"'s parent
 *      is ".", as the rename reads it).
 *   POSIX allocates nothing in the call.
 *
 * Windows (crfileswindows.c):
 *   1. Both paths to UTF-16 (crfiles_windows_wide()): OUT_OF_MEMORY or
 *      NOT_FOUND (not WTF-8), nothing changed.
 *   2. GetFileAttributesW(source), which reads a link or junction itself:
 *      INVALID by the table, sent; FILE_ATTRIBUTE_DIRECTORY without
 *      FILE_ATTRIBUTE_REPARSE_POINT NOT_A_FILE. A directory reparse point
 *      that is no link (a cloud placeholder) is a directory, as
 *      CRFILES_ENTRY_KIND says: told apart by its tag
 *      (GetFileInformationByHandleEx, FileAttributeTagInfo, opened with
 *      FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, no access
 *      but attributes, every share mode, closed before step 4 on every
 *      path; its failure by the table, sent), only when both bits are set.
 *   3. GetFileAttributesW(target) not INVALID: ALREADY_EXISTS, not sent;
 *      ERROR_FILE_NOT_FOUND goes on; the rest by the table, sent. On
 *      Windows this step is what makes a case-only rename refused:
 *      MoveFileExW without the replace flag renames "a" to "A" on NTFS
 *      (Not verified yet).
 *   4. MoveFileExW(source, target, level != NONE ? MOVEFILE_WRITE_THROUGH :
 *      0), every failure sent (M2). ERROR_ALREADY_EXISTS and
 *      ERROR_FILE_EXISTS ALREADY_EXISTS; ERROR_ACCESS_DENIED ALREADY_EXISTS
 *      where something is now at target (that second GetFileAttributesW
 *      failing, not-found aside: ACCESS_DENIED, its own message too), else
 *      ACCESS_DENIED (the source being no directory,
 *      no handle inside it can cause it: an ACL or a read-only volume), sent;
 *      ERROR_SHARING_VIOLATION IN_USE by the table; ERROR_NOT_SAME_DEVICE
 *      DIFFERENT_VOLUME; the rest by the table.
 *      MoveFileExW's documentation names no error for an existing target;
 *      which of the two it gives, and whether a write-through failure can
 *      follow a move made (Q2), is read at the build (Not verified yet).
 *   5. Both UTF-16 paths freed on every path.
 *
 * The Debug seam (no public header; the form of crnetshared.h's TLS floor
 * seam): crfiles_instance_t gains, under _DEBUG only,
 *   uint32_t testing_rename_new_next;
 * set by crfiles___testing_rename_new_next(instance, bits), defined in
 * src/crfiles.c and declared by the test itself. The backend's entry
 * (past the front end's checks, so a refused call leaves the bits) reads
 * the field only when it is not 0, into a local every step reads, and
 * clears it; seam tests set it on one thread, before the call. Its bits,
 * each making one step behave as the platform could:
 *   CRFILES_RENAME_NEW_TESTING_FLAG_REFUSED  1u  step 5 returns EINVAL
 *       (Linux), ENOTSUP (Apple) without calling; POSIX only.
 *   CRFILES_RENAME_NEW_TESTING_SKIP_TARGET   2u  the target's lstat or
 *       GetFileAttributesW (POSIX 2, Windows 3) skipped, so the
 *       native call's own refusal is what a test sees.
 *   CRFILES_RENAME_NEW_TESTING_OPEN_FAILS    4u  step 3's first open, and
 *   CRFILES_RENAME_NEW_TESTING_OPEN2_FAILS   8u  its second, fail with
 *       EACCES; POSIX only.
 *   CRFILES_RENAME_NEW_TESTING_SYNC_FAILS   16u  step 6's first fsync
 *       fails with EIO; POSIX only.
 *   CRFILES_RENAME_NEW_TESTING_SYNC_NOTSUP  32u  step 6's first sync fails
 *       as F_FULLFSYNC's ENOTSUP (FLUSH_LEVEL_NOT_SUPPORTED); POSIX only.
 *   CRFILES_RENAME_NEW_TESTING_SYNC2_FAILS  64u  step 6's second fsync
 *       fails with EIO; POSIX only.
 *   CRFILES_RENAME_NEW_TESTING_CAP_CLEAR   128u  step 4 reads the
 *       capability valid and clear; Apple only.
 * In Release the field and function don't exist; the backends' reads of it
 * are under _DEBUG. So T4, T10, T11's seam cases, T12 and T14 run in Debug
 * only (T11's real directories run in Release too): Release
 * never sees the native refusal or a failure after the rename.
 *
 * ---------------------------------------------------------------------------
 * ABI
 * ---------------------------------------------------------------------------
 *
 * Read against abi.txt (2026-12-22): additions only, no break.
 *   + const CR_RESULT_FILES_NO_REPLACE_NOT_SUPPORTED = 1025
 *   + fn crfiles_path_rename_new CR_RESULT (crfiles_instance, const char *, const char *, CRFILES_FLUSH_LEVEL)
 * No struct, enum layout or existing signature changes; no struct base. The
 * code is appended to Files' range and never renumbered (CONVENTIONS.md,
 * "Codes"); from 1.0 both are frozen as they are. The misuse generator
 * (tests/misuse/make_misuse_tests.py) is rerun, so the call enters
 * cr_misuse_tests with a destroyed instance.
 *
 * ---------------------------------------------------------------------------
 * Tests (crfiles_test.c, C; none runs now)
 * ---------------------------------------------------------------------------
 *
 * Each is first seen failing on Linux (the build machine) against a stub
 * crfiles_backend_path_rename_new() returning CR_RESULT_API_SPECIFIC_FAILURE
 * (T1's front end checks against a stub front end returning CR_SUCCESS);
 * on Apple and Windows at their port passes ("Not verified yet").
 *  T1  crcore_test.c's result names gain 1025's. Arguments in order: NULL
 *      instance; a destroyed one (Debug, the
 *      misuse harness); NULL and "" source; NULL and "" target; level 3.
 *      Each its code, nothing renamed.
 *  T2  A file to a free name at NONE, DEVICE and MEDIA, in its directory
 *      and into another: SUCCESS, source gone, target holds its bytes.
 *  T3  Something at target, each ALREADY_EXISTS, no message (the
 *      lstat's own finding), both
 *      unchanged (bytes, kind, a link's text): a file; an empty directory;
 *      one holding a file; a link to a file, to a directory, dangling (a
 *      junction on Windows: symbolic links aren't made there, as for S39);
 *      a hard link to the source's file; the source's own name.
 *  T4  The same with SKIP_TARGET (POSIX; on Windows the bit is honoured
 *      too): the native call's own refusal, ALREADY_EXISTS, one message
 *      with EEXIST or the Win32 code;
 *      T3's cases again. This is the atomic refusal.
 *  T5  A case-only rename where the volume folds case ("a" to "A"):
 *      ALREADY_EXISTS, the listing still says "a". Run where it folds:
 *      Windows (NTFS), Apple (APFS's default); on Linux only with
 *      CRFILES_TEST_CASEFOLD_DIR (an ext4 casefold directory; none here:
 *      not run, said so).
 *  T6  Trailing separators: source "f/" NOT_FOUND, "l/" (a link to a
 *      directory) NOT_A_FILE, target "x/" NOT_FOUND, each kept (seen so on
 *      Linux by lens 1's run; Not verified yet elsewhere).
 *      The source's kinds: a directory NOT_A_FILE, no message, kept; a
 *      link to a file, to a directory and dangling (a junction on Windows)
 *      each renamed itself, its text the same at target, what it points at
 *      untouched; a FIFO renamed (POSIX).
 *  T7  No source NOT_FOUND; no parent of target NOT_FOUND, source kept; a
 *      file on target's way NOT_FOUND, source kept.
 *  T8  Across volumes DIFFERENT_VOLUME, both kept: with
 *      CRFILES_TEST_OTHER_VOLUME_DIR (here /tmp, tmpfs, from /home,
 *      btrfs), else not run, said so.
 *  T9  Windows: source open without CRFILES_SHARE_DELETE IN_USE, kept; a
 *      source mapped with its file closed renamed (Not verified yet).
 *  T10 FLAG_REFUSED (POSIX), and CAP_CLEAR (Apple): NO_REPLACE_NOT_SUPPORTED,
 *      both unchanged; one message with EINVAL (Linux) or ENOTSUP (Apple),
 *      none for CAP_CLEAR.
 *  T11 OPEN_FAILS, then OPEN2_FAILS with source in another directory, at
 *      DEVICE: ACCESS_DENIED, nothing renamed, one message each. Then a
 *      real target directory of mode 0333 (POSIX, not root): SUCCESS at
 *      NONE, ACCESS_DENIED at DEVICE, nothing renamed; one of 0555 at
 *      NONE: ACCESS_DENIED, one message, both kept; a source below a
 *      directory that can't be searched: ACCESS_DENIED, one message.
 *  T12 SYNC_FAILS and SYNC_NOTSUP at DEVICE: API_SPECIFIC_FAILURE and
 *      FLUSH_LEVEL_NOT_SUPPORTED, target names the file, source gone (the
 *      stated exception), one message; SYNC2_FAILS with source in another
 *      directory: the same, one message.
 *  T13 Out of memory (crtest_allocator, failing each allocation in turn):
 *      Windows' two UTF-16 conversions each OUT_OF_MEMORY, nothing
 *      renamed, nothing leaked; POSIX: the call makes no allocation
 *      (counted 0), on a success and on a refusal.
 *  T14 Two threads (label threads, so -tsan runs it; pthreads, Win32
 *      threads on Windows), each with its own instance, each renaming its
 *      own file to one free target, 1,000 rounds, each round's sources made
 *      and target removed, then SKIP_TARGET set on both instances, then a
 *      start barrier: every round one SUCCESS and one ALREADY_EXISTS, the
 *      target one of the two files whole, the other source kept. Its
 *      outcome is checked, not its timing.
 *  Every failure test counts messages: one per platform failure, none for
 *  a finding of Carrottus's own.
 *
 * ---------------------------------------------------------------------------
 * Compared
 * ---------------------------------------------------------------------------
 *
 * - Linux, rename(2) (man-pages 6.x, installed, and man7.org): RENAME_NOREPLACE
 *   "Don't overwrite newpath ... Return an error if newpath already
 *   exists"; it "requires support from the underlying filesystem": ext4
 *   3.15; btrfs, tmpfs, cifs 3.17; xfs 4.0; ext2, minix, reiserfs, jfs,
 *   vfat, bpf 4.9. EEXIST "flags contains RENAME_NOREPLACE and newpath
 *   already exists"; EINVAL "The filesystem does not support one of the
 *   flags", and also "an attempt was made to make a directory a
 *   subdirectory of itself". The kernel's source (torvalds/linux, read
 *   2026-12-22): nfs_rename() refuses any flag with -EINVAL; fuse_rename2()
 *   returns -EINVAL when the server lacks RENAME2 (an -ENOSYS reply sets
 *   no_rename2); vfat_rename2() and cifs_rename2() take RENAME_NOREPLACE
 *   (the VFS itself refuses a positive target). glibc's wrapper since 2.28.
 *   Run on btrfs, tmpfs and ext4 (the record's table, each the same):
 *   anything at the target, a hard link to the source and its own name
 *   EEXIST, both kept; a directory into itself EINVAL. No flagless or
 *   case-folding volume here: the
 *   flag's refusal and the case-only rename are Not verified yet on Linux
 *   but by the seam (T10) and T5's variable.
 * - Android: bionic declares renameat2() from API level 30
 *   (libc/include/stdio.h, __INTRODUCED_IN(30), under __USE_GNU, which
 *   CMakeLists.txt's _GNU_SOURCE gives); the host's minSdk is 33 (card
 *   S66), so it links. A kernel older than 3.15 (none an API 33 device
 *   ships) gives ENOSYS, mapped as the flag's refusal. Shared storage is a
 *   FUSE file system on Android 11 and later: MediaProvider's do_rename
 *   (jni/FuseDaemon.cpp) takes RENAME_NOREPLACE, leaves the check to the
 *   VFS and renames beneath with no flag, so the refusal is atomic only
 *   through that mount (the doc says so). Not verified yet.
 * - Apple, rename(2) (Xcode's man pages, renamex_np): RENAME_EXCL "On file
 *   systems that support it (see getattrlist(2) VOL_CAP_INT_RENAME_EXCL),
 *   it will cause EEXIST to be returned if the destination already
 *   exists"; ENOTSUP "flags has a value that is not supported by the file
 *   system". Apple names no volume that lacks it, nor says every volume
 *   lacking it returns ENOTSUP
 *   rather than ignoring the flag; FSKit documents ENOTSUP for a flag a
 *   volume doesn't declare (FSVolume supportedRenameFlags). So the
 *   capability is read first (POSIX step 4). macOS 10.12, iOS 10. What a
 *   case alias under RENAME_EXCL gives isn't documented: step 2 decides it.
 *   Not verified yet.
 * - Windows, MoveFileExW (learn.microsoft.com): without
 *   MOVEFILE_REPLACE_EXISTING an existing target fails the call (implied
 *   by that flag's row; the page names no error code);
 *   MOVEFILE_WRITE_THROUGH "does not return until the file is actually
 *   moved on the disk. Setting this value guarantees that a move performed
 *   as a copy and delete operation is flushed to disk before the function
 *   returns", and says nothing of a rename on one volume (Q2); across
 *   drives needs MOVEFILE_COPY_ALLOWED, which is never passed.
 *   GetFileAttributesW: "If the path points to a symbolic link, the
 *   function returns attributes for the symbolic link." "Symbolic Link
 *   Effects on File Systems Functions" lists no MoveFile function, so that
 *   a link is renamed itself is inferred, as crfiles_directory_rename()
 *   already relies on (T6). Not verified yet.
 * - A link then an unlink where the flag is refused (linkat(..., 0), then
 *   unlink(source)): not taken, decided 2026-12-22. It shows both names
 *   between the two calls and after a crash between them; an unlink that
 *   fails after the link leaves both, against "a failed call changes
 *   nothing"; link() itself is refused where the flag usually is (FAT,
 *   many FUSE servers) and changes the file's link count and change time;
 *   and it is a fallback chosen for the caller.
 * - A check then a rename: not taken (S130's "What"). It is what
 *   crfiles_directory_rename() does today where the flag is refused, which
 *   is "For the user"'s Q1.
 * - crfiles_path_replace() with a flag: not taken; the two contracts
 *   differ (case-only renames, the new code), so each call keeps one.
 */
