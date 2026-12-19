/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2 host tests (docs/design/pccard-cardbus.md 9-10): the
 * real 16-bit client drivers, unchanged Linux v6.12 donors registered by
 * pccard_drivers.c, on the simulated laptop of pcmcia_test.c (a TI PCI1450
 * whose ISA interrupts do not reach the PIC, so its cards use its PCI line,
 * and a Ricoh RL5C476 II whose ISA lines 5 and 9 answer the autoprobe), with
 * linux-firmware's real CIS dumps:
 *   serial_cs (drivers/tty/serial/8250/serial_cs.c) over the system's COM
 *   driver (serial8250.c -> platform pcp_serial_*): the number of UARTs
 *   serial_cs's own rules find (serial_check_for_multi: the first entry's
 *   window / 8, a quirk otherwise), each inside the card's I/O window with
 *   the window's lease, on the card's line (ISA 5 on the Ricoh, the PCI line
 *   on the TI), the driver bound and the function configured, removal (in
 *   use and through Stop) unregistering every UART before the card goes,
 *   standby suspending and resuming them.
 * Round 2, the client bridge (pccard_client.c) for drivers compiled outside
 * the port's Linux API (the netlinux NIC units): a plain-C client bound by
 * ds.c's own id matching to linux-firmware's KTI PE520 CIS sees the bound
 * device's fields, configures it with pcmcia_loop_config/request_io/
 * enable_device (window inside the socket's I/O, COR written, the card's
 * registers decoded), maps the attribute memory, reads a tuple, takes the
 * card's interrupt on the socket's line (ISA 5 on the Ricoh, the TI's PCI
 * line), is suspended and resumed with the socket, and is removed on Stop
 * (card still there) and on surprise removal (card-detect gone).
 * Round 2, pata_pcmcia (drivers/ata/pata_pcmcia.c over libata.c and the
 * system's ATA layer, platform pcp_ata_*): a CompactFlash card's CIS
 * (funcid fixed disk, the CF specification's contiguous-I/O and primary
 * entries) binds it through its PCMCIA_DEVICE_FUNC_ID(4) entry (pcmciautils'
 * allow_func_id_match); pcmcia_check_one_config takes the 16-port entry,
 * the command block at the window and the control register at +0x0e get
 * the channel with nIEN written first; the driver's own set_mode drops a
 * ghost slave (same model, firmware and serial) and keeps a real one; Stop
 * ends the channel with the card in, a removal as a surprise; standby
 * suspends the ATA port while the card is powered and resumes it after the
 * card is configured again (Linux's dpm order). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sim.h"
#include "probe.h"
#include "../../../src/kernel/drivers/pcmcia/platform.h"
#include "../../../src/kernel/drivers/pcmcia/pccard.h"
#include "../../../src/kernel/drivers/pcmcia/pccard_client.h"
#include <ciuki/abi.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define CHECKF(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); failures++; } } while (0)
#define DONOR "third_party/linux-pcmcia-6.12/"

static struct mbridge *ti, *ricoh;
static unsigned ti_sock = 99, ricoh_sock = 99;
static struct mcard card16;
static uint8_t cis_buf[1024];
static void make_card16(const char *name, unsigned config_base)
{
    memset(&card16, 0, sizeof(card16));
    char path[160]; snprintf(path, sizeof(path), DONOR "firmware/cis/%s", name);
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "missing %s\n", path); failures++; return; }
    card16.cis_len = fread(cis_buf, 1, sizeof(cis_buf), f);
    fclose(f);
    card16.cis = cis_buf; card16.key = 50; card16.ready_us = 20000;
    card16.functions = 1; card16.function_base[0] = config_base;
}
struct st_wait { unsigned n, mask, want; };
static bool st_cond(void *a) { struct st_wait *w = a; return (tprobe_state(w->n) & w->mask) == w->want; }
static bool wait_state(unsigned n, unsigned mask, unsigned want, unsigned ms)
{ struct st_wait w = { n, mask, want }; return sim_wait_until(st_cond, &w, ms); }
static struct ciuki_pccard_info info;
static struct ciuki_pccard_socket *query_socket(unsigned n)
{
    pccard_query(&info);
    for (unsigned i = 0; i < info.socket_count; i++) if (info.sockets[i].number == n) return &info.sockets[i];
    return 0;
}
static unsigned active_uarts(void)
{ unsigned n = 0; for (unsigned i = 0; i < 8; i++) n += sim_uarts[i].active; return n; }

static void test_start(void)
{
    CHECK(pccard_start() == 2);
    sim_sleep_ms(3000);
    CHECK(tprobe_socket_count() == 2);
    for (unsigned n = 0; n < 2; n++) {
        struct tprobe_socket s;
        CHECK(tprobe_socket(n, &s));
        if (s.devfn == ti->devfn) ti_sock = n; else ricoh_sock = n;
    }
}

/* One serial card: its UARTs registered as serial_cs's rules say, inside
 * the card's window, on the socket's line; removed with the card. */
