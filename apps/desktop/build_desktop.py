#!/usr/bin/env python3
"""Build and inspect desktop, demo, libdeskui, Files, Tasks, CiukNote, the Control Panel, Terminal and the accessories using the static Ciuki SDK."""
# SPDX-License-Identifier: MIT
import hashlib
import importlib.util
import json
import os
import runpy
from pathlib import Path
import subprocess
import sys
import time

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/apps/desktop"
SDK = ROOT / "build/tools/ciuki-sdk"
CFLAGS = ["-O2", "-Wall", "-Wextra", "-Werror"]
# Tango-first store, selected supplements, PNG assets and per-icon provenance.
_icon_spec = importlib.util.spec_from_file_location("desktop_system_icons", ROOT / "apps/desktop/system_icons.py")
_system_icons = importlib.util.module_from_spec(_icon_spec)
_icon_spec.loader.exec_module(_system_icons)
ICON_NOTICES = _system_icons.NOTICES
ICON_FILES = ("tango.cis", *ICON_NOTICES, *_system_icons.output_names())
# Accessories recovered from the 0.8 line (apps/accessories; launcher names in apps/desktop/catalog.h).
ACCESSORIES = {
    "briefcase": ["briefcase_main.c", "briefcase_view.c", "briefcase.c", "com_bridge.c", "../files/model.c", "../files/vfs.c", "../../src/kernel/lib/sha256.c"],
    "clipbrd": ["clipbrd_main.c"],
    "calc": ["calc_main.c", "calc_view.c", "calc_model.c"],
    "charmap": ["charmap_main.c", "charmap_view.c", "charmap_model.c"],
    "clock": ["clock_main.c", "clock_view.c", "clock_model.c"],
    "help": ["help_main.c", "help_view.c", "help_topics.c", "help_navigation.c", "help_wizard.c",
             "helpfile.c", "help_hlp.c", "help_chm.c", "help_markup.c", "help_render.c", "viewer_stb.c",
             "../../sdk/win32/lz32/mspack/chmd.c", "../../sdk/win32/lz32/mspack/lzxd.c"],
    "logview": ["logview_main.c", "logview_view.c", "logview_model.c"],   # G13: boot, NetSurf, Setup and crash logs
    "quickview": ["quickview_main.c", "quickview_view.c", "quickview_model.c", "quickview_version.c", "viewer_model.c", "viewer_stb.c"],   # FM-32
    "mixer": ["mixer_main.c", "mixer_view.c"],
    "recorder": ["recorder_main.c", "recorder.c", "recorder_wav.c", "../wordpad/ole.c", "../../sdk/win32/codecs/pcm.c", "../../sdk/win32/codecs/adpcm.c"],
    "mplayer": ["../mplayer/main.c", "../mplayer/model.c", "../mplayer/runtime.c"],
    "music": ["../music/main.c", "../music/view.c", "../music/player.c", "../music/runtime.c", "../music/decoder.c", "../music/playlist.c", "../music/vorbis.c"],
    "scandisk": ["scandisk_main.c", "scandisk_view.c", "../sysrecovery/scanreport.c"],
    "msconfig": ["msconfig_main.c", "msconfig_view.c", "msconfig_model.c", "../sysrecovery/regcheck.c", "../sysrecovery/sfc.c", "../sysrecovery/bootcfg.c", "../sysrecovery/sigverif.c", "../sysrecovery/vcm.c", "../../src/kernel/lib/sha256.c"],
    # G28: WordPad (RTF editor); links libfont for the Liberation faces and shares CiukNote's file helpers.
    # G28b adds the Word and Write importers, the picture codec (stb) and the shared printing code.
    "wordpad": ["../wordpad/main.c", "../wordpad/app.c", "../wordpad/rich.c", "../wordpad/rtf.c", "../wordpad/layout.c",
                "../wordpad/ole.c", "../wordpad/msword.c", "../wordpad/write.c", "../wordpad/export.c", "../wordpad/image.c",
                "../wordpad/fonts.c", "../wordpad/objects.c", "../wordpad/links.c", "../wordpad/linksrc.c", "com_bridge.c", "send.c", "../ciuknote/doc.c", "../ciuknote/vfs.c"],
    "paint": ["../paint/main.c", "../paint/paint.c", "../paint/io.c", "../paint/stb.c", "../paint/xform.c", "wallpaper.c", "send.c", "../desktop/settings.c"],
    "viewer": ["viewer_main.c", "viewer_view.c", "viewer_model.c", "viewer_wang.c", "viewer_stb.c", "scan.c", "com_bridge.c", "wallpaper.c", "../desktop/settings.c"],
    # G27 games (apps/games): engine, window and main; the card drawing is shared.
    "mines": ["../games/mines_main.c", "../games/mines_view.c", "../games/mines_model.c", "../games/cards.c"],
    "solitaire": ["../games/solitaire_main.c", "../games/solitaire_view.c", "../games/solitaire_model.c", "../games/cards.c"],
    "freecell": ["../games/freecell_main.c", "../games/freecell_view.c", "../games/freecell_model.c", "../games/cards.c"],
    # G27 Serial Terminal (HyperTerminal equivalent) on the native COM ports.
    # fx-net-scope: Direct Cable Connection (Accessories, Communications in Windows 98).
    "dcc": ["dcc_main.c", "dcc_view.c", "dcc_model.c", "dunsrv_view.c", "dunsrv_model.c"],  # fx-bc-nw5: + Dial-Up Server window
    "serial": ["../serial/serial_main.c", "../serial/serial_view.c", "../serial/serial_model.c", "../serial/serial_profile.c", "../serial/screen.c", "../serial/xmodem.c", "../serial/transfer.c",
               # fx-bc-net7 (AX-8): TAPI line calls over the shared telephony core and the registry RPC
               "../serial/serial_tapi.c", "../serial/serial_registry.c", "../files/registry_transport.c",
               "../../sdk/win32/tapi32/core_modem.c", "../../sdk/win32/tapi32/core_store.c", "../../sdk/win32/tapi32/core_text.c", "../../sdk/win32/tapi32/core_translate.c"],
    "hearts": ["../games/hearts_main.c", "../games/hearts_view.c", "../games/hearts_model.c", "../games/cards.c"],
    # fx-bc-net7 (NW-9): Mail and News with the Windows Address Book shared with Find People.
    # Round 3: SSL/STARTTLS through the browser's BearSSL port (tls.c, same trust store) and IMAP4rev1; mail_tls() adds BearSSL and the anchors.
    # fx-mail: charset.c converts message charsets with NetSurf's libparserutils codecs (mail_parserutils()).
    # fx-mail round 2: mail_html.c hosts NetSurf (--mail-view) for HTML messages; charset.c's KOI8/CJK tables come with mail_parserutils().
    # fx-mail round 4: mail_print.c prints plain-text messages through libprint (added with the other printing programs below).
    "mail": ["../mail/mail_main.c", "send.c", "../mail/mail_view.c", "../mail/mail_html.c", "../mail/mail_print.c", "../mail/mime.c", "../mail/charset.c", "../mail/store.c", "../mail/conn.c", "../mail/secure.c", "../mail/session.c", "../mail/imap.c",
             "../mail/wab.c", "../mail/wab_format.c", "../mail/groups.c", "../mail/ldap.c", "../files/people.c", "../../sdk/netsurf/port/tls.c"],
    # fx-bc-net7 (NW-10): Telnet on the VT100/VT52 screen of the Serial Terminal.
    # fx-gap61 (NW-10): + the fixed-pitch terminal face (Preferences > Fonts...).
    "telnet": ["../serial/telnet_main.c", "../serial/telnet_view.c", "../serial/telnet_model.c", "../serial/screen.c", "../serial/telnet_font.c"],
    # fx-bc-ux1: Welcome to CiukiOS (BT-14) and the CiukiOS Update centre (SY-14).
    "welcome": ["welcome_main.c", "welcome_view.c"],
    "update": ["update_gui.c", "update_view.c", "update_centre.c"],
    # fx-area-selftest: the trial self-test driver, started by the desktop for an SSH request (docs/design/area-selftest.md).
    "areatest": ["../areatest/areatest_main.c", "../areatest/model.c", "../areatest/shots.c"],
}
# G30 system tools (apps/systools): Start > Programs > Accessories > System Tools.
SYSTOOLS = ("diskmgmt", "resmeter", "schedtask", "sysinfo", "sysmon")
# sec-user-06: the runtime security probe of the acceptance and security suites (console only, no toolkit).
PROGRAMS = ("desktop", "shell-launch", "demo", "gfxdemo", "dosbox", "files", "diskmaint", "tasks", "ciuknote", "ciukide", "control", "terminal", "cmd", "regedit", "hwreport", "printers", "printspool", "netshare", *SYSTOOLS, "sectest", "ciuki-update", *ACCESSORIES)
# Desktop shell (shell.c and friends): shell, startup, users, files, scheduler and resource meter.
SHELL = ["access.c", "access_desktop.c", "serialkeys.c", "serialkeys_desktop.c", "users.c", "users_io.c", "../../src/kernel/lib/sha256.c", "startup.c", "firstboot.c", "firstboot_native.c", "firstboot_games.c", "sounds.c", "sound_storage.c", "master_storage.c", "sound_runtime.c", "shell.c", "autoplay.c", "autoplay_content.c", "autoplay_registry.c", "settings.c", "power_policy.c", "settings_io.c", "wallpaper.c", "wallpaper_io.c", "image.c", "keymap.c", "folder.c", "schedsvc.c", "printconn.c", "printconn_exec.c", "resources.c", "pccard.c", "../systools/sched.c", "../systools/service.c", "../systools/resmeter.c", "../files/model.c", "../files/transfer.c", "../files/clipboard.c", "../files/vfs.c"]

