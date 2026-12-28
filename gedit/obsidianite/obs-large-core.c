/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define _GNU_SOURCE
#include "obs-large-core.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#ifdef __SSE2__
#include <emmintrin.h>
#endif

G_DEFINE_QUARK (obs-error-quark, obs_error)

#define DETECT_WINDOW  ((gsize) 65536)
#define SEARCH_CHUNK   ((gsize) 32 << 20)
#define SCAN_CHUNK     ((gsize) 1 << 20)

/* ======================================================================== */
/* Source                                                                    */
/* ======================================================================== */

struct _ObsSource
{
	gint ref_count;
	int fd;              /* -1 for in-memory sources */
	guint8 *map;         /* mmap'ed (fd >= 0) or owned copy */
	guint64 size;
	ObsEncoding enc;
	guint bom_len;
	gchar *path;
};

ObsEncoding
obs_detect_encoding (const guint8 *data,
                     gsize         len,
                     guint        *bom_len)
{
	const gchar *end = NULL;
	gsize check_len;

	*bom_len = 0;

	if (len >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF)
	{
		*bom_len = 3;
		return OBS_ENC_UTF8;
	}
	if (len >= 2 && data[0] == 0xFF && data[1] == 0xFE)
	{
		*bom_len = 2;
		return OBS_ENC_UTF16LE;
	}
	if (len >= 2 && data[0] == 0xFE && data[1] == 0xFF)
	{
		*bom_len = 2;
		return OBS_ENC_UTF16BE;
	}

	check_len = MIN (len, DETECT_WINDOW);
	if (g_utf8_validate_len ((const gchar *) data, check_len, &end))
	{
		return OBS_ENC_UTF8;
	}

	/* A multi-byte sequence cut by the detection window is not an error. */
	if (check_len < len || check_len == DETECT_WINDOW)
	{
		gsize consumed = (gsize) ((const guint8 *) end - data);

		if (check_len - consumed < 4 && data[consumed] >= 0xC0)
		{
			return OBS_ENC_UTF8;
		}
	}

	/* g_utf8_validate_len() also stops at NUL bytes: tolerate them. */
	if (end != NULL && *end == '\0')
	{
		const guint8 *p = (const guint8 *) end;
		const guint8 *stop = data + check_len;

		while (p < stop)
		{
			const gchar *e2 = NULL;

			if (*p == '\0')
			{
				p++;
				continue;
			}
			if (g_utf8_validate_len ((const gchar *) p, stop - p, &e2))
			{
				return OBS_ENC_UTF8;
			}
			if (*e2 != '\0')
			{
				if ((gsize) (stop - (const guint8 *) e2) < 4 && *(const guint8 *) e2 >= 0xC0)
				{
					return OBS_ENC_UTF8;
				}
				return OBS_ENC_LATIN1;
			}
			p = (const guint8 *) e2;
		}
		return OBS_ENC_UTF8;
	}

	return OBS_ENC_LATIN1;
}

const gchar *
obs_encoding_to_charset (ObsEncoding enc)
{
	switch (enc)
	{
		case OBS_ENC_UTF8: return "UTF-8";
		case OBS_ENC_UTF16LE: return "UTF-16LE";
		case OBS_ENC_UTF16BE: return "UTF-16BE";
		case OBS_ENC_LATIN1: return "ISO-8859-1";
		default: break;
	}
	return "UTF-8";
}

guint
obs_encoding_unit (ObsEncoding enc)
{
	return (enc == OBS_ENC_UTF16LE || enc == OBS_ENC_UTF16BE) ? 2 : 1;
}

static void
source_detect (ObsSource *src)
{
	guint8 head[DETECT_WINDOW];
	gsize n;

	n = obs_source_read (src, 0, head, sizeof head);
	src->enc = obs_detect_encoding (head, n, &src->bom_len);
}

ObsSource *
obs_source_open (const gchar  *path,
                 GError      **error)
{
	ObsSource *src;
	struct stat st;
	int fd;

	g_return_val_if_fail (path != NULL, NULL);

	fd = open (path, O_RDONLY | O_CLOEXEC | O_NOCTTY);
	if (fd < 0)
	{
		int errsv = errno;
		g_set_error (error, OBS_ERROR, OBS_ERROR_IO, "%s", g_strerror (errsv));
		return NULL;
	}

	if (fstat (fd, &st) != 0 || !S_ISREG (st.st_mode))
	{
		close (fd);
		g_set_error_literal (error, OBS_ERROR, OBS_ERROR_NOT_REGULAR,
		                     "Not a regular file");
		return NULL;
	}

	src = g_new0 (ObsSource, 1);
	src->ref_count = 1;
	src->fd = fd;
	src->size = (guint64) st.st_size;
	src->path = g_strdup (path);

	if (src->size > 0)
	{
		void *m = mmap (NULL, (size_t) src->size, PROT_READ, MAP_PRIVATE, fd, 0);

		if (m == MAP_FAILED)
		{
			int errsv = errno;
			g_set_error (error, OBS_ERROR, OBS_ERROR_IO, "mmap: %s", g_strerror (errsv));
			close (fd);
			g_free (src->path);
			g_free (src);
			return NULL;
		}
		src->map = m;
	}

	source_detect (src);
	return src;
}

ObsSource *
obs_source_new_from_data (const guint8 *data,
                          gsize         len)
{
	ObsSource *src = g_new0 (ObsSource, 1);

	src->ref_count = 1;
	src->fd = -1;
	src->size = len;
	src->map = len > 0 ? g_memdup2 (data, len) : NULL;
	source_detect (src);
	return src;
}

ObsSource *
obs_source_ref (ObsSource *src)
{
	g_atomic_int_inc (&src->ref_count);
	return src;
}

void
obs_source_unref (ObsSource *src)
{
	if (src == NULL || !g_atomic_int_dec_and_test (&src->ref_count))
	{
		return;
	}

	if (src->fd >= 0)
	{
		if (src->map != NULL)
		{
			munmap (src->map, (size_t) src->size);
		}
		close (src->fd);
	}
	else
	{
		g_free (src->map);
	}

	g_free (src->path);
	g_free (src);
}

guint64 obs_source_get_size (ObsSource *src) { return src->size; }
ObsEncoding obs_source_get_encoding (ObsSource *src) { return src->enc; }
guint obs_source_get_bom_len (ObsSource *src) { return src->bom_len; }
const gchar *obs_source_get_path (ObsSource *src) { return src->path; }

const guint8 *
obs_source_peek (ObsSource *src,
                 guint64    offset,
                 gsize      len)
{
	if (src->map == NULL || offset >= src->size || len == 0)
	{
		return NULL;
	}
	return src->map + offset;
}

gsize
obs_source_read (ObsSource *src,
                 guint64    offset,
                 guint8    *buf,
                 gsize      len)
{
	gsize done = 0;

	if (offset >= src->size)
	{
		return 0;
	}
	if (len > src->size - offset)
	{
		len = (gsize) (src->size - offset);
	}

	if (src->fd < 0)
	{
		memcpy (buf, src->map + offset, len);
		return len;
	}

	/* pread() rather than the mapping: indexing and searching must not grow
	 * the resident set with file-backed pages.
	 */
	while (done < len)
	{
		ssize_t r = pread (src->fd, buf + done, len - done, (off_t) (offset + done));

		if (r < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			break;
		}
		if (r == 0)
		{
			break;
		}
		done += (gsize) r;
	}

	return done;
}

/* ---- row conversion ------------------------------------------------------ */

static void
append_sanitized_utf8 (GString     *out,
                       const gchar *s,
                       gssize       len)
{
	const gchar *p = s;
	const gchar *end = s + len;

	while (p < end)
	{
		guchar c = (guchar) *p;

		if (c == '\0')
		{
			g_string_append (out, "\xE2\x90\x80"); /* U+2400 SYMBOL FOR NULL */
			p++;
		}
		else if (c == '\n')
		{
			g_string_append (out, "\xE2\x86\xB5"); /* U+21B5, byte-addressing rows */
			p++;
		}
		else if (c == '\r')
		{
			g_string_append (out, "\xE2\x90\x8D"); /* U+240D */
			p++;
		}
		else
		{
			g_string_append_c (out, (gchar) c);
			p++;
		}
	}
}