static void serial_card(struct mbridge *b, unsigned sock, const char *name, unsigned base, unsigned ports, unsigned irq, bool pci)
{
    make_card16(name, base);
    unsigned before = active_uarts();
    sim_insert(b, &card16);
    CHECKF(wait_state(sock, T_SOCKET_PRESENT, T_SOCKET_PRESENT, 4000), "%s", name);
    sim_sleep_ms(500);
    struct tprobe_device dev;
    CHECKF(tprobe_device(sock, 0, &dev) && dev.locked && dev.bound, "%s not configured", name);
    CHECKF(active_uarts() == before + ports, "%s: %u UARTs, want %u", name, active_uarts() - before, ports);
    for (unsigned i = 0; i < 8; i++) {
        struct sim_uart *u = &sim_uarts[i];
        if (!u->active) continue;
        bool inside = false;
        for (unsigned w = 0; w < 2; w++)
            if (dev.io_end[w] && u->iobase >= dev.io_start[w] && u->iobase + 7 <= dev.io_end[w]) inside = true;
        CHECKF(inside && u->irq == irq && u->pci == pci && u->clock == 1843200 && u->irq == dev.irq,
               "%s UART 0x%x irq %u pci %d clock %u (window %x-%x %x-%x, card irq %u)", name, u->iobase, u->irq, u->pci,
               u->clock, dev.io_start[0], dev.io_end[0], dev.io_start[1], dev.io_end[1], dev.irq);
    }
    struct ciuki_pccard_socket *q = query_socket(sock);
    CHECKF(q && q->function_count == 1 && !strcmp(q->functions[0].driver, "serial_cs") &&
           (q->functions[0].flags & (CIUKI_PCCARD_FN_BOUND | CIUKI_PCCARD_FN_CONFIGURED)) == (CIUKI_PCCARD_FN_BOUND | CIUKI_PCCARD_FN_CONFIGURED),
           "%s: driver '%s'", name, q ? q->functions[0].driver : "?");
    sim_remove(b);
    CHECKF(wait_state(sock, T_SOCKET_PRESENT | T_SOCKET_INUSE, 0, 4000), "%s not removed", name);
    CHECKF(active_uarts() == before, "%s: %u UARTs left after removal", name, active_uarts() - before);
    sim_sleep_ms(100);
}
static void test_serial(void)
{
    /* serial_check_for_multi: COMpad-32/85 (two 8-port windows), the
     * COMpad-32/85B-4 (one 32-port window), RS-COM 2P (two windows); the
     * MultiTech modem one window */
    serial_card(ricoh, ricoh_sock, "COMpad2.cis", 0x100, 2, 5, false);
    serial_card(ricoh, ricoh_sock, "COMpad4.cis", 0x100, 4, 5, false);
    serial_card(ricoh, ricoh_sock, "RS-COM-2P.cis", 0x100, 2, 5, false);
    serial_card(ricoh, ricoh_sock, "MT5634ZLX.cis", 0xff80, 1, 5, false);
    /* the TI's cards: its PCI line (no ISA line answered its autoprobe) */
    serial_card(ti, ti_sock, "COMpad2.cis", 0x100, 2, 11, true);
}
/* Stop: serial_cs's remove unregisters the UARTs before the socket is off. */
static void test_serial_stop_and_standby(void)
{
    make_card16("MT5634ZLX.cis", 0xff80);
    sim_insert(ricoh, &card16);
    CHECK(wait_state(ricoh_sock, T_SOCKET_PRESENT, T_SOCKET_PRESENT, 4000));
    sim_sleep_ms(500);
    CHECK(active_uarts() == 1);
    unsigned line = 0; while (line < 8 && !sim_uarts[line].active) line++;
    /* standby: serial_suspend / serial_resume through pcmcia_dev_suspend/resume */
    CHECK(pccard_suspend() == 0);
    CHECK(line < 8 && sim_uarts[line].suspended && card16.vcc == 0);
    sim_power_cycle();
    CHECK(pccard_resume_early() == 0);
    pccard_resume_complete();
    CHECKF(line < 8 && sim_uarts[line].active && !sim_uarts[line].suspended && sim_uarts[line].resumes == 1 && card16.vcc == 50,
           "UART after resume: active %d suspended %d resumes %u vcc %u", sim_uarts[line].active, sim_uarts[line].suspended,
           sim_uarts[line].resumes, card16.vcc);
    CHECK(pccard_stop(ricoh_sock) == 0);
    CHECK(active_uarts() == 0 && card16.vcc == 0);
    struct ciuki_pccard_socket *q = query_socket(ricoh_sock);
    CHECK(q && (q->flags & CIUKI_PCCARD_STOPPED));
    sim_remove(ricoh);
    sim_sleep_ms(200);
}

/* ------------------------------------------------ the client bridge */
struct test_id {                         /* include/linux/mod_devicetable.h */
    uint16_t match_flags, manf_id, card_id;
    uint8_t func_id, function, device_no;
    uint32_t prod_id_hash[4];
    const char *prod_id[4];
    unsigned long driver_info;
    char *cisfile;
};
_Static_assert(sizeof(struct test_id) == PCC_DEVICE_ID_SIZE, "pcmcia_device_id layout");
/* pcnet_cs.c's own entry for the card, byte for byte:
 * PCMCIA_DEVICE_CIS_PROD_ID12("KTI", "PE520 PLUS", 0xad180345, 0x9d58d392, "cis/PE520.cis") */