OUTPUTS = {*PROGRAMS, "fatresz", "libdeskui.a", "ciuki-portrait.xrgb", *ICON_FILES}


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def inputs():
    files = [p for directory in (ROOT / "apps/fatresz", ROOT / "third_party/parted-fatresize", ROOT / "apps/desktop", ROOT / "apps/demo", ROOT / "apps/gfxdemo", ROOT / "apps/dosbox", ROOT / "apps/libdeskui",
                                 ROOT / "apps/files", ROOT / "apps/netshare", ROOT / "apps/tasks", ROOT / "apps/ciuknote", ROOT / "apps/control",
                                 ROOT / "apps/ciukide", ROOT / "apps/wordpad", ROOT / "apps/regedit", ROOT / "apps/hwreport", ROOT / "apps/systools", ROOT / "apps/accessories", ROOT / "apps/paint",
                                 ROOT / "apps/music", ROOT / "apps/mplayer", ROOT / "apps/terminal", ROOT / "apps/printers", ROOT / "apps/libprint", ROOT / "apps/games", ROOT / "apps/serial", ROOT / "apps/mail", ROOT / "apps/sysrecovery", ROOT / "apps/logon", ROOT / "apps/update", ROOT / "apps/areatest", ROOT / "third_party/minimp3", ROOT / "third_party/stb", ROOT / "third_party/ijg-wallpaper", ROOT / "third_party/zlib-wallpaper", ROOT / "assets/fonts/native")
             for p in directory.rglob("*") if p.is_file() and "__pycache__" not in p.parts]
    files.extend(p for p in (ROOT / "assets/emoji").iterdir() if p.is_file())
    files.append(ROOT / "scripts/build_emoji.py")
    files.append(ROOT / "third_party/xorg-server-headers/ciuki/exa_offscreen.inc")  # fx-deskaccel: accel_backend.c
    # fx-anim3d: the static Mesa the desktop links (sdk/mesa/build.py, its sources and headers).
    files.extend(p for directory in (ROOT / "sdk/mesa", ROOT / "third_party/mesa-7.11.2", ROOT / "third_party/libdrm-headers",
                                     ROOT / "third_party/linux-savage-drm", ROOT / "third_party/linux-dri1-drm")
                 for p in directory.rglob("*") if p.is_file() and "__pycache__" not in p.parts)
    files.append(ROOT / "sdk/private/machine_folders.h")  # fx-folderids: the user-mode folder-ID helper
    files.append(ROOT / "sdk/private/system_ansi.h")  # NDIS INF values and UTF-8 driver labels
    files.extend(ROOT / p for p in ("src/shared/native_locations.h", "src/shared/native_machine_locations.inc",
                                    "src/shared/unicode_upper.inc"))  # fx-gap61: the SMB client's NTLMv2 account uppercasing
    files.append(ROOT / "src/kernel/fs/native_namespace.inc")  # real-mode DOS view projection
    files.extend(ROOT / name for name in ("scripts/build_sounds.py", "assets/sounds/LICENSE.txt",
                 "assets/sounds/CREDITS.TXT", "assets/sounds/kenney-interface/UPSTREAM.json",
                 "assets/sounds/kenney-interface/upstream.zip"))
    files.extend(ROOT / name for name in ("src/kernel/ndis/package.c", "src/kernel/ndis/package.h",
                 "src/kernel/lib/sha256.c", "src/kernel/include/ciuki/sha256.h"))
    # fx-ndis round 33: the LE VxD census the Control Panel runs (le.c, vxd.c, the host's export table).
    files.extend(ROOT / name for name in ("src/kernel/ndis/le.c", "src/kernel/ndis/le.h", "src/kernel/ndis/vxd.c",
                 "src/kernel/ndis/scan.c", "src/kernel/ndis/scan.h",
                 "src/kernel/ndis/vxd.h", "src/kernel/ndis/exports.c", "src/kernel/ndis/ndis_exports.def",
                 "src/kernel/ndis/ntimage.h", "src/kernel/ndis/flags.h", "sdk/pe/pe.h"))
    # fx-ndis round 13: Device Manager's co-installer run (driver_pack_coinst.c).
    files.extend(ROOT / name for name in ("apps/ndhelper/netcfg.c", "apps/ndhelper/netcfg.h",   # fx-ndis round 31
                 "apps/ndhelper/netcfg_list.c", "apps/ndhelper/netcfg_list.h"))
    files.extend(ROOT / name for name in ("apps/ndhelper/command.c", "apps/ndhelper/command.h",
                 "sdk/private/ndis_capture.h", "sdk/private/registry_names.h", "sdk/private/registry_protocol.h",
                 "sdk/libreg/upcase.h"))  # registry_names.h compares names with the registry's table
    files.extend(ROOT / n for n in ("sdk/netsurf/port/trust_store.h", "sdk/netsurf/port/client_identity.h", "apps/control/certificate_sources.py"))
    # NW-9 Mail and News TLS: the browser's port, the whole pinned BearSSL, the CA bundle and its generator.
    files.extend(ROOT / n for n in ("sdk/netsurf/port/http.c", "sdk/netsurf/port/http.h", "sdk/netsurf/port/tls.c", "sdk/netsurf/port/tls.h", "sdk/netsurf/port/l10n.h", "sdk/netsurf/anchors.c",
                                    "sdk/netsurf/build.py", "third_party/cacert/CACERT.PEM"))
    files.extend(ROOT / n for n in ("sdk/libzip/zlib.h", "sdk/libzip/zconf.h"))
    # fx-mail: the libparserutils codecs come from the pinned NetSurf archive (apps/mail/parserutils.py).
    files.extend(ROOT / n for n in ("config/netsurf.json", "build/downloads/netsurf/netsurf-all-3.11.tar.gz"))
    files.extend(p for p in (ROOT / "third_party/bearssl").rglob("*") if p.is_file())
    files.extend(ROOT / n for n in runpy.run_path(str(ROOT / "apps/control/certificate_sources.py"))["CRYPTO"])
    files.extend((ROOT / "third_party/bearssl/inc").glob("*.h"))
    files.extend(ROOT / "third_party/bearssl" / name for name in ("LICENSE.txt", "src/config.h", "src/inner.h",
        "src/x509/x509_decoder.c", "src/codec/pemdec.c", "src/codec/dec32be.c", "src/codec/enc32be.c", "src/hash/sha2small.c",
        "src/symcipher/des_ct.c", "src/symcipher/des_ct_cbcenc.c", "src/symcipher/des_support.c"))
    if (ROOT / "apps/netshare").is_dir():files.extend((ROOT / "apps/netshare").glob("*.[ch]"))
    files.append(ROOT / "assets/brand/ciuki-logo.png")
    files.extend((ROOT / "third_party/bearssl/inc").glob("*.h"))
    files.extend(ROOT / "third_party/bearssl" / name for name in ("LICENSE.txt", "src/config.h", "src/inner.h", "src/symcipher/des_ct.c", "src/symcipher/des_ct_cbcenc.c", "src/symcipher/des_support.c"))
    files.append(ROOT / "sdk/win32/gdi32/metafile_records.h")
    files.append(ROOT / "sdk/win32/include/w32/server.h")
    files.append(ROOT / "sdk/win32/include/w32/console.h")
    # Recorder reuses the standalone ACM PCM converter; changes invalidate it.
    files.extend(ROOT / name for name in ("sdk/win32/codecs/pcm.c", "sdk/win32/codecs/adpcm.c", "sdk/win32/codecs/codec.h",
                                         "sdk/win32/include/w32/base.h", "sdk/win32/codecs/gsm_codec.inc", "sdk/win32/codecs/ima_step.h"))
    files.extend(p for p in (ROOT / "third_party/audio/gsm").rglob("*") if p.is_file())
    files.append(ROOT / "apps/w32srv/console_protocol.h")
    files.extend(p for p in (ROOT / "sdk/win32/lz32/mspack").iterdir() if p.is_file())
    files.append(ROOT / "src/kernel/include/ciuki/game_ports_settings.h")
    files.append(ROOT / "src/kernel/include/ciuki/mouse_motion.h")
    # fx-testerlogs round 2: hwreport's bundle.c decodes the raw boot status and black-box records.
    files.extend(ROOT / "src/kernel/include/ciuki" / n for n in ("bootstat.h", "blackbox.h"))
    # fx-testerlogs round 4: the privacy filter's generated schema (scripts/gen_log_schema.py) and the
    # Uninstall reader's protocol and transport headers.
    files.extend(ROOT / p for p in ("apps/hwreport/log_schema.inc", "sdk/win32/include/w32/server.h", "sdk/libreg/transport.h"))
    files.append(ROOT / "src/probes/desktop_v3/controller.h")
    files.append(ROOT / "src/probes/win32_installers/controller.h")
    files.append(ROOT / "src/probes/win32_restart/controller.h")
    files.append(ROOT / "src/probes/win32_core/controller.h")
    files.extend(ROOT / "assets/cursors" / name for name in ("cursors.h", "README.md", "paint.h", "paint.md", "hourglass.h", "hourglass.ani", "working.ani"))
    files.append(ROOT / "assets/fonts/LICENSES.TXT")
    files.extend(ROOT / "assets/icons" / name for name in ("upstream/tango-icon-theme-0.8.90.tar.gz", "upstream/haiku-icons.tar.gz", "system-store.json", "inventory.json"))
    files.extend(ROOT / "assets/icons" / name for name in ICON_NOTICES.values())
    # UI fonts (apps/desktop/ui_fonts.h is generated from these by convert_fonts.py).
    for face in ("inter", "inconsolata"):
        files.extend(p for p in (ROOT / "assets/fonts/upstream" / face).iterdir() if p.is_file())
    if (SDK / "sysroot/include/ciuki/desktop.h").read_bytes() != (ROOT / "apps/desktop/protocol.h").read_bytes():
        raise ValueError("SDK desktop header is stale; rebuild SDK")
    # fx-deskaccel: the SDK headers precede src/kernel/include, so an SDK built
    # before an abi.h change compiles the desktop against the old ABI
    # (accel_backend.c needs CIUKI_ACCEL_VBLANK). Refuse it, as for desktop.h.
    if (SDK / "sysroot/include/ciuki/abi.h").read_bytes() != (ROOT / "src/kernel/include/ciuki/abi.h").read_bytes():
        raise ValueError("SDK ciuki/abi.h is stale; rebuild SDK")
    return {"sdk_manifest_sha256": digest(SDK / "manifest.json"),
            "sources": {str(p.relative_to(ROOT)): digest(p) for p in sorted(files)},
            "cflags": CFLAGS,
            "lua_manifest_sha256": digest(ROOT / "build/apps/lua/manifest.json"),
            "lua_library_sha256": digest(ROOT / "build/apps/lua/liblua.a")}