gchar *
obs_row_to_utf8 (ObsEncoding   enc,
                 const guint8 *data,
                 gsize         len,
                 gboolean     *truncated)
{
	guint unit = obs_encoding_unit (enc);
	gchar *conv = NULL;
	gsize conv_len = 0;
	GString *out;

	*truncated = FALSE;

	if (len > OBS_RENDER_LINE_CAP)
	{
		len = OBS_RENDER_LINE_CAP;
		*truncated = TRUE;
	}
	if (unit == 2)
	{
		len &= ~(gsize) 1;
	}

	/* Strip one trailing CR (CRLF line ending). */
	if (enc == OBS_ENC_UTF16LE && len >= 2 && data[len - 2] == '\r' && data[len - 1] == 0)
	{
		len -= 2;
	}
	else if (enc == OBS_ENC_UTF16BE && len >= 2 && data[len - 2] == 0 && data[len - 1] == '\r')
	{
		len -= 2;
	}
	else if (unit == 1 && len >= 1 && data[len - 1] == '\r')
	{
		len -= 1;
	}

	switch (enc)
	{
		case OBS_ENC_UTF8:
			conv = g_utf8_make_valid ((const gchar *) data, (gssize) len);
			conv_len = strlen (conv);
			/* g_utf8_make_valid() stops at NUL: redo it piecewise. */
			if (memchr (data, '\0', len) != NULL)
			{
				GString *tmp = g_string_sized_new (len + 8);
				gsize i = 0;

				g_free (conv);
				while (i < len)
				{
					const guint8 *nul = memchr (data + i, '\0', len - i);
					gsize seg = nul != NULL ? (gsize) (nul - (data + i)) : len - i;

					if (seg > 0)
					{
						gchar *v = g_utf8_make_valid ((const gchar *) data + i, (gssize) seg);
						g_string_append (tmp, v);
						g_free (v);
					}
					if (nul != NULL)
					{
						g_string_append_c (tmp, '\0');
						seg++;
					}
					i += seg;
				}
				conv_len = tmp->len;
				conv = g_string_free (tmp, FALSE);
			}
			break;

		case OBS_ENC_LATIN1:
		case OBS_ENC_UTF16LE:
		case OBS_ENC_UTF16BE:
		default:
			conv = g_convert_with_fallback ((const gchar *) data, (gssize) len,
			                                "UTF-8", obs_encoding_to_charset (enc),
			                                "\xEF\xBF\xBD", NULL, &conv_len, NULL);
			if (conv == NULL)
			{
				conv = g_strdup ("\xEF\xBF\xBD");
				conv_len = strlen (conv);
			}
			break;
	}

	out = g_string_sized_new (conv_len + 16);
	append_sanitized_utf8 (out, conv, (gssize) conv_len);
	g_free (conv);

	return g_string_free (out, FALSE);
}

/* ---- 1.6.0: display index <-> source offset (selection) ------------------- */

/* The input part obs_row_to_utf8() converts: capped, a trailing CR off. */
static gsize
row_effective_len (ObsEncoding   enc,
                   const guint8 *data,
                   gsize         len)
{
	guint unit = obs_encoding_unit (enc);

	if (len > OBS_RENDER_LINE_CAP)
	{
		len = OBS_RENDER_LINE_CAP;
	}
	if (unit == 2)
	{
		len &= ~(gsize) 1;
	}
	if (enc == OBS_ENC_UTF16LE && len >= 2 && data[len - 2] == '\r' && data[len - 1] == 0)
	{
		len -= 2;
	}
	else if (enc == OBS_ENC_UTF16BE && len >= 2 && data[len - 2] == 0 && data[len - 1] == '\r')
	{
		len -= 2;
	}
	else if (unit == 1 && len >= 1 && data[len - 1] == '\r')
	{
		len -= 1;
	}
	return len;
}

static inline guint
utf16_unit (ObsEncoding   enc,
            const guint8 *p)
{
	return enc == OBS_ENC_UTF16LE ? (guint) p[0] | ((guint) p[1] << 8)
	                              : ((guint) p[0] << 8) | (guint) p[1];
}

static gboolean
utf16_valid (ObsEncoding   enc,
             const guint8 *data,
             gsize         len)
{
	gsize p;

	for (p = 0; p + 1 < len; p += 2)
	{
		guint u = utf16_unit (enc, data + p);

		if (u >= 0xD800 && u <= 0xDBFF)
		{
			guint v;

			if (p + 3 >= len)
			{
				return FALSE;
			}
			v = utf16_unit (enc, data + p + 2);
			if (v < 0xDC00 || v > 0xDFFF)
			{
				return FALSE;
			}
			p += 2;
		}
		else if (u >= 0xDC00 && u <= 0xDFFF)
		{
			return FALSE;
		}
	}
	return TRUE;
}

/* One display character at data[p]: its source length and display length. */
static inline void
row_char (ObsEncoding   enc,
          const guint8 *data,
          gsize         len,
          gsize         p,
          gsize        *src_len,
          gsize        *out_len)
{
	if (enc == OBS_ENC_UTF16LE || enc == OBS_ENC_UTF16BE)
	{
		guint u = utf16_unit (enc, data + p);

		if (u >= 0xD800 && u <= 0xDBFF)
		{
			*src_len = 4;
			*out_len = 4;
		}
		else
		{
			*src_len = 2;
			*out_len = (u == 0 || u == '\n' || u == '\r') ? 3 : u < 0x80 ? 1 : u < 0x800 ? 2 : 3;
		}
		return;
	}

	{
		guint8 c = data[p];

		*src_len = 1;
		if (c == 0 || c == '\n' || c == '\r')
		{
			*out_len = 3;
		}
		else if (c < 0x80)
		{
			*out_len = 1;
		}
		else if (enc != OBS_ENC_UTF8)
		{
			*out_len = 2;    /* Latin-1 */
		}
		else
		{
			/* g_utf8_make_valid(): a valid character as is, else one
			 * U+FFFD per byte */
			gunichar ch = g_utf8_get_char_validated ((const gchar *) data + p, (gssize) (len - p));

			if (ch == (gunichar) -1 || ch == (gunichar) -2)
			{
				*out_len = 3;
			}
			else
			{
				*src_len = (gsize) g_utf8_skip[c];
				*out_len = *src_len;
			}
		}
	}
}

gsize
obs_row_index_to_offset (ObsEncoding   enc,
                         const guint8 *data,
                         gsize         len,
                         gsize         index)
{
	gsize eff = row_effective_len (enc, data, len);
	gsize p = 0;
	gsize out = 0;

	if ((enc == OBS_ENC_UTF16LE || enc == OBS_ENC_UTF16BE) && !utf16_valid (enc, data, eff))
	{
		return index == 0 ? 0 : eff;   /* shown as one U+FFFD */
	}
	while (p < eff)
	{
		gsize sl;
		gsize ol;

		row_char (enc, data, eff, p, &sl, &ol);
		if (out + ol > index)
		{
			return p;
		}
		out += ol;
		p += sl;
	}
	return eff;
}

gsize
obs_row_offset_to_index (ObsEncoding   enc,
                         const guint8 *data,
                         gsize         len,
                         gsize         offset)
{
	gsize eff = row_effective_len (enc, data, len);
	gsize p = 0;
	gsize out = 0;

	if ((enc == OBS_ENC_UTF16LE || enc == OBS_ENC_UTF16BE) && !utf16_valid (enc, data, eff))
	{
		return offset == 0 ? 0 : 3;
	}
	while (p < eff)
	{
		gsize sl;
		gsize ol;

		row_char (enc, data, eff, p, &sl, &ol);
		if (p + sl > offset)
		{
			return out;
		}
		out += ol;
		p += sl;
	}
	return out;
}

gchar *
obs_bytes_to_utf8 (ObsEncoding   enc,
                   const guint8 *data,
                   gsize         len)
{
	GString *out;

	if (enc == OBS_ENC_UTF8)
	{
		const guint8 *nul;
		gsize i = 0;

		out = g_string_sized_new (len + 16);
		while (i < len)
		{
			gsize seg;

			nul = memchr (data + i, '\0', len - i);
			seg = nul != NULL ? (gsize) (nul - (data + i)) : len - i;
			if (seg > 0)
			{
				const gchar *end;

				if (g_utf8_validate ((const gchar *) data + i, (gssize) seg, &end))
				{
					g_string_append_len (out, (const gchar *) data + i, (gssize) seg);
				}
				else
				{
					gchar *v = g_utf8_make_valid ((const gchar *) data + i, (gssize) seg);
					g_string_append (out, v);
					g_free (v);
				}
			}
			if (nul != NULL)
			{
				g_string_append (out, "\xE2\x90\x80");
				seg++;
			}
			i += seg;
		}
		return g_string_free (out, FALSE);
	}

	{
		gsize w = 0;
		gchar *conv = g_convert_with_fallback ((const gchar *) data, (gssize) len, "UTF-8",
		                                       obs_encoding_to_charset (enc), "\xEF\xBF\xBD", NULL, &w, NULL);
		gsize i;

		if (conv == NULL)
		{
			/* invalid UTF-16: unit by unit */
			out = g_string_sized_new (len + 16);
			for (i = 0; i + 1 < len; i += 2)
			{
				gchar *c = g_convert_with_fallback ((const gchar *) data + i, 2, "UTF-8",
				                                    obs_encoding_to_charset (enc), "\xEF\xBF\xBD",
				                                    NULL, NULL, NULL);
				g_string_append (out, c != NULL ? c : "\xEF\xBF\xBD");
				g_free (c);
			}
		}
		else
		{
			out = g_string_sized_new (w + 16);
			for (i = 0; i < w; i++)
			{
				if (conv[i] == '\0')
				{
					g_string_append (out, "\xE2\x90\x80");
				}
				else
				{
					g_string_append_c (out, conv[i]);
				}
			}
			g_free (conv);
		}
		return g_string_free (out, FALSE);
	}
}

