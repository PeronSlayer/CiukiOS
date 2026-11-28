#!/usr/bin/env python3
"""fx-ataerr: the libata EH policy in src/kernel/drivers/ata_eh.c and
include/ciuki/ata_eh.h against the pinned Linux v6.12 donors
(third_party/linux-sata/upstream, sha256 in UPSTREAM.json): constants,
timeout tables, speed-down thresholds, the ATA-to-SCSI sense tables and the
AHCI error bits the SATA controller classifies."""
import hashlib
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
PIN = ROOT / "third_party/linux-sata"
UP = PIN / "upstream"
meta = json.loads((PIN / "UPSTREAM.json").read_text())
assert meta["ref"] == "v6.12"
DONORS = ("drivers/ata/libata-eh.c", "drivers/ata/libata-sff.c", "drivers/ata/libata-scsi.c",
          "drivers/ata/libata-core.c", "drivers/ata/libata-sata.c", "drivers/ata/libata.h",
          "include/linux/libata.h", "drivers/scsi/sd.h", "drivers/ata/ahci.h",
          # fx-ataerr round 2: partial completion, sr retries, AHCI result taskfile.
          "drivers/scsi/sd.c", "drivers/scsi/sr.c", "drivers/scsi/sr.h", "drivers/ata/libahci.c",
          "drivers/ata/sata_svw.c")
for name in DONORS:
    assert hashlib.sha256((UP / name).read_bytes()).hexdigest() == meta["files"][name], name

eh = (UP / "drivers/ata/libata-eh.c").read_text()
libata_h = (UP / "include/linux/libata.h").read_text()
private_h = (UP / "drivers/ata/libata.h").read_text()
scsi = (UP / "drivers/ata/libata-scsi.c").read_text()
core = (UP / "drivers/ata/libata-core.c").read_text()
sata = (UP / "drivers/ata/libata-sata.c").read_text()
sd_h = (UP / "drivers/scsi/sd.h").read_text()
ahci_h = (UP / "drivers/ata/ahci.h").read_text()
ours_h = (ROOT / "src/kernel/include/ciuki/ata_eh.h").read_text()
ours_c = (ROOT / "src/kernel/drivers/ata_eh.c").read_text()
controller = (ROOT / "src/kernel/drivers/sata_controller.c").read_text()

def enum_value(text, name):
    m = re.search(r"\b" + name + r"\s*=\s*([^,\n]+)", text)
    assert m, name
    expr = re.sub(r"/\*.*?\*/", "", m.group(1)).strip()
    expr = re.sub(r"BIT\((\d+)\)", r"(1 << \1)", expr)
    return int(eval(expr, {}))

def our_define(name):
    m = re.search(r"#define\s+" + name + r"\s+\(?([^/\n]+?)\)?\s*(?:/\*.*)?$", ours_h, re.M)
    assert m, name
    return int(eval(m.group(1).replace("u", ""), {}))

checks = 0
# include/linux/libata.h: completion errors, actions, ring and tries.
for donor, ours in (("AC_ERR_DEV", "ATA_AC_DEV"), ("AC_ERR_HSM", "ATA_AC_HSM"), ("AC_ERR_TIMEOUT", "ATA_AC_TIMEOUT"),
                    ("AC_ERR_MEDIA", "ATA_AC_MEDIA"), ("AC_ERR_ATA_BUS", "ATA_AC_ATA_BUS"),
                    ("AC_ERR_HOST_BUS", "ATA_AC_HOST_BUS"), ("AC_ERR_SYSTEM", "ATA_AC_SYSTEM"),
                    ("AC_ERR_INVALID", "ATA_AC_INVALID"), ("AC_ERR_OTHER", "ATA_AC_OTHER"),
                    ("ATA_EH_REVALIDATE", "ATA_EH_ACT_REVALIDATE"), ("ATA_ERING_SIZE", "ATA_ERING_SIZE"),
                    ("ATA_EH_DEV_TRIES", "ATA_EH_DEV_TRIES"), ("ATA_WAIT_AFTER_RESET", "ATA_EH_WAIT_AFTER_RESET_MS")):
    assert enum_value(libata_h, donor) == our_define(ours), (donor, ours)
    checks += 1