def current_build(expected):
    try:
        m = json.loads((OUT / "manifest.json").read_text())
        return (m["inputs"] == expected and set(m["files"]) == OUTPUTS and
                all(digest(OUT / n) == h for n, h in m["files"].items()))
    except (OSError, ValueError, KeyError):
        return False


def validate_payloads():
    lua = module("desktop_sdk_validator", ROOT / "apps/lua/build_lua.py")
    lua.validate_sdk()
    icons = module("desktop_icon_check", ROOT / "apps/desktop/system_icons.py")
    icons.check()
    module("desktop_font_check", ROOT / "apps/desktop/convert_fonts.py").check()
    module("desktop_emoji_check", ROOT / "scripts/build_emoji.py").build(check=True)
    if not current_build(inputs()):
        raise ValueError("missing/stale desktop payloads; run make desktop")
    m = json.loads((OUT / "manifest.json").read_text())
    if m["files"]["tango.cis"] != icons.store_record()["store_sha256"] or m["icons"] != icon_record(icons):
        raise ValueError("System icon store provenance mismatch")
    converter = module("desktop_portrait", ROOT / "apps/desktop/convert_portrait.py")
    converter.check_geometry()
    if (m["files"]["ciuki-portrait.xrgb"] != converter.ARRAY_SHA256 or
            digest(ROOT / "assets/brand/ciuki-logo.png") != converter.SOURCE_SHA256 or
            m["portrait"] != portrait_record(converter)):
        raise ValueError("approved Ciuki portrait provenance mismatch")
    inspect = lua.checker().inspect
    for name in PROGRAMS:
        if inspect(OUT / name) != m["elf"][name]:
            raise ValueError(f"desktop ELF evidence: {name}")
    return m