/* ======================================================================== */
/* Line index                                                                */
/* ======================================================================== */

struct _ObsLineIndex
{
	ObsSource *src;
	guint unit;
	gint n_cp_alloc;
	ObsCheckpoint *cp;
	gint n_cp;              /* published checkpoints, atomic */
	gint complete;          /* atomic */

	GMutex lock;
	guint64 indexed_bytes;
	guint64 newlines_so_far;
	guint64 max_line_len;
};

/* Is there a newline unit starting at absolute offset p, given @buf holding
 * bytes [buf_off, buf_off + buf_len)?
 */
static inline gboolean
is_newline_unit (ObsEncoding    enc,
                 const guint8  *buf,
                 guint64        buf_off,
                 gsize          buf_len,
                 guint64        hit) /* absolute position of a 0x0A byte */
{
	gsize i = (gsize) (hit - buf_off);

	switch (enc)
	{
		case OBS_ENC_UTF16LE:
			return (hit % 2) == 0 && i + 1 < buf_len && buf[i + 1] == 0;
		case OBS_ENC_UTF16BE:
			return (hit % 2) == 1 && i >= 1 && buf[i - 1] == 0;
		default:
			return TRUE;
	}
}

/* Absolute start of the newline unit given the absolute position of its 0x0A. */
static inline guint64
newline_unit_start (ObsEncoding enc,
                    guint64     hit)
{
	return enc == OBS_ENC_UTF16BE ? hit - 1 : hit;
}

ObsLineIndex *
obs_line_index_new (ObsSource *src)
{
	ObsLineIndex *idx = g_new0 (ObsLineIndex, 1);

	idx->src = obs_source_ref (src);
	idx->unit = obs_encoding_unit (src->enc);
	idx->n_cp_alloc = (gint) (src->size / OBS_CHECKPOINT_INTERVAL) + 2;
	idx->cp = g_new0 (ObsCheckpoint, idx->n_cp_alloc);
	idx->cp[0].byte_off = 0;
	idx->cp[0].line_no = 0;
	g_atomic_int_set (&idx->n_cp, 1);
	g_mutex_init (&idx->lock);

	if (src->size == 0)
	{
		g_atomic_int_set (&idx->complete, 1);
	}

	return idx;
}

void
obs_line_index_free (ObsLineIndex *idx)
{
	if (idx == NULL)
	{
		return;
	}
	g_mutex_clear (&idx->lock);
	g_free (idx->cp);
	obs_source_unref (idx->src);
	g_free (idx);
}

/* ---- 1.6.0 (D-LAZY-7): SIMD newline scanning ---------------------------- */

/* 64-bit mask of the 0x0A bytes in p[0..64). */
static inline guint64
nl_mask64 (const guint8 *p)
{
#ifdef __SSE2__
	const __m128i nl = _mm_set1_epi8 ('\n');

	return (guint64) (guint32) _mm_movemask_epi8 (_mm_cmpeq_epi8 (_mm_loadu_si128 ((const __m128i *) p), nl)) |
	       ((guint64) (guint32) _mm_movemask_epi8 (_mm_cmpeq_epi8 (_mm_loadu_si128 ((const __m128i *) (p + 16)), nl)) << 16) |
	       ((guint64) (guint32) _mm_movemask_epi8 (_mm_cmpeq_epi8 (_mm_loadu_si128 ((const __m128i *) (p + 32)), nl)) << 32) |
	       ((guint64) (guint32) _mm_movemask_epi8 (_mm_cmpeq_epi8 (_mm_loadu_si128 ((const __m128i *) (p + 48)), nl)) << 48);
#else
	guint64 m = 0;
	guint b;

	for (b = 0; b < 64; b++)
	{
		m |= (guint64) (p[b] == '\n') << b;
	}
	return m;
#endif
}

/* Mask of the 0x0A bytes in p[0..len), len < 64. */
static inline guint64
nl_mask_tail (const guint8 *p,
              gsize         len)
{
	guint64 m = 0;
	gsize b;

	for (b = 0; b < len; b++)
	{
		m |= (guint64) (p[b] == '\n') << b;
	}
	return m;
}

/* Iterator over the positions of 0x0A bytes in buf[0..n), 64 bytes at a time. */
typedef struct
{
	const guint8 *buf;
	gsize n;
	gsize next;     /* first byte not yet loaded into mask */
	gsize base;     /* position of bit 0 of mask */
	guint64 mask;
} NlIter;

static inline void
nl_iter_init (NlIter       *it,
              const guint8 *buf,
              gsize         n)
{
	it->buf = buf;
	it->n = n;
	it->next = 0;
	it->base = 0;
	it->mask = 0;
}

static inline gboolean
nl_iter_next (NlIter *it,
              gsize  *pos)
{
	while (it->mask == 0)
	{
		if (it->next >= it->n)
		{
			return FALSE;
		}
		it->base = it->next;
		if (it->next + 64 <= it->n)
		{
			it->mask = nl_mask64 (it->buf + it->next);
			it->next += 64;
		}
		else
		{
			it->mask = nl_mask_tail (it->buf + it->next, it->n - it->next);
			it->next = it->n;
		}
	}
	*pos = it->base + (gsize) __builtin_ctzll (it->mask);
	it->mask &= it->mask - 1;
	return TRUE;
}

/* ---- Parallel index build ------------------------------------------------ */

typedef struct
{
	guint64 count;       /* newline units in the block */
	guint64 first_start; /* start of the first newline unit */
	guint64 last_after;  /* offset just after the last newline unit */
	guint64 inner_max;   /* longest line between two newline units of the block */
	guint64 len;         /* bytes read (short at EOF or if the file shrank) */
	gint done;           /* atomic */
} BlockStat;

typedef struct
{
	ObsLineIndex *idx;
	GCancellable *cancellable;
	BlockStat *st;
	gint n_blocks;
	gint next;           /* atomic: next unclaimed block */
	gint stop;           /* atomic */
	GMutex m;
	GCond cond;
} BuildCtx;

guint
obs_large_threads (void)
{
	static gsize once = 0;
	static guint n = 1;

	if (g_once_init_enter (&once))
	{
		const gchar *env = g_getenv ("OBS_LARGE_THREADS");
		gint v = env != NULL ? (gint) g_ascii_strtoll (env, NULL, 10) : 0;

		n = v > 0 ? (guint) v : g_get_num_processors ();
		n = CLAMP (n, 1, 16);
		g_once_init_leave (&once, 1);
	}
	return n;
}

static void
scan_block (ObsLineIndex *idx,
            gint          k,
            guint8       *buf,
            BlockStat    *st)
{
	ObsSource *src = idx->src;
	ObsEncoding enc = src->enc;
	guint64 off = (guint64) k * OBS_CHECKPOINT_INTERVAL;
	gsize block_len = (gsize) MIN (OBS_CHECKPOINT_INTERVAL, src->size - off);
	gsize n = obs_source_read (src, off, buf, block_len + 1);
	gboolean eight_bit = obs_encoding_unit (enc) == 1;
	guint64 prev_after = 0;
	NlIter it;
	gsize pos;

	if (n < block_len)
	{
		block_len = n; /* file shrank underneath us: index what we have */
	}

	st->count = 0;
	st->inner_max = 0;
	st->len = block_len;

	nl_iter_init (&it, buf, block_len);
	while (nl_iter_next (&it, &pos))
	{
		guint64 abs = off + pos;
		guint64 start;

		if (abs < src->bom_len || (!eight_bit && !is_newline_unit (enc, buf, off, n, abs)))
		{
			continue;
		}
		start = newline_unit_start (enc, abs);
		if (st->count == 0)
		{
			st->first_start = start;
		}
		else if (start - prev_after > st->inner_max)
		{
			st->inner_max = start - prev_after;
		}
		prev_after = start + idx->unit;
		st->count++;
	}
	st->last_after = prev_after;
}

