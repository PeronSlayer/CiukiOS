/* fx-descent2 round 3: an MPU-401 status-poll loop retired in one exit.
 *
 * HMI SOS's mpu401.com (Descent, Descent II) waits for DSR at exit with
 * `L: in al,dx; and al,80h; jz X; loop L` (ECX = 3FFFFh) and delays its
 * start-up with `L: in al,dx; loop L` (ECX = FFFFh). With nothing at MIDI IN
 * every read answers the same byte, so the exit loop runs to its count:
 * 262,143 lean exits, 1.6-2.1 s on the T23 (docs/validation/fx-descent2.md).
 *
 * After a lean status read at an IN AL,DX of 331h, one pass of the loop is
 * executed on a scratch copy of the registers with fx-oplpoll's decoder in
 * its MPU mode (dosvm_opl_poll.inc: register forms, short and near Jcc,
 * LOOP; no memory load, no OUT, no other port). When the pass
 *  - returns to the same IN within DOSVM_OPL_POLL_GAP instructions,
 *  - executes exactly one LOOP/LOOPE/LOOPNE, taken, and no other
 *    instruction reads or writes its count (ECX or CX),
 *  - and arrives with every register, flag and EIP equal to those this
 *    exit's read started from, the count one lower,
 * then every later pass is the same pass (the same instructions on the same
 * values; the count only decides the LOOP, which stays taken while it is
 * above 1). The reads the device would answer the same way
 * (dosvm_mpu_status_poll) are retired at once: the count drops by their
 * number, nothing else changes, and the CPU executes the last pass natively.
 *
 * Exactness: AND/OR/XOR/TEST leave AF undefined (Intel SDM Vol. 2), and the
 * loop's own AND writes the flags every pass, so the scratch pass cannot
 * know AF. The CPU can: a run needs a witness, the previous exit, which was
 * this VM's very last one, at the same IN with the same answer, with every
 * register equal but the count, one higher, and equal arithmetic flags.
 * Then the native pass between the two exits executed the same instructions
 * on the same inputs (the count excepted, which only the LOOP reads), and
 * the AF it left in this exit's frame is the one each later pass leaves:
 * the committed flags are the CPU's own, never computed here.
 *
 * Interrupt boundaries: a run starts only where the exit could return lean
 * (opl_poll_quiet at this read's boundary; the caller's lean_after tests the
 * last), and only while IRQ 0 is masked at the virtual PIC: the PIT is the
 * one request source the retired ISA time drives. The others (keyboard,
 * mouse, SB DMA, network) follow wall time, which a run does not consume.
 *
 * Time: each retired read charges its ISA microsecond to the PIT (mpu_byte
 * charges every access the same way), so the guest's clock sees at least
 * the time the reads take on an ISA card and never less (fx-port61's rule).
 *
 * Bounded: at most DOSVM_MPU_POLL_MAX reads per exit (about 1 s of ISA
 * time); a longer or endless poll returns to the guest between runs.
 *
 * A deviation from Windows 9x, where a trapped port costs one VxD callback
 * per access (Install_IO_Handler), as fx-oplpoll records; the guest-visible
 * result (registers, flags, EIP, device state, PIT time, IRQ boundaries) is
 * that of the same reads one exit each.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DOSVM_MPU_POLL_MAX 0x100000u
static inline bool mpu_poll_count_reg(unsigned r, unsigned size)
{
    return size == 1 ? (r & 3u) == 1u : r == 1u;   /* CL/CH, CX/ECX */
}
/* d reads or writes the LOOP's count register (the LOOP itself excepted). */
static bool mpu_poll_uses_count(const struct opl_insn *d)
{
    switch (d->kind) {
    case OPLK_LOOP: return d->g == 0xE3;            /* JCXZ/JECXZ reads it */
    case OPLK_INC: case OPLK_DEC: case OPLK_MOV_RI: case OPLK_ALU_RI:
        return mpu_poll_count_reg(d->r1, d->size);
    case OPLK_MOV_RR: case OPLK_ALU_RR:
        return mpu_poll_count_reg(d->r1, d->size) || mpu_poll_count_reg(d->r2, d->size);
    default: return false;
    }
}
static inline uint32_t mpu_poll_exit_seq(const struct dosvm *v)
{
    return v->perf.exits[0] + v->perf.exits[1] + v->perf.exits[2] + v->perf.exits[3] + v->perf.exits[4];
}
/* The run at the boundary f (count c in ECX/CX), witnessed by the previous
 * exit's count prev. Returns the reads retired (f's count lowered by them). */