assert enum_value(libata_h, "ATA_EH_SOFTRESET") | enum_value(libata_h, "ATA_EH_HARDRESET") == our_define("ATA_EH_ACT_RESET")
checks += 1
# libata-eh.c: flags, categories, verdicts, timing.
for donor, ours in (("ATA_EFLAG_IS_IO", "ATA_EFLAG_IS_IO"), ("ATA_EFLAG_DUBIOUS_XFER", "ATA_EFLAG_DUBIOUS_XFER"),
                    ("ATA_EFLAG_OLD_ER", "ATA_EFLAG_OLD_ER"), ("ATA_EH_SPDN_NCQ_OFF", "ATA_EH_SPDN_NCQ_OFF"),
                    ("ATA_EH_SPDN_SPEED_DOWN", "ATA_EH_SPDN_SPEED_DOWN"),
                    ("ATA_EH_SPDN_FALLBACK_TO_PIO", "ATA_EH_SPDN_FALLBACK_TO_PIO"),
                    ("ATA_EH_SPDN_KEEP_ERRORS", "ATA_EH_SPDN_KEEP_ERRORS"),
                    ("ATA_EH_RESET_COOL_DOWN", "ATA_EH_RESET_COOL_DOWN_MS"),
                    ("ATA_EH_PRERESET_TIMEOUT", "ATA_EH_PRERESET_TIMEOUT_MS"), ("ATA_EH_UA_TRIES", "ATA_EH_UA_TRIES")):
    assert enum_value(eh, donor) == our_define(ours), (donor, ours)
    checks += 1
categories = ["ATA_ECAT_NONE", "ATA_ECAT_ATA_BUS", "ATA_ECAT_TOUT_HSM", "ATA_ECAT_UNK_DEV", "ATA_ECAT_DUBIOUS_NONE",
              "ATA_ECAT_DUBIOUS_ATA_BUS", "ATA_ECAT_DUBIOUS_TOUT_HSM", "ATA_ECAT_DUBIOUS_UNK_DEV", "ATA_ECAT_NR"]
assert [enum_value(eh, c) for c in categories] == list(range(9))
ours_enum = re.search(r"enum \{ (ATA_ECAT_NONE.*?) \};", ours_h, re.S).group(1)
assert [x.strip() for x in ours_enum.split(",")] == categories
checks += 1
# drivers/ata/libata.h: ATA_DNXFER_* order; drivers/scsi/sd.h SD_MAX_RETRIES.
dnxfer = re.findall(r"(ATA_DNXFER_\w+)\s*=\s*(\d+)", private_h)
assert [v for _, v in dnxfer] == ["0", "1", "2", "3", "4"]
ours_dnx = re.search(r"enum \{ (ATA_DNXFER_PIO.*?) \};", ours_h).group(1)
assert [x.strip() for x in ours_dnx.split(",")] == [n for n, _ in dnxfer]
assert int(re.search(r"#define SD_MAX_RETRIES\s+(\d+)", sd_h).group(1)) == our_define("ATA_EH_SD_MAX_RETRIES")
checks += 2

# Timeout tables (UINT_MAX terminators dropped).
def table(text, name):
    body = re.search(name + r"\[[^\]]*\]\s*=\s*\{(.*?)\};", text, re.S).group(1)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    return [int(x.rstrip("u")) for x in re.findall(r"\b\d+u?\b", body)]
assert table(eh, "ata_eh_reset_timeouts") == table(ours_c, "reset_timeouts")
assert table(eh, "ata_eh_identify_timeouts") == table(ours_c, "identify_timeouts")
assert table(eh, "ata_eh_other_timeouts") == table(ours_c, "other_timeouts")
assert table(eh, "ata_eh_flush_timeouts") == table(ours_c, "flush_timeouts")
assert enum_value(libata_h, "ATA_TMOUT_INTERNAL_QUICK") == 5000 and "return 5000u; /* ATA_TMOUT_INTERNAL_QUICK */" in ours_c
checks += 5

# ata_eh_speed_down_verdict: the five rules' terms and thresholds, in order.
def rules(text, fn, array):
    body = text[text.index(fn):]
    body = body[:body.index("\n}\n")]
    found = []
    for terms, limit in re.findall(r"((?:" + array + r"\[ATA_ECAT_\w+\]\s*\+?\s*)+)>\s*(\d+)", body):
        found.append((tuple(re.findall(r"ATA_ECAT_\w+", terms)), int(limit)))
    return found
donor_rules = rules(eh, "static unsigned int ata_eh_speed_down_verdict", r"arg\.nr_errors")
assert len(donor_rules) == 6, donor_rules
assert donor_rules == rules(ours_c, "uint32_t ata_eh_speed_down_verdict", "nr"), (donor_rules,)
checks += 1

# libata-scsi.c ata_to_sense_error tables against ata_eh_sense.
keys = {"ABORTED_COMMAND": 0x0b, "HARDWARE_ERROR": 4, "NOT_READY": 2, "MEDIUM_ERROR": 3, "ILLEGAL_REQUEST": 5,
        "UNIT_ATTENTION": 6, "RECOVERED_ERROR": 1, "ATA_SK_ABORTED_COMMAND": 0x0b, "ATA_SK_HARDWARE_ERROR": 4,
        "ATA_SK_NOT_READY": 2, "ATA_SK_MEDIUM_ERROR": 3, "ATA_SK_ILLEGAL_REQUEST": 5, "ATA_SK_UNIT_ATTENTION": 6,
        "ATA_SK_RECOVERED_ERROR": 1}
