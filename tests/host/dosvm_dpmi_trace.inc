/* Optional host-harness observation, never guest policy. Trace the startup
 * calls and their actual return frames, including asynchronous DOS calls
 * made by entry/INT 31h. GUEST_DPMI_TRACE=1; bounded to DPMI_DEPTH calls.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct dpmi_trace_call {
    const char *kind;
    uint16_t cs, ss;
    uint32_t ip, sp;
    unsigned clients;
    bool pm, entry;
} dpmi_trace_calls[DPMI_DEPTH];
static unsigned dpmi_trace_depth;
static int dpmi_trace_on = -1;

static void dpmi_trace_line(const char *direction, const char *kind)
{
    bool pm = frame_pm();
    printf("DPMIT %s %s mode=%s pc=%04x:%08x ax=%08x bx=%08x cx=%08x dx=%08x si=%08x di=%08x bp=%08x ds=%04x es=%04x ss:sp=%04x:%08x flags=%08x depth=%u clients=%u\n",
           direction, kind, pm ? "pm" : "v86", (uint16_t)cpu.tf.cs, cpu.tf.eip,
           cpu.tf.eax, cpu.tf.ebx, cpu.tf.ecx, cpu.tf.edx, cpu.tf.esi, cpu.tf.edi, cpu.tf.ebp,
           (uint16_t)(pm ? cpu.tf.ds : cpu.ds), (uint16_t)(pm ? cpu.tf.es : cpu.es),
           (uint16_t)cpu.tf.user_ss, cpu.tf.user_esp, cpu.tf.eflags, gv->dpmi.depth, gv->dpmi.clients);
}

static void dpmi_trace_before(const struct gcpu_event *ev)
{
    if (dpmi_trace_on < 0) dpmi_trace_on = getenv("GUEST_DPMI_TRACE") != NULL;
    if (!dpmi_trace_on || ev->vector != 13) return;
    bool pm = frame_pm();
    uint8_t op[2];
    if (dosvm_read(gv, dpmi_fault_linear(gv, &cpu), op, sizeof(op))) return;
    struct dpmi_trace_call c = {.cs = (uint16_t)cpu.tf.cs, .ss = (uint16_t)cpu.tf.user_ss,
        .ip = pm ? cpu.tf.eip + 2 : (uint16_t)(cpu.tf.eip + 2),
        .sp = cpu.tf.user_esp, .clients = gv->dpmi.clients, .pm = pm};
    uint16_t ax = (uint16_t)cpu.tf.eax;
    if (op[0] == 0xCD && op[1] == 0x31 && pm) c.kind = "int31";
    else if (op[0] == 0xCD && op[1] == 0x2F &&
             (ax == 0x1686 || ax == 0x1687 || ax == 0x168A || ax == 0x1600)) c.kind = "int2f";
    else if (!pm && c.cs == 0xF000 && cpu.tf.eip == DPMI_RM_ENTRY) {
        uint16_t ret[2];
        if (dosvm_read(gv, ((uint32_t)c.ss << 4) + (uint16_t)c.sp, ret, sizeof(ret))) return;
        c.kind = "entry"; c.entry = true; c.cs = ret[1]; c.ip = ret[0];
        c.sp = (uint16_t)(c.sp + 4);
    } else if (pm && c.cs == DPMI_HOST_CS && cpu.tf.eip == DPMI_PM_MSDOS) {
        struct v86_frame f = cpu;
        uint32_t cs;
        if (!dpmi_pop(gv, &f, &c.ip, dpmi_width(gv)) ||
            !dpmi_pop(gv, &f, &cs, dpmi_width(gv))) return;
        c.kind = "msdos"; c.cs = (uint16_t)cs; c.sp = f.tf.user_esp;
    } else return;
    dpmi_trace_line("in", c.kind);
    if (ax == 0x168A && pm) {
        char vendor[7]; uint32_t linear;
        if (dpmi_client_ptr(gv, &cpu, (uint16_t)cpu.tf.ds, cpu.tf.esi, sizeof(vendor), false, &linear) &&
            !dosvm_read(gv, linear, vendor, sizeof(vendor)) && !memcmp(vendor, "MS-DOS", sizeof(vendor)))
            puts("DPMIT vendor=MS-DOS");
    }
    if (dpmi_trace_depth < ARRAY_SIZE(dpmi_trace_calls)) dpmi_trace_calls[dpmi_trace_depth++] = c;
    else puts("DPMIT trace capacity exceeded");
}

static void dpmi_trace_after(void)
{
    if (dpmi_trace_on <= 0) return;
    bool pm = frame_pm();
    for (unsigned i = dpmi_trace_depth; i-- > 0;) {
        const struct dpmi_trace_call *c = &dpmi_trace_calls[i];
        bool returned = c->pm == pm && c->cs == (uint16_t)cpu.tf.cs && c->ip == cpu.tf.eip &&
            c->ss == (uint16_t)cpu.tf.user_ss && (pm ? c->sp == cpu.tf.user_esp : (uint16_t)c->sp == (uint16_t)cpu.tf.user_esp);
        if (c->entry && pm && gv->dpmi.clients == c->clients + 1 && !gv->dpmi.depth) {
            struct dpmi_seg cs;
            returned = dpmi_seg(gv, (uint16_t)cpu.tf.cs, &cs) && cs.base == (uint32_t)c->cs << 4 &&
                c->ip == cpu.tf.eip && (uint16_t)c->sp == (uint16_t)cpu.tf.user_esp;
        }
        if (!returned) continue;
        dpmi_trace_line("out", c->kind);
        dpmi_trace_depth = i;
        break;
    }
}
