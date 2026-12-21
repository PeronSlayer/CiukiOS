"""T0 payload provenance and real mtools read-back, without building/booting an image."""
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tarfile
import tempfile
import time
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


image = load("image_payload_build", ROOT / "scripts/build_image.py")
dos = load("image_dos_build", ROOT / "scripts/build_dos_image.py")
lua = load("lua_payload_build", ROOT / "apps/lua/build_lua.py")


class ImagePayloadTests(unittest.TestCase):
    @unittest.skipUnless(all(shutil.which(t) for t in ("mkfs.fat", "mmd", "mcopy")), "mtools required")
    def test_wallpapers_use_epoch_instead_of_checkout_mtimes(self):
        source = self.work / "wall.bin"
        source.write_bytes(b"identical wallpaper bytes")
        normal = self.work / "normal.bin"
        normal.write_bytes(b"ordinary payload")
        volumes = []
        for index, mtime in enumerate((1609459200, 946684800)):
            volume = self.work / f"timestamps-{index}.fat"
            with volume.open("wb") as stream:
                stream.truncate(4 * 1024 * 1024)
            subprocess.run(["mkfs.fat", "--invariant", str(volume)], check=True, stdout=subprocess.DEVNULL)
            os.utime(source, (mtime, mtime))
            os.utime(normal, (mtime, mtime))
            # Deliberately different host timezone, independent of both source
            # mtimes. The production helper must force UTC for directories too.
            with patch.dict(os.environ, SOURCE_DATE_EPOCH="1262347200", TZ="Pacific/Honolulu"):
                image.populate_payloads(volume, {"/system/wallpapers/wall.bin": source, "/normal.bin": normal},
                                        {"/system", "/system/wallpapers"})
            self.assertEqual(source.stat().st_mtime, mtime)
            self.assertEqual(normal.stat().st_mtime, mtime)
            volumes.append(volume.read_bytes())
        self.assertEqual(volumes[0], volumes[1])
        # Inspect the on-disk short entries independently of mtools' listing:
        # creation, access and write dates all carry the build epoch (UTC).
        from datetime import datetime, timezone
        stamp = datetime.fromtimestamp(1262347200, timezone.utc)
        fat_date = ((stamp.year - 1980) << 9) | (stamp.month << 5) | stamp.day
        fat_time = (stamp.hour << 11) | (stamp.minute << 5) | (stamp.second // 2)
        for name in (b"WALL    BIN", b"NORMAL  BIN", b"SYSTEM     ", b"WALLPA~1   "):
            offset = volumes[0].index(name)
            entry = volumes[0][offset:offset + 32]
            self.assertEqual(struct.unpack_from("<HHH", entry, 14), (fat_time, fat_date, fat_date))
            self.assertEqual(struct.unpack_from("<HH", entry, 22), (fat_time, fat_date))

    def test_volume_serial_from_build_clock(self):
        """fx-sshchk: FORMAT's date/time serial from the build clock; mkfs.fat takes -i after --invariant."""
        # 2026-11-21 16:45:30 UTC: (11<<8|21)+(30<<8) = 0x2915, (16<<8|45)+2026 = 0x1817
        epoch = 1795279530
        self.assertEqual(image.format_serial(epoch), 0x18172915)
        self.assertNotEqual(image.format_serial(epoch), image.format_serial(epoch + 1))
        self.assertNotEqual(image.format_serial(epoch), 0x1234ABCD)
        # fx-sshchk decision 5: the MBR disk signature is per build, reproducible, never the Setup CD's
        self.assertEqual(image.disk_signature(epoch), image.disk_signature(epoch))
        self.assertNotEqual(image.disk_signature(epoch), image.disk_signature(epoch + 1))
        self.assertNotIn(image.disk_signature(epoch), (0, 0x4B554943))
        source = (ROOT / 'scripts/build_image.py').read_text()
        self.assertIn('struct.pack_into("<I", mbr, 440, disk_signature(build_clock["utc_epoch"]))', source)
        self.assertNotIn('struct.pack_into("<I", mbr, 440, 0x4B554943)', source)
        if not shutil.which('mkfs.fat'):
            self.skipTest('mkfs.fat missing')
        out = ROOT / 'build/host/image-serial'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=out) as temporary:
            volume = Path(temporary) / 'volume.fat'
            images = []
            for _ in range(2):
                with volume.open('wb') as stream:
                    stream.truncate(40 * 1024 * 1024)
                subprocess.run(['mkfs.fat', '--invariant', '-i', f'{image.format_serial(epoch):08x}', '-F', '32', '-n', 'CIUKIOS', str(volume)],
                               check=True, stdout=subprocess.DEVNULL)
                images.append(volume.read_bytes())
            self.assertEqual(images[0], images[1])   # reproducible
            self.assertEqual(struct.unpack_from('<I', images[0], 67)[0], 0x18172915)
            self.assertEqual(image.volume_identity(volume) & 0xFFFFFFFF, 0x18172915)

    def test_fresh_clock_region(self):
        sources = image.default_settings_payloads()
        self.assertEqual(set(sources), {"/system/settings/desktop.cfg"})
        settings = sources["/system/settings/desktop.cfg"].read_text()
        values = dict(line.split("=", 1) for line in settings.splitlines()
                      if line and not line.startswith("#"))
        self.assertEqual(values, {"regional_locale": "it_IT", "ui_language": "en"})
        records = image.payload_records(sources)
        self.assertEqual(records[0]["sha256"], hashlib.sha256(settings.encode()).hexdigest())
        update = load("clock_update", ROOT / "scripts/make_update.py")
        self.assertEqual(update.manifest_files({"payloads": records}), {})
        self.assertEqual(image.stage_sfc(self.work / "clock-sfc", sources), 0)
        # This is a small host FAT fixture, not a kernel/image build.
        if shutil.which("mkfs.fat") and shutil.which("mcopy"):
            volume = self.work / "clock-fat.img"
            with volume.open("wb") as stream:
                stream.truncate(4 * 1024 * 1024)
            subprocess.run(["mkfs.fat", str(volume)], check=True, stdout=subprocess.DEVNULL)
            directories = {"/system", "/system/settings"}
            image.populate_payloads(volume, sources, directories)
            with patch.object(image, "PART_LBA", 0):
                image.check_payloads(volume, image.payload_records(sources), directories)
        print("PASS fresh clock region: Italy, English UI, mutable settings, payload hash and FAT read-back")

    def soundfont_fixture(self):
        folder=self.work/'soundfonts';folder.mkdir()
        record=json.loads((ROOT/'assets/audio/soundfonts/inventory.json').read_text())
        for row in record['banks']:
            if row['file']=='FluidR3_Ciuki.sf2':
                data=b'reduced bank fixture';(folder/row['file']).write_bytes(data)
                row.update(bytes=len(data),sha256=hashlib.sha256(data).hexdigest())
        (folder/'inventory.json').write_text(json.dumps(record))
        for name in ('LICENSE-FluidR3.txt','AUTHORS-FluidR3.txt'):(folder/name).write_text(name)
        # fx-dxextras: the DirectMusic GM collection derived from the reduced bank.
        reduced=next(b for b in record['banks'] if b['file']=='FluidR3_Ciuki.sf2')
        dls=b'RIFF dls fixture';(folder/'FluidR3_Ciuki.dls').write_bytes(dls)
        (folder/'dls.json').write_text(json.dumps(dict(schema=1,file='FluidR3_Ciuki.dls',license='MIT',
            input_sha256=reduced['sha256'],archive_sha256=record['archive_sha256'],gm_programs=128,drum_kits=1,
            bytes=len(dls),sha256=hashlib.sha256(dls).hexdigest())))
        return folder

    def test_soundfont_reduced_disk_and_pinned_optional_record(self):
        folder=self.soundfont_fixture()
        sources,_=image.soundfont_payloads(folder)
        reduced='/system/SoundFonts/FluidR3_Ciuki.sf2';full='/system/SoundFonts/FluidR3_GM.sf3'
        self.assertIn(reduced,sources);self.assertNotIn(full,sources)
        record=image.soundfont_optional_records(folder)
        self.assertEqual(record,[dict(path=full,size=26966862,
            sha256='8ccb4592436ce88e20a5f8eca7cd3db5a96300eab454ca63ce76442d6284668e')])
        image.stage_sfc(self.work/'sfc',sources)
        baseline=sources['/System/SFC.LST'].read_text()
        self.assertIn(reduced,baseline);self.assertNotIn('FluidR3_GM',baseline)
        with self.assertRaisesRegex(ValueError,'bank size/hash'):image.soundfont_payloads(folder,optional=True)
        (folder/'FluidR3_GM.sf3').write_bytes(b'corrupt')
        with self.assertRaisesRegex(ValueError,'bank size/hash'):image.soundfont_payloads(folder,optional=True)
        inventory=json.loads((folder/'inventory.json').read_text())
        inventory['banks'][0]['sha256']='0'*64
        (folder/'inventory.json').write_text(json.dumps(inventory))
        with self.assertRaisesRegex(ValueError,'full FluidR3 pin'):image.soundfont_optional_records(folder)

    def test_dmusic_gm_collection_staged_and_checked(self):
        """fx-dxextras: the DLS GM collection is a required system payload at
        the path the registry's GMFilePath names; a changed file, a record of
        another reduced bank or a missing record is refused."""
        folder=self.soundfont_fixture()
        sources,_=image.soundfont_payloads(folder)
        self.assertEqual(sources[image.GM_COLLECTION],folder/'FluidR3_Ciuki.dls')
        self.assertIn('/system/soundfonts/fluidr3_ciuki.dls',image.SFC_INCLUDE)
        (folder/'FluidR3_Ciuki.dls').write_bytes(b'RIFF dls fixturX')
        with self.assertRaisesRegex(ValueError,'GM collection size/hash'):image.soundfont_payloads(folder)
        record=json.loads((folder/'dls.json').read_text());record['input_sha256']='0'*64
        (folder/'dls.json').write_text(json.dumps(record))
        with self.assertRaisesRegex(ValueError,'GM collection record'):image.soundfont_payloads(folder)
        (folder/'dls.json').unlink()
        with self.assertRaisesRegex(ValueError,'GM collection missing'):image.soundfont_payloads(folder)
        print('PASS DirectMusic GM collection: staged at /system/SoundFonts/FluidR3_Ciuki.dls (GMFilePath), in the SFC identity, changed bytes/record refused')

    def test_soundfont_required_bank_corruption_refused(self):
        folder=self.soundfont_fixture();(folder/'FluidR3_Ciuki.sf2').write_bytes(b'corrupt')
        with self.assertRaisesRegex(ValueError,'bank size/hash'):image.soundfont_payloads(folder)

    def test_mail_unicode_tables_notice(self):
        # fx-mail round 3 (decision D5): the Apache-2.0 notice of the RISC OS !Unicode tables Mail links,
        # written by apps/mail/parserutils.py beside the generated tables in the desktop build.
        sources = image.desktop_license_payloads()
        self.assertEqual(sources["/system/licenses/Mail-Unicode-tables-NOTICE.txt"],
                         image.DESKTOP / "temp/mail-parserutils/unicode/NOTICE-unicode-tables.txt")
        desktop = (ROOT / "apps/desktop/build_desktop.py").read_text()
        self.assertIn('temp = OUT / "temp"', desktop); self.assertIn('mail_parserutils(temp / "mail-parserutils")', desktop)
        tables = (ROOT / "apps/mail/parserutils.py").read_text()
        self.assertIn('out = folder / "unicode"', tables); self.assertIn('(out / "NOTICE-unicode-tables.txt")', tables)

    def test_tiff_fax_notice_and_source_provenance(self):
        sources = image.desktop_license_payloads()
        vendor = ROOT / "third_party/tiff"
        self.assertEqual(sources["/system/licenses/TIFF-fax.txt"], vendor / "LICENSE")
        self.assertEqual(sources["/system/licenses/TIFF-fax-UPSTREAM.json"], vendor / "UPSTREAM.json")
        record = json.loads((vendor / "UPSTREAM.json").read_text())
        table = (vendor / "t4.h").read_bytes()
        self.assertEqual(hashlib.sha256(table).hexdigest(), record["vendored_sha256"])
        original = table.replace(b"static const tableentry TIFFFax", b"const tableentry TIFFFax")
        self.assertEqual(hashlib.sha256(original).hexdigest(), record["source_sha256"])
        self.assertEqual((vendor / "LICENSE").read_text().strip(),
                         table.decode().split("\n#ifndef", 1)[0].strip())

    def test_startup_disk_qualified_inputs(self):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='rescue-inputs-',dir=parent) as temporary:
            folder=Path(temporary);source=folder/'source.img'
            # Small independent FAT16 fixture. No loader/kernel/image build.
            start,sectors,fats,roots,data=1,4192,17,35,37
            mbr=bytearray(512);mbr[450]=6;mbr[510:]=b'\x55\xaa';struct.pack_into('<II',mbr,454,start,sectors)
            boot=bytearray(512);struct.pack_into('<HBHBHHBHHHII',boot,11,512,1,1,2,32,sectors,0xf8,fats,32,2,0,0);boot[510:]=b'\x55\xaa'
            fat=bytearray(fats*512);struct.pack_into('<HH',fat,0,0xfff8,0xffff)
            directory=bytearray(1024);contents={'KERNEL.SYS':b'qualified kernel'*110,'COMMAND.COM':b'pinned shell'*75}
            identity={};cluster=2
            with source.open('wb') as stream:
                stream.truncate((sectors+1)*512);stream.seek(0);stream.write(mbr);stream.write(boot)
                for index,(name,blob) in enumerate(contents.items()):
                    count=(len(blob)+511)//512;stem,ext=name.split('.')
                    entry=bytearray(32);entry[:11]=(stem.ljust(8)+ext).encode();entry[11]=0x20
                    struct.pack_into('<H',entry,26,cluster);struct.pack_into('<I',entry,28,len(blob));directory[index*32:(index+1)*32]=entry
                    for i in range(count):struct.pack_into('<H',fat,(cluster+i)*2,0xffff if i==count-1 else cluster+i+1)
                    stream.seek((start+data+cluster-2)*512);stream.write(blob)
                    identity['kernel' if index==0 else 'shell']={'sha256':hashlib.sha256(blob).hexdigest()};cluster+=count
                for lba in (1,1+fats):stream.seek((start+lba)*512);stream.write(fat)
                stream.seek((start+roots)*512);stream.write(directory)
            notices=folder/'notices';notices.mkdir()
            for name in ('CIUKIDOS.TXT','FDK-GPL2.TXT','FREECOM.TXT','SUPPL.TXT'):(notices/name).write_text(name+' preserved')
            paths=image.startup_disk_payloads(source,identity,notices,folder/'rescue')
            self.assertEqual(set(paths),{'/system/rescue/'+n for n in ('KERNEL.SYS','COMMAND.COM','BOOT12.BIN','COPYING.TXT','XCDROM.SYS','SHSUCDX.COM','CDNOTICE.TXT','FDISK.EXE','FDISK.INI','FDISKPT.INI','FORMAT.EXE','CHKDSK.EXE','SYS.COM','TOOLS.TXT','DOSFSCK.EXE')})
            for name,blob in contents.items():self.assertEqual(paths['/system/rescue/'+name].read_bytes(),blob)
            notice=paths['/system/rescue/COPYING.TXT'].read_text()
            for name in ('CIUKIDOS.TXT','FDK-GPL2.TXT','FREECOM.TXT','SUPPL.TXT'):self.assertIn(name+' preserved',notice)
            self.assertEqual(paths['/system/rescue/BOOT12.BIN'].read_bytes(),(ROOT/'third_party/freedos/1.3/boot12.bin').read_bytes())
            identity['kernel']['sha256']='0'*64
            with self.assertRaisesRegex(ValueError,'rescue source identity'):image.startup_disk_payloads(source,identity,notices,folder/'wrong')
        print('PASS Startup Disk inputs: qualified kernel/shell identity, pinned FAT12 sector, all notices and stale-kernel refusal')

    def test_firmware_delivery_and_sfc(self):
        sources, directories, record = image.firmware_payloads()
        self.assertIn("/System/firmware", directories)
        firmware = sources["/System/firmware/r128_cce.bin"].read_bytes()
        self.assertEqual(len(firmware), 256 * 8)
        self.assertEqual(hashlib.sha256(firmware).hexdigest(),
                         "13a9e203bd49387926088448d2dc45d1e442bfc0646bf2255da5c17c959e3f63")
        self.assertEqual(firmware[:8], b"\0\0\0\0\x10\x80\x38\0")
        whence = sources["/System/firmware/r128-WHENCE.txt"].read_text()
        self.assertIn("File: r128/r128_cce.bin", whence)
        self.assertIn("Licence: MIT", whence)
        self.assertIn("Copyright 2000 Advanced Micro Devices, Inc.", whence)
        self.assertIn("Permission is hereby granted", sources["/System/firmware/r128-LICENSE.txt"].read_text())
        self.assertEqual(len(record["files"]), 9)   # r128 (3) + fx-r300 round 5 R300/R420 (4) + fx-radeonops R100/R200 (2)
        image.stage_sfc(self.work / "sfc", sources)
        baseline = sources["/System/SFC.LST"].read_text()
        for row in record["files"]:
            self.assertIn(f'{row["sha256"]} {row["size"]} {row["path"]}', baseline)

    def test_r300_r420_firmware_delivery(self):
        """fx-r300 round 5 (directive item 3): the CP microcode of the
        R300/R4xx KMS module in the image's firmware folder, the bytes of the
        pinned linux-firmware copy, with the WHENCE notice and the licence;
        T1 (check_payloads) reads every payload back from the built image."""
        sources, directories, record = image.firmware_payloads(stage=self.work / "fw-stage")
        self.assertIn("/System/firmware", directories)
        # fx-gpuplat round 6 (N6): the Linux name below the FIRMWARE folder.
        self.assertIn("/System/firmware/radeon", directories)
        pinned = json.loads((ROOT / "third_party/linux-firmware/radeon/UPSTREAM.json").read_text())["files"]
        manifest = sources["/System/firmware/manifest.txt"].read_text().splitlines()
        for name in ("R300_cp.bin", "R420_cp.bin"):
            self.assertNotIn("/System/firmware/" + name, sources)
            data = sources["/System/firmware/radeon/" + name].read_bytes()
            self.assertIn(f"{pinned['radeon/' + name]} 2048 radeon/{name}", manifest)
            # r100_cp_init_microcode: a non-zero multiple of 8 bytes; the ME RAM holds 256 entries
            self.assertEqual(len(data), 2048)
            self.assertEqual(hashlib.sha256(data).hexdigest(), pinned["radeon/" + name])
            self.assertEqual(data, (ROOT / "third_party/linux-firmware/radeon" / name).read_bytes())
        whence = sources["/System/firmware/radeon-r300-WHENCE.txt"].read_text()
        self.assertIn("File: radeon/R300_cp.bin", whence)
        self.assertIn("File: radeon/R420_cp.bin", whence)
        self.assertIn("SPDX-License-Identifier: MIT", whence)
        self.assertIn("Permission is hereby granted", sources["/System/firmware/radeon-r300-LICENSE.txt"].read_text())
        self.assertIn("radeon_r300", record["provenance"])
        image.stage_sfc(self.work / "sfc-r300", sources)
        baseline = sources["/System/SFC.LST"].read_text()
        for row in record["files"]:
            if row["source"].startswith("radeon-r300/"):
                self.assertIn(f'{row["sha256"]} {row["size"]} {row["path"]}', baseline)
        print("PASS R300/R420 CP microcode delivery: /System/firmware/radeon/R300_cp.bin and R420_cp.bin (their Linux "
              "names, N6) equal the pinned linux-firmware bytes and their manifest.txt lines, WHENCE and MIT licence "
              "beside them, all four in SFC.LST")

    def test_firmware_manifest_for_the_kernel_hook(self):
        """fx-gpuplat round 6 (N6): the FIRMWARE folder's manifest.txt, one
        line per installed file (sha256, bytes, the name below the folder),
        the format src/kernel/drivers/video/linuxdrm/firmware_kernel.c
        checks every request against; only written with a stage folder."""
        sources, directories, record = image.firmware_payloads()
        self.assertNotIn("/System/firmware/manifest.txt", sources)
        sources, directories, record = image.firmware_payloads(stage=self.work / "fw-manifest")
        text = sources["/System/firmware/manifest.txt"].read_text()
        self.assertEqual(text, image.firmware_manifest_text(record))
        lines = text.splitlines()
        self.assertTrue(lines[0].startswith("# CiukiOS firmware manifest 1"))
        rows = [line.split(" ") for line in lines[1:]]
        self.assertEqual(len(rows), len(record["files"]))
        self.assertEqual([r[2] for r in rows], sorted(r[2] for r in rows))
        for digest, size, name in rows:
            data = sources["/System/firmware/" + name].read_bytes()
            self.assertRegex(digest, "^[0-9a-f]{64}$")
            self.assertEqual((digest, int(size)), (hashlib.sha256(data).hexdigest(), len(data)))
            self.assertLessEqual(name.count("/"), 1)
        # Rewritten only when it changes (the image build's stage folder).
        stamp = sources["/System/firmware/manifest.txt"].stat().st_mtime_ns
        image.firmware_payloads(stage=self.work / "fw-manifest")
        self.assertEqual(sources["/System/firmware/manifest.txt"].stat().st_mtime_ns, stamp)
        print("PASS firmware manifest.txt: one sorted line per installed file, sha256/bytes of the installed bytes, "
              "names with at most one subfolder (the kernel firmware hook's input)")

    def test_firmware_delivery_refuses_corruption(self):
        folder = self.work / "firmware"
        shutil.copytree(ROOT / "assets/firmware", folder)
        path = folder / "r128/r128_cce.bin"
        original = path.read_bytes()
        for bad in (original[:-1], bytes([original[0] ^ 1]) + original[1:]):
            path.write_bytes(bad)
            with self.assertRaisesRegex(ValueError, "firmware identity"):
                image.firmware_payloads(folder)
        path.unlink()
        with self.assertRaisesRegex(ValueError, "firmware missing"):
            image.firmware_payloads(folder)
        path.write_bytes(original)
        manifest = folder / "manifest.json"
        record = json.loads(manifest.read_text())
        for key, bad in (("source", "../outside"), ("path", "/System/other.bin"),
                         # round 6 (N6): one subfolder level at most, plain
                         # names, and never the manifest's own name
                         ("path", "/System/firmware/nouveau/nv40/ctxprog.bin"),
                         ("path", "/System/firmware/radeon/../R300_cp.bin"),
                         ("path", "/System/firmware/radeon/R300 cp.bin"),
                         ("path", "/System/firmware/manifest.txt"),
                         ("path", "/System/firmware/")):
            changed = json.loads(json.dumps(record))
            changed["files"][0][key] = bad
            manifest.write_text(json.dumps(changed))
            with self.assertRaisesRegex(ValueError, "firmware .* path"):
                image.firmware_payloads(folder)
        record["files"].append(dict(record["files"][0], path="/System/firmware/R128_CCE.BIN"))
        manifest.write_text(json.dumps(record))
        with self.assertRaisesRegex(ValueError, "duplicate firmware destination"):
            image.firmware_payloads(folder)

    def test_cmipci_notices_are_in_the_payload(self):
        sources = image.desktop_license_payloads()
        for name in ("linux-cmipci-v6.12-NOTICES.txt", "linux-cmipci-v6.12-GPL-2.0.txt"):
            self.assertEqual(sources[f"/system/licenses/{name}"], ROOT / "docs/licenses" / name)
            self.assertTrue(sources[f"/system/licenses/{name}"].is_file())

    def test_ntfs3_fslog_notice_is_in_the_payload(self):
        # fx-ntfslog: the kernel carries the Linux ntfs3 $LogFile replay (GPL-2.0).
        sources = image.desktop_license_payloads()
        name = "linux-ntfs3-fslog-v6.12-NOTICES.txt"
        self.assertEqual(sources[f"/system/licenses/{name}"], ROOT / "docs/licenses" / name)
        self.assertTrue(sources[f"/system/licenses/{name}"].is_file())

    def test_timezone_map_notices_are_in_the_payload(self):
        sources = image.desktop_license_payloads()
        for destination, source in (("Natural-Earth-LICENSE.md", "NATURAL-EARTH-LICENSE.md"),
                                    ("timezone-map-NOTICE.md", "README.md"), ("IANA-zone-tab.txt", "zone.tab")):
            self.assertEqual(sources[f"/system/licenses/{destination}"], ROOT / "assets/maps" / source)
            self.assertTrue(sources[f"/system/licenses/{destination}"].is_file())

    def setUp(self):
        parent = ROOT / "build/host"
        parent.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(prefix="payloads-", dir=parent)
        self.addCleanup(self.temp.cleanup)
        self.work = Path(self.temp.name)

    @unittest.skipUnless(shutil.which("mkfs.fat") and shutil.which("fsck.fat"), "requires FAT tools")
    def test_raw_blackbox_reservation(self):
        import re
        loader = (ROOT / "src/boot/ciukldr/disk.inc").read_text()
        reserved = int(re.search(r"%define CIUKI_FAT_RESERVED_SECTORS (\d+)", loader)[1])
        self.assertEqual(reserved, image.FAT_RESERVED)
        # G29d: the loader takes the reserved-sector count from the BPB (a converted volume may differ from the
        # canonical 160); the define stays the canonical layout the builder and the Black Box use.
        self.assertIn("mov [reserved_sectors], eax", loader)
        self.assertIn("cmp dword [reserved_sectors], 32", loader)
        self.assertEqual(loader.count("add eax, [reserved_sectors]"), 2)
        if shutil.which("nasm"):
            binary = self.work / "loader.bin"
            subprocess.run(["nasm", "-f", "bin", "-I", str(ROOT) + "/",
                            str(ROOT / "src/boot/ciukldr.asm"), "-o", str(binary)], check=True, cwd=ROOT)
            prepared = image.prepare_loader(binary.read_bytes())
            self.assertEqual(prepared[:4], b"CLDR")
            self.assertEqual(len(prepared) % 512, 0)
        volume = self.work / "raw.fat"
        with volume.open("wb") as stream:
            stream.truncate(40 * 1024 * 1024)
        subprocess.run(["mkfs.fat", "--invariant", "-a", "-F", "32", "-s", "1",
                        "-R", str(image.FAT_RESERVED), "-b", "6", str(volume)], check=True)
        with volume.open("rb") as stream:
            before = stream.read(image.FAT_RESERVED * 512)
        image.initialize_blackbox(volume)
        with volume.open("rb") as stream:
            after = stream.read(image.FAT_RESERVED * 512)
        import struct, zlib
        self.assertEqual(before[:8*512], after[:8*512])
        self.assertEqual(before[9*512:32*512], after[9*512:32*512])
        desc = after[8*512:9*512]
        self.assertEqual(struct.unpack_from("<4sIII", desc), (b"CBB1", 1, 32, 128))
        self.assertEqual(struct.unpack_from("<I", desc, 508)[0], zlib.crc32(desc[:508]))
        self.assertEqual(after[32*512:], bytes(65536))
        subprocess.run(["fsck.fat", "-n", str(volume)], check=True)
        with volume.open("r+b") as stream:
            stream.seek(14); stream.write(struct.pack("<H", 32))
        with self.assertRaisesRegex(ValueError, "blackbox reserved geometry"):
            image.initialize_blackbox(volume)

    def test_bootstat_sector_and_sfc_baseline(self):
        """G14: a clean CBS1 record in sector 9 and the SFC.LST baseline."""
        import struct, zlib
        record = image.bootstat_record()
        self.assertEqual((record[:4], record[4], record[5]), (b"CBS1", 0, 1))
        self.assertEqual(struct.unpack_from("<I", record, 508)[0], zlib.crc32(record[5:508], zlib.crc32(record[:4])))
        self.assertEqual(record[6:508], bytes(502))
        volume = self.work / "bootstat.fat"
        volume.write_bytes(bytes(160 * 512))
        image.initialize_bootstat(volume)
        data = volume.read_bytes()
        self.assertEqual(data[9 * 512:10 * 512], record)
        self.assertEqual(data[:9 * 512] + data[10 * 512:], bytes(159 * 512))
        with self.assertRaisesRegex(ValueError, "boot-status sector free"):
            image.initialize_bootstat(volume)
        files = {}
        for name, body in (("/Programs/desktop", b"desktop"), ("/system/VMM.ELF", b"kernel"),
                           ("/System/Registry/System.reg", b"reg"), ("/system/BOOT.CFG", b"cfg"),
                           ("/WINDOWS/SYSTEM/FluidR3_GM.sf3", b"bank"), ("/System/Win32/kernel32.dll", b"dll"),
                           ("/system/cache/x", b"cache"), ("/Documents/a.txt", b"doc")):
            path = self.work / ("src" + str(len(files)))
            path.write_bytes(body)
            files[name] = path
        count = image.stage_sfc(self.work / "sfc", files)
        self.assertEqual(count, 4)
        lines = files["/System/SFC.LST"].read_text().splitlines()
        self.assertTrue(lines[0].startswith("; CiukiOS System File Checker"))
        self.assertEqual(lines[1:], [f"{hashlib.sha256(b).hexdigest()} {len(b)} {n}" for n, b in
                                     (("/Programs/desktop", b"desktop"), ("/system/VMM.ELF", b"kernel"),
                                      ("/System/Win32/kernel32.dll", b"dll"),
                                      ("/WINDOWS/SYSTEM/FluidR3_GM.sf3", b"bank"))])

    def test_registry_seed_and_payload_readback(self):
        with patch.object(image, "git_identity", return_value=("abc123", "clean")):
            sources, directories = image.registry_payloads(self.work / "registry")
        # sec-k06: the machine roots live in the SYSTEM broker's backing tree.
        machine = "/System/Security/Registry/Machine"
        self.assertEqual(set(sources), {machine + "/System.reg", machine + "/Programs.reg"})
        self.assertEqual(directories, {"/System", "/System/Security", "/System/Security/Registry", machine})
        self.assertEqual(sources[machine + "/Programs.reg"].read_text(encoding="utf-8"),
                         "; ciuki-registry generation=0\n[Programs]\n")
        text = sources[machine + "/System.reg"].read_text(encoding="utf-8")
        self.assertIn("; ciuki-registry generation=1", text)
        self.assertIn("[System\\Version]", text)
        self.assertIn('name = "CiukiOS"', text)
        self.assertIn('version = ' + json.dumps(image.read_version()["display"]), text)
        self.assertIn('build = "abc123"', text)
        self.assertIn("[System\\Identity]", text)
        self.assertIn('Tagline = "Classic computing, one woof at a time."', text)
        records = image.payload_records(sources)
        system = next(r for r in records if r["path"] == machine + "/System.reg")
        self.assertEqual(system["size"], len(text.encode("utf-8")))
        self.assertEqual(system["sha256"], hashlib.sha256(text.encode("utf-8")).hexdigest())
        if all(shutil.which(t) for t in ("mkfs.fat", "mmd", "mcopy", "mdir")):
            volume = self.work / "registry.fat"
            with volume.open("wb") as stream:
                stream.truncate(8 * 1024 * 1024)
            subprocess.run(["mkfs.fat", str(volume)], check=True, stdout=subprocess.DEVNULL)
            image.populate_payloads(volume, sources, directories)
            with patch.object(image, "PART_LBA", 0):
                image.check_payloads(volume, records, directories)

    def test_records_and_manifest_include_every_payload(self):
        a, b = self.work / "binary", self.work / "empty"
        a.write_bytes(bytes(range(256)) * 256)
        b.write_bytes(b"")
        sources = {"/system/tests/long-name.lua": a, "/Programs/empty": b}
        records = image.payload_records(sources)
        self.assertEqual([p["path"] for p in records], sorted(sources))
        self.assertEqual(records[1], {"path": "/system/tests/long-name.lua",
                                     "sha256": hashlib.sha256(a.read_bytes()).hexdigest(),
                                     "size": 65536, "attributes": 32})
        disk = self.work / "disk.img"
        # The kernel build records its UTC epoch and binds it to the ELF hash;
        # the image builder consumes that record rather than choosing a new time.
        clock_record = {"utc_epoch": int(time.time()), "kernel_sha256": image.sha256(a)}
        (self.work / "build-clock.json").write_text(json.dumps(clock_record, indent=2) + "\n")
        with patch.object(image, "git_identity", return_value=("unknown", "unknown")):
            image.write_manifest(disk, a, "image-hash", records, {"sdk_manifest_sha256": "sdk-hash"},
                                 directories={"/Documents", "/Documents/Empty"}, boot_cfg=b"safe=0 serial=1  \r\n")
        manifest = json.loads((self.work / "build-manifest.json").read_text())
        self.assertEqual(manifest["payloads"], records)
        self.assertEqual(manifest["boot_cfg_template"], "safe=0 serial=1  \r\n")
        self.assertEqual(manifest["boot_cfg_sha256"], hashlib.sha256(b"safe=0 serial=1  \r\n").hexdigest())
        self.assertEqual(manifest["directories"], [{"path": p, "attributes": 16} for p in ("/Documents", "/Documents/Empty")])
        self.assertEqual(manifest["sdk_manifest_sha256"], "sdk-hash")
        self.assertEqual(manifest["image_sha256"], "image-hash")
        self.assertEqual(manifest["build_epoch"], clock_record["utc_epoch"])
        self.assertEqual(manifest["kernel_sha256"], clock_record["kernel_sha256"])
        self.assertEqual(image.IMAGE_BYTES, 512 * 1024 * 1024)
        self.assertEqual(image.PART_LBA, 2048)

    def test_base_dos_layout_defaults_remain_128_mib(self):
        self.assertEqual((dos.SECTORS, dos.SPC, dos.RESERVED, dos.FAT_SECTORS, dos.ROOT_SECTORS, dos.DATA_LBA),
                         (262144, 8, 73, 128, 32, 361))
        boot = bytearray(512); boot[:3] = b"\xeb\x3c\x90"
        struct.pack_into("<HBHBHHBHHHII", boot, 11, 512, 8, 73, 2, 512, 0, 0xf8, 128, 63, 16, 0, 262144)
        boot[510:] = b"\x55\xaa"
        fixture = self.work / "base-layout.img"
        dos.write_fat16(fixture, bytes(boot), b"fixture loader", {"/BASE.TXT": b"Base recipe fixture\n"})
        self.assertEqual(fixture.stat().st_size, 128 * 1024**2)
        # Golden bytes from the pre-fx-relbeta2 recipe, including its zero tail.
        self.assertEqual(dos.digest(fixture), "6cd94677b1d97fd331236563068d26960fc7ed407917ac37198a6f5b0c6a01b0")

    @unittest.skipUnless(all(shutil.which(t) for t in ("mkfs.fat", "mmd", "mcopy", "mdir", "mrd")),
                         "requires mtools and mkfs.fat")
    def test_real_fat_readback_rejects_changed_missing_and_wrong_size(self):
        # Small host FAT fixture, not a canonical image build or a copied image.
        volume = self.work / "fixture.fat"
        with volume.open("wb") as stream:
            stream.truncate(8 * 1024 * 1024)
        subprocess.run(["mkfs.fat", str(volume)], check=True, stdout=subprocess.DEVNULL)
        source = self.work / "data"
        source.write_bytes(bytes(range(256)) * 256 + b"\0\r\n\xff")
        empty = self.work / "empty"
        empty.write_bytes(b"")
        directories = {"/Programs", "/tmp", "/Documents", "/System", "/Games", "/system/tests",
                       "/system/tests/lua-5.4.8-tests", "/system/tests/lua-5.4.8-tests/libs",
                       "/system/tests/lua-5.4.8-tests/libs/P1"}
        sources = {"/system/tests/lua-5.4.8-tests/long-name.lua": source, "/Programs/empty": empty}
        image.populate_payloads(volume, sources, directories)
        records = image.payload_records(sources)
        with patch.object(image, "PART_LBA", 0):
            image.check_payloads(volume, records, directories)
            # Preserve disk spelling while lowercase System paths and the
            # kernel's uppercase GAMES path still resolve.
            image.check_payloads(volume, records, {"/programs", "/documents", "/system", "/GAMES"})
            wrong_size = [dict(records[1], size=records[1]["size"] + 1)]
            with self.assertRaisesRegex(ValueError, "payload size"):
                image.check_payloads(volume, wrong_size, directories)
            source.write_bytes(b"X" * records[1]["size"])
            subprocess.run(["mcopy", "-o", "-i", str(volume), str(source),
                            "::" + records[1]["path"]], check=True)
            with self.assertRaisesRegex(ValueError, "payload SHA-256"):
                image.check_payloads(volume, records, directories)
            with self.assertRaises(subprocess.CalledProcessError):
                image.check_payloads(volume, [{"path": "/Programs/missing", "size": 0,
                                              "sha256": records[0]["sha256"]}], directories)
            # Case-insensitive existence is insufficient for the display contract.
            subprocess.run(["mrd", "-i", str(volume), "::/Games"], check=True)
            subprocess.run(["mmd", "-i", str(volume), "::/GAMES"], check=True)
            with self.assertRaisesRegex(ValueError, "directory display name: Games"):
                image.check_payloads(volume, [], directories)

    @unittest.skipUnless((ROOT / "build/f0/dos/UNIFIED.IMG").is_file() and
                         all(shutil.which(t) for t in ("mkfs.fat", "mmd", "mcopy", "mdir")),
                         "run python3 scripts/build_dos_image.py first; requires mtools")
    def test_games_disk_payloads(self):
        """Owner decision 2026-10-12: the shareware games disk at /Games/CIUKIGAM.IMG with the
        packages' licence documents and provenance; the guard accepts only pinned shareware files."""
        sources, directories, metadata, free = image.games_payloads(ROOT / "build/f0/dos/UNIFIED.IMG",
                                                                    self.work / "games/CIUKIGAM.IMG")
        licences = {f"/system/licenses/{p}-{n}" for p, n in (("wolf3d-shareware", "VENDOR.DOC"),
                    ("wolf3d-shareware", "FILE_ID.DIZ"), ("wolf3d-shareware", "UPSTREAM.json"),
                    ("doom-shareware", "README.TXT"), ("doom-shareware", "DOOMS_19.DAT"), ("doom-shareware", "UPSTREAM.json"), ("quake-shareware", "SLICNSE.TXT"),
                    ("quake-shareware", "LICINFO.TXT"), ("quake-shareware", "UPSTREAM.json"),
                    ("war2-demo", "VENDOR.TXT"), ("war2-demo", "README.TXT"), ("war2-demo", "UPSTREAM.json"),
                    ("duke3d-shareware", "LICENSE.TXT"), ("duke3d-shareware", "UPSTREAM.json"))}   # fx-duke-t23
        self.assertEqual(set(sources), {"/Games/CIUKIGAM.IMG"} | licences)
        # Owner request 2026-10-25: Blizzard's licence notice travels with the Warcraft II demo.
        self.assertEqual(sources["/system/licenses/war2-demo-VENDOR.TXT"].read_bytes(),
                         (ROOT / "third_party/games/war2-demo/VENDOR.TXT").read_bytes())
        self.assertIn("war2-demo", [p["name"] for p in metadata["packages"]])
        self.assertTrue({"/WAR2/WAR2.EXE", "/WAR2/DEMODATA/MAINDAT.WAR", "/WAR2/DRIVERS/DIG.INI"} <=
                        {f["path"] for f in metadata["files"]})
        self.assertTrue({"/Games", "/system/licenses"} <= directories)
        self.assertNotIn("checkers", metadata)
        records = image.payload_records(sources)
        disk = next(r for r in records if r["path"] == "/Games/CIUKIGAM.IMG")
        self.assertEqual((disk["sha256"], disk["size"]), (metadata["image_sha256"], metadata["size"]))
        self.assertLess(disk["size"], 128 * 1024 * 1024)
        self.assertTrue(all(f["redistribution"] in ("free", "ciukios") for f in metadata["files"]))
        names = {f["path"].rsplit("/", 1)[1] for f in metadata["files"]}
        self.assertFalse({n for n in names if dos.REGISTERED_DATA.fullmatch(n)})
        # The shareware README.TXT equals the registered release's: only the pin admits it.
        local = self.work / "third_party/Doom"
        local.mkdir(parents=True)
        shutil.copyfile(sources["/system/licenses/doom-shareware-README.TXT"], local / "README.TXT")
        (local / "DOOM.WAD").write_bytes(b"IWAD" + bytes(100))
        payloads = {r["path"]: r["sha256"] for r in records}
        dos.refuse_local_payloads(payloads, self.work, free=free)
        with self.assertRaisesRegex(SystemExit, "local commercial payload"):
            dos.refuse_local_payloads(payloads, self.work)
        with self.assertRaisesRegex(SystemExit, "registered game data"):
            dos.refuse_local_payloads({**payloads, "/Games/DOOM.WAD": hashlib.sha256((local / "DOOM.WAD").read_bytes()).hexdigest()},
                                      self.work, free=free)
        # The FAT32 read-back the image build performs.
        volume = self.work / "games.fat"
        with volume.open("wb") as stream:
            stream.truncate(128 * 1024 * 1024)
        subprocess.run(["mkfs.fat", str(volume)], check=True, stdout=subprocess.DEVNULL)
        image.populate_payloads(volume, sources, {"/System"} | directories)
        with patch.object(image, "PART_LBA", 0):
            image.check_payloads(volume, records, directories)
        # build() installs it and hands the same pin set to the guard.
        text = (ROOT / "scripts/build_image.py").read_text()
        self.assertIn("dos_payloads(out)", text)
        self.assertIn("refuse_local_payloads({p[\"path\"]: p[\"sha256\"] for p in payloads}, free=free)", text)

    def test_archive_rejects_traversal_and_links(self):
        for name, kind in (("lua-5.4.8-tests/../../escape", tarfile.REGTYPE),
                           ("lua-5.4.8-tests/link", tarfile.SYMTYPE)):
            archive = self.work / "bad.tar"
            with tarfile.open(archive, "w") as out:
                entry = tarfile.TarInfo(name)
                entry.type = kind
                if kind == tarfile.SYMTYPE:
                    entry.linkname = "../../escape"
                    out.addfile(entry)
                else:
                    entry.size = 1
                    out.addfile(entry, io.BytesIO(b"x"))
            with self.assertRaisesRegex(ValueError, "unexpected archive member"):
                lua.extract(archive, self.work / "extracted", lua.TEST_DIR)
        self.assertFalse((self.work / "escape").exists())

    def test_bad_archive_fails_before_replacing_output(self):
        archive = self.work / "bad.tar.gz"
        archive.write_bytes(b"wrong archive")
        sentinel = self.work / "existing/manifest.json"
        sentinel.parent.mkdir()
        sentinel.write_bytes(b"previous build")
        with patch.object(lua, "OUT", sentinel.parent):
            with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                lua.build(archive, archive, 1)
        self.assertEqual(sentinel.read_bytes(), b"previous build")

    def test_built_payloads_match_complete_unmodified_archive_inventory(self):
        for label, directory in (("Lua SDK", lua.OUT), ("SDK", image.SDK),
                                 ("Desktop payload", image.DESKTOP)):
            if not (directory / "manifest.json").is_file():
                self.skipTest(f"{label} build not present")
        sources, directories, metadata = image.application_payloads()
        manifest = json.loads((lua.OUT / "manifest.json").read_text())
        expected = {image.TEST_PATH + "/" + n for n in manifest["test_files"]} | {image.TEST_PATH + "/ciuki-f2.lua"}
        self.assertEqual({n for n in sources if n.startswith(image.TEST_PATH + "/")}, expected)
        self.assertTrue({"/Programs", "/tmp", "/Documents", "/System",
                         image.TEST_PATH + "/libs/P1"}.issubset(directories))
        self.assertEqual(metadata["lua"]["archives"],
                         json.loads((ROOT / "config/sdk-pins.json").read_text())["lua"])
        for name in ("/Programs/lua", "/System/tests/libc_smoke", "/system/tests/ciuki-f2.lua"):
            self.assertIn(name, sources)
        self.assertIn(image.TEST_PATH + "/ciuki-f2.lua", sources)
        self.assertIn("/system/tests/app-gate.meta", sources)
        # An extra edited upstream test must not be silently copied onto the volume.
        extra = lua.OUT / lua.TEST_DIR / "unexpected.lua"
        extra.write_text("error('unexpected')\n")
        try:
            with self.assertRaisesRegex(ValueError, "stale Lua"):
                image.application_payloads()
        finally:
            extra.unlink()

    def test_unbuilt_payloads_skip_before_inventory_validation(self):
        lua_out, sdk_out, desktop_out = (self.work / name for name in ("lua", "sdk", "desktop"))
        for directory in (lua_out, sdk_out, desktop_out):
            directory.mkdir()
            (directory / "manifest.json").write_text("{}")
        for label, directory in (("Lua SDK", lua_out), ("SDK", sdk_out),
                                 ("Desktop payload", desktop_out)):
            with self.subTest(payload=label):
                manifest = directory / "manifest.json"
                manifest.unlink()
                with patch.object(lua, "OUT", lua_out), patch.object(image, "SDK", sdk_out), \
                        patch.object(image, "DESKTOP", desktop_out), \
                        patch.object(image, "application_payloads") as inventory:
                    with self.assertRaisesRegex(unittest.SkipTest, f"{label} build not present"):
                        self.test_built_payloads_match_complete_unmodified_archive_inventory()
                    inventory.assert_not_called()
                manifest.write_text("{}")


if __name__ == "__main__":
    unittest.main()