def sense_rows(text, name):
    body = re.search(name + r"\[\]\[4\]\s*=\s*\{(.*?)\};", text, re.S).group(1)
    body = re.sub(r"/\*.*?\*/|//[^\n]*", "", body, flags=re.S)
    rows = []
    for row in re.findall(r"\{([^{}]*)\}", body):
        cells = [c.strip() for c in row.split(",")]
        if cells[0] == "0xFF":
            continue
        rows.append(tuple(keys[c] if c in keys else int(c, 0) for c in cells))
    return rows
for name in ("sense_table", "stat_table"):
    assert sense_rows(scsi, name) == sense_rows(ours_c, name), name
    checks += 1
assert "ATA_SK_ABORTED_COMMAND = 0x0b" in ours_h

# ata_eh_analyze_tf / categorize / worth_retry / speed_down: key statements.
for needle in ("if ((stat & (ATA_BUSY | ATA_DRQ | ATA_DRDY)) != ATA_DRDY)",
               "if (err & (ATA_UNC | ATA_AMNF))", "if (err & ATA_IDNF)", "if (err & ATA_ICRC)",
               "if (qc->err_mask & AC_ERR_MEDIA)", "return qc->err_mask != AC_ERR_DEV;",
               "static const int dma_dnxfer_sel[] =", "{ ATA_DNXFER_DMA, ATA_DNXFER_40C };",
               "{ ATA_DNXFER_PIO, ATA_DNXFER_FORCE_PIO0 };", "(dev->spdn_cnt >= 2)",
               "ehc->tries[dev->devno] = min(ehc->tries[dev->devno], 1);"):
    assert needle in eh, needle
    checks += 1
assert "if (ata_eh_reset_timeouts[max_tries] != UINT_MAX)" not in eh  # sanity: the loop form below is the donor's
assert "while (ata_eh_reset_timeouts[max_tries] != UINT_MAX)" in eh
assert "udma_mask &= ATA_UDMA_MASK_40C;" in core and "case ATA_DNXFER_FORCE_PIO0:" in core
assert "mask &= (1 << (spd - 1)) - 1;" in sata and "mask &= ~(1 << bit);" in sata
checks += 3

# drivers/ata/ahci.h port interrupt bits used by sata_controller.c classify.
bits = {name: enum_value(ahci_h, name) for name in ("PORT_IRQ_TF_ERR", "PORT_IRQ_HBUS_ERR", "PORT_IRQ_HBUS_DATA_ERR",
        "PORT_IRQ_IF_ERR", "PORT_IRQ_BAD_PMP", "PORT_IRQ_PHYRDY", "PORT_IRQ_CONNECT", "PORT_IRQ_UNK_FIS")}
assert bits == {"PORT_IRQ_TF_ERR": 1 << 30, "PORT_IRQ_HBUS_ERR": 1 << 29, "PORT_IRQ_HBUS_DATA_ERR": 1 << 28,
                "PORT_IRQ_IF_ERR": 1 << 27, "PORT_IRQ_BAD_PMP": 1 << 23, "PORT_IRQ_PHYRDY": 1 << 22,
                "PORT_IRQ_CONNECT": 1 << 6, "PORT_IRQ_UNK_FIS": 1 << 4}
freeze = re.search(r"PORT_IRQ_FREEZE\s*=\s*(.*?),\n\s*PORT_IRQ_ERROR", ahci_h, re.S).group(1)
assert sorted(re.findall(r"PORT_IRQ_\w+", freeze)) == sorted(["PORT_IRQ_HBUS_ERR", "PORT_IRQ_IF_ERR", "PORT_IRQ_CONNECT",
                                                              "PORT_IRQ_PHYRDY", "PORT_IRQ_UNK_FIS", "PORT_IRQ_BAD_PMP"])
assert "(1u<<29)|(1u<<27)|(1u<<23)|(1u<<22)|(1u<<6)|(1u<<4)))p->eh_reset=true; /* PORT_IRQ_FREEZE */" in controller
checks += 3

