/* Private worker policy, also used by the scheduler replay. LGPL-2.1-or-later. */
#ifndef WA_WORKER_WAIT_H
#define WA_WORKER_WAIT_H

/* Keep a quantum in reserve for mixer quantization and dispatch delay.
 * All callers bound lead by WA_LEAD; no wide division is needed on i686. */
static inline uint32_t wa_refill_wait(uint32_t lead, uint32_t rate) {
  uint32_t ms = lead > WA_QUANTUM ? (lead - WA_QUANTUM) * 1000u / rate : 0;
  return ms ? ms : 1;
}
#endif