static const struct test_id client_ids[] = {
    { .match_flags = 0x0010 | 0x0020 | 0x0200, .prod_id_hash = { 0xad180345, 0x9d58d392, 0, 0 },
      .prod_id = { "KTI", "PE520 PLUS", 0, 0 }, .cisfile = "cis/PE520.cis" },
    /* Authored two-entry CIS below, without the replacement-CIS flag. */
    { .match_flags = 0x0001 | 0x0002, .manf_id = 0x0161, .card_id = 0x0010 },
    { 0 },
};
static struct {
    struct pcc_dev *dev;
    struct pcc_state probe, state;
    unsigned probes, removes, suspends, resumes, checks, irq_hits;
    bool present_at_remove, detect_at_remove, configured;
    int irq_result, window_result, suspend_error, resume_error;
    uint32_t cis0, attr_phys;
    uint8_t manfid[8];
    size_t manfid_len;
} cl;
static bool reject_probe;
static struct pcc_dev *rejected_dev;
static uint32_t rejected_generation;
static bool client_irq(unsigned irq, void *cookie)
{
    (void)irq;
    if (cookie != &cl || !card16.ireq) return false;
    cl.irq_hits++;
    pcp_port_write(cl.state.resource[0].start + 7, 1, 1);    /* the sim's NE2000 ISR ack */
    return true;
}
/* pcnet_confcheck's shape: an entry with a 32-port range, then the request */
static int client_check(struct pcc_state *s, void *data)
{
    (void)data;
    cl.checks++;
    if (!s->config_index || s->resource[0].end + s->resource[1].end < 32) return -EINVAL;
    s->resource[0].flags = (s->resource[0].flags & ~0x18u) | 0x10u;   /* IO_DATA_PATH_WIDTH_AUTO */
    return pcc_request_io(cl.dev, s);
}
static int client_probe(struct pcc_dev *d, const struct pcc_state *s)
{
    cl.dev = d; cl.probe = *s; cl.probes++;
    if (reject_probe) {
        rejected_dev = d; rejected_generation = pcc_generation(d);
        CHECK(pcc_retain(d, rejected_generation));
        return -ENOMEM;
    }
    struct pcc_state st = *s;
    st.config_flags |= 0x0001 | 0x0800;  /* CONF_ENABLE_IRQ | CONF_AUTO_SET_IO */
    int e = pcc_loop_config(d, &st, client_check, 0);
    if (!e) e = pcc_enable_device(d, &st);
    cl.state = st;
    if (e) return e;
    cl.configured = true;
    /* get_hwinfo's attribute window */
    st.resource[2].flags |= 0x20 | 0x01; /* WIN_MEMORY_TYPE_AM | WIN_ENABLE */
    st.resource[2].start = st.resource[2].end = 0;
    cl.window_result = pcc_request_window_owned(d, pcc_generation(d), &st, 2, 0);
    if (!cl.window_result) {
        void *v = pcc_ioremap(st.resource[2].start, st.resource[2].end - st.resource[2].start + 1);
        cl.attr_phys = st.resource[2].start;
        CHECK(pcc_modify_window_owned(d, pcc_generation(d), &st, 2, 0x21, 250) == 0);
        CHECK(pcc_map_mem_page_owned(d, pcc_generation(d), &st, 2, 0) == 0);
        cl.cis0 = pcp_mmio_read(v, 1);
        pcc_iounmap(v);
        CHECK(pcc_release_window_owned(d, pcc_generation(d), &st, 2) == 0);
    }
    cl.manfid_len = pcc_get_tuple(d, 0x20, cl.manfid, sizeof(cl.manfid));   /* CISTPL_MANFID */
    int lease;uint32_t lease_generation;
    CHECK(pcc_resource_lease(d,pcc_generation(d),0,&lease,&lease_generation)==0 && lease>=0 && lease_generation);
    CHECK(pcc_resource_lease(d,pcc_generation(d)+1,0,&lease,&lease_generation)==-ENODEV);
    CHECK(pcc_resource_lease(d,pcc_generation(d),PCC_RESOURCES,&lease,&lease_generation)==-ENODEV);
    CHECK(pcc_irq_gate(d,pcc_generation(d),true));
    CHECK(pcc_irq_gate(d,pcc_generation(d),true));
    CHECK(!pcc_irq_gate(d,pcc_generation(d)+1,false));
    CHECK(pcc_irq_gate(d,pcc_generation(d),false));
    cl.irq_result = pcc_irq_attach(d, client_irq, &cl, "client");
    cl.state = st;
    return 0;
}
static void client_remove(struct pcc_dev *d)
{
    cl.removes++;
    cl.present_at_remove = pcc_dev_present(d);
    cl.detect_at_remove = pcc_card_detect(d);
    struct pcc_state cleanup;
    CHECK(pcc_cleanup_snapshot(d, pcc_generation(d), &cleanup) == 0);
    CHECK(pcc_release_configuration(d, pcc_generation(d), &cl.state) == 0);
    CHECK(pcc_release_io(d, pcc_generation(d), &cl.state) == 0);
    if (!cl.irq_result) pcc_irq_detach(d, &cl);
    pcc_disable_device(d, &cl.state);
    cl.dev = 0;
}
static int client_suspend(struct pcc_dev *d) { (void)d; cl.suspends++; return cl.suspend_error; }
static int client_resume(struct pcc_dev *d) { (void)d; cl.resumes++; return cl.resume_error; }
static struct pcc_driver client_driver = { .name = "test_cs", .id_table = client_ids, .probe = client_probe,
    .remove = client_remove, .suspend = client_suspend, .resume = client_resume };