# fx-ataerr round 2. drivers/scsi/sd.c sd_completed_bytes as sd_done applies
# it, drivers/scsi/sr.c sr_done and sr.h MAX_RETRIES; the AHCI result
# taskfile (libahci.c ahci_qc_fill_rtf, libata-sata.c ata_tf_from_fis); the
# SFF/ServerWorks HOB reads; ata_eh_reset's tries and give-up; the -ENODEV
# of ata_dev_reread_id.
sd_c = (UP / "drivers/scsi/sd.c").read_text()
sr_c = (UP / "drivers/scsi/sr.c").read_text()
sr_h = (UP / "drivers/scsi/sr.h").read_text()
libahci = (UP / "drivers/ata/libahci.c").read_text()
sff = (UP / "drivers/ata/libata-sff.c").read_text()
svw = (UP / "drivers/ata/sata_svw.c").read_text()
native = (ROOT / "src/kernel/drivers/sata_native.c").read_text()
for needle in ("if (scsi_bufflen(scmd) <= sdev->sector_size)", "if (bad_lba < start_lba || bad_lba >= end_lba)",
               "transferred = scsi_bufflen(scmd) - scsi_get_resid(scmd);", "return min(good_bytes, transferred);",
               "case HARDWARE_ERROR:\n\tcase MEDIUM_ERROR:\n\t\tgood_bytes = sd_completed_bytes(SCpnt);"):
    assert needle in sd_c, needle
    checks += 1
for needle in ("dev->disabled", "dev->sense_key != ATA_SK_MEDIUM_ERROR && dev->sense_key != ATA_SK_HARDWARE_ERROR",
               "if (sectors <= 1) return 0;", "if (dev->lba < start || dev->lba >= start + sectors) return 0;",
               "return good < moved ? (uint32_t)good : moved;"):
    assert needle in ours_c, needle
    checks += 1
for needle in ("case MEDIUM_ERROR:\n\t\tcase VOLUME_OVERFLOW:\n\t\tcase ILLEGAL_REQUEST:",
               "if (!(SCpnt->sense_buffer[0] & 0x90))", "(SCpnt->sense_buffer[0] & 0x7f) == 0x70",
               "good_bytes = (error_sector - blk_rq_pos(rq)) << 9;", "if (good_bytes < 0 || good_bytes >= this_count)",
               "cd->capacity - error_sector < 4 * 75", "SCpnt->allowed = MAX_RETRIES;"):
    assert needle in sr_c, needle
    checks += 1
assert re.search(r"#define MAX_RETRIES\s+3\b", sr_h) and our_define("ATA_EH_SR_MAX_RETRIES") == 3
for needle in ("if (!sense || length < 7 || (sense[0] & 0x7f) != 0x70) return 0;", "if (!(sense[0] & 0x90)) return 0;",
               "sense[2] != ATA_SK_MEDIUM_ERROR && sense[2] != 0x0d && sense[2] != ATA_SK_ILLEGAL_REQUEST",
               "if (good < 0 || good >= (int64_t)blocks) good = 0;", "capacity - error < 75"):
    assert needle in ours_c, needle
    checks += 1
assert enum_value(ahci_h, "RX_FIS_D2H_REG") == 0x40 and enum_value(ahci_h, "AHCI_RX_FIS_SZ") == 256
assert "ata_tf_from_fis(rx_fis + RX_FIS_D2H_REG, &qc->result_tf);" in libahci
for field, index in (("lbal", 4), ("lbam", 5), ("lbah", 6), ("device", 7), ("hob_lbal", 8), ("hob_lbam", 9), ("hob_lbah", 10)):
    assert re.search(r"tf->" + field + r"\s*=\s*fis\[" + str(index) + r"\];", sata), field
assert "const uint8_t *fis=p->table+1024+0x40;" in controller
assert "lba=fis[4]|(uint64_t)fis[5]<<8|(uint64_t)fis[6]<<16;" in controller
assert "(uint64_t)fis[8]<<24|(uint64_t)fis[9]<<32|(uint64_t)fis[10]<<40" in controller and "(fis[7]&15)<<24" in controller
assert "iowrite8(tf->ctl | ATA_HOB, ioaddr->ctl_addr);" in sff and "pw(p,p->control,1,(uint8_t)(ctl|0x80));" in controller
assert "tf->hob_lbal = lbal >> 8;" in svw and "(l>>8&255)<<24" in controller
checks += 6
assert "if (try == max_tries - 1) {\n\t\tsata_down_spd_limit(link, 0);" in eh
assert 'ata_link_err(link, "reset failed, giving up\\n");' in eh
assert "ata_for_each_dev(dev, &ap->link, ALL)\n\t\t\tata_dev_disable(dev);" in eh
assert "if (!ata_dev_same_device(dev, class, id))\n\t\treturn -ENODEV;" in core
assert "if(attempt+2==ATA_EH_RESET_TRIES)(void)sata_down_spd_limit(&p->port,d->unit);" in native
assert "if(e==SATA_CHANGED)return ATA_EH_DEV_ENODEV;" in native
checks += 6
print(f"PASS fx-ataerr libata v6.12 donor oracle: {len(DONORS)} pins, {checks} constant/table/rule checks")
