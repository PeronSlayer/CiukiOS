/* fx-ataerr: the pure libata EH policy (src/kernel/drivers/ata_eh.c) against
 * the behaviour of Linux v6.12 libata-eh.c/libata-core.c/libata-scsi.c,
 * case by case. SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <string.h>
#include <ciuki/ata_eh.h>

static unsigned failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define MIN (60ull * 1000u)

static struct ata_eh_device fresh_dev(unsigned udma, bool sata)
{
    struct ata_eh_device d;
    memset(&d, 0, sizeof(d));
    d.xfer.pio_mask = 0x1f; d.xfer.udma_mask = (uint8_t)((2u << udma) - 1u);
    d.xfer.dma = true; d.xfer.sata = sata; d.xfer.pio_fixed = true;
    return d;
}
static int link_calls, link_result;
static int link_down(void *ctx) { (void)ctx; link_calls++; return link_result; }

static void test_analyze_and_retry(void)
{
    uint32_t m = 0;
    CHECK(ata_eh_analyze_tf(0x51, 0x40, false, &m) == 0 && m == (ATA_AC_DEV | ATA_AC_MEDIA));
    m = 0; CHECK(ata_eh_analyze_tf(0x51, 0x01, false, &m) == 0 && m == (ATA_AC_DEV | ATA_AC_MEDIA)); /* AMNF */
    m = 0; CHECK(ata_eh_analyze_tf(0x51, 0x10, false, &m) == 0 && m == (ATA_AC_DEV | ATA_AC_INVALID));
    m = 0; CHECK(ata_eh_analyze_tf(0x51, 0x84, false, &m) == ATA_EH_ACT_RESET && (m & ATA_AC_ATA_BUS));
    m = 0; CHECK(ata_eh_analyze_tf(0x51, 0x04, false, &m) == 0 && m == ATA_AC_DEV);
    m = 0; CHECK(ata_eh_analyze_tf(0x50, 0x00, false, &m) == 0 && !m);
    m = 0; CHECK(ata_eh_analyze_tf(0xd0, 0x00, false, &m) == ATA_EH_ACT_RESET && m == ATA_AC_HSM);   /* BSY */
    m = 0; CHECK(ata_eh_analyze_tf(0x58, 0x00, false, &m) == ATA_EH_ACT_RESET && m == ATA_AC_HSM);   /* DRQ */
    m = 0; CHECK(ata_eh_analyze_tf(0x01, 0x04, false, &m) == ATA_EH_ACT_RESET && m == ATA_AC_HSM);   /* no DRDY */
    m = ATA_AC_TIMEOUT; CHECK(ata_eh_analyze_tf(0x51, 0x04, false, &m) == ATA_EH_ACT_RESET);
    m = 0; CHECK(ata_eh_analyze_tf(0x51, 0x40, true, &m) == 0 && m == ATA_AC_DEV);                  /* ATAPI: no ATA bits */
    CHECK(!ata_eh_worth_retry(ATA_AC_DEV | ATA_AC_MEDIA, true));
    CHECK(ata_eh_worth_retry(ATA_AC_DEV | ATA_AC_INVALID, true) && !ata_eh_worth_retry(ATA_AC_DEV | ATA_AC_INVALID, false));
    CHECK(ata_eh_worth_retry(ATA_AC_DEV, true) && !ata_eh_worth_retry(ATA_AC_DEV, false));
    CHECK(ata_eh_worth_retry(ATA_AC_TIMEOUT, false) && ata_eh_worth_retry(ATA_AC_HOST_BUS, false));
    int ok = 0;
    CHECK(ata_eh_categorize_error(ATA_EFLAG_IS_IO, ATA_AC_DEV, &ok) == ATA_ECAT_UNK_DEV);
    ok = 0; CHECK(ata_eh_categorize_error(ATA_EFLAG_IS_IO, ATA_AC_DEV | ATA_AC_MEDIA, &ok) == 0);
    ok = 0; CHECK(ata_eh_categorize_error(0, ATA_AC_DEV, &ok) == 0);              /* not I/O */
    ok = 0; CHECK(ata_eh_categorize_error(0, ATA_AC_TIMEOUT, &ok) == ATA_ECAT_TOUT_HSM);
    ok = 0; CHECK(ata_eh_categorize_error(0, ATA_AC_HSM, &ok) == 0);              /* HSM counts only on I/O */
    ok = 0; CHECK(ata_eh_categorize_error(ATA_EFLAG_DUBIOUS_XFER, ATA_AC_ATA_BUS, &ok) == ATA_ECAT_DUBIOUS_ATA_BUS);
    ok = 0; CHECK(ata_eh_categorize_error(0, ATA_AC_HOST_BUS, &ok) == 0);
}
static void test_sense(void)
{
    uint8_t k, a, q;
    ata_eh_sense(0x51, 0x40, &k, &a, &q); CHECK(k == ATA_SK_MEDIUM_ERROR && a == 0x11 && q == 0x04);
    ata_eh_sense(0x51, 0x10, &k, &a, &q); CHECK(k == ATA_SK_ILLEGAL_REQUEST && a == 0x21 && q == 0);
    ata_eh_sense(0x51, 0x04, &k, &a, &q); CHECK(k == ATA_SK_ILLEGAL_REQUEST && a == 0x21 && q == 0x04);
    ata_eh_sense(0x51, 0x84, &k, &a, &q); CHECK(k == ATA_SK_ABORTED_COMMAND && a == 0x47 && q == 0);
    ata_eh_sense(0x61, 0x04, &k, &a, &q); CHECK(k == ATA_SK_ILLEGAL_REQUEST && a == 0x21 && q == 0x04); /* DRDY wins */
    ata_eh_sense(0x21, 0x04, &k, &a, &q); CHECK(k == ATA_SK_HARDWARE_ERROR && a == 0x44);
    ata_eh_sense(0x80, 0x40, &k, &a, &q); CHECK(k == ATA_SK_ABORTED_COMMAND && a == 0x47);              /* BSY: no Error bits */
    ata_eh_sense(0x00, 0x00, &k, &a, &q); CHECK(k == ATA_SK_ABORTED_COMMAND && a == 0 && q == 0);
    ata_eh_sense(0x51, 0x01, &k, &a, &q); CHECK(k == ATA_SK_MEDIUM_ERROR && a == 0x13);
}
static void test_verdict_windows(void)
{
    struct ata_ering r; memset(&r, 0, sizeof(r));
    /* Four ATA_BUS errors within 10 minutes: rule 5 SPEED_DOWN; three are not. */
    for (unsigned i = 0; i < 3; i++) ata_ering_record(&r, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, 20 * MIN + i * MIN);
    CHECK(!(ata_eh_speed_down_verdict(&r, 23 * MIN) & ATA_EH_SPDN_SPEED_DOWN));
    ata_ering_record(&r, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, 24 * MIN);
    CHECK(ata_eh_speed_down_verdict(&r, 24 * MIN) & ATA_EH_SPDN_SPEED_DOWN);
    /* Older than 10 minutes: no longer counted. */
    CHECK(!(ata_eh_speed_down_verdict(&r, 31 * MIN) & ATA_EH_SPDN_SPEED_DOWN));
    /* Cleared entries (OLD_ER) end the scan. */
    ata_ering_clear(&r);
    CHECK(!ata_eh_speed_down_verdict(&r, 24 * MIN));
    /* Rule 3: seven unknown device errors within 5 minutes fall back to PIO;
     * rule 4/5: more than 3 -> NCQ_OFF, more than 6 -> SPEED_DOWN. */
    memset(&r, 0, sizeof(r));
    for (unsigned i = 0; i < 7; i++) ata_ering_record(&r, ATA_EFLAG_IS_IO, ATA_AC_DEV, 100 * MIN + i);
    uint32_t v = ata_eh_speed_down_verdict(&r, 100 * MIN + 7);
    CHECK((v & ATA_EH_SPDN_FALLBACK_TO_PIO) && (v & ATA_EH_SPDN_SPEED_DOWN) && (v & ATA_EH_SPDN_NCQ_OFF));
    /* Rule 3 window is 5 minutes, rule 5's 10. */
    v = ata_eh_speed_down_verdict(&r, 106 * MIN);
    CHECK(!(v & ATA_EH_SPDN_FALLBACK_TO_PIO) && (v & ATA_EH_SPDN_SPEED_DOWN));
    /* Rule 1: two dubious timeouts -> SPEED_DOWN|FALLBACK|KEEP_ERRORS. */
    memset(&r, 0, sizeof(r));
    ata_ering_record(&r, ATA_EFLAG_IS_IO | ATA_EFLAG_DUBIOUS_XFER, ATA_AC_TIMEOUT, 5);
    CHECK(!ata_eh_speed_down_verdict(&r, 6));
    ata_ering_record(&r, ATA_EFLAG_IS_IO | ATA_EFLAG_DUBIOUS_XFER, ATA_AC_TIMEOUT, 6);
    v = ata_eh_speed_down_verdict(&r, 7);
    CHECK(v == (ATA_EH_SPDN_SPEED_DOWN | ATA_EH_SPDN_FALLBACK_TO_PIO | ATA_EH_SPDN_KEEP_ERRORS | ATA_EH_SPDN_NCQ_OFF));
    /* A newer verified error makes the older dubious ones count as verified
     * (xfer_ok carries backward through the scan). */
    ata_ering_record(&r, ATA_EFLAG_IS_IO, ATA_AC_TIMEOUT, 8);
    v = ata_eh_speed_down_verdict(&r, 9);
    CHECK(!(v & ATA_EH_SPDN_KEEP_ERRORS) && !(v & ATA_EH_SPDN_SPEED_DOWN));
    /* The ring keeps the last ATA_ERING_SIZE entries. */
    memset(&r, 0, sizeof(r));
    for (unsigned i = 0; i < ATA_ERING_SIZE + 5; i++) ata_ering_record(&r, ATA_EFLAG_IS_IO, ATA_AC_DEV, 1000 + i);
    CHECK(ata_ering_top(&r)->timestamp_ms == 1000 + ATA_ERING_SIZE + 4);
}
static void test_speed_down_sequence(void)
{
    /* PATA UDMA5: DMA, then 40C, then (rule 3) PIO; KEEP_ERRORS only on dubious. */
    struct ata_eh_device d = fresh_dev(5, false);
    uint64_t t = 1000;
    uint32_t act = 0;
    for (unsigned i = 0; i < 4; i++) act = ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, t++, 0, 0);
    CHECK(act == ATA_EH_ACT_RESET && d.xfer.udma_mask == 0x1f && d.xfer.spdn_cnt == 1 && d.speed_downs == 1);
    CHECK(!ata_ering_top(&d.ering) || (ata_ering_top(&d.ering)->eflags & ATA_EFLAG_OLD_ER));
    for (unsigned i = 0; i < 4; i++) act = ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, t++, 0, 0);
    CHECK(act == ATA_EH_ACT_RESET && d.xfer.udma_mask == 0x07 && d.xfer.spdn_cnt == 2);
    for (unsigned i = 0; i < 6; i++) CHECK(!ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, t++, 0, 0));
    act = ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, t++, 0, 0);
    CHECK(act == ATA_EH_ACT_RESET && !d.xfer.udma_mask && !d.xfer.spdn_cnt);
    /* Media errors never enter the ring. */
    d = fresh_dev(5, false);
    for (unsigned i = 0; i < 20; i++) CHECK(!ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_DEV | ATA_AC_MEDIA, t++, 0, 0));
    CHECK(!ata_ering_top(&d.ering) && d.xfer.udma_mask == 0x3f);
    /* SATA: the link first; no PIO fallback for a SATA disk. */
    d = fresh_dev(6, true); link_calls = 0; link_result = 0;
    for (unsigned i = 0; i < 4; i++) act = ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, t++, link_down, 0);
    CHECK(act == ATA_EH_ACT_RESET && link_calls == 1 && d.xfer.udma_mask == 0x7f && !d.xfer.spdn_cnt);
    link_result = -1;
    for (unsigned i = 0; i < 30; i++) (void)ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, t++, link_down, 0);
    CHECK(d.xfer.udma_mask == 0x07 && d.xfer.dma && d.xfer.spdn_cnt == 2);
    /* udma_fixed: no lower UDMA, the counter still moves, then FORCE_PIO. */
    d = fresh_dev(2, false); d.xfer.udma_fixed = true;
    for (unsigned i = 0; i < 4; i++) act = ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_TIMEOUT, t++, 0, 0);
    CHECK(!act && d.xfer.spdn_cnt == 1 && d.xfer.udma_mask == 0x07);
    for (unsigned i = 0; i < 3; i++) act = ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_TIMEOUT, t++, 0, 0);
    CHECK(act == ATA_EH_ACT_RESET && !d.xfer.udma_mask);
}
static void test_masks_tries_timeouts(void)
{
    struct ata_eh_xfer x = { .pio_mask = 0x1f, .udma_mask = 0x01, .dma = true };
    CHECK(ata_eh_down_xfermask_limit(&x, ATA_DNXFER_DMA) == -1 && x.udma_mask == 0x01); /* would empty it */
    CHECK(ata_eh_down_xfermask_limit(&x, ATA_DNXFER_40C) == -1);                       /* unchanged */
    CHECK(!ata_eh_down_xfermask_limit(&x, ATA_DNXFER_FORCE_PIO) && !x.udma_mask);
    CHECK(!ata_eh_down_xfermask_limit(&x, ATA_DNXFER_PIO) && x.pio_mask == 0x0f);
    x.pio_mask = 1; CHECK(ata_eh_down_xfermask_limit(&x, ATA_DNXFER_PIO) == -1);        /* no PIO left */
    x.pio_mask = 0x1f; x.pio_fixed = true; CHECK(ata_eh_down_xfermask_limit(&x, ATA_DNXFER_PIO) == -1);
    struct ata_eh_device d = fresh_dev(5, false);
    d.tries = ATA_EH_DEV_TRIES;
    CHECK(!ata_eh_dev_fail(&d, ATA_EH_DEV_EIO, 0, 0) && d.tries == 2);
    CHECK(!ata_eh_dev_fail(&d, ATA_EH_DEV_EAGAIN, 0, 0) && d.tries == 2);
    CHECK(!ata_eh_dev_fail(&d, ATA_EH_DEV_EIO, 0, 0) && d.tries == 1);
    CHECK(ata_eh_dev_fail(&d, ATA_EH_DEV_EIO, 0, 0) && !d.tries);
    d.tries = ATA_EH_DEV_TRIES; link_calls = 0;
    CHECK(!ata_eh_dev_fail(&d, ATA_EH_DEV_ENODEV, link_down, 0) && d.tries == 1 && link_calls == 1);
    CHECK(ata_eh_dev_fail(&d, ATA_EH_DEV_ENODEV, link_down, 0));
    CHECK(ata_eh_cmd_timeout(&d, 0xec) == 5000 && ata_eh_cmd_timeout(&d, 0xef) == 5000 && ata_eh_cmd_timeout(&d, 0xe7) == 15000);
    CHECK(ata_eh_cmd_timeout(&d, 0xc6) == 5000);
    ata_eh_cmd_timed_out(&d, 0xec); CHECK(ata_eh_cmd_timeout(&d, 0xa1) == 10000);
    ata_eh_cmd_timed_out(&d, 0xec); ata_eh_cmd_timed_out(&d, 0xec); CHECK(ata_eh_cmd_timeout(&d, 0xec) == 30000);
    ata_eh_cmd_timed_out(&d, 0xef); ata_eh_cmd_timed_out(&d, 0xef); CHECK(ata_eh_cmd_timeout(&d, 0xef) == 10000);
    CHECK(ata_eh_reset_timeout(0) == 10000 && ata_eh_reset_timeout(2) == 35000 && ata_eh_reset_timeout(3) == 5000 &&
          !ata_eh_reset_timeout(4));
    /* ata_verify_xfer / ata_set_mode's DUBIOUS handling. */
    d = fresh_dev(5, false); d.dubious_xfer = true;
    ata_eh_verify_xfer(&d, false); CHECK(d.dubious_xfer);     /* PIO on a DMA-capable unit proves nothing */
    ata_eh_verify_xfer(&d, true); CHECK(!d.dubious_xfer);
    ata_ering_record(&d.ering, ATA_EFLAG_IS_IO | ATA_EFLAG_DUBIOUS_XFER, ATA_AC_TIMEOUT, 1);
    ata_eh_mode_changing(&d); CHECK(!(ata_ering_top(&d.ering)->eflags & ATA_EFLAG_DUBIOUS_XFER));
    ata_eh_mode_changed(&d, true); CHECK(d.dubious_xfer);
}
/* fx-piixmwdma: the MWDMA half of libata-core.c ata_down_xfermask_limit and
 * ata_verify_xfer (Linux v6.12). ATA_DNXFER_DMA lowers UDMA while any is
 * left and refuses to empty it; MWDMA is lowered only when the unit has no
 * UDMA at all, so a UDMA unit never steps down to MWDMA. */