static void client_card(struct mbridge *b, unsigned sock, unsigned irq, bool repeated)
{
    memset(&cl, 0, sizeof(cl));
    make_card16("PE520.cis", 0x0fd0);
    if (repeated) {
        /* Preserve the real dump in the other case. This authored variant
         * has two distinct CFTABLE_ENTRY tuples in the same CIS chain. */
        cis_buf[0x11] = '1';
        cis_buf[0x37] = 2;
        memmove(cis_buf + 0x46 + 11, cis_buf + 0x46, card16.cis_len - 0x46);
        memcpy(cis_buf + 0x46, cis_buf + 0x3b, 11);
        cis_buf[0x48] = 0xc2;
        card16.cis_len += 11;
    }
    sim_insert(b, &card16);
    CHECK(wait_state(sock, T_SOCKET_PRESENT, T_SOCKET_PRESENT, 4000));
    sim_sleep_ms(500);
    CHECKF(cl.probes == 1 && cl.probe.manf_id == 0x0161 && cl.probe.card_id == 0x0010 && cl.probe.has_manf_id &&
           cl.probe.irq == irq && cl.probe.prod_id[0] && !strcmp(cl.probe.prod_id[0], "KTI") &&
           cl.probe.prod_id[1] && !strcmp(cl.probe.prod_id[1], repeated ? "PE521 PLUS" : "PE520 PLUS") && cl.probe.config_base == 0x0fd0,
           "probe %u manf %x card %x irq %u base %x", cl.probes, cl.probe.manf_id, cl.probe.card_id, cl.probe.irq, cl.probe.config_base);
    struct tprobe_device dev;
    CHECKF(cl.configured && cl.checks >= 1 && tprobe_device(sock, 0, &dev) && dev.locked && dev.bound &&
           cl.state.resource[0].start == dev.io_start[0] && cl.state.resource[0].end == dev.io_end[0] &&
           dev.io_end[0] - dev.io_start[0] + 1 == 32 && (card16.cor[0] & 0x3f) == 1,
           "configured %d checks %u window %x-%x (port %x-%x) cor %x", cl.configured, cl.checks, cl.state.resource[0].start,
           cl.state.resource[0].end, dev.io_start[0], dev.io_end[0], card16.cor[0]);
    card16.io[3] = 0x5a;
    CHECKF(pcp_port_read(cl.state.resource[0].start + 3, 1) == 0x5a, "the card's registers at the window");
    CHECKF(!cl.window_result && cl.attr_phys && cl.cis0 == cis_buf[0], "attribute window %d at %x reads %x (CIS %x)",
           cl.window_result, cl.attr_phys, cl.cis0, cis_buf[0]);
    CHECKF(cl.manfid_len == 4 && cl.manfid[0] == 0x61 && cl.manfid[1] == 0x01 && cl.manfid[2] == 0x10 && !cl.manfid[3],
           "MANFID tuple %zu", cl.manfid_len);
    CHECKF(!cl.irq_result, "irq member %d", cl.irq_result);
    /* fx-ndis round 2: Windows 98's device-ID inputs from the function-0
     * walk. The CRCs come from an independent model of PCCARD _GetCRC and
     * CONFIGMG_Get_CRC_CheckSum over the same CIS bytes (part 18). */
    struct pcc_windows_cis wcis;
    CHECK(pcc_windows_cis(cl.dev, pcc_generation(cl.dev), &wcis) == 0);
    CHECKF(wcis.has_vers1 && wcis.vers1_length == 35 && !memcmp(wcis.vers1, cis_buf + 7, 35) && !wcis.vers1[35] &&
           wcis.crc == (repeated ? 0x4387 : 0x1edf), "Windows CIS: VERS_1 %u bytes, CRC %04x", wcis.vers1_length, wcis.crc);
    CHECK(pcc_windows_cis(cl.dev, pcc_generation(cl.dev) + 1, &wcis) == -ENODEV && !wcis.has_vers1 && !wcis.crc);
    card16.io[7] = 1;
    sim_card_irq(&card16, true);
    sim_sleep_ms(5);
    CHECKF(cl.irq_hits >= 1 && !card16.ireq, "card interrupt: %u hits, ireq %d", cl.irq_hits, card16.ireq);
    struct ciuki_pccard_socket *q = query_socket(sock);
    CHECKF(q && q->function_count == 1 && !strcmp(q->functions[0].driver, "test_cs"), "driver '%s'", q ? q->functions[0].driver : "?");
}
static void test_client_bridge(void)
{
    CHECK(pcc_driver_register(&client_driver) == 0 && client_driver.port);
    /* the Ricoh: an ISA line from the autoprobe; surprise removal */
    client_card(ricoh, ricoh_sock, 5, true);
    struct pcc_dev *old = cl.dev;
    uint32_t generation = pcc_generation(old);
    CHECK(generation && pcc_owned(old, generation) && !pcc_retain(old, generation + 1));
    struct pcc_state snapshot;
    CHECK(pcc_snapshot(old, generation, &snapshot) == 0 && snapshot.socket == ricoh_sock &&
          snapshot.func == cl.state.func && snapshot.config_base == cl.state.config_base);
    uint8_t attribute[12]={0};
    CHECK(pcc_attribute_transfer(old,generation,false,0,attribute,sizeof(attribute))==sizeof(attribute));
    CHECK(!memcmp(attribute,cis_buf,sizeof(attribute))); /* odd bytes omitted */
    CHECK(!pcc_attribute_transfer(old,generation+1,false,0,attribute,sizeof(attribute)));
    CHECK(!pcc_attribute_transfer(old,generation,false,UINT32_MAX,attribute,1));
    CHECK(pcc_attribute_transfer(old,generation,false,0x7fc,attribute,sizeof(attribute))==sizeof(attribute));
    for(unsigned i=0;i<sizeof(attribute);i++) CHECK(attribute[i]==0xff); /* cross a window, beyond CIS */
    /* Configuration memory is outside the donor's 512-byte CIS guard. */
    uint8_t original=card16.cor[0],written=(uint8_t)(original^0x40u),readback=0;
    CHECK(card16.function_base[0]/2u>512);
    CHECK(pcc_attribute_transfer(old,generation,true,card16.function_base[0]/2u,&written,1)==1);
    CHECK(card16.cor[0]==written);
    CHECK(pcc_attribute_transfer(old,generation,false,card16.function_base[0]/2u,&readback,1)==1 && readback==written);
    CHECK(pcc_attribute_transfer(old,generation,true,card16.function_base[0]/2u,&original,1)==1);
    snapshot.resource[2]=(struct pcc_resource){.flags=0x21};
    CHECK(tprobe_mem_fail(ricoh_sock,true,false));
    int window_error=pcc_request_window_owned(old,generation,&snapshot,2,250);
    CHECKF(window_error == -EIO && !(snapshot.resource[2].flags&0x1c), "request error %d flags %x",window_error,snapshot.resource[2].flags);
    CHECK(tprobe_mem_fail(ricoh_sock,true,true));
    snapshot.resource[2]=(struct pcc_resource){.flags=0x21};
    window_error=pcc_request_window_owned(old,generation,&snapshot,2,250);
    CHECKF(window_error == -EIO && (snapshot.resource[2].flags&0x1c), "request error %d flags %x",window_error,snapshot.resource[2].flags);
    CHECK(pcc_release_window_owned(old,generation,&snapshot,2) == -EIO && (snapshot.resource[2].flags&0x1c));
    CHECK(tprobe_mem_fail(ricoh_sock,false,false));
    CHECK(pcc_release_window_owned(old,generation,&snapshot,2) == 0 && !(snapshot.resource[2].flags&0x1c));
    CHECK(pcc_release_io(old, generation, &snapshot) == -EBUSY);
    CHECK(tprobe_configuration_fail(ricoh_sock,true,false));
    CHECK(pcc_release_configuration(old,generation,&snapshot)==-EIO);
    CHECK(pcc_release_io(old,generation,&snapshot)==-EBUSY);
    CHECK(tprobe_configuration_fail(ricoh_sock,false,true));
    CHECK(pcc_release_configuration(old,generation,&snapshot)==-EIO);
    CHECK(pcc_release_io(old,generation,&snapshot)==-EBUSY);
    CHECK(tprobe_configuration_fail(ricoh_sock,false,false));
    CHECK(pcc_release_configuration(old, generation, &snapshot) == 0);
    CHECK(pcc_release_io(old, generation, &snapshot) == 0);
    snapshot.resource[0].end = 32;
    CHECK(pcc_request_io_owned(old, generation + 1, &snapshot) == -ENODEV);
    CHECK(pcc_request_io_owned(old, generation, &snapshot) == 0);
    snapshot.config_regs = 15;
    const uint8_t values[4] = { 0x41, 0x12, 0x34, 0x56 };
    CHECK(pcc_configure_owned(old, generation, &snapshot, values) == 0 && card16.cor[0] == 0x41);
    /* fx-ndis round 2: Card Services' card-side operations on the unchanged
     * units. GetStatus takes READY/WP/BVD from the PRR of a configured I/O
     * card (Linux v2.6.35 pccard_get_status), card detect from the socket. */
    uint16_t card_state = 0, socket_state = 1;
    card16.prr[0] = 0x02;
    CHECKF(pcc_status_owned(old, generation, &card_state, &socket_state) == 0 && (card_state & PCC_CS_DETECT) &&
           (card_state & PCC_CS_READY) && !(card_state & PCC_CS_WRITE_PROTECT) && !socket_state,
           "status %x/%x", card_state, socket_state);
    card16.prr[0] = 0x0d;
    CHECKF(pcc_status_owned(old, generation, &card_state, &socket_state) == 0 && !(card_state & PCC_CS_READY) &&
           (card_state & (PCC_CS_WRITE_PROTECT | PCC_CS_BATTERY_LOW | PCC_CS_BATTERY_DEAD)) ==
           (PCC_CS_WRITE_PROTECT | PCC_CS_BATTERY_LOW | PCC_CS_BATTERY_DEAD), "status %x", card_state);
    card16.prr[0] = 0x02;
    CHECK(pcc_status_owned(old, generation + 1, &card_state, &socket_state) == -ENODEV);
    /* AccessConfigurationRegister: pcmcia_read/write_config_byte */
    uint8_t reg = 0;
    CHECK(pcc_config_register_owned(old, generation, false, 0, &reg) == 0 && reg == 0x41);
    CHECK(pcc_config_register_owned(old, generation, false, 2, &reg) == 0 && reg == 0x12);
    reg = 0x08;
    CHECK(pcc_config_register_owned(old, generation, true, 2, &reg) == 0 && card16.ccsr[0] == 0x08);
    CHECK(pcc_config_register_owned(old, generation + 1, false, 0, &reg) == -ENODEV);
    /* ModifyConfiguration: Vpp through the socket driver's set_socket, IRQ
     * steering on the Ricoh's ISA line (ExCA interrupt control, low nibble) */
    CHECK(pcc_vpp_owned(old, generation, &snapshot, 120) == 0 && card16.vpp == 120 && snapshot.vpp == 120);
    CHECK(pcc_vpp_owned(old, generation, &snapshot, 0) == 0 && card16.vpp == 0 && card16.vcc == 50);
    CHECKF((ricoh->exca[0x03] & 0x0f) == 5, "steered line %x", ricoh->exca[0x03]);
    CHECK(pcc_irq_steering_owned(old, generation, &snapshot, false) == 0 && !(ricoh->exca[0x03] & 0x0f));
    /* ResetCard: one reset pulse, the READY wait, the configuration and the
     * explicit register values written again, steering still off, no
     * client suspend/resume (this is no standby) */
    unsigned pulses = card16.reset_pulses;
    card16.cor[0] = card16.ccsr[0] = 0;   /* what the card's reset clears */
    CHECKF(pcc_reset_owned(old, generation) == 0 && card16.reset_pulses == pulses + 1 && card16.cor[0] == 0x41 &&
           card16.ccsr[0] == 0x12 && card16.prr[0] == 0x34 && card16.scr[0] == 0x56 && !(ricoh->exca[0x03] & 0x0f) &&
           !cl.suspends && !cl.resumes, "reset: pulses %u cor %x ccsr %x line %x suspends %u",
           card16.reset_pulses - pulses, card16.cor[0], card16.ccsr[0], ricoh->exca[0x03] & 0x0f, cl.suspends);
    CHECK(pcc_irq_steering_owned(old, generation, &snapshot, true) == 0 && (ricoh->exca[0x03] & 0x0f) == 5);
    CHECK(pcc_reset_owned(old, generation + 1) == -ENODEV);
    /* No reset starts inside the standby stage */
    pcc_power_transition(true);
    CHECK(pcc_reset_owned(old, generation) == -EAGAIN && card16.reset_pulses == pulses + 1);
    pcc_power_transition(false);
    card16.prr[0] = 0x02;
    cl.state = snapshot;
    CHECK(pcc_retain(old, generation));
    struct pcc_tuple *cursor = 0;
    CHECK(pcc_tuple_open(old, generation + 1, 0x1b, 0, &cursor) == -ENODEV && !cursor);
    CHECK(pcc_tuple_open(old, generation, 0x1b, 4, &cursor) == -EINVAL && !cursor);
    CHECK(pcc_tuple_open(old, generation, 0x1b, 0, &cursor) == 0 && cursor);
    uint8_t code = 0, length = 0;
    CHECK(pcc_tuple_next(cursor, &code, &length) == 0 && code == 0x1b && length);
    uint8_t first[255], second[255]; size_t copied = 0, total = 0;
    CHECK(pcc_tuple_read(cursor, 0, first, sizeof(first), &copied, &total) == 0 && copied == length && total == length);
    struct pcc_tuple *copy = 0;
    uint8_t first_length = length;
    copy=(struct pcc_tuple *)(uintptr_t)1;
    CHECK(pcc_tuple_clone(cursor, 0x1b, 4, &copy) == -EINVAL && !copy);
    copy=(struct pcc_tuple *)(uintptr_t)1;
    CHECK(pcc_tuple_clone(NULL, 0x1b, 0, &copy) == -EINVAL && !copy);
    CHECK(pcc_tuple_clone(cursor, 0x1b, 0, &copy) == 0 && copy);
    CHECK(pcc_tuple_next(copy, &code, &length) == 0 && code == 0x1b && length);
    CHECK(pcc_tuple_read(copy, 0, second, sizeof(second), &copied, &total) == 0 && first[0] != second[0]);
    pcc_tuple_close(copy);
    length = first_length;
    CHECK(pcc_tuple_read(cursor, 0, second, 1, &copied, &total) == 0 && copied == 1 && total == length && second[0] == first[0]);
    CHECK(pcc_tuple_read(cursor, length, 0, 0, &copied, &total) == 0 && !copied && total == length);
    CHECK(pcc_tuple_read(cursor, length + 1u, second, sizeof(second), &copied, &total) == -EINVAL);
    CHECK(pcc_tuple_next(cursor, &code, &length) == 0 && code == 0x1b && length);
    CHECK(pcc_tuple_read(cursor, 0, second, sizeof(second), &copied, &total) == 0 && copied == length && first[0] != second[0]);
    code = length = 0xa5;
    CHECK(pcc_tuple_next(cursor, &code, &length) == -ENOSPC && code == 0xa5 && length == 0xa5);
    CHECK(pcc_tuple_next(cursor, &code, &length) == -ENOSPC && code == 0xa5 && length == 0xa5);
    cl.suspend_error = -EBUSY;
    CHECK(pccard_suspend() == -EBUSY && !pccard_suspended() && card16.vcc == 50 && !cl.resumes);
    cl.suspend_error = 0;
    CHECK(pccard_suspend() == 0);
    CHECK(cl.suspends == 2 && card16.vcc == 0);
    sim_power_cycle();
    CHECK(pccard_resume_early() == 0);
    pccard_resume_complete();
    CHECKF(cl.resumes == 1 && card16.vcc == 50 && (card16.cor[0] & 0x3f) == 1 && cl.removes == 0,
           "resume %u vcc %u cor %x removes %u", cl.resumes, card16.vcc, card16.cor[0], cl.removes);
    /* A client resume refusal reaches the system's standby result. */
    CHECK(pccard_suspend() == 0);
    sim_power_cycle();
    cl.resume_error = -EIO;
    CHECK(pccard_resume_early() == -EIO && !pccard_suspended() && cl.resumes == 2);
    pccard_resume_complete();
    cl.resume_error = 0;
    /* fx-ndis round 2: a function without a configuration before standby
     * has none after it (pcmcia_dev_resume requests one for every bound
     * function); a configured one gets its explicit register values back */
    card16.cor[0] = 0;
    CHECK(pccard_suspend() == 0);
    sim_power_cycle();
    CHECK(pccard_resume_early() == 0);
    pccard_resume_complete();
    CHECKF(card16.cor[0] == 0x41 && card16.ccsr[0] == 0x12, "explicit values after standby: cor %x ccsr %x",
           card16.cor[0], card16.ccsr[0]);
    CHECK(pcc_release_configuration(old, generation, &snapshot) == 0);
    CHECK(pccard_suspend() == 0);
    sim_power_cycle();
    CHECK(pccard_resume_early() == 0);
    pccard_resume_complete();
    struct tprobe_device unlocked;
    CHECKF(tprobe_device(ricoh_sock, 0, &unlocked) && !unlocked.locked, "configuration after standby: %d", unlocked.locked);
    sim_remove(ricoh);
    /* No cached presence can authorize work before pccardd handles CD. */
    CHECK(!pcc_owned(old, generation) && !pcc_retain(old, generation));
    /* Existing resource lifetime is distinct from new hardware admission. */
    int retained_claim;uint32_t retained_generation;
    CHECK(pcc_resource_lease(old,generation,0,&retained_claim,&retained_generation)==0);
    CHECK(wait_state(ricoh_sock, T_SOCKET_PRESENT | T_SOCKET_INUSE, 0, 4000));
    CHECKF(cl.removes == 1 && !cl.detect_at_remove, "surprise removal: removes %u detect %d", cl.removes, cl.detect_at_remove);
    CHECK(pcc_resource_lease(old,generation,0,&retained_claim,&retained_generation)==-ENODEV);
    CHECK(!pcc_owned(old, generation) && !pcc_retain(old, generation));
    memset(&snapshot, 0x5a, sizeof(snapshot));
    CHECK(pcc_snapshot(old, generation, &snapshot) == -ENODEV && snapshot.socket == 0x5a5a5a5au);
    CHECK(pcc_tuple_next(cursor, &code, &length) == -ENODEV);
    copy = (void *)1;
    CHECK(pcc_tuple_clone(cursor, 0x1b, 0, &copy) == -ENODEV && !copy);
    memset(second, 0xa5, sizeof(second)); copied = total = 999;
    CHECK(pcc_tuple_read(cursor, 0, second, sizeof(second), &copied, &total) == -ENODEV && !copied && !total);
    for (unsigned i = 0; i < sizeof(second); i++) CHECK(second[i] == 0xa5);
    CHECK(!pcc_driver_of(old) && !pcc_client(old));
    CHECK(pcc_cleanup_snapshot(old, generation, &snapshot) == -ENODEV);
    CHECK(pcc_release_configuration(old, generation, &snapshot) == -ENODEV);
    CHECK(pcc_release_io(old, generation, &snapshot) == -ENODEV);
    pcc_tuple_close(cursor);
    sim_sleep_ms(100);
    /* the TI: its PCI line; Stop with the card in */
    client_card(ti, ti_sock, 11, false);
    CHECK(pcc_generation(cl.dev) != generation && !pcc_owned(cl.dev, generation));
    /* A retained old function remains safe while a fresh insertion runs. */
    CHECK(!pcc_owned(old, generation));
    pcc_release(old);
    old = cl.dev; generation = pcc_generation(old);
    CHECK(pcc_retain(old, generation));
    CHECK(pcc_tuple_open(old, generation, 0x20, 0, &cursor) == 0);
    CHECK(pccard_stop(ti_sock) == 0);
    /* ds.c's view is "not present" while it removes (pcmcia_bus_remove sets
     * socket->present 0 first), the card itself is still detected */
    CHECKF(cl.removes == 1 && !cl.present_at_remove && cl.detect_at_remove && card16.vcc == 0,
           "Stop: removes %u present %d detect %d vcc %u", cl.removes, cl.present_at_remove, cl.detect_at_remove, card16.vcc);
    CHECK(!pcc_owned(old, generation) && !pcc_retain(old, generation));
    CHECK(pcc_tuple_next(cursor, &code, &length) == -ENODEV);
    pcc_tuple_close(cursor);
    pcc_release(old);
    sim_remove(ti);
    sim_sleep_ms(200);
    /* A failed asynchronous admission can hold its insertion while its
     * owner unwinds. It must not retain a dangling driver/client pointer. */
    reject_probe = true;
    make_card16("PE520.cis", 0x0fd0);
    sim_insert(ricoh, &card16);
    CHECK(wait_state(ricoh_sock, T_SOCKET_PRESENT, T_SOCKET_PRESENT, 4000));
    sim_sleep_ms(500);
    CHECK(rejected_dev && !pcc_owned(rejected_dev, rejected_generation) &&
          !pcc_driver_of(rejected_dev) && !pcc_client(rejected_dev));
    sim_remove(ricoh);
    CHECK(wait_state(ricoh_sock, T_SOCKET_PRESENT | T_SOCKET_INUSE, 0, 4000));
    pcc_driver_unregister(&client_driver);
    CHECK(!client_driver.port);
    pcc_release(rejected_dev); rejected_dev = 0; reject_probe = false;
}