static gpointer
build_worker (gpointer data)
{
	BuildCtx *ctx = data;
	guint8 *buf = g_malloc (OBS_CHECKPOINT_INTERVAL + 1);

	while (!g_atomic_int_get (&ctx->stop))
	{
		gint k = g_atomic_int_add (&ctx->next, 1);

		if (k >= ctx->n_blocks)
		{
			break;
		}
		scan_block (ctx->idx, k, buf, &ctx->st[k]);
		g_mutex_lock (&ctx->m);
		g_atomic_int_set (&ctx->st[k].done, 1);
		g_cond_broadcast (&ctx->cond);
		g_mutex_unlock (&ctx->m);

		if (g_cancellable_is_cancelled (ctx->cancellable))
		{
			g_atomic_int_set (&ctx->stop, 1);
		}
	}

	g_mutex_lock (&ctx->m);
	g_cond_broadcast (&ctx->cond);
	g_mutex_unlock (&ctx->m);
	g_free (buf);
	return NULL;
}

/* Blocks are scanned by all threads in (roughly) file order and published by
 * the calling thread strictly in order, so checkpoints, the newline count and
 * the progress callback advance exactly as with a sequential scan.
 */
void
obs_line_index_build (ObsLineIndex    *idx,
                      GCancellable    *cancellable,
                      ObsProgressFunc  progress,
                      gpointer         user_data)
{
	ObsSource *src = idx->src;
	BuildCtx ctx = { 0 };
	GThread *helpers[16];
	guint n_helpers = 0;
	guint n_threads;
	guint8 *buf;
	guint64 count = 0;
	guint64 line_start = src->bom_len;
	guint64 max_len = 0;
	gboolean truncated = FALSE;
	gint pub = 0;
	guint i;

	if (g_atomic_int_get (&idx->complete))
	{
		return;
	}

	ctx.idx = idx;
	ctx.cancellable = cancellable;
	ctx.n_blocks = (gint) ((src->size + OBS_CHECKPOINT_INTERVAL - 1) / OBS_CHECKPOINT_INTERVAL);
	ctx.st = g_new0 (BlockStat, ctx.n_blocks);
	g_mutex_init (&ctx.m);
	g_cond_init (&ctx.cond);
	buf = g_malloc (OBS_CHECKPOINT_INTERVAL + 1);

	/* Helpers only pay off beyond a few blocks. */
	n_threads = ctx.n_blocks >= 8 ? MIN (obs_large_threads (), (guint) ctx.n_blocks / 4) : 1;
	for (i = 1; i < n_threads && n_helpers < G_N_ELEMENTS (helpers); i++)
	{
		GThread *t = g_thread_try_new ("obs-index", build_worker, &ctx, NULL);

		if (t == NULL)
		{
			break;
		}
		helpers[n_helpers++] = t;
	}

	while (pub < ctx.n_blocks)
	{
		gint k;

		if (g_cancellable_is_cancelled (cancellable))
		{
			break;
		}

		/* Work on a block when there is one left, else wait for the next
		 * one to publish.
		 */
		k = g_atomic_int_get (&ctx.stop) ? ctx.n_blocks : g_atomic_int_add (&ctx.next, 1);
		if (k < ctx.n_blocks)
		{
			scan_block (idx, k, buf, &ctx.st[k]);
			g_atomic_int_set (&ctx.st[k].done, 1);
		}
		else
		{
			g_mutex_lock (&ctx.m);
			while (!g_atomic_int_get (&ctx.st[pub].done) && !g_cancellable_is_cancelled (cancellable))
			{
				/* bounded wait: cancellation does not signal the cond */
				g_cond_wait_until (&ctx.cond, &ctx.m, g_get_monotonic_time () + 20 * G_TIME_SPAN_MILLISECOND);
			}
			g_mutex_unlock (&ctx.m);
		}

		while (pub < ctx.n_blocks && g_atomic_int_get (&ctx.st[pub].done))
		{
			BlockStat *st = &ctx.st[pub];
			guint64 off = (guint64) pub * OBS_CHECKPOINT_INTERVAL;
			guint64 expect = MIN (OBS_CHECKPOINT_INTERVAL, src->size - off);

			if (st->count > 0)
			{
				max_len = MAX (max_len, st->first_start - line_start);
				max_len = MAX (max_len, st->inner_max);
				line_start = st->last_after;
				count += st->count;
			}

			/* The current (unterminated) line also counts, so that byte
			 * addressing can be selected before the scan completes.
			 */
			if (off + st->len >= line_start && off + st->len - line_start > max_len)
			{
				max_len = off + st->len - line_start;
			}

			g_mutex_lock (&idx->lock);
			idx->indexed_bytes = off + st->len;
			idx->newlines_so_far = count;
			idx->max_line_len = max_len;
			g_mutex_unlock (&idx->lock);

			if (pub + 1 < idx->n_cp_alloc && off + OBS_CHECKPOINT_INTERVAL < src->size)
			{
				idx->cp[pub + 1].byte_off = off + OBS_CHECKPOINT_INTERVAL;
				idx->cp[pub + 1].line_no = count;
				g_atomic_int_set (&idx->n_cp, pub + 2);
			}

			if (progress != NULL)
			{
				progress (off + st->len, src->size, user_data);
			}

			pub++;
			if (st->len < expect)
			{
				truncated = TRUE;
				break;
			}
		}

		if (truncated)
		{
			break;
		}
	}

	g_atomic_int_set (&ctx.stop, 1);
	for (i = 0; i < n_helpers; i++)
	{
		g_thread_join (helpers[i]);
	}
	g_cond_clear (&ctx.cond);
	g_mutex_clear (&ctx.m);
	g_free (ctx.st);
	g_free (buf);

	if (pub == ctx.n_blocks && !truncated && !g_cancellable_is_cancelled (cancellable))
	{
		g_atomic_int_set (&idx->complete, 1);
	}
}

gboolean
obs_line_index_is_complete (ObsLineIndex *idx)
{
	return g_atomic_int_get (&idx->complete) != 0;
}

guint64
obs_line_index_get_indexed_bytes (ObsLineIndex *idx)
{
	guint64 v;

	if (obs_line_index_is_complete (idx))
	{
		return idx->src->size;
	}
	g_mutex_lock (&idx->lock);
	v = idx->indexed_bytes;
	g_mutex_unlock (&idx->lock);
	return v;
}

guint64
obs_line_index_get_n_lines (ObsLineIndex *idx)
{
	guint64 v;

	g_mutex_lock (&idx->lock);
	v = idx->newlines_so_far;
	g_mutex_unlock (&idx->lock);
	return v + 1;
}

guint64
obs_line_index_estimate_n_lines (ObsLineIndex *idx)
{
	guint64 nl;
	guint64 done;

	if (obs_line_index_is_complete (idx))
	{
		return obs_line_index_get_n_lines (idx);
	}

	g_mutex_lock (&idx->lock);
	nl = idx->newlines_so_far;
	done = idx->indexed_bytes;
	g_mutex_unlock (&idx->lock);

	if (done == 0)
	{
		return 1;
	}

	return (guint64) ((long double) nl * (long double) idx->src->size / (long double) done) + 1;
}

guint64
obs_line_index_get_max_line_len (ObsLineIndex *idx)
{
	guint64 v;

	g_mutex_lock (&idx->lock);
	v = idx->max_line_len;
	g_mutex_unlock (&idx->lock);
	return v;
}

/* Finds the @need-th newline unit (1-based) at or after @start; scans at most
 * @limit bytes. Returns the offset just after it.
 */
static gboolean
scan_newlines (ObsSource *src,
               guint64    start,
               guint64    need,
               guint64    limit,
               guint64   *after)
{
	ObsEncoding enc = src->enc;
	guint unit = obs_encoding_unit (enc);
	gsize step = 4096;
	guint8 *buf = g_malloc (step + 1);
	guint64 off = start;
	guint64 end = (limit == G_MAXUINT64 || start + limit > src->size) ? src->size : start + limit;
	gboolean found = FALSE;
	NlIter it;
	gsize pos;

	/* Adaptive read size: most lookups end within a few KiB. */
	while (off < end && !found)
	{
		gsize chunk = (gsize) MIN ((guint64) step, end - off);
		gsize n = obs_source_read (src, off, buf, chunk + 1);
		gsize i = 0;

		if (n == 0)
		{
			break;
		}
		chunk = MIN (chunk, n);

		/* 8-bit encodings: skip whole 64-byte groups by popcount */
		if (unit == 1 && off >= src->bom_len)
		{
			while (i + 64 <= chunk)
			{
				guint pc = (guint) __builtin_popcountll (nl_mask64 (buf + i));

				if (pc >= need)
				{
					break;
				}
				need -= pc;
				i += 64;
			}
		}

		nl_iter_init (&it, buf + i, chunk - i);
		while (nl_iter_next (&it, &pos))
		{
			guint64 abs = off + i + pos;

			if (abs < src->bom_len || (unit != 1 && !is_newline_unit (enc, buf, off, n, abs)))
			{
				continue;
			}
			if (--need == 0)
			{
				*after = newline_unit_start (enc, abs) + unit;
				found = TRUE;
				break;
			}
		}
		off += chunk;
		if (step < SCAN_CHUNK)
		{
			step *= 2;
			buf = g_realloc (buf, step + 1);
		}
	}

	g_free (buf);
	return found;
}