static void test_mwdma_masks(void)
{
    struct ata_eh_xfer x = { .pio_mask = 0x1f, .mwdma_mask = 0x06, .dma = true };
    CHECK(!ata_eh_down_xfermask_limit(&x, ATA_DNXFER_DMA) && x.mwdma_mask == 0x02 && x.pio_mask == 0x1f);
    CHECK(ata_eh_down_xfermask_limit(&x, ATA_DNXFER_DMA) == -1 && x.mwdma_mask == 0x02); /* would empty it */
    CHECK(ata_eh_down_xfermask_limit(&x, ATA_DNXFER_40C) == -1 && x.mwdma_mask == 0x02); /* UDMA only */
    CHECK(!ata_eh_down_xfermask_limit(&x, ATA_DNXFER_FORCE_PIO) && !x.mwdma_mask && x.pio_mask == 0x1f);
    x = (struct ata_eh_xfer){ .pio_mask = 0x1f, .mwdma_mask = 0x06, .dma = true };
    CHECK(!ata_eh_down_xfermask_limit(&x, ATA_DNXFER_FORCE_PIO0) && !x.mwdma_mask && x.pio_mask == 0x01);
    x = (struct ata_eh_xfer){ .pio_mask = 0x1f, .mwdma_mask = 0x06, .udma_mask = 0x07, .dma = true };
    CHECK(!ata_eh_down_xfermask_limit(&x, ATA_DNXFER_DMA) && x.udma_mask == 0x03 && x.mwdma_mask == 0x06);
    CHECK(!ata_eh_down_xfermask_limit(&x, ATA_DNXFER_DMA) && x.udma_mask == 0x01 && x.mwdma_mask == 0x06);
    CHECK(ata_eh_down_xfermask_limit(&x, ATA_DNXFER_DMA) == -1 && x.udma_mask == 0x01 && x.mwdma_mask == 0x06);
    CHECK(!ata_eh_down_xfermask_limit(&x, ATA_DNXFER_FORCE_PIO) && !x.udma_mask && !x.mwdma_mask);
    /* The PATA chain on an MWDMA2 unit: DMA (MWDMA1), 40C (unchanged, so the
     * counter moves without an action), then FORCE_PIO by verdict rule 3. */
    struct ata_eh_device d;
    memset(&d, 0, sizeof(d));
    d.xfer.pio_mask = 0x1f; d.xfer.mwdma_mask = 0x06; d.xfer.dma = true; d.xfer.pio_fixed = true;
    uint64_t t = 5000;
    uint32_t act = 0;
    for (unsigned i = 0; i < 4; i++) act = ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, t++, 0, 0);
    CHECK(act == ATA_EH_ACT_RESET && d.xfer.mwdma_mask == 0x02 && d.xfer.spdn_cnt == 1 && d.speed_downs == 1);
    for (unsigned i = 0; i < 4; i++) act = ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, t++, 0, 0);
    CHECK(!act && d.xfer.mwdma_mask == 0x02 && d.xfer.spdn_cnt == 2 && d.speed_downs == 1);
    for (unsigned i = 0; i < 2; i++) CHECK(!ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, t++, 0, 0));
    act = ata_eh_speed_down(&d, ATA_EFLAG_IS_IO, ATA_AC_ATA_BUS, t++, 0, 0);
    CHECK(act == ATA_EH_ACT_RESET && !d.xfer.mwdma_mask && !d.xfer.udma_mask && !d.xfer.spdn_cnt && d.speed_downs == 2);
    /* ata_verify_xfer: a PIO command proves nothing on an MWDMA-only unit. */
    memset(&d, 0, sizeof(d));
    d.xfer.pio_mask = 0x1f; d.xfer.mwdma_mask = 0x04; d.xfer.dma = true; d.dubious_xfer = true;
    ata_eh_verify_xfer(&d, false); CHECK(d.dubious_xfer);
    ata_eh_verify_xfer(&d, true); CHECK(!d.dubious_xfer);
    d.xfer.mwdma_mask = 0; d.dubious_xfer = true;
    ata_eh_verify_xfer(&d, false); CHECK(!d.dubious_xfer);
}
static void test_autopsy(void)
{
    struct ata_eh_device d = fresh_dev(5, false);
    struct ata_eh_verdict v;
    struct ata_eh_qc qc = { .status = 0x51, .error = 0x40, .io = true };
    ata_eh_autopsy(&d, &qc, 1, 0, 0, &v);
    CHECK(v.err_mask == (ATA_AC_DEV | ATA_AC_MEDIA) && v.action == ATA_EH_ACT_REVALIDATE && !v.retry && !v.category);
    qc = (struct ata_eh_qc){ .err_mask = ATA_AC_TIMEOUT, .status = 0xd0, .io = true, .frozen = true };
    ata_eh_autopsy(&d, &qc, 2, 0, 0, &v);
    CHECK(v.err_mask == (ATA_AC_TIMEOUT | ATA_AC_HSM) && (v.action & ATA_EH_ACT_RESET) && v.retry && v.category == ATA_ECAT_TOUT_HSM);
    /* "DEV errors are probably spurious in case of ATA_BUS error". */
    qc = (struct ata_eh_qc){ .status = 0x51, .error = 0xc4, .io = true };
    ata_eh_autopsy(&d, &qc, 3, 0, 0, &v);
    CHECK(v.err_mask == ATA_AC_ATA_BUS && (v.action & ATA_EH_ACT_RESET) && v.retry);
    /* A FLUSH the device refused: no retry, no recovery action. */
    qc = (struct ata_eh_qc){ .status = 0x51, .error = 0x04, .flush = true };
    ata_eh_autopsy(&d, &qc, 4, 0, 0, &v);
    CHECK(v.err_mask == ATA_AC_DEV && !v.action && !v.retry);
    /* A host bus error on I/O: revalidate, retry, uncategorized. */
    qc = (struct ata_eh_qc){ .err_mask = ATA_AC_HOST_BUS, .status = 0x50, .io = true };
    ata_eh_autopsy(&d, &qc, 5, 0, 0, &v);
    CHECK(v.err_mask == ATA_AC_HOST_BUS && v.action == ATA_EH_ACT_REVALIDATE && v.retry && !v.category);
    /* "any real error trumps unknown error". */
    qc = (struct ata_eh_qc){ .err_mask = ATA_AC_OTHER | ATA_AC_SYSTEM, .status = 0x50, .io = true };
    ata_eh_autopsy(&d, &qc, 6, 0, 0, &v);
    CHECK(v.err_mask == ATA_AC_SYSTEM);
}
/* fx-ataerr round 2: drivers/scsi/sd.c sd_completed_bytes and sr.c sr_done. */
static void test_partial(void)
{
    struct ata_eh_device d = fresh_dev(5, false);
    d.sense_key = ATA_SK_MEDIUM_ERROR; d.lba_valid = true; d.lba = 111;
    CHECK(ata_eh_good_sectors(&d, 100, 16, 16) == 11);
    CHECK(ata_eh_good_sectors(&d, 100, 16, 8) == 8);            /* min(good_bytes, transferred) */
    CHECK(ata_eh_good_sectors(&d, 100, 16, 0) == 0);
    CHECK(ata_eh_good_sectors(&d, 111, 1, 1) == 0);             /* bufflen <= sector size */
    CHECK(ata_eh_good_sectors(&d, 112, 16, 16) == 0);           /* bad LBA before the command */
    CHECK(ata_eh_good_sectors(&d, 90, 21, 21) == 0);            /* end_lba = 111: outside */
    CHECK(ata_eh_good_sectors(&d, 90, 22, 22) == 21);
    CHECK(ata_eh_good_sectors(&d, 111, 16, 16) == 0);           /* the first sector bad */
    d.sense_key = ATA_SK_HARDWARE_ERROR; CHECK(ata_eh_good_sectors(&d, 100, 16, 16) == 11);
    d.sense_key = ATA_SK_ILLEGAL_REQUEST; CHECK(ata_eh_good_sectors(&d, 100, 16, 16) == 0);
    d.sense_key = ATA_SK_ABORTED_COMMAND; CHECK(ata_eh_good_sectors(&d, 100, 16, 16) == 0);
    d.sense_key = ATA_SK_MEDIUM_ERROR; d.lba_valid = false; CHECK(ata_eh_good_sectors(&d, 100, 16, 16) == 0);
    d.lba_valid = true; d.disabled = true; CHECK(ata_eh_good_sectors(&d, 100, 16, 16) == 0);  /* NOT READY 04/21 */
    uint8_t sense[18] = { 0xf0, 0, ATA_SK_MEDIUM_ERROR, 0, 0, 0, 215, 0, 0, 0, 0, 0, 0x11 };
    bool trim; uint32_t error;
    CHECK(ata_eh_sr_good_blocks(sense, 18, 200, 32, 1000, &trim, &error) == 15 && !trim && error == 215);
    CHECK(ata_eh_sr_good_blocks(sense, 18, 216, 32, 1000, &trim, &error) == 0);   /* before the command */
    CHECK(ata_eh_sr_good_blocks(sense, 18, 180, 32, 1000, &trim, &error) == 0);   /* good_bytes >= this_count */
    CHECK(ata_eh_sr_good_blocks(sense, 18, 200, 32, 260, &trim, &error) == 15 && trim);  /* 260-215 < 75 */
    CHECK(ata_eh_sr_good_blocks(sense, 18, 200, 32, 290, &trim, &error) == 15 && !trim); /* 290-215 = 75 */
    CHECK(ata_eh_sr_good_blocks(sense, 18, 200, 32, 215, &trim, &error) == 15 && !trim); /* not below capacity */
    sense[0] = 0x70; CHECK(ata_eh_sr_good_blocks(sense, 18, 200, 32, 1000, &trim, &error) == 15); /* 0x70 & 0x90 */
    sense[0] = 0x71; CHECK(ata_eh_sr_good_blocks(sense, 18, 200, 32, 1000, &trim, &error) == 0);  /* deferred */
    sense[0] = 0xf0; sense[2] = 0x0d; CHECK(ata_eh_sr_good_blocks(sense, 18, 200, 32, 1000, &trim, &error) == 15);
    sense[2] = ATA_SK_ILLEGAL_REQUEST; CHECK(ata_eh_sr_good_blocks(sense, 18, 200, 32, 1000, &trim, &error) == 15);
    sense[2] = ATA_SK_NOT_READY; CHECK(ata_eh_sr_good_blocks(sense, 18, 200, 32, 1000, &trim, &error) == 0 && !trim);
    sense[2] = 0x20 | ATA_SK_MEDIUM_ERROR;                      /* ILI: switch on the whole byte */
    CHECK(ata_eh_sr_good_blocks(sense, 18, 200, 32, 1000, &trim, &error) == 0);
    sense[2] = ATA_SK_MEDIUM_ERROR; CHECK(ata_eh_sr_good_blocks(sense, 6, 200, 32, 1000, &trim, &error) == 0);
}
int main(void)
{
    test_analyze_and_retry(); test_sense(); test_verdict_windows(); test_speed_down_sequence();
    test_masks_tries_timeouts(); test_mwdma_masks(); test_autopsy(); test_partial();
    printf("%s fx-ataerr libata EH policy units: %u checks, %u failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures ? 1 : 0;
}