/* ------------------------------------------------- pata_pcmcia */
/* A CompactFlash card's attribute memory (CF+ and CompactFlash
 * Specification 3.0, 6.3 "Card Information Structure"; the tuple codes of
 * include/pcmcia/cistpl.h): MANFID SanDisk, VERS_1, FUNCID fixed disk,
 * FUNCE PC Card ATA, CONFIG at 0x200 (last index 2), entry 1: 16 contiguous
 * ports anywhere, 8/16-bit, a level IRQ any line, Vcc 5 V (default); entry
 * 2: primary 0x1f0-0x1f7 and 0x3f6-0x3f7, IRQ 14. */
static const uint8_t cf_cis[] = {
    0x01, 0x03, 0xd9, 0x01, 0xff,                               /* CISTPL_DEVICE */
    0x20, 0x04, 0x45, 0x00, 0x01, 0x04,                         /* CISTPL_MANFID 0x0045, 0x0401 */
    0x15, 0x17, 0x04, 0x01, 'S', 'a', 'n', 'D', 'i', 's', 'k', 0, 'S', 'D', 'P', 0,
          '5', '/', '3', ' ', '0', '.', '6', 0, 0xff,           /* CISTPL_VERS_1 */
    0x21, 0x02, 0x04, 0x01,                                     /* CISTPL_FUNCID fixed disk, POST */
    0x22, 0x02, 0x01, 0x01,                                     /* CISTPL_FUNCE disk interface: PC Card ATA */
    0x1a, 0x05, 0x01, 0x02, 0x00, 0x02, 0x0f,                   /* CISTPL_CONFIG base 0x200, last 2 */
    0x1b, 0x09, 0xc1, 0x41, 0x19, 0x01, 0x55, 0x64, 0x30, 0xff, 0xff,   /* entry 1 [default] */
    0x1b, 0x0e, 0x82, 0x41, 0x19, 0x01, 0x55, 0xea, 0x61, 0xf0, 0x01, 0x07, 0xf6, 0x03, 0x01, 0x2e, /* entry 2 */
    0x14, 0x00,                                                  /* CISTPL_NO_LINK */
    0xff,
};
static void cf_card(struct mbridge *b, unsigned sock, unsigned irq)
{
    memset(&card16, 0, sizeof(card16));
    card16.cis = cf_cis; card16.cis_len = sizeof(cf_cis); card16.key = 50; card16.ready_us = 20000;
    card16.functions = 1; card16.function_base[0] = 0x200;
    unsigned adds = sim_ata.adds;
    sim_ata.card = &card16;
    sim_insert(b, &card16);
    CHECK(wait_state(sock, T_SOCKET_PRESENT, T_SOCKET_PRESENT, 4000));
    sim_sleep_ms(500);
    struct tprobe_device dev;
    CHECKF(tprobe_device(sock, 0, &dev) && dev.locked && dev.bound && sim_ata.adds == adds + 1 && sim_ata.active,
           "CF not bound: adds %u active %d", sim_ata.adds - adds, sim_ata.active);
    CHECKF(sim_ata.cmd == dev.io_start[0] && dev.io_end[0] - dev.io_start[0] + 1 == 16 && sim_ata.ctl == sim_ata.cmd + 0x0e &&
           sim_ata.irq == irq && sim_ata.irq == dev.irq && !sim_ata.bits8 && (card16.cor[0] & 0x3f) == 1,
           "CF channel cmd %x ctl %x irq %u (window %x-%x, card irq %u) cor %x", sim_ata.cmd, sim_ata.ctl, sim_ata.irq,
           dev.io_start[0], dev.io_end[0], dev.irq, card16.cor[0]);
    CHECKF(card16.io[0x0e] == 0x02, "nIEN before the channel: %x", card16.io[0x0e]);
    struct ciuki_pccard_socket *q = query_socket(sock);
    CHECKF(q && q->function_count == 1 && !strcmp(q->functions[0].driver, "pata_pcmcia") &&
           (q->functions[0].flags & (CIUKI_PCCARD_FN_BOUND | CIUKI_PCCARD_FN_CONFIGURED)) == (CIUKI_PCCARD_FN_BOUND | CIUKI_PCCARD_FN_CONFIGURED),
           "CF driver '%s'", q ? q->functions[0].driver : "?");
}
static void test_pata(void)
{
    memset(&sim_ata, 0, sizeof(sim_ata));
    /* one unit; Stop */
    cf_card(ricoh, ricoh_sock, 5);
    CHECK(sim_ata.starts == 1 && sim_ata.keep[0] && !sim_ata.keep[1]);
    sim_ata.stop_error = -EBUSY;
    CHECK(pccard_stop(ricoh_sock) == -EBUSY);
    CHECK(sim_ata.active && !sim_ata.removes && card16.vcc == 50);
    struct ciuki_pccard_socket *busy = query_socket(ricoh_sock);
    CHECK(busy && busy->function_count == 1 && !(busy->flags & CIUKI_PCCARD_STOPPED));
    sim_ata.stop_error = 0;
    CHECK(pccard_stop(ricoh_sock) == 0);
    CHECKF(sim_ata.removes == 1 && !sim_ata.surprise && !sim_ata.active, "Stop: removes %u surprise %d", sim_ata.removes, sim_ata.surprise);
    sim_remove(ricoh);
    sim_sleep_ms(200);
    /* an adapter without slave decode: the driver's set_mode drops the ghost */
    sim_ata.ghost = true;
    cf_card(ricoh, ricoh_sock, 5);
    CHECKF(sim_ata.keep[0] && !sim_ata.keep[1], "ghost kept: %d %d", sim_ata.keep[0], sim_ata.keep[1]);
    sim_remove(ricoh);
    CHECK(wait_state(ricoh_sock, T_SOCKET_PRESENT | T_SOCKET_INUSE, 0, 4000));
    CHECKF(sim_ata.removes == 2 && sim_ata.surprise, "removal: removes %u surprise %d", sim_ata.removes, sim_ata.surprise);
    sim_sleep_ms(200);
    /* two real units; standby around the socket's power loss */
    sim_ata.ghost = false; sim_ata.two_units = true;
    cf_card(ti, ti_sock, 11);
    CHECK(sim_ata.keep[0] && sim_ata.keep[1]);
    CHECK(pccard_suspend() == 0);
    CHECKF(sim_ata.suspends == 1 && sim_ata.powered_at_suspend && card16.vcc == 0, "suspend %u powered %d vcc %u",
           sim_ata.suspends, sim_ata.powered_at_suspend, card16.vcc);
    sim_power_cycle();
    CHECK(pccard_resume_early() == 0);
    pccard_resume_complete();
    CHECKF(sim_ata.resumes == 1 && sim_ata.powered_at_resume && (sim_ata.cor_at_resume & 0x3f) == 1 && sim_ata.active,
           "resume %u powered %d cor %x", sim_ata.resumes, sim_ata.powered_at_resume, sim_ata.cor_at_resume);
    CHECK(pccard_suspend() == 0);
    sim_power_cycle();
    sim_ata.resume_error = -EIO;
    CHECK(pccard_resume_early() == -EIO && !pccard_suspended());
    CHECK(sim_ata.resumes == 2 && sim_ata.powered_at_resume);
    sim_ata.resume_error = 0;
    pccard_resume_complete();
    sim_remove(ti);
    CHECK(wait_state(ti_sock, T_SOCKET_PRESENT | T_SOCKET_INUSE, 0, 4000));
    CHECK(sim_ata.removes == 3 && sim_ata.surprise && !sim_ata.active);
    sim_sleep_ms(200);
    /* A replacement is detected during standby. ds.c must retire the old
     * host on CIS mismatch as lost media, even though SS_DETECT is set. */
    cf_card(ti, ti_sock, 11);
    unsigned adds = sim_ata.adds;
    CHECK(pccard_suspend() == 0);
    sim_remove(ti);
    uint8_t replacement[sizeof(cf_cis)];
    memcpy(replacement, cf_cis, sizeof(replacement)); replacement[9] ^= 1;
    card16.cis = replacement;
    sim_insert(ti, &card16);
    sim_power_cycle();
    CHECK(pccard_resume_early() == 0);
    pccard_resume_complete();
    sim_sleep_ms(500);
    CHECK(sim_ata.removes == 4 && sim_ata.surprise && sim_ata.active && sim_ata.adds == adds + 1);
    struct tprobe_device replacement_dev;
    CHECK(tprobe_device(ti_sock, 0, &replacement_dev) && replacement_dev.card_id == 0x0400 && replacement_dev.locked);
    CHECK(pccard_stop(ti_sock) == 0);
    sim_remove(ti);
    sim_sleep_ms(200);
    sim_ata.card = 0;
}

