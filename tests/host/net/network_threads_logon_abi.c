/* fx-pointprint c24: the ABI view of struct ciuki_network_logon for network_threads_test.c. The CiukiOS ABI header redefines names of the host's <unistd.h>
 * (_SC_*), so the test reaches the record only through these helpers, compiled apart. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>

struct ciuki_network_logon;
struct ciuki_network_logon *lq_new(unsigned operation, uint32_t uid, uint32_t attempt, const char *user, const char *password, const char *controller)
{
    struct ciuki_network_logon *q = calloc(1, sizeof(*q));
    if (!q) abort();
    q->operation = operation; q->uid = uid; q->attempt_lo = attempt;
    if (user) strncpy(q->user, user, sizeof(q->user) - 1);
    if (password) strncpy(q->password, password, sizeof(q->password) - 1);
    if (controller) strncpy(q->controller, controller, sizeof(q->controller) - 1);
    return q;
}
unsigned lq_state(const struct ciuki_network_logon *q) { return q->state; }
int lq_password_blank(const struct ciuki_network_logon *q) { for (size_t i = 0; i < sizeof(q->password); i++) if (q->password[i]) return 0; return 1; }
unsigned lq_op_query(void) { return CIUKI_NETWORK_LOGON_QUERY; }
unsigned lq_op_cancel(void) { return CIUKI_NETWORK_LOGON_CANCEL; }
unsigned lq_state_validated(void) { return CIUKI_NETWORK_LOGON_VALIDATED; }