gboolean
obs_line_index_line_to_offset (ObsLineIndex *idx,
                               guint64       line,
                               guint64      *offset)
{
	gint n;
	gint lo;
	gint hi;
	gboolean complete;
	guint64 limit;

	if (line == 0)
	{
		*offset = idx->src->bom_len;
		return TRUE;
	}

	complete = obs_line_index_is_complete (idx);
	if (complete && line >= obs_line_index_get_n_lines (idx))
	{
		return FALSE;
	}

	n = g_atomic_int_get (&idx->n_cp);

	/* Largest k with cp[k].line_no < line. cp[0].line_no == 0 < line. */
	lo = 0;
	hi = n - 1;
	while (lo < hi)
	{
		gint mid = lo + (hi - lo + 1) / 2;

		if (idx->cp[mid].line_no < line)
		{
			lo = mid;
		}
		else
		{
			hi = mid - 1;
		}
	}

	/* Bounded scan: inside one block when a later checkpoint exists. */
	if (lo + 1 < n)
	{
		limit = OBS_CHECKPOINT_INTERVAL;
	}
	else if (complete)
	{
		limit = G_MAXUINT64;
	}
	else
	{
		guint64 indexed = obs_line_index_get_indexed_bytes (idx);
		limit = indexed > idx->cp[lo].byte_off ? indexed - idx->cp[lo].byte_off : 0;
	}

	return scan_newlines (idx->src, idx->cp[lo].byte_off,
	                      line - idx->cp[lo].line_no, limit, offset);
}

static guint64
count_newlines (ObsSource *src,
                guint64    start,
                guint64    end)
{
	ObsEncoding enc = src->enc;
	gsize step = 4096;
	guint8 *buf = g_malloc (step + 1);
	guint64 off = start;
	guint64 count = 0;
	NlIter it;
	gsize pos;

	while (off < end)
	{
		gsize chunk = (gsize) MIN ((guint64) step, end - off);
		gsize n = obs_source_read (src, off, buf, chunk + 1);
		gsize i = 0;

		if (n == 0)
		{
			break;
		}
		chunk = MIN (chunk, n);

		if (obs_encoding_unit (enc) == 1 && off >= src->bom_len)
		{
			/* 8-bit encodings: every 0x0A is a newline */
			for (; i + 64 <= chunk; i += 64)
			{
				count += (guint64) __builtin_popcountll (nl_mask64 (buf + i));
			}
			for (; i < chunk; i++)
			{
				count += buf[i] == '\n';
			}
			off += chunk;
			if (step < SCAN_CHUNK)
			{
				step *= 2;
				buf = g_realloc (buf, step + 1);
			}
			continue;
		}

		nl_iter_init (&it, buf, chunk);
		while (nl_iter_next (&it, &pos))
		{
			guint64 abs = off + pos;

			if (abs < src->bom_len || !is_newline_unit (enc, buf, off, n, abs))
			{
				continue;
			}
			/* BE: the unit starts one byte before the 0x0A; it belongs
			 * to [start, end) only if it starts before end.
			 */
			if (newline_unit_start (enc, abs) < end)
			{
				count++;
			}
		}
		off += chunk;
		if (step < SCAN_CHUNK)
		{
			step *= 2;
			buf = g_realloc (buf, step + 1);
		}
	}

	g_free (buf);
	return count;
}

gboolean
obs_line_index_offset_to_line (ObsLineIndex *idx,
                               guint64       offset,
                               guint64      *line)
{
	gint n = g_atomic_int_get (&idx->n_cp);
	guint64 k = offset / OBS_CHECKPOINT_INTERVAL;

	if (offset > idx->src->size)
	{
		return FALSE;
	}
	if (k >= (guint64) n)
	{
		if (!obs_line_index_is_complete (idx))
		{
			return FALSE;
		}
		k = (guint64) (n - 1);
	}

	*line = idx->cp[k].line_no + count_newlines (idx->src, idx->cp[k].byte_off, offset);
	return TRUE;
}

gboolean
obs_line_end (ObsSource *src,
              guint64    start,
              guint64    max_scan,
              guint64   *end)
{
	guint64 after;

	if (start >= src->size)
	{
		*end = src->size;
		return TRUE;
	}

	if (scan_newlines (src, start, 1, max_scan, &after))
	{
		*end = after - obs_encoding_unit (src->enc);
		return TRUE;
	}

	if (max_scan == G_MAXUINT64 || start + max_scan >= src->size)
	{
		*end = src->size;
		return TRUE;
	}

	*end = start + max_scan;
	return FALSE;
}

/* ======================================================================== */
/* Search                                                                    */
/* ======================================================================== */

static void
ascii_fold (guint8 *p,
            gsize   len)
{
	gsize i;

	for (i = 0; i < len; i++)
	{
		p[i] = (guint8) g_ascii_tolower (p[i]);
	}
}

static gboolean
encode_needle (ObsSource    *src,
               const gchar  *needle_utf8,
               gboolean      fold,
               guint8      **out,
               gsize        *out_len)
{
	gsize len = strlen (needle_utf8);

	if (len == 0)
	{
		return FALSE;
	}

	if (src->enc == OBS_ENC_UTF8)
	{
		*out = (guint8 *) g_strndup (needle_utf8, len);
		*out_len = len;
	}
	else
	{
		gsize w = 0;
		gchar *c = g_convert (needle_utf8, (gssize) len,
		                      obs_encoding_to_charset (src->enc), "UTF-8",
		                      NULL, &w, NULL);
		if (c == NULL || w == 0)
		{
			g_free (c);
			return FALSE;
		}
		*out = (guint8 *) c;
		*out_len = w;
	}

	if (fold)
	{
		ascii_fold (*out, *out_len);
	}

	return TRUE;
}

static gboolean
aligned (ObsSource *src,
         guint64    pos)
{
	if (obs_encoding_unit (src->enc) == 2)
	{
		return ((pos - src->bom_len) % 2) == 0;
	}
	return TRUE;
}

/* ---- 1.6.0 (D-LAZY-7): SIMD candidate filter + parallel windows ---------- */

typedef struct
{
	const guint8 *needle;  /* folded when fold */
	gsize nlen;
	gboolean fold;
	guint8 f1, f2;         /* both cases of the first byte */
	guint8 l1, l2;         /* both cases of the last byte */
} Needle;

static void
needle_init (Needle       *nd,
             const guint8 *needle,
             gsize         nlen,
             gboolean      fold)
{
	nd->needle = needle;
	nd->nlen = nlen;
	nd->fold = fold;
	nd->f1 = needle[0];
	nd->l1 = needle[nlen - 1];
	nd->f2 = fold ? (guint8) g_ascii_toupper (nd->f1) : nd->f1;
	nd->l2 = fold ? (guint8) g_ascii_toupper (nd->l1) : nd->l1;
}

static inline gboolean
needle_eq (const Needle *nd,
           const guint8 *p)
{
	gsize i;

	if (!nd->fold)
	{
		return memcmp (p, nd->needle, nd->nlen) == 0;
	}
	for (i = 0; i < nd->nlen; i++)
	{
		if ((guint8) g_ascii_tolower (p[i]) != nd->needle[i])
		{
			return FALSE;
		}
	}
	return TRUE;
}

/* Candidate mask for the 64 start positions p[0..64): first and last needle
 * bytes match. Reads p[0 .. 64 + nlen - 1).
 */
static inline guint64
cand_mask64 (const Needle *nd,
             const guint8 *p)
{
#ifdef __SSE2__
	const __m128i f1 = _mm_set1_epi8 ((char) nd->f1), f2 = _mm_set1_epi8 ((char) nd->f2);
	const __m128i l1 = _mm_set1_epi8 ((char) nd->l1), l2 = _mm_set1_epi8 ((char) nd->l2);
	const guint8 *q = p + nd->nlen - 1;
	guint64 m = 0;
	guint j;

	for (j = 0; j < 64; j += 16)
	{
		__m128i a = _mm_loadu_si128 ((const __m128i *) (p + j));
		__m128i z = _mm_loadu_si128 ((const __m128i *) (q + j));
		__m128i e = _mm_and_si128 (_mm_or_si128 (_mm_cmpeq_epi8 (a, f1), _mm_cmpeq_epi8 (a, f2)),
		                           _mm_or_si128 (_mm_cmpeq_epi8 (z, l1), _mm_cmpeq_epi8 (z, l2)));

		m |= (guint64) (guint32) _mm_movemask_epi8 (e) << j;
	}
	return m;
#else
	const guint8 *q = p + nd->nlen - 1;
	guint64 m = 0;
	guint j;

	for (j = 0; j < 64; j++)
	{
		m |= (guint64) ((p[j] == nd->f1 || p[j] == nd->f2) && (q[j] == nd->l1 || q[j] == nd->l2)) << j;
	}
	return m;
#endif
}