/* fx-ndis round 2: CONFIGMG_Get_CRC_CheckSum and PCCARD's per-tuple bytes
 * (expected values from the independent model, part 18). */
static void test_windows_id(void)
{
    CHECK(pcc_windows_crc16(0, "123456789", 9) == 0x593c);        /* CRC-16/ARC gives 0xbb3d */
    CHECK(pcc_windows_crc16(pcc_windows_crc16(0, "123", 3), "456789", 6) == 0x593c);
    uint8_t data[40];
    for (unsigned i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i + 1);
    CHECK(pcc_windows_tuple_bytes(0x1b, data, 40, true, 0x40, 0x50) == 8 && pcc_windows_crc16(0, data, 8) == 0xc4f0);
    CHECK(pcc_windows_tuple_bytes(0x1b, data, 40, false, 0x40, 0x50) == 40);     /* common memory */
    CHECK(pcc_windows_tuple_bytes(0x1b, data, 40, true, 0x40, 0x40 + 80) == 40); /* registers after the data */
    CHECK(pcc_windows_tuple_bytes(0x1b, data, 40, true, 0x40, 0x3e) == 40);      /* before it */
    CHECK(pcc_windows_tuple_bytes(0x1b, data, 40, true, 0x40, 0x40) == 0);
    CHECK(pcc_windows_tuple_bytes(0x1b, data, 40, true, 4, 0) == 40);            /* no CISTPL_CONFIG */
    static const uint8_t vers1[] = { 4, 1, 'A', 'B', 0, 'C', 'D', 0, 'E', 'F', 0, 0xff };
    CHECK(pcc_windows_tuple_bytes(0x15, vers1, sizeof(vers1), true, 4, 0) == 8 && pcc_windows_crc16(0, vers1, 8) == 0xf9a4);
    CHECK(pcc_windows_tuple_bytes(0x15, vers1, 6, true, 4, 0) == 6);
    CHECK(pcc_windows_tuple_bytes(0x20, vers1, sizeof(vers1), true, 4, 0) == sizeof(vers1));
    static const uint8_t big[200];
    CHECK(pcc_windows_tuple_bytes(0x01, big, sizeof(big), false, 0, 0) == 128);
}
static void body(void)
{
    test_windows_id();
    test_start();
    test_serial();
    test_serial_stop_and_standby();
    test_client_bridge();
    test_pata();
}