def mail_tls(folder):
    """NW-9: Mail and News links the browser's TLS port. BearSSL (pinned
    portable C, no OS seeder) and the CA anchors header come from the browser
    build's own functions (sdk/netsurf/build.py), so both programs trust the
    same pinned bundle (third_party/cacert/CACERT.PEM)."""
    import shutil
    ns = module("desktop_netsurf_recipe", ROOT / "sdk/netsurf/build.py")
    env = ns.environment(); (folder / "temp").mkdir(parents=True, exist_ok=True); env["TMPDIR"] = str(folder / "temp")
    host, target, include = folder / "host-prefix", folder / "prefix", folder / "include"
    ns.bearssl(folder / "host-bearssl", host, shutil.which("clang"), env, ns.flags(folder))
    ns.bearssl(folder / "bearssl", target, SDK / "bin/ciuki-cc", env, ns.flags(folder))
    include.mkdir(exist_ok=True)
    ns.anchors(folder, host, include / "anchors.h", env)
    return ["-DCIUKI_TLS_NO_TEST_HOOKS", "-I", str(include), "-I", str(ROOT / "third_party/bearssl/inc")], [str(target / "lib/libbearssl.a")]


def mail_parserutils(folder):
    """fx-mail: the complete libparserutils 0.2.5 charset codecs of the pinned
    NetSurf 3.11 release (MIT), unchanged, as a static archive for Mail and News."""
    pu = module("desktop_mail_parserutils", ROOT / "apps/mail/parserutils.py")
    return pu.prepare(folder, SDK / "bin/ciuki-cc", ["-O2"])


def portrait_record(c):
    return {"source": "assets/brand/ciuki-logo.png", "source_sha256": c.SOURCE_SHA256,
            "array_sha256": c.ARRAY_SHA256, "width": c.SIZE, "height": c.SIZE,
            "format": "XRGB8888 little-endian B,G,R,0", "bytes": c.SIZE*c.SIZE*4,
            "conversion": "floor(x*1254/256), floor(y*1254/256); integer alpha over #375564"}


def icon_record(icons):
    record = icons.store_record()
    return {"path": "/system/icons/tango.cis", "record": "assets/icons/system-store.json",
            "store_sha256": record["store_sha256"], "store_bytes": record["store_bytes"],
            "decoded_sha256": record["decoded_sha256"], "archive_sha256": record["archive_sha256"],
            "names": record["names"], "images": record["images"], "members": len(record["members"]),
            "sizes": record["sizes"], "supplements": record["supplements"], "notices": {name: "assets/icons/" + source for name, source in ICON_NOTICES.items()}}