static inline gboolean
cand_at (const Needle *nd,
         const guint8 *p)
{
	return (p[0] == nd->f1 || p[0] == nd->f2) &&
	       (p[nd->nlen - 1] == nd->l1 || p[nd->nlen - 1] == nd->l2) &&
	       needle_eq (nd, p);
}

/* First (or last, @backward) start position s in [0, n_starts) of a match
 * in buf, buf holding at least n_starts + nlen - 1 bytes, such that
 * base + s is aligned. Returns -1 if none.
 */
static gssize
find_in (ObsSource    *src,
         const Needle *nd,
         const guint8 *buf,
         gsize         n_starts,
         guint64       base,
         gboolean      backward)
{
	gsize groups = n_starts / 64;
	gsize g;
	gsize s;

	if (!backward)
	{
		for (g = 0; g < groups; g++)
		{
			guint64 m = cand_mask64 (nd, buf + g * 64);

			while (m != 0)
			{
				s = g * 64 + (gsize) __builtin_ctzll (m);
				m &= m - 1;
				if (needle_eq (nd, buf + s) && aligned (src, base + s))
				{
					return (gssize) s;
				}
			}
		}
		for (s = groups * 64; s < n_starts; s++)
		{
			if (cand_at (nd, buf + s) && aligned (src, base + s))
			{
				return (gssize) s;
			}
		}
		return -1;
	}

	for (s = n_starts; s > groups * 64; s--)
	{
		if (cand_at (nd, buf + s - 1) && aligned (src, base + s - 1))
		{
			return (gssize) (s - 1);
		}
	}
	for (g = groups; g > 0; g--)
	{
		guint64 m = cand_mask64 (nd, buf + (g - 1) * 64);

		while (m != 0)
		{
			guint b = 63 - (guint) __builtin_clzll (m);

			s = (g - 1) * 64 + b;
			m &= ~((guint64) 1 << b);
			if (needle_eq (nd, buf + s) && aligned (src, base + s))
			{
				return (gssize) s;
			}
		}
	}
	return -1;
}

#define SEARCH_SUB ((gsize) 1 << 20)

typedef struct
{
	ObsSource *src;
	const Needle *nd;
	guint64 a, b;        /* start positions [a, b) */
	gint *abort_before;  /* forward: a segment ahead found a match; backward: one behind */
	guint64 hit;
	gboolean backward;
	gint seg;
	gboolean found;
} SearchSeg;

/* Searches the starts [a, b) in sub-windows of SEARCH_SUB, nearest first. */
static gpointer
search_seg (gpointer data)
{
	SearchSeg *sg = data;
	guint8 *buf = g_malloc (SEARCH_SUB + sg->nd->nlen);
	guint64 lo = sg->a, hi = sg->b;

	while (lo < hi)
	{
		guint64 w0 = sg->backward ? (hi - lo > SEARCH_SUB ? hi - SEARCH_SUB : lo) : lo;
		guint64 w1 = sg->backward ? hi : MIN (hi, lo + SEARCH_SUB);
		gsize want = (gsize) MIN ((w1 - w0) + sg->nd->nlen - 1, sg->src->size - w0);
		gsize n = obs_source_read (sg->src, w0, buf, want);
		gssize s;

		if (n < sg->nd->nlen)
		{
			break;
		}
		s = find_in (sg->src, sg->nd, buf, MIN ((gsize) (w1 - w0), n - sg->nd->nlen + 1), w0, sg->backward);
		if (s >= 0)
		{
			sg->hit = w0 + (guint64) s;
			sg->found = TRUE;
			if (sg->abort_before != NULL)
			{
				/* segments farther away than this one can stop */
				gint cur;

				do
				{
					cur = g_atomic_int_get (sg->abort_before);
				}
				while ((sg->backward ? sg->seg > cur : sg->seg < cur) &&
				       !g_atomic_int_compare_and_exchange (sg->abort_before, cur, sg->seg));
			}
			break;
		}
		if (sg->abort_before != NULL &&
		    (sg->backward ? g_atomic_int_get (sg->abort_before) > sg->seg
		                  : g_atomic_int_get (sg->abort_before) < sg->seg))
		{
			break;
		}
		if (sg->backward)
		{
			hi = w0;
		}
		else
		{
			lo = w1;
		}
	}

	g_free (buf);
	return NULL;
}