int main(void)
{
    ti = sim_bridge(FAMILY_TI1450, 0, 0x50, 11);
    ti->serial_irq_ok = false;
    ricoh = sim_bridge(FAMILY_RICOH476, 0, 0x58, 10);
    ricoh->cfg[0x18] = 0; ricoh->cfg[0x19] = 5; ricoh->cfg[0x1a] = 5;
    for (unsigned l = 0; l < 16; l++) if ((1u << l) & 0xd058) sim_isa_holder(l, true);
    sim_isa_noise(7, 30);
    sim_run(body);
    if (failures) { fprintf(stderr, "--- log ---\n"); sim_log_dump(); fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("PC Card 16-bit drivers: serial_cs (COMpad-32/85, COMpad-32/85B-4, RS-COM 2P, MultiTech 56K) UARTs on the COM "
         "driver inside their windows with the window's lease, ISA and PCI lines, removal, Stop, standby; the client bridge "
         "(ds.c matching, loop_config/request_io/enable_device, attribute window, tuple, interrupt on ISA and PCI lines, "
         "suspend/resume, Stop and surprise removal); pata_pcmcia (CompactFlash CIS, FUNC_ID match, contiguous I/O entry, "
         "nIEN, ghost slave dropped, two units kept, Stop, removal, standby in dpm order) PASS");
    return 0;
}
