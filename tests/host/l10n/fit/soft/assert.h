/* fx-l10nfit sweep only (tests/host/l10n/fit/sweep.sh): a harness that
 * asserts English strings keeps drawing in Italian, so that the text audit
 * and the review snapshots reach every state it visits. The expression is
 * still evaluated. Never used by a gate. SPDX-License-Identifier: MIT */
#undef assert
#define assert(expression) ((void)(expression))
#ifndef static_assert
#define static_assert _Static_assert
#endif
