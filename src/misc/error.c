#define _GNU_SOURCE
#include <error.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "stdio_impl.h"
#include "pthread_impl.h"
#include "lock.h"

void (*error_print_progname)(void) = 0;
unsigned int error_message_count = 0;
int error_one_per_line = 0;

/*
 * Lock stderr across the entire diagnostic line (with cancellation deferred)
 * so concurrent threads never interleave progname, file:line, message, and
 * errno description fragments.
 */
static void error_emit(int status, int errnum, const char *filename,
                       unsigned int linenum, int at_line,
                       const char *format, va_list ap)
{
	int cs;
	__pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);

	fflush(stdout);

	FILE *f = stderr;
	flockfile(f);
	int old_mode = f->mode;
	void *old_locale = f->locale;

	if (error_print_progname) {
		(*error_print_progname)();
	} else {
		fputs(program_invocation_name ? program_invocation_name : "", f);
		fputs(at_line ? ":" : ": ", f);
	}

	if (at_line) {
		if (filename)
			fprintf(f, "%s:%u: ", filename, linenum);
		else
			putc(' ', f);
	}

	if (format)
		vfprintf(f, format, ap);

	error_message_count++;

	if (errnum) {
		char errbuf[256];
		fprintf(f, ": %s", strerror_r(errnum, errbuf, sizeof errbuf));
	}

	putc('\n', f);
	fflush(f);

	f->mode = old_mode;
	f->locale = old_locale;
	funlockfile(f);

	__pthread_setcancelstate(cs, 0);

	if (status)
		exit(status);
}

void error(int status, int errnum, const char *format, ...)
{
	va_list ap;
	va_start(ap, format);
	error_emit(status, errnum, 0, 0, 0, format, ap);
	va_end(ap);
}

void error_at_line(int status, int errnum, const char *filename,
                   unsigned int linenum, const char *format, ...)
{
	if (error_one_per_line) {
		static volatile int dedup_lock[1];
		static const char *old_filename;
		static unsigned int old_linenum;
		int same;

		LOCK(dedup_lock);
		same = (old_linenum == linenum) &&
		       (old_filename == filename ||
		        (old_filename && filename && strcmp(old_filename, filename) == 0));
		if (!same) {
			old_filename = filename;
			old_linenum = linenum;
		}
		UNLOCK(dedup_lock);

		if (same)
			return;
	}

	va_list ap;
	va_start(ap, format);
	error_emit(status, errnum, filename, linenum, 1, format, ap);
	va_end(ap);
}
