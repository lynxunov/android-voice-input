/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Large-document engine core (no GTK): read-only source mapping, charset
 * detection, sparse line index, streaming search, piece table with undo, and
 * atomic streaming save. See DECISIONS.md D-LAZY-*.
 */

#ifndef OBS_LARGE_CORE_H
#define OBS_LARGE_CORE_H

#include <gio/gio.h>
#include <stdint.h>

G_BEGIN_DECLS

#define OBS_CHECKPOINT_INTERVAL   ((guint64) 1 << 20)   /* 1 MiB */
#define OBS_BYTE_MODE_LINE_LIMIT  ((guint64) 1 << 20)   /* longer line => byte addressing */
#define OBS_BYTE_ROW_WIDTH        ((guint64) 256)
#define OBS_RENDER_LINE_CAP       ((gsize) 16384)        /* bytes rendered per row */

#define OBS_ERROR (obs_error_quark ())
GQuark obs_error_quark (void);

typedef enum
{
	OBS_ERROR_NOT_REGULAR,
	OBS_ERROR_IO,
	OBS_ERROR_INVALID
} ObsErrorCode;

typedef enum
{
	OBS_ENC_UTF8,
	OBS_ENC_UTF16LE,
	OBS_ENC_UTF16BE,
	OBS_ENC_LATIN1
} ObsEncoding;

/* ---- Source -------------------------------------------------------------- */

typedef struct _ObsSource ObsSource;

ObsSource      *obs_source_open             (const gchar   *path,
                                             GError       **error);
ObsSource      *obs_source_new_from_data    (const guint8  *data,
                                             gsize          len);
ObsSource      *obs_source_ref              (ObsSource     *src);
void            obs_source_unref            (ObsSource     *src);
guint64         obs_source_get_size         (ObsSource     *src);
ObsEncoding     obs_source_get_encoding     (ObsSource     *src);
guint           obs_source_get_bom_len      (ObsSource     *src);
const gchar    *obs_source_get_path         (ObsSource     *src);
const guint8   *obs_source_peek             (ObsSource     *src,
                                             guint64        offset,
                                             gsize          len);
gsize           obs_source_read             (ObsSource     *src,
                                             guint64        offset,
                                             guint8        *buf,
                                             gsize          len);

ObsEncoding     obs_detect_encoding         (const guint8  *data,
                                             gsize          len,
                                             guint         *bom_len);
const gchar    *obs_encoding_to_charset     (ObsEncoding    enc);
guint           obs_encoding_unit           (ObsEncoding    enc);

/* Converts raw bytes of one row to valid UTF-8 (invalid input replaced with
 * U+FFFD). Strips a trailing CR. Truncates to OBS_RENDER_LINE_CAP bytes of
 * input and sets *truncated.
 */
gchar          *obs_row_to_utf8             (ObsEncoding    enc,
                                             const guint8  *data,
                                             gsize          len,
                                             gboolean      *truncated);

/* 1.6.0: maps between byte indexes of obs_row_to_utf8 (enc, data, len)'s
 * result and offsets into @data (selection in the large view). An index
 * inside a character maps to that character's start; an index at or past the
 * end, to the end of the converted input (before a stripped CR). The offset
 * mapping is its inverse for character starts.
 */
gsize           obs_row_index_to_offset     (ObsEncoding    enc,
                                             const guint8  *data,
                                             gsize          len,
                                             gsize          index);
gsize           obs_row_offset_to_index     (ObsEncoding    enc,
                                             const guint8  *data,
                                             gsize          len,
                                             gsize          offset);
/* Converts raw bytes (any length, nothing stripped or truncated) to valid
 * UTF-8 as copied to the clipboard: invalid input becomes U+FFFD, NUL is
 * shown as U+2400 (clipboard text cannot hold NUL).
 */
gchar          *obs_bytes_to_utf8           (ObsEncoding    enc,
                                             const guint8  *data,
                                             gsize          len);

/* ---- Sparse line index ---------------------------------------------------- */

typedef struct
{
	guint64 byte_off;   /* multiple of OBS_CHECKPOINT_INTERVAL */
	guint64 line_no;    /* number of newlines in [0, byte_off) */
} ObsCheckpoint;

typedef struct _ObsLineIndex ObsLineIndex;