/* Starts [a, b), split over the worker threads when it is large. */
static gboolean
search_window (ObsSource    *src,
               const Needle *nd,
               guint64       a,
               guint64       b,
               gboolean      backward,
               guint64      *hit)
{
	guint nt = obs_large_threads ();
	SearchSeg seg[16];
	GThread *th[16] = { NULL };
	gint abort_mark;
	guint64 span = b - a;
	guint64 per;
	guint i;

	if (nt > 1 && span >= (guint64) 2 * SEARCH_SUB * 2)
	{
		nt = (guint) MIN ((guint64) nt, span / (2 * SEARCH_SUB));
	}
	else
	{
		nt = 1;
	}
	per = (span + nt - 1) / nt;
	abort_mark = backward ? -1 : (gint) nt;

	for (i = 0; i < nt; i++)
	{
		seg[i] = (SearchSeg) { src, nd, a + i * per, MIN (b, a + (i + 1) * per),
		                       nt > 1 ? &abort_mark : NULL, 0, backward, (gint) i, FALSE };
	}
	for (i = 1; i < nt; i++)
	{
		th[i] = g_thread_try_new ("obs-search", search_seg, &seg[i], NULL);
		if (th[i] == NULL)
		{
			search_seg (&seg[i]);
		}
	}
	search_seg (&seg[0]);
	for (i = 1; i < nt; i++)
	{
		if (th[i] != NULL)
		{
			g_thread_join (th[i]);
		}
	}

	for (i = 0; i < nt; i++)
	{
		guint k = backward ? nt - 1 - i : i;

		if (seg[k].found)
		{
			*hit = seg[k].hit;
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
obs_search (ObsSource    *src,
            const gchar  *needle_utf8,
            guint64       from,
            gboolean      backward,
            gboolean      case_insensitive,
            GCancellable *cancellable,
            guint64      *match_off,
            guint64      *match_len)
{
	gboolean fold = case_insensitive && src->enc != OBS_ENC_UTF16LE && src->enc != OBS_ENC_UTF16BE;
	guint8 *needle = NULL;
	gsize nlen = 0;
	gboolean found = FALSE;
	guint64 begin = src->bom_len;
	guint64 hit = 0;
	Needle nd;

	if (!encode_needle (src, needle_utf8, fold, &needle, &nlen))
	{
		return FALSE;
	}
	if (nlen > src->size)
	{
		g_free (needle);
		return FALSE;
	}
	needle_init (&nd, needle, nlen, fold);

	if (!backward)
	{
		/* Match starts in [pos, last]; adaptive window: consecutive
		 * matches are usually close, so the cost per match stays small;
		 * far matches grow the window up to SEARCH_CHUNK.
		 */
		guint64 pos = MAX (from, begin);
		guint64 last = src->size - nlen + 1;   /* exclusive bound of starts */
		guint64 step = 65536;

		while (pos < last && !found)
		{
			guint64 w1 = MIN (last, pos + step);

			found = search_window (src, &nd, pos, w1, FALSE, &hit);
			pos = w1;
			step = MIN (step * 2, (guint64) SEARCH_CHUNK);
			if (g_cancellable_is_cancelled (cancellable))
			{
				break;
			}
		}
	}
	else
	{
		/* Last match with start < from. Windows walk backwards. */
		guint64 end = MIN (MIN (from, src->size), src->size - nlen + 1);
		guint64 step = 65536;

		while (end > begin && !found)
		{
			guint64 w0 = end > begin + step ? end - step : begin;

			found = search_window (src, &nd, w0, end, TRUE, &hit);
			end = w0;
			step = MIN (step * 2, (guint64) SEARCH_CHUNK);
			if (g_cancellable_is_cancelled (cancellable))
			{
				break;
			}
		}
	}

	if (found)
	{
		*match_off = hit;
		*match_len = nlen;
	}
	g_free (needle);
	return found;
}

/* ======================================================================== */
/* Piece table                                                               */
/* ======================================================================== */

#define PT_BLOCK_MAX 256
#define PT_ORIG_PIECE_MAX ((guint64) 1 << 30)

typedef struct
{
	guint n;
	guint64 bytes;
	ObsPiece p[PT_BLOCK_MAX];
} PtBlock;

typedef enum
{
	EDIT_INSERT,
	EDIT_DELETE
} EditKind;

typedef struct
{
	EditKind kind;
	guint64 pos;
	guint64 len;
	guint n;
	ObsPiece *pieces;
} PtEdit;

struct _ObsPieceTable
{
	ObsSource *orig;
	GPtrArray *blocks;
	guint64 length;
	guint n_pieces;

	int add_fd;
	GByteArray *add_mem;
	guint64 add_len;

	GArray *undo;
	GArray *redo;
};

static void
edit_clear (gpointer p)
{
	PtEdit *e = p;
	g_free (e->pieces);
}

static void
block_recount (PtBlock *b)
{
	guint i;

	b->bytes = 0;
	for (i = 0; i < b->n; i++)
	{
		b->bytes += b->p[i].len;
	}
}

static int
open_add_file (const gchar *dir)
{
	int fd;
	gchar *tmpl;

#ifdef O_TMPFILE
	fd = open (dir, O_TMPFILE | O_RDWR | O_CLOEXEC | O_EXCL, 0600);
	if (fd >= 0)
	{
		return fd;
	}
#endif

	tmpl = g_build_filename (dir, ".obs-add-XXXXXX", NULL);
	fd = g_mkstemp_full (tmpl, O_RDWR | O_CLOEXEC, 0600);
	if (fd >= 0)
	{
		g_unlink (tmpl);
	}
	g_free (tmpl);
	return fd;
}

ObsPieceTable *
obs_piece_table_new (ObsSource    *orig,
                     const gchar  *add_dir,
                     GError      **error)
{
	ObsPieceTable *pt = g_new0 (ObsPieceTable, 1);
	PtBlock *b = g_new0 (PtBlock, 1);
	guint64 off;

	pt->orig = obs_source_ref (orig);
	pt->blocks = g_ptr_array_new_with_free_func (g_free);
	g_ptr_array_add (pt->blocks, b);
	pt->add_fd = -1;
	pt->undo = g_array_new (FALSE, FALSE, sizeof (PtEdit));
	pt->redo = g_array_new (FALSE, FALSE, sizeof (PtEdit));
	g_array_set_clear_func (pt->undo, edit_clear);
	g_array_set_clear_func (pt->redo, edit_clear);

	if (add_dir != NULL)
	{
		pt->add_fd = open_add_file (add_dir);
		if (pt->add_fd < 0)
		{
			int errsv = errno;
			g_set_error (error, OBS_ERROR, OBS_ERROR_IO,
			             "add buffer: %s", g_strerror (errsv));
			obs_piece_table_free (pt);
			return NULL;
		}
	}
	else
	{
		pt->add_mem = g_byte_array_new ();
	}

	/* Piece lengths are 32-bit: split the original into 1 GiB pieces. */
	for (off = 0; off < orig->size; off += PT_ORIG_PIECE_MAX)
	{
		ObsPiece pc;

		pc.off = off;
		pc.len = (guint32) MIN (PT_ORIG_PIECE_MAX, orig->size - off);
		pc.src = OBS_PIECE_ORIG;

		if (b->n == PT_BLOCK_MAX)
		{
			b = g_new0 (PtBlock, 1);
			g_ptr_array_add (pt->blocks, b);
		}
		b->p[b->n++] = pc;
		b->bytes += pc.len;
		pt->n_pieces++;
	}
	pt->length = orig->size;

	return pt;
}

void
obs_piece_table_free (ObsPieceTable *pt)
{
	if (pt == NULL)
	{
		return;
	}
	if (pt->add_fd >= 0)
	{
		close (pt->add_fd);
	}
	if (pt->add_mem != NULL)
	{
		g_byte_array_unref (pt->add_mem);
	}
	g_array_unref (pt->undo);
	g_array_unref (pt->redo);
	g_ptr_array_unref (pt->blocks);
	obs_source_unref (pt->orig);
	g_free (pt);
}

guint64 obs_piece_table_get_length (ObsPieceTable *pt) { return pt->length; }
guint obs_piece_table_get_n_pieces (ObsPieceTable *pt) { return pt->n_pieces; }

/* Locates @pos: block @bi, piece @pi, offset @o inside the piece. For
 * pos == length: last block, pi == n, o == 0.
 */
static void
locate (ObsPieceTable *pt,
        guint64        pos,
        guint         *bi,
        guint         *pi,
        guint64       *o)
{
	guint b;

	for (b = 0; b < pt->blocks->len; b++)
	{
		PtBlock *blk = g_ptr_array_index (pt->blocks, b);
		guint i;

		if (pos >= blk->bytes && b + 1 < pt->blocks->len)
		{
			pos -= blk->bytes;
			continue;
		}

		for (i = 0; i < blk->n; i++)
		{
			if (pos < blk->p[i].len)
			{
				*bi = b;
				*pi = i;
				*o = pos;
				return;
			}
			pos -= blk->p[i].len;
		}

		*bi = b;
		*pi = blk->n;
		*o = 0;
		return;
	}

	g_assert_not_reached ();
}

/* Inserts @pc before index @pi of block @bi. Updates @bi/@pi to the
 * position of the inserted piece.
 */
static void
block_insert (ObsPieceTable *pt,
              guint         *bi,
              guint         *pi,
              ObsPiece       pc)
{
	PtBlock *b = g_ptr_array_index (pt->blocks, *bi);

	if (b->n == PT_BLOCK_MAX)
	{
		PtBlock *nb = g_new0 (PtBlock, 1);
		guint half = PT_BLOCK_MAX / 2;

		memcpy (nb->p, b->p + half, (PT_BLOCK_MAX - half) * sizeof (ObsPiece));
		nb->n = PT_BLOCK_MAX - half;
		b->n = half;
		block_recount (b);
		block_recount (nb);
		g_ptr_array_insert (pt->blocks, (gint) (*bi + 1), nb);

		if (*pi > half)
		{
			*bi += 1;
			*pi -= half;
			b = nb;
		}
	}

	memmove (b->p + *pi + 1, b->p + *pi, (b->n - *pi) * sizeof (ObsPiece));
	b->p[*pi] = pc;
	b->n++;
	b->bytes += pc.len;
	pt->n_pieces++;
}

/* Ensures a piece boundary at @pos; returns the location of the piece that
 * starts at @pos (or the end position).
 */
static void
split_at (ObsPieceTable *pt,
          guint64        pos,
          guint         *bi,
          guint         *pi)
{
	guint64 o;
	PtBlock *b;
	ObsPiece right;

	locate (pt, pos, bi, pi, &o);
	if (o == 0)
	{
		return;
	}

	b = g_ptr_array_index (pt->blocks, *bi);
	right = b->p[*pi];
	right.off += o;
	right.len -= (guint32) o;
	b->p[*pi].len = (guint32) o;
	b->bytes -= right.len;

	*pi += 1;
	block_insert (pt, bi, pi, right);
}

static void
insert_pieces (ObsPieceTable  *pt,
               guint64         pos,
               const ObsPiece *pieces,
               guint           n)
{
	guint bi;
	guint pi;
	guint k;

	split_at (pt, pos, &bi, &pi);

	for (k = 0; k < n; k++)
	{
		if (pieces[k].len == 0)
		{
			continue;
		}
		block_insert (pt, &bi, &pi, pieces[k]);
		pt->length += pieces[k].len;
		pi++;
	}
}

static void
delete_range (ObsPieceTable *pt,
              guint64        pos,
              guint64        len,
              GArray        *removed)
{
	guint bi;
	guint pi;
	guint dummy_b;
	guint dummy_p;
	guint64 left = len;

	if (len == 0)
	{
		return;
	}

	split_at (pt, pos + len, &dummy_b, &dummy_p);
	split_at (pt, pos, &bi, &pi);

	while (left > 0)
	{
		PtBlock *b = g_ptr_array_index (pt->blocks, bi);

		if (pi >= b->n)
		{
			bi++;
			pi = 0;
			g_assert (bi < pt->blocks->len);
			continue;
		}

		g_assert (b->p[pi].len <= left);

		if (removed != NULL)
		{
			g_array_append_val (removed, b->p[pi]);
		}

		left -= b->p[pi].len;
		pt->length -= b->p[pi].len;
		b->bytes -= b->p[pi].len;
		memmove (b->p + pi, b->p + pi + 1, (b->n - pi - 1) * sizeof (ObsPiece));
		b->n--;
		pt->n_pieces--;

		if (b->n == 0 && pt->blocks->len > 1)
		{
			g_ptr_array_remove_index (pt->blocks, bi);
			pi = 0;
			if (bi >= pt->blocks->len)
			{
				g_assert (left == 0);
				break;
			}
		}
	}
}

static gboolean
add_append (ObsPieceTable  *pt,
            const guint8   *data,
            gsize           len,
            GError        **error)
{
	if (pt->add_fd >= 0)
	{
		gsize done = 0;

		while (done < len)
		{
			ssize_t w = pwrite (pt->add_fd, data + done, len - done,
			                    (off_t) (pt->add_len + done));
			if (w < 0)
			{
				int errsv = errno;

				if (errsv == EINTR)
				{
					continue;
				}
				g_set_error (error, OBS_ERROR, OBS_ERROR_IO,
				             "add buffer: %s", g_strerror (errsv));
				return FALSE;
			}
			done += (gsize) w;
		}
	}
	else
	{
		g_byte_array_append (pt->add_mem, data, (guint) len);
	}

	pt->add_len += len;
	return TRUE;
}

static void
push_edit (GArray  *stack,
           EditKind kind,
           guint64  pos,
           guint64  len,
           ObsPiece *pieces,
           guint    n)
{
	PtEdit e;

	e.kind = kind;
	e.pos = pos;
	e.len = len;
	e.n = n;
	e.pieces = pieces;
	g_array_append_val (stack, e);
}

gboolean
obs_piece_table_insert (ObsPieceTable  *pt,
                        guint64         pos,
                        const guint8   *data,
                        gsize           len,
                        GError        **error)
{
	ObsPiece pc;

	g_return_val_if_fail (pos <= pt->length, FALSE);

	if (len == 0)
	{
		return TRUE;
	}
	if (len > G_MAXUINT32)
	{
		g_set_error_literal (error, OBS_ERROR, OBS_ERROR_INVALID, "insertion too large");
		return FALSE;
	}

	pc.off = pt->add_len;
	pc.len = (guint32) len;
	pc.src = OBS_PIECE_ADD;

	if (!add_append (pt, data, len, error))
	{
		return FALSE;
	}

	insert_pieces (pt, pos, &pc, 1);

	g_array_set_size (pt->redo, 0);
	push_edit (pt->undo, EDIT_INSERT, pos, len, g_memdup2 (&pc, sizeof pc), 1);
	return TRUE;
}

gboolean
obs_piece_table_delete (ObsPieceTable *pt,
                        guint64        pos,
                        guint64        len)
{
	GArray *removed;
	guint n;

	if (pos > pt->length || len > pt->length - pos)
	{
		return FALSE;
	}
	if (len == 0)
	{
		return TRUE;
	}

	removed = g_array_new (FALSE, FALSE, sizeof (ObsPiece));
	delete_range (pt, pos, len, removed);
	n = removed->len;

	g_array_set_size (pt->redo, 0);
	push_edit (pt->undo, EDIT_DELETE, pos, len,
	           (ObsPiece *) g_array_free (removed, FALSE), n);
	return TRUE;
}

static void
apply_inverse (ObsPieceTable *pt,
               PtEdit        *e)
{
	if (e->kind == EDIT_INSERT)
	{
		delete_range (pt, e->pos, e->len, NULL);
	}
	else
	{
		insert_pieces (pt, e->pos, e->pieces, e->n);
	}
}

static void
apply_forward (ObsPieceTable *pt,
               PtEdit        *e)
{
	if (e->kind == EDIT_INSERT)
	{
		insert_pieces (pt, e->pos, e->pieces, e->n);
	}
	else
	{
		delete_range (pt, e->pos, e->len, NULL);
	}
}

gboolean obs_piece_table_can_undo (ObsPieceTable *pt) { return pt->undo->len > 0; }
gboolean obs_piece_table_can_redo (ObsPieceTable *pt) { return pt->redo->len > 0; }

static void
move_top (GArray *from,
          GArray *to)
{
	PtEdit e = g_array_index (from, PtEdit, from->len - 1);

	g_array_append_val (to, e);
	/* Remove without running the clear func: ownership moved. */
	from->len--;
}

gboolean
obs_piece_table_undo (ObsPieceTable *pt)
{
	if (pt->undo->len == 0)
	{
		return FALSE;
	}
	apply_inverse (pt, &g_array_index (pt->undo, PtEdit, pt->undo->len - 1));
	move_top (pt->undo, pt->redo);
	return TRUE;
}

gboolean
obs_piece_table_redo (ObsPieceTable *pt)
{
	if (pt->redo->len == 0)
	{
		return FALSE;
	}
	apply_forward (pt, &g_array_index (pt->redo, PtEdit, pt->redo->len - 1));
	move_top (pt->redo, pt->undo);
	return TRUE;
}

static gsize
read_piece (ObsPieceTable  *pt,
            const ObsPiece *pc,
            guint64         o,
            guint8         *buf,
            gsize           len)
{
	guint64 avail = pc->len - o;

	if (len > avail)
	{
		len = (gsize) avail;
	}

	if (pc->src == OBS_PIECE_ORIG)
	{
		return obs_source_read (pt->orig, pc->off + o, buf, len);
	}

	if (pt->add_fd >= 0)
	{
		gsize done = 0;

		while (done < len)
		{
			ssize_t r = pread (pt->add_fd, buf + done, len - done,
			                   (off_t) (pc->off + o + done));
			if (r < 0 && errno == EINTR)
			{
				continue;
			}
			if (r <= 0)
			{
				break;
			}
			done += (gsize) r;
		}
		return done;
	}

	memcpy (buf, pt->add_mem->data + pc->off + o, len);
	return len;
}

gsize
obs_piece_table_read (ObsPieceTable *pt,
                      guint64        pos,
                      guint8        *buf,
                      gsize          len)
{
	guint bi;
	guint pi;
	guint64 o;
	gsize done = 0;

	if (pos >= pt->length || len == 0)
	{
		return 0;
	}
	if (len > pt->length - pos)
	{
		len = (gsize) (pt->length - pos);
	}

	locate (pt, pos, &bi, &pi, &o);

	while (done < len && bi < pt->blocks->len)
	{
		PtBlock *b = g_ptr_array_index (pt->blocks, bi);

		if (pi >= b->n)
		{
			bi++;
			pi = 0;
			continue;
		}

		{
			gsize r = read_piece (pt, &b->p[pi], o, buf + done, len - done);

			if (r == 0)
			{
				break;
			}
			done += r;
		}
		o = 0;
		pi++;
	}

	return done;
}

static gboolean
write_all (int           fd,
           const guint8 *data,
           gsize         len)
{
	gsize done = 0;

	while (done < len)
	{
		ssize_t w = write (fd, data + done, len - done);

		if (w < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			return FALSE;
		}
		done += (gsize) w;
	}
	return TRUE;
}

gboolean
obs_piece_table_save_atomic (ObsPieceTable  *pt,
                             const gchar    *target_path,
                             GError        **error)
{
	gchar *real_target = NULL;
	gchar *dir = NULL;
	gchar *base = NULL;
	gchar *tmp = NULL;
	guint8 *buf = NULL;
	struct stat st;
	gboolean have_st;
	guint64 pos = 0;
	int fd = -1;
	int dfd;
	gboolean ok = FALSE;
	int errsv = 0;

	/* Write through a symlink to its target, as GIO does. */
	real_target = g_file_test (target_path, G_FILE_TEST_IS_SYMLINK)
		? realpath (target_path, NULL) : NULL;
	if (real_target == NULL)
	{
		real_target = g_strdup (target_path);
	}

	have_st = stat (real_target, &st) == 0;
	dir = g_path_get_dirname (real_target);
	base = g_path_get_basename (real_target);
	tmp = g_strdup_printf ("%s/.%s.obs-save-XXXXXX", dir, base);

	fd = g_mkstemp_full (tmp, O_RDWR | O_CLOEXEC, 0600);
	if (fd < 0)
	{
		errsv = errno;
		goto out;
	}

	buf = g_malloc (SCAN_CHUNK);
	while (pos < pt->length)
	{
		gsize n = obs_piece_table_read (pt, pos, buf, SCAN_CHUNK);

		if (n == 0 || !write_all (fd, buf, n))
		{
			errsv = n == 0 ? EIO : errno;
			goto out;
		}
		pos += n;
	}

	if (fsync (fd) != 0)
	{
		errsv = errno;
		goto out;
	}

	if (have_st)
	{
		if (fchmod (fd, st.st_mode & 07777) != 0)
		{
			errsv = errno;
			goto out;
		}
		if ((st.st_uid != geteuid () || st.st_gid != getegid ()) &&
		    fchown (fd, st.st_uid, st.st_gid) != 0 && errno != EPERM)
		{
			errsv = errno;
			goto out;
		}
	}

	if (close (fd) != 0)
	{
		fd = -1;
		errsv = errno;
		goto out;
	}
	fd = -1;

	if (rename (tmp, real_target) != 0)
	{
		errsv = errno;
		goto out;
	}

	dfd = open (dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dfd >= 0)
	{
		(void) fsync (dfd);
		close (dfd);
	}

	ok = TRUE;

out:
	if (!ok)
	{
		if (fd >= 0)
		{
			close (fd);
		}
		if (tmp != NULL)
		{
			g_unlink (tmp);
		}
		g_set_error (error, OBS_ERROR, OBS_ERROR_IO, "save: %s", g_strerror (errsv));
	}

	g_free (buf);
	g_free (tmp);
	g_free (base);
	g_free (dir);
	g_free (real_target);
	return ok;
}