def build():
    lua = module("desktop_sdk_build", ROOT / "apps/lua/build_lua.py")
    lua.validate_sdk()
    lua.build(ROOT / "build/downloads/newlib/lua-5.4.8.tar.gz", ROOT / "build/downloads/newlib/lua-5.4.8-tests.tar.gz", 1)
    icons = module("desktop_icon_build", ROOT / "apps/desktop/system_icons.py")
    icons.check()
    module("desktop_font_build", ROOT / "apps/desktop/convert_fonts.py").check()
    module("desktop_emoji_build", ROOT / "scripts/build_emoji.py").build()
    c = module("desktop_portrait", ROOT / "apps/desktop/convert_portrait.py")
    c.check_geometry()
    data = c.convert(ROOT / "assets/brand/ciuki-logo.png")
    if hashlib.sha256(data).hexdigest() != c.ARRAY_SHA256:
        raise ValueError("converted portrait differs from recorded SHA-256")
    module("desktop_sounds", ROOT / "scripts/build_sounds.py").build()
    expected = inputs()
    if current_build(expected):
        validate_payloads()
        print("[desktop] inputs and output hashes unchanged")
        return
    OUT.mkdir(parents=True, exist_ok=True)
    temp = OUT / "temp"
    temp.mkdir(exist_ok=True)
    env = os.environ.copy()
    env["TMPDIR"] = str(temp)
    start = time.monotonic()
    sources = {"shell-launch": ["win32_launcher.c", "win32_launch.c", "protocol.c"],
               "desktop": ["fd_guard.c", "clipboard.c", "v3_fixture.c", "w32_fixture_gate.c", "installer_fixture.c", "installer_registry.c", "installer_title.c", "win32_presenter.c", "win32_crash.c", "win32_syscall.c", "win32_native.c", "win32_registry.c", "win32_service.c", "win32_restart.c", "win32_launch.c", "desktop.c", "selftest_frames.c", "areatest_desk.c", "../areatest/model.c", "client.c", "gl_present.c", "protocol.c", "input.c", "compositor.c", "accel_backend.c", "anim3d.c", "anim3d_mesa.c", "theme.c", "assets.c", *SHELL,
                           "../libdeskui/icons.c", "../libdeskui/icon_map.c", "recovery.c", "recovery_view.c", "../sysrecovery/regcheck.c", "../sysrecovery/scanreport.c",
                           # sec-user-03: LOGON session binding and the private LOGON client
                           "logon_session.c", "../logon/logon_proto.c", "../logon/client_ciuki.c",
                           # fx-acctpics: the session account's picture (ACCOUNTS LIST, User Accounts' client)
                           "account_picture_query.c", "../control/accounts_client.c",
                           # fx-sessionend: the session-end card is LOGON_UI's view (apps/logon/ui.c, frame.c)
                           "session_screen.c", "session_compose.c", "../logon/ui.c", "../logon/frame.c"],
               "demo": ["../demo/demo.c", "protocol.c", "compositor.c", "theme.c"],
               "dosbox": ["../dosbox/dosbox.c", "../dosbox/clipboard.c", "win32_launch.c", "protocol.c"]}
    evidence, commands = {}, {}
    sdk = json.loads((SDK / "manifest.json").read_text())
    objects = []
    for source in [*sorted((ROOT / "apps/libdeskui").glob("*.c")), ROOT / "apps/desktop/protocol.c", ROOT / "apps/desktop/compositor.c", ROOT / "apps/desktop/theme.c"]:
        obj = temp / (source.stem + ".o")
        command = [str(SDK / "bin/ciuki-cc"), *CFLAGS, "-ffunction-sections", "-fdata-sections", "-c", str(source), "-o", str(obj)]
        subprocess.run(command, check=True, env=env)
        # The whole toolkit draws with integers only, like the compositor.
        audit_integer(obj, sdk)
        objects.append(obj)
    library = OUT / "libdeskui.a"
    library.unlink(missing_ok=True)
    archive = [sdk["tools"]["llvm-ar"]["path"], "rcsD", str(library), *(str(p) for p in objects)]
    subprocess.run(archive, check=True, env=env)
    commands["libdeskui"] = archive
    sources["files"] = ["autoplay_content.c", "../files/files.c", "../files/zip.c", "../files/people.c", "../files/registry_transport.c", "../files/backup.c", "../files/app.c", "../files/model.c", "../files/transfer.c", "../files/clipboard.c", "../files/vfs.c",
                        "../files/office_preview.c", "../wordpad/ole.c",
                        # fx-bc-ax8: Send To and Update Status share the Briefcase window's model for its folders
                        "../accessories/briefcase.c", "../accessories/com_bridge.c", "../../src/kernel/lib/sha256.c",
                        "../sysrecovery/regcheck.c"]  # fx-bc-st2: System Recovery set requests to the registry broker
    sources["diskmaint"] = ["../files/maintenance_main.c", "../files/maintenance_job.c", "../files/model.c", "../files/transfer.c", "../files/clipboard.c", "../files/vfs.c"]
    sources["tasks"] = ["../tasks/tasks.c", "../tasks/model.c", "../tasks/view.c"]
    sources["ciuknote"] = ["../ciuknote/main.c", "../ciuknote/app.c", "../ciuknote/doc.c", "../ciuknote/vfs.c"]
    sources["ciukide"] = ["../ciukide/main.c", "../ciukide/app.c", "../ciukide/model.c", "../ciukide/job.c", "../ciukide/process.c",
                          "../ciuknote/doc.c", "../ciuknote/vfs.c"]
    # fx-sshcmd: the engine is shared by the Terminal window and cmd, its console
    # front-end (/WINDOWS/COMMAND/cmd, the SSH session's command prompt; no window).
    # fx-sshcmd round 2: the command modules (terminal.h), one line each.
    term_users = ["../terminal/admin_users.c", "../terminal/admin_users_native.c", "../control/accounts_client.c", "../logon/logon_proto.c", "../logon/client_ciuki.c", "../control/provider.c", "../netshare/config.c", "../netshare/secrets.c", "../netshare/auth.c", *["../../third_party/bearssl/src/symcipher/"+n for n in ("des_ct.c", "des_ct_cbcenc.c", "des_support.c")], "../control/programs.c", "../desktop/win32_registry.c", "../control/components.c", "../systools/sched.c"]   # NET USER/LOCALGROUP/SHARE/CONFIG, PROGRAMS, SETUP, SC, SCHTASKS
    term_system = ["../terminal/admin_system.c", "../terminal/admin_system_native.c",       # XCOPY, CLEANMGR, POWERCFG, PRINTERS, STARTUP, DISPLAY3D, BOOTCFG
                   "../libprint/print.c", "../desktop/power_policy.c", "../accessories/msconfig_model.c", "../sysrecovery/bootcfg.c",
                   "../desktop/startup.c", "../desktop/win32_syscall.c", "../desktop/win32_native.c", "../desktop/win32_registry.c",
                   "../desktop/win32_service.c", "../desktop/win32_restart.c", "../desktop/win32_launch.c", "../desktop/autoplay_registry.c"]
    term_settings = ["../terminal/settings.c", "../terminal/settings_native.c", "../desktop/settings.c", "../desktop/sounds.c", "../desktop/sound_storage.c", "../desktop/settings_io.c", "../desktop/power_policy.c", "../desktop/console_bridge.c", "../logon/client_ciuki.c", "../logon/logon_proto.c"]   # SETTINGS, console bridge
    # fx-sshdisk (merged on wt/beta-img53L at edc78f6f5, not in this lane's base): DISKPART, CHKDSK, DEFRAG, FSUTIL.
    # The Terminal and cmd both link them (cmd inherits this list and -ldisk); interactive DISKPART reads
    # the typed lines through child_input and pump, which the console front-end feeds as the window does.
    term_disk = ["../terminal/diskcmds.c", "../terminal/diskpart.c", "../terminal/diskcmds_native.c", "../systools/diskmgmt_model.c"]
    sources["terminal"] = ["../terminal/main.c", "../terminal/app.c", "../terminal/core.c", "../terminal/admin.c", *term_users, *term_system, *term_settings, "../terminal/providers.c", "../terminal/commands.c", "../terminal/script.c", "../terminal/native_commands.c", "../terminal/format.c", "../terminal/network.c", "../terminal/nettime.c", "../terminal/internet.c", "../terminal/disktools.c", *term_disk, "../files/backup.c", "../terminal/lua.c", "../files/model.c", "../files/transfer.c", "../files/clipboard.c", "../files/vfs.c", "../tasks/model.c", "../terminal/recovery.c", "../sysrecovery/regcheck.c", "../sysrecovery/sfc.c", "../sysrecovery/scanreport.c", "../../src/kernel/lib/sha256.c"]
    sources["terminal"] = list(dict.fromkeys(sources["terminal"]))   # the modules may share a source
    sources["cmd"] = ["../terminal/console_main.c", "../terminal/console.c", "../terminal/console_io.c", *[p for p in sources["terminal"] if p not in ("../terminal/main.c", "../terminal/app.c")]]
    sources["hwreport"] = ["../hwreport/main.c", "../hwreport/native.c", "../hwreport/report.c", "../hwreport/archive.c", "../hwreport/textlink.c",
                           "../hwreport/scrub.c", "../hwreport/bundle.c", "../hwreport/collect.c", "../hwreport/collect_ui.c", "../accessories/acc.c",
                           "../hwreport/uninstall.c", "../hwreport/hwmanifest.c", "../hwreport/upload.c", "../hwreport/upload_native.c",
                           "../../sdk/netsurf/port/tls.c", "../../sdk/netsurf/port/http.c"]  # fx-logupload: the browser's verified TLS and HTTP framing

    systools = ["../systools/sysinfo.c", "../systools/resmeter.c", "../systools/monitor.c", "../systools/devctl.c", "../systools/sched.c", "../systools/profiles.c",
                "../systools/service.c", "../accessories/acc.c"]
    sources["diskmgmt"] = ["../systools/diskmgmt_main.c", "../systools/diskmgmt_model.c", "../systools/diskmgmt_view.c", "../accessories/acc.c"]
    sources["sysinfo"] = ["../systools/sysinfo_main.c", "../systools/sysinfo_view.c", *systools]
    sources["sysmon"] = ["../systools/sysmon_main.c", "../systools/sysmon_view.c", *systools, "../tasks/model.c"]
    sources["resmeter"] = ["../systools/resmeter_main.c", "../systools/resmeter_view.c", *systools]
    sources["schedtask"] = ["../systools/schedtask_main.c", "../systools/schedtask_ui.c", *systools]
    sources["sectest"] = ["../systools/sectest_main.c", "../systools/sectest_model.c"]   # sec-user-06
    sources["ciuki-update"] = ["../update/update_main.c", "../logon/logon_proto.c", "../logon/client_ciuki.c"]
    # sec-user-04: the Control Panel links accounts_client.c and the LOGON CSC1 client (User Accounts).
    sources["ciuknote"] += ["../ciuknote/fonts.c", "../control/fonts_service.c"]
    sources["control"] = ["../files/model.c", "users.c", "users_io.c", "startup.c", "win32_syscall.c", "win32_native.c", "win32_registry.c", "win32_service.c", "win32_restart.c", "win32_launch.c", "autoplay_registry.c", "../control/main.c", "../control/decoder.c", "../control/programs.c", "../control/default_programs.c", "../control/components.c", "../control/app.c", "../control/accounts_client.c", "../logon/logon_proto.c", "../logon/client_ciuki.c", "../systools/devctl.c", "../systools/profiles.c", "../control/driver_pack_ui.c", "../control/driver_pack.c", "../control/driver_pack_io.c", "../control/driver_pack_coinst.c", "../../src/kernel/ndis/isa_cm.c", "../ndhelper/command.c", "../ndhelper/netcfg.c", "../ndhelper/netcfg_list.c", "../control/registry_bytes.c", "../../src/kernel/ndis/package.c", "../../src/kernel/lib/sha256.c", "../control/display.c", "../control/fonts.c", "../control/fonts_service.c", "sounds.c", "sound_storage.c", "settings.c", "power_policy.c", "settings_io.c", "wallpaper.c", "image.c"]
    sources["regedit"] = ["../regedit/main.c", "../regedit/app.c", "../regedit/cmdline.c", "../regedit/windows.c", "../accessories/acc.c"]
    sources["control"].append("../control/provider.c")
    sources["control"].append("../control/dialup.c")
    # fx-ndis round 33: Windows 98 VxD (LE) adapter drivers checked as the NDIS host loads them.
    sources["control"] += ["../../src/kernel/ndis/le.c", "../../src/kernel/ndis/vxd.c", "../../src/kernel/ndis/exports.c",
                           # vxd.c's site scan uses ndis_instruction_length (fx-ndis round 34 part 16).
                           "../../src/kernel/ndis/scan.c"]
    sources["control"] += ["../control/multimedia.c", "../../sdk/pe/pe.c", "soundfont.c"]
    sources["desktop"] += ["soundfont.c", "midi_synth.c", "midi_runtime.c"]
    sources["desktop"] += ["console_bridge.c", "console_bridge_desktop.c", "../control/fonts_service.c"]   # fx-sshcmd: same-user console bridge (FONTS uses the Fonts folder service)
    sources["control"].append("../control/certificates.c")
    sources["control"] += ["../../"+n for n in runpy.run_path(str(ROOT / "apps/control/certificate_sources.py"))["CRYPTO"]]
    # nw2 owns these interfaces. Link its protected store when the service
    # lane is integrated; an isolated cp build advertises no fake provider.
    if (ROOT / "apps/netshare/share.h").is_file():
        sources["control"] += ["../netshare/config.c", "../netshare/secrets.c", "../netshare/auth.c"]
        sources["control"] += ["../../third_party/bearssl/src/symcipher/"+n for n in ("des_ct.c", "des_ct_cbcenc.c", "des_support.c")]
    # The certificate CRYPTO list (fx-bc-cp) and the share store (nw2) both
    # bring BearSSL DES; link each source once.
    sources["control"] = list(dict.fromkeys(sources["control"]))
    sources["gfxdemo"] = ["../gfxdemo/main.c", "../gfxdemo/app.c", "../gfxdemo/scene.c", "../accessories/acc.c"]
    sources["printers"] = ["../printers/main.c", "../files/model.c", "../files/registry_transport.c", "../libprint/print.c", "../libprint/render.c", "../libprint/dialog.c",
                           "../accessories/acc.c", "../accessories/viewer_model.c", "../accessories/viewer_stb.c"]
    # fx-pointprint: native session-router discovery and private-fd staging.
    # Shared preparation controller; protected installer/DDI remain separate.
    sources["printers"] += ["../libprint/pointprint.c", "../libprint/pointprint_copy.c",
                            "../libprint/pointprint_stage.c", "../libprint/pointprint_native.c",
                            "../libprint/pointprint_inf.c", "../libprint/pointprint_media.c", "../libprint/pointprint_cab.c",
                            "../../sdk/win32/lz32/mspack/lzxd.c", "../libprint/pointprint_kwaj.c",
                            "../../sdk/win32/lz32/mspack/kwajd.c", "../../sdk/win32/lz32/mspack/lzssd.c",
                            "../../sdk/win32/lz32/mspack/mszipd.c",
                            "../libprint/pointprint_binary.c", "../../sdk/pe/pe.c", "../../sdk/win16/ne/ne.c",
                            "../libprint/pointprint_package.c", "../libprint/pointprint_package_stage.c",
                            "../libprint/pointprint_package_native.c", "../libprint/pointprint_connect.c", "../libprint/pointprint_local.c",
                            "../libprint/pointprint_store.c", "../libprint/pointprint_install.c",
                            "../libprint/pointprint_client.c", "../logon/logon_proto.c", "../logon/client_ciuki.c",   # continuation 17: installer broker client
                            "../libprint/nwcred.c", "../libprint/netprint_netware.c", "../libprint/netprint_order.c",   # continuation 21: Enter Network Password for NetWare
                            "../libprint/pointprint_ncp.c", "../libprint/pointprint_ncp_ipx.c", "../libprint/pointprint_ncp_login.c",
                            "../libprint/pointprint_ncp_sign.c", "../libprint/pointprint_ipx_sock.c",
                            "../../src/kernel/lib/sha256.c",
                            "../libprint/w16render.c"]   # fx-pointprint c30: Set&up... of a printer bound to a Windows driver (cp_setup_start)
    # fx-pointprint c25: Microsoft Service for NetWare Directory Services (NDS login and authentication, ncpfs-derived, BearSSL's i31 arithmetic) behind the NetWare provider.
    NDS_SOURCES = ["../libprint/netprint_nds.c", "../libprint/netware_config.c", "../libprint/pointprint_nds.c", "../libprint/pointprint_nds_name.c", "../libprint/pointprint_nds_conn.c", "../libprint/pointprint_nds_login.c", "../libprint/pointprint_nds_auth.c",
                   *["../../third_party/bearssl/src/"+n for n in (
                       "int/i31_add.c", "int/i31_bitlen.c", "int/i31_decmod.c", "int/i31_decode.c", "int/i31_decred.c", "int/i31_encode.c", "int/i31_fmont.c", "int/i31_iszero.c",
                       "int/i31_modpow.c", "int/i31_montmul.c", "int/i31_mulacc.c", "int/i31_muladd.c", "int/i31_ninv31.c", "int/i31_reduce.c", "int/i31_rshift.c", "int/i31_sub.c",
                       "int/i31_tmont.c", "int/i32_div32.c", "int/i31_moddiv.c", "codec/dec32be.c", "codec/enc32be.c", "codec/ccopy.c")]]
    sources["printers"] += NDS_SOURCES
    # fx-pointprint c26: Change Other Passwords for a NetWare server or tree and the Network pages of the NetWare client run the NetWare client in the Control Panel too
    # (cp_netware_change_password; the registry settings are netware_config.c). BearSSL's integer core is already among its certificate sources, so each file is linked once.
    sources["control"] += [f for f in ["../libprint/nwcred.c", "../libprint/netprint_netware.c", "../libprint/netprint_order.c",
                                       "../libprint/pointprint_ncp.c", "../libprint/pointprint_ncp_ipx.c", "../libprint/pointprint_ncp_login.c",
                                       "../libprint/pointprint_ncp_sign.c", "../libprint/pointprint_ipx_sock.c", *NDS_SOURCES] if f not in sources["control"]]
    sources["printspool"] = ["../printers/spool.c", "../libprint/print.c", "../libprint/render.c", "../libprint/emf.c", "../libprint/netprint.c", "../libprint/netprint_netware.c", "../libprint/netprint_async.c", "../libprint/netprint_order.c", "../libprint/nwcred.c", "../libprint/pointprint_ncp.c", "../libprint/pointprint_ncp_ipx.c", "../libprint/pointprint_ncp_login.c", "../libprint/pointprint_ncp_sign.c", "../libprint/pointprint_ipx_sock.c", "../printers/spool_notify.c", "../printers/spool_netware.c", "protocol.c"]   # fx-notify: print notifications
    # fx-pointprint c28: EMF jobs of printers bound to an installed Win16 driver are rendered by that driver in the Win16
    # host (w16render.c); the generation is revalidated from the sealed store (pp_store_get) first.
    sources["printspool"] += ["../libprint/w16render.c", "../libprint/pointprint_store.c", "../libprint/pointprint_package.c",
                              "../libprint/pointprint.c", "../libprint/pointprint_binary.c", "../libprint/pointprint_package_stage.c",
                              "../libprint/pointprint_stage.c", "../../sdk/pe/pe.c", "../../sdk/win16/ne/ne.c",
                              "../../src/kernel/lib/sha256.c"]
    sources["printspool"] += NDS_SOURCES
    sources["netshare"] = ["../netshare/"+name for name in ("main.c", "config.c", "secrets.c", "locks.c", "print.c", "auth.c", "metadata.c", "server.c", "browser.c", "election.c", "registration.c", "browse_client.c", "daemon.c", "ui.c")]
    sources["netshare"] += ["../accessories/acc.c", "../libprint/print.c", *["../../third_party/bearssl/src/symcipher/"+name for name in ("des_ct.c", "des_ct_cbcenc.c", "des_support.c")]]
    for name, files in ACCESSORIES.items():
        sources[name] = [f"../accessories/{p}" for p in (*files, "acc.c")]
    sources["control"] += ["../control/printing.c"]
    # fx-updatedist: CiukiOS Update's online client (apps/update/ota.h) over the browser's verified TLS and HTTP framing,
    # as the Hardware Report's upload; the window also hosts the Automatic Updates agent (--agent, agent.c).
    ota = ["../update/ota.c", "../update/ota_native.c", "../../sdk/netsurf/port/tls.c", "../../sdk/netsurf/port/http.c"]
    sources["update"] += [*ota, "../update/agent.c"]
    sources["ciuki-update"] += ota
    # fx-mail round 4 (D13): Mail prints plain-text messages through libprint, as CiukNote.
    for name in ("ciuknote", "paint", "viewer", "wordpad", "control", "help", "sysinfo", "serial", "mail", "areatest"):
        sources[name] += ["../libprint/print.c", "../libprint/render.c", "../libprint/dialog.c"]
    sources["areatest"] += ["../libprint/emf.c"]
    mail_flags, mail_libs = mail_tls(temp / "mail-tls")
    upload_flags, upload_libs = list(mail_flags), list(mail_libs)
    pu_flags, pu_libs = mail_parserutils(temp / "mail-parserutils")
    mail_flags, mail_libs = [*mail_flags, *pu_flags], [*mail_libs, *pu_libs]
    # fx-anim3d: large window animations through the 3D engine link the complete
    # Mesa 7.11.2 savage driver, built offline with this SDK (sdk/mesa/build.py
    # --sdk: no configure, no target executable; objects reused while unchanged).
    # anim3d_mesa.c registers the Savage family alone (cm_drivers), so the other
    # families' drivers.o and DRI objects stay out of the desktop's link.
    mesa_lib = module("desktop_mesa_build", ROOT / "sdk/mesa/build.py").build(ROOT / "build/apps/mesa-native", sdk=SDK)
    for name, files in sources.items():
        commands[name] = [str(SDK / "bin/ciuki-cc"), *CFLAGS, *(["-DDP_NATIVE_VFS"] if name == "control" else []), "-I", str(ROOT / "apps/desktop"), "-I", str(ROOT / "sdk/win32/include"),
                          # G14 sfc.c and G32 users.c include the kernel's ciuki/sha256.h; the SDK headers win.
                          "-idirafter" + str(ROOT / "src/kernel/include"),  # joined: ciuki-cc forwards single "-" arguments
                          *(["-I",str(ROOT / "third_party/bearssl/src"),"-I",str(ROOT / "third_party/bearssl/inc")] if name in ("control", "terminal", "cmd") else []),   # fx-sshcmd: NET SHARE's DES (term_users)
                          *(["-I",str(ROOT / "sdk/win32/lz32/mspack"),"-DHAVE_INTTYPES_H=1","-DSIZEOF_OFF_T=8"] if name=="help" else []),
                          *(["-I",str(ROOT / "sdk/win32/lz32/mspack"),"-DHAVE_INTTYPES_H=1"] if name=="printers" else []),
                          *(["-I",str(ROOT / "third_party/bearssl/src"),"-I",str(ROOT / "third_party/bearssl/inc")] if name in ("printers", "printspool") else []),   # fx-pointprint c25: NDS arithmetic
                          *(["-I",str(ROOT / "third_party/bearssl/src"),"-I",str(ROOT / "third_party/bearssl/inc")] if name=="netshare" else []),
                          *(mail_flags if name == "mail" else []),
                          *([*upload_flags, "-I", str(ROOT / "sdk/libzip")] if name in ("hwreport", "update", "ciuki-update") else []),
                          *(str(ROOT / "apps/desktop" / p) for p in files), *(mail_libs if name == "mail" else []),
                          *(upload_libs if name in ("hwreport", "update", "ciuki-update") else []),
                          *([str(library)] if name in ("desktop", "dosbox", "files", "tasks", "ciuknote", "ciukide", "control", "terminal", "cmd", "regedit", "gfxdemo", "hwreport", "printers", "printspool", "netshare", *SYSTOOLS, *ACCESSORIES) else []),
                          *( ["-I", str(ROOT / "build/apps/lua/lua-5.4.8/src"), str(ROOT / "build/apps/lua/liblua.a")] if name in ("terminal", "cmd") else []),
                          *(["-lzip"] if name in ("files", "printers", "hwreport", "update", "ciuki-update") else []),
                          *( ["-ldisk"] if name in ("terminal", "cmd", "diskmgmt") else []), *( [str(mesa_lib), "-lm"] if name == "desktop" else ["-lm"] if name in ACCESSORIES else []),
                          # fx-picfreeze round 2: fd_guard.c protects the desktop's display, input and output descriptors.
                          *(["-Wl,--wrap=close,--wrap=_close_r,--wrap=dup2"] if name == "desktop" else []), *( ["-lgl"] if name == "gfxdemo" else []), *( ["-lfont"] if name in ("control", "charmap", "wordpad", "dosbox", "ciuknote", "telnet", "desktop") else []), *( ["-lreg"] if name in ("regedit", "desktop", "control", "terminal", "cmd", "msconfig", "sectest", "ciuknote", "files", "welcome", "serial", "printers", "printspool", "hwreport") else []), "-o", str(OUT / name)]
        subprocess.run(commands[name], check=True, cwd=ROOT, env=env)
        evidence[name] = lua.checker().inspect(OUT / name)
    # Toolkit/compositor remain integer-only; TinyGL's scene uses the SDK x87 ABI.
    for source in ("apps/desktop/compositor.c", "apps/desktop/theme.c", "apps/gfxdemo/app.c"):
        obj = temp / f"{Path(source).stem}.audit.o"
        subprocess.run([str(SDK / "bin/ciuki-cc"), *CFLAGS, "-c", str(ROOT / source),
                        "-o", str(obj)], check=True, env=env)
        audit_integer(obj, sdk)
        obj.unlink()
    module("fatresz_build", ROOT / "apps/fatresz/build.py").build(OUT / "fatresz", SDK / "bin/ciuki-cc")
    evidence["fatresz"] = lua.checker().inspect(OUT / "fatresz")
    (OUT / "ciuki-portrait.xrgb").write_bytes(data)
    for name, content in icons.payloads().items():
        (OUT / name).write_bytes(content)
    for name, source in ICON_NOTICES.items():
        (OUT / name).write_bytes((ROOT / "assets/icons" / source).read_bytes())
    m = {"schema_version": 1, "application": "Ciuki desktop", "protocol_version": 1,
         "protocol_extensions": [2],
         "inputs": expected, "commands": commands, "elf": evidence,
         "files": {name: digest(OUT / name) for name in (*sources, "fatresz", "libdeskui.a", "ciuki-portrait.xrgb", *ICON_FILES)},
         "portrait": portrait_record(c), "icons": icon_record(icons), "integer_compositor_audit": "PASS",
         "graphics_demo_audit": "SDK x87; no SSE/MMX",
         "guest_qualification": "not_run"}   # fx-redsd item 3: no timing (TinyCC pins this manifest's SHA-256)
    (OUT / "manifest.json").write_text(json.dumps(m, indent=2, sort_keys=True)+"\n")
    for obj in objects:
        obj.unlink(missing_ok=True)
    print(f"[desktop] built/inspected desktop, demo, dosbox, libdeskui, Files, Tasks, CiukNote, Control Panel and Terminal in {round(time.monotonic()-start, 3)} seconds; "
          f"Tango store {m['icons']['store_bytes']} bytes, {m['icons']['names']} names; guest not_run")


def audit_integer(obj, sdk):
    import re
    audit = module("desktop_opcode_audit", ROOT / "scripts/build_kernel.py")
    dis = subprocess.check_output([sdk["tools"]["llvm-objdump"]["path"], "-d", "--no-show-raw-insn", str(obj)], text=True)
    for line in dis.splitlines():
        ins = re.match(r"\s*[0-9a-f]+:\s+([a-z][a-z0-9]*)\s*(.*)", line)
        if ins and (audit.is_fpu_or_simd(ins[1]) or re.search(r"%(?:xmm|ymm|zmm|mm)[0-9]+", ins[2])):
            raise ValueError(f"noninteger compositor instruction: {line}")


if __name__ == "__main__":
    try:
        build()
    except (OSError, ValueError) as error:
        raise SystemExit(str(error))