/* Worker threads used by indexing and search: the number of processors
 * (at most 16), or $OBS_LARGE_THREADS when set (tests, benchmarks).
 */
guint           obs_large_threads           (void);

typedef void (*ObsProgressFunc) (guint64 done, guint64 total, gpointer user_data);

ObsLineIndex   *obs_line_index_new          (ObsSource     *src);
void            obs_line_index_free         (ObsLineIndex  *idx);
/* Builds the whole index. Thread-safe against concurrent readers. */
void            obs_line_index_build        (ObsLineIndex  *idx,
                                             GCancellable  *cancellable,
                                             ObsProgressFunc progress,
                                             gpointer       user_data);
gboolean        obs_line_index_is_complete  (ObsLineIndex  *idx);
guint64         obs_line_index_get_indexed_bytes (ObsLineIndex *idx);
guint64         obs_line_index_get_n_lines  (ObsLineIndex  *idx);
guint64         obs_line_index_estimate_n_lines (ObsLineIndex *idx);
guint64         obs_line_index_get_max_line_len (ObsLineIndex *idx);
gboolean        obs_line_index_line_to_offset (ObsLineIndex *idx,
                                             guint64        line,
                                             guint64       *offset);
gboolean        obs_line_index_offset_to_line (ObsLineIndex *idx,
                                             guint64        offset,
                                             guint64       *line);
/* Offset of the newline that ends the line starting at @start, or the file
 * size. Scans at most @max_scan bytes; returns FALSE if not found within it.
 */
gboolean        obs_line_end                (ObsSource     *src,
                                             guint64        start,
                                             guint64        max_scan,
                                             guint64       *end);

/* ---- Search --------------------------------------------------------------- */

/* Finds the first match at or after @from (forward) or the last match
 * starting before @from (backward). @needle is UTF-8; it is converted to the
 * source encoding. Matches never overlap a previous match when iterating with
 * from = match + needle_len.
 */
gboolean        obs_search                  (ObsSource     *src,
                                             const gchar   *needle_utf8,
                                             guint64        from,
                                             gboolean       backward,
                                             gboolean       case_insensitive,
                                             GCancellable  *cancellable,
                                             guint64       *match_off,
                                             guint64       *match_len);

/* ---- Piece table ---------------------------------------------------------- */

typedef struct
{
	guint64 off;
	guint32 len;
	guint8  src;      /* OBS_PIECE_ORIG | OBS_PIECE_ADD */
} ObsPiece;

enum
{
	OBS_PIECE_ORIG = 0,
	OBS_PIECE_ADD = 1
};

typedef struct _ObsPieceTable ObsPieceTable;

/* @add_dir: directory for the unlinked append-only add buffer file (mode 0600),
 * or NULL to keep the add buffer in memory.
 */
ObsPieceTable  *obs_piece_table_new         (ObsSource     *orig,
                                             const gchar   *add_dir,
                                             GError       **error);
void            obs_piece_table_free        (ObsPieceTable *pt);
guint64         obs_piece_table_get_length  (ObsPieceTable *pt);
guint           obs_piece_table_get_n_pieces (ObsPieceTable *pt);
gboolean        obs_piece_table_insert      (ObsPieceTable *pt,
                                             guint64        pos,
                                             const guint8  *data,
                                             gsize          len,
                                             GError       **error);
gboolean        obs_piece_table_delete      (ObsPieceTable *pt,
                                             guint64        pos,
                                             guint64        len);
gsize           obs_piece_table_read        (ObsPieceTable *pt,
                                             guint64        pos,
                                             guint8        *buf,
                                             gsize          len);
gboolean        obs_piece_table_can_undo    (ObsPieceTable *pt);
gboolean        obs_piece_table_can_redo    (ObsPieceTable *pt);
gboolean        obs_piece_table_undo        (ObsPieceTable *pt);
gboolean        obs_piece_table_redo        (ObsPieceTable *pt);

/* Streams the content to a temp file in the target's directory (mode 0600),
 * fsyncs it, restores mode and owner of an existing target, then renames it
 * over the target and fsyncs the directory. The original mapping is never
 * written. On failure the target is untouched and the temp file removed.
 */
gboolean        obs_piece_table_save_atomic (ObsPieceTable *pt,
                                             const gchar   *target_path,
                                             GError       **error);

G_END_DECLS

#endif /* OBS_LARGE_CORE_H */
