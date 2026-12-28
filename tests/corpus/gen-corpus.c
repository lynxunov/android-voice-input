/* SPDX-License-Identifier: GPL-2.0-or-later
 * Deterministic performance corpus generator (see gen.sh).
 *   gen-corpus KIND SIZE_BYTES OUT [SEED]
 * KIND: mixed | lines (fixed short lines, SIZE = number of lines) |
 *       single (no newline) | crlf | utf16 (LE with BOM) | invalid-utf8
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t s;
static uint64_t rnd (void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }

static const char *words[] = { "lorem", "ipsum", "dolor", "sit", "amet", "consectetur",
	"adipiscing", "elit", "sed", "do", "eiusmod", "tempor", "incididunt", "ut", "labore",
	"et", "dolore", "magna", "aliqua", "caf\xc3\xa9", "na\xc3\xafve", "\xe2\x82\xac" "5", "{", "}", "0x1F", "==" };

int
main (int argc, char **argv)
{
	const char *kind;
	unsigned long long size;
	FILE *f;
	static char buf[1 << 20];
	size_t bl = 0;
	unsigned long long written = 0;
	unsigned long long lines = 0;

	if (argc < 4) { fprintf (stderr, "usage\n"); return 2; }
	kind = argv[1];
	size = strtoull (argv[2], NULL, 10);
	s = argc > 4 ? strtoull (argv[4], NULL, 10) : 0x0b51d1a417e5eedULL;
	f = fopen (argv[3], "wb");
	if (f == NULL) { perror ("fopen"); return 1; }

#define FLUSH() do { fwrite (buf, 1, bl, f); written += bl; bl = 0; } while (0)
#define PUT(c) do { buf[bl++] = (char) (c); if (bl == sizeof buf) FLUSH (); } while (0)

	if (strcmp (kind, "utf16") == 0) { PUT (0xFF); PUT (0xFE); }

	for (;;)
	{
		unsigned long long total = written + bl;

		if (strcmp (kind, "lines") == 0) { if (lines >= size) break; }
		else if (total >= size) break;

		if (strcmp (kind, "single") == 0)
		{
			const char *w = words[rnd () % (sizeof words / sizeof *words)];
			while (*w) PUT (*w++);
			PUT (' ');
			continue;
		}
		{
			/* mixed line lengths: mostly short, some long */
			unsigned r = (unsigned) (rnd () % 100);
			unsigned nw = r < 70 ? 1 + rnd () % 12 : r < 97 ? 12 + rnd () % 60 : 200 + rnd () % 2000;
			unsigned i;

			if (strcmp (kind, "lines") == 0) nw = 1 + rnd () % 6;
			for (i = 0; i < nw; i++)
			{
				const char *w = words[rnd () % (sizeof words / sizeof *words)];
				for (; *w; w++)
				{
					if (strcmp (kind, "utf16") == 0) { PUT (*w); PUT (0); }
					else PUT (*w);
				}
				if (strcmp (kind, "invalid-utf8") == 0 && rnd () % 50 == 0) { PUT (0xC3); PUT (0x28); PUT (0xFF); }
				if (strcmp (kind, "utf16") == 0) { PUT (' '); PUT (0); } else PUT (' ');
			}
			if (strcmp (kind, "crlf") == 0) PUT ('\r');
			if (strcmp (kind, "utf16") == 0) { PUT ('\n'); PUT (0); } else PUT ('\n');
			lines++;
		}
	}
	FLUSH ();
	fclose (f);
	printf ("%s %s bytes=%llu lines=%llu\n", kind, argv[3], written, lines);
	return 0;
}
