/* fx-nsheap: libnslog's filter parser under ASan/UBSan, built from the pinned
 * NetSurf 3.11 archive with the build host's flex and bison
 * (tests/host/netsurf/test_nslog_filter.py). NetSurf's nslog_init() parses
 * the built-in log filter before anything else at start-up; with flex 2.6.5
 * and later the unpatched nslog_filter_from_text() freed its scan buffer
 * twice there (patch 0070). Each call below must be free of heap errors,
 * and the parsed filters must keep their meaning. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nslog/nslog.h"

static int failures;

static void parse(const char *text, nslog_error want, const char *shown)
{
	nslog_filter_t *filter = NULL;
	nslog_error got = nslog_filter_from_text(text, &filter);
	if (got != want) {
		printf("FAIL \"%s\": error %d, expected %d\n", text, (int)got, (int)want);
		failures++;
	}
	if (want != NSLOG_NO_ERROR) {
		if (filter != NULL) {
			printf("FAIL \"%s\": filter returned with an error\n", text);
			failures++;
		}
		return;
	}
	if (filter == NULL) {
		printf("FAIL \"%s\": no filter\n", text);
		failures++;
		return;
	}
	char *round = nslog_filter_sprintf(filter);
	if (round == NULL || strcmp(round, shown) != 0) {
		printf("FAIL \"%s\": parsed as \"%s\", expected \"%s\"\n", text, round ? round : "(null)", shown);
		failures++;
	}
	free(round);
	nslog_filter_unref(filter);
}

int main(void)
{
	/* NetSurf's NETSURF_BUILTIN_LOG_FILTER and _VERBOSE_FILTER
	 * (Makefile.defaults), the log_filter/verbose_filter option defaults. */
	static const char builtin_log[] = "(level:WARNING || cat:jserrors)";
	static const char builtin_verbose[] = "(level:VERBOSE || cat:jserrors)";
	for (int round = 0; round < 64; round++) {
		parse(builtin_log, NSLOG_NO_ERROR, "(lvl:WARNING || cat:jserrors)");
		parse(builtin_verbose, NSLOG_NO_ERROR, "(lvl:VERBOSE || cat:jserrors)");
		parse("level:DEBUG", NSLOG_NO_ERROR, "lvl:DEBUG");
		parse("(cat:netsurf && !file:content/llcache.c)", NSLOG_NO_ERROR,
		      "(cat:netsurf && !file:content/llcache.c)");
		parse("(func:fetch_ciuki_poll ^ dir:frontends)", NSLOG_NO_ERROR,
		      "(func:fetch_ciuki_poll ^ dir:frontends)");
		/* Rejected input leaves the scanner the same way. */
		parse("(level:WARNING ||", NSLOG_PARSE_ERROR, NULL);
		parse("cat:", NSLOG_PARSE_ERROR, NULL);
		parse("", NSLOG_PARSE_ERROR, NULL);
	}
	/* The filter NetSurf installs keeps working after the parser's buffer
	 * is gone: its category pattern is the filter's own copy. */
	nslog_filter_t *active = NULL;
	if (nslog_filter_from_text(builtin_log, &active) != NSLOG_NO_ERROR ||
	    nslog_filter_set_active(active, NULL) != NSLOG_NO_ERROR) {
		printf("FAIL set active filter\n");
		failures++;
	}
	nslog_filter_unref(active);
	nslog_filter_set_active(NULL, NULL);
	nslog_cleanup();
	if (failures) {
		printf("FAIL nslog filter (%d)\n", failures);
		return 1;
	}
	printf("PASS nslog filter\n");
	return 0;
}