static uint32_t mpu_poll_run(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs, uint32_t site,
                             uint32_t entry_eax, uint32_t prev)
{
    if ((f->tf.eflags & V86_TF) || v->dpmi.dr7 || v->dpmi.return_steps || v->dpmi.return_step ||
        (v->frame_pm ? v->dpmi.shadow : v->monitor.shadow) || v->frame_pm != !!cs) return 0;
    if (!(v->monitor.pic[0].imr & 1u)) return 0;
    struct opl_poll p;
    p.v = v; p.cs = cs; p.ds_sel = (uint16_t)(cs ? f->tf.ds : f->ds); p.big = cs && cs->big; p.mpu = true;
    if (!opl_poll_window(&p, f)) return 0;
    p.cached = 0;
    p.r[0] = f->tf.eax; p.r[1] = f->tf.ecx; p.r[2] = f->tf.edx; p.r[3] = f->tf.ebx;
    p.r[4] = f->tf.user_esp; p.r[5] = f->tf.ebp; p.r[6] = f->tf.esi; p.r[7] = f->tf.edi;
    p.eip = f->tf.eip; p.flags = f->tf.eflags; p.undef = 0;
    unsigned loops = 0, size = 0, gap = 0, len = 0;
    uint16_t port = 0;
    int s;
    for (;;) {
        uint32_t at = p.eip;
        if ((s = opl_poll_step(&p, &port, &len)) != OPLP_DONE) break;
        const struct opl_insn *d = &p.cache[at & (OPLP_CACHE - 1u)];
        if (mpu_poll_uses_count(d) || ++gap > DOSVM_OPL_POLL_GAP) return 0;
        if (d->kind == OPLK_LOOP) {
            if (loops++) return 0;
            size = d->size;
        }
    }
    if (s != OPLP_IN || p.eip != site || loops != 1) return 0;
    uint32_t mask = size == 4 ? UINT32_MAX : 0xFFFFu, c = f->tf.ecx & mask;
    /* The LOOP stays taken for c-1 more passes (c of 0 would wrap). */
    if (c < 2 || ((p.r[1] ^ f->tf.ecx) & ~mask) || (p.r[1] & mask) != c - 1) return 0;
    /* The witness: one pass earlier, the same state. */
    if (((prev ^ f->tf.ecx) & ~mask) || ((prev - 1u) & mask) != c) return 0;
    /* The fixed point: back at the read with this exit's entry state. */
    if (p.r[0] != entry_eax || p.r[2] != f->tf.edx || p.r[3] != f->tf.ebx || p.r[4] != f->tf.user_esp ||
        p.r[5] != f->tf.ebp || p.r[6] != f->tf.esi || p.r[7] != f->tf.edi || ((p.flags ^ f->tf.eflags) & ~p.undef))
        return 0;
    uint32_t reads = c - 1 < DOSVM_MPU_POLL_MAX ? c - 1 : DOSVM_MPU_POLL_MAX;
    if (!opl_poll_quiet(v, f) || !dosvm_mpu_status_poll(v, (uint8_t)f->tf.eax, reads)) return 0;
    f->tf.ecx = (f->tf.ecx & ~mask) | ((c - reads) & mask);
    if (!v->frame_pm) v->monitor.stats.insn[V86_IN] += reads;
    return reads;
}
/* f: the boundary after a lean IN AL,DX of 331h at site (its exit has not
 * returned); entry_eax: EAX before that read. Records the boundary as the
 * next exit's witness, after the run it may have allowed. */
static void dosvm_mpu_poll(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs, uint32_t site,
                           uint32_t entry_eax)
{
    __typeof__(v->mpu_seen) *w = &v->mpu_seen;
    uint8_t status = (uint8_t)f->tf.eax;
    uint32_t seq = mpu_poll_exit_seq(v);
    /* No decode unless CX/ECX dropped by one since the previous exit: a lone
     * read repeated at one site (HMI's DRR poll before each MIDI byte)
     * pays these compares only. */
    if (w->valid && w->exit + 1u == seq && w->pm == v->frame_pm && w->cs == f->tf.cs && w->site == site &&
        w->status == status && !(((w->r[1] - 1u) ^ f->tf.ecx) & 0xFFFFu) &&
        !((w->flags ^ f->tf.eflags) & OPLP_ARITH) && w->r[0] == f->tf.eax &&
        w->r[2] == f->tf.edx && w->r[3] == f->tf.ebx && w->r[4] == f->tf.user_esp && w->r[5] == f->tf.ebp &&
        w->r[6] == f->tf.esi && w->r[7] == f->tf.edi)
        mpu_poll_run(v, f, cs, site, entry_eax, w->r[1]);
    w->r[0] = f->tf.eax; w->r[1] = f->tf.ecx; w->r[2] = f->tf.edx; w->r[3] = f->tf.ebx;
    w->r[4] = f->tf.user_esp; w->r[5] = f->tf.ebp; w->r[6] = f->tf.esi; w->r[7] = f->tf.edi;
    w->site = site; w->cs = f->tf.cs; w->flags = f->tf.eflags; w->exit = seq; w->status = status;
    w->pm = v->frame_pm; w->valid = true;
}
