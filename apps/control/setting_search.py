#!/usr/bin/env python3
"""Generate the bilingual Control Panel setting-name index from production UI.

Run after scripts/l10n.py extract/translating catalogs; --check is read-only.
The ownership map is UI source ownership, never a new persistence schema.
"""
# SPDX-License-Identifier: MIT
import argparse
import importlib.util
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('cp_index_l10n', ROOT / 'scripts/l10n.py')
l10n = importlib.util.module_from_spec(spec)
spec.loader.exec_module(l10n)
FILES = {
    'access.inc': ['CP_ACCESS'], 'notifications.inc': ['CP_NOTIFICATIONS'],
    'datetime.inc': ['CP_DATETIME'], 'regional.inc': ['CP_REGIONAL'],
    'internet.inc': ['CP_INTERNET'], 'certificates.inc': ['CP_INTERNET'],
    'ratings_ui.inc': ['CP_INTERNET'], 'dialup.inc': ['CP_INTERNET'],
    'network.inc': ['CP_NETWORK'], 'network_admin.inc': ['CP_NETWORK'],
    'provider.inc': ['CP_NETWORK'], 'power.inc': ['CP_POWER'],
    'accounts.inc': ['CP_USERS'], 'users.inc': ['CP_USERS'],
    'joystick.inc': ['CP_JOYSTICK'], 'game_properties.inc': ['CP_JOYSTICK'],
    'midisf.inc': ['CP_MULTIMEDIA'], 'midicustom.inc': ['CP_MULTIMEDIA'],
    'multimedia.inc': ['CP_MULTIMEDIA'], 'codecs_ui.inc': ['CP_MULTIMEDIA'],
    'fonts.c': ['CP_FONTS'], 'setup_ui.inc': ['CP_UNINSTALL'],
    'programs_owned.inc': ['CP_UNINSTALL'],
    'driver_pack_ui.c': ['CP_DEVICES', 'CP_DRIVERS', 'CP_ADDHW'],
}

def generate():
    translations = {}
    for domain in ('control', 'desktop'):
        for e in l10n.parse_po((ROOT / f'apps/{domain}/po/it.po').read_text()):
            if not e.obsolete and e.msgid:
                translations[(e.context, e.msgid)] = e.strs[0]
    rows = set()
    def add(pages, text):
        for _, ctx, en, _, _ in l10n.scan_markers(text):
            it = translations.get((ctx, en), '')
            # Remove accelerator notation; literal && is an ampersand.
            names = (en + ' | ' + it).replace('&&', '\x01').replace('&', '').replace('\x01', '&')
            for page in pages:
                rows.add((page, names))
    for name, pages in FILES.items():
        source = (ROOT / 'apps/control' / name).read_text()
        if name == 'internet.inc':
            # Programs is a category spoke backed by the existing Programs tab.
            start = source.index('    case 4:', source.index('static void internet_build'))
            end = source.index('    case 5:', start)
            add(['CP_DEFAULT_PROGRAMS'], source[start:end])
            source = source[:start] + source[end:]
        add(pages, source)
    settings = (ROOT / 'apps/desktop/settings.c').read_text()
    add(['CP_DISPLAY'], settings[settings.index('desk_wallpaper_pattern_labels'):settings.index('cfg_theme_names')])
    hardware = (ROOT / 'apps/control/hardware.inc').read_text()
    functions = list(re.finditer(r'^static [^;\n]+\([^;\n]*\)', hardware, re.M))
    for i, f in enumerate(functions):
        name = re.search(r'(\w+)\(', f[0]).group(1)
        pages = ['CP_PERFORMANCE'] if name.startswith('perf_') else ['CP_DEVICES'] if name.startswith('dm_') else ['CP_ADDHW'] if name.startswith('aw_') else ['CP_SYSTEM']
        add(pages, hardware[f.start():functions[i+1].start() if i+1<len(functions) else len(hardware)])
    app = (ROOT / 'apps/control/app.c').read_text()
    # Private helper functions: include their dialogs and dynamic arrays.
    helpers = {'appearance_': ['CP_DISPLAY', 'CP_DESKTOP_THEMES'],
               'web_': ['CP_DESKTOP_WEB'], 'advanced_': ['CP_DISPLAY'],
               'taskbar_': ['CP_TASKBAR'], 'system_pages': ['CP_SYSTEM'],
               'properties': ['CP_DEVICES'], 'details': ['CP_DRIVERS'],
               'firmware_show': ['CP_DEVICES']}
    functions = list(re.finditer(r'^static [^;\n]+\([^;\n]*\)\n\{', app, re.M))
    for i, f in enumerate(functions):
        name = re.search(r'(\w+)\(', f[0]).group(1)
        for prefix, pages in helpers.items():
            if name.startswith(prefix):
                add(pages, app[f.start():functions[i+1].start() if i+1<len(functions) else len(app)])
    # Dialog captions constructed directly by the shared event switch retain
    # the owner of that control family (for example Mouse > Save Pointer Scheme).
    events=app[app.index('static void event_dispatch('):app.index('static void event(struct du_ui *u,const')]
    cases=list(re.finditer(r'^    case ([A-Za-z_0-9]+):',events,re.M))
    for i,case in enumerate(cases):
        key=case[1];pages=[]
        if key.startswith('C_POINTER'):pages=['CP_MOUSE']
        elif key.startswith(('C_KEY','C_REPEAT','C_BLINK')):pages=['CP_KEYBOARD']
        elif key.startswith(('C_SOUND','C_SCHEME','D_SOUND','D_SCHEME','C_UI_VOL','C_VOL','C_MUTE')):pages=['CP_SOUNDS']
        elif key.startswith(('C_MM','D_MM')):pages=['CP_MULTIMEDIA']
        elif key.startswith(('C_SERIAL','C_BOOT','C_TREE','C_DRIVERS','C_PROPERTIES','C_FIRMWARE','D_FIRMWARE','D_PROPERTIES')):pages=['CP_SYSTEM']
        elif key in ('4130','4131','4132','4133') or key.startswith(('C_THEME','C_WALL','C_POS','C_COL','C_RGB','C_ICONS','CP_SAVER')):pages=['CP_DISPLAY']
        elif key in ('986','987','988','989','990'):pages=['CP_UNINSTALL']
        if pages:add(pages,events[case.start():cases[i+1].start() if i+1<len(cases) else len(events)])
    body = app[app.index('static void build(struct cp_app *a)\n{'):app.index('\nvoid cp_open(')]
    # Page branches in the common builder. Nested Display sub-pages have
    # distinct owners, so Effects and Web cannot appear as Display results.
    branches = list(re.finditer(r'^    } else if[^\n]*(?:a->page\s*==\s*(CP_\w+)|cp_display_page\(a->page\))[^\n]*', body, re.M))
    for i, b in enumerate(branches):
        pages = [b.group(1)] if b.group(1) else ['CP_DISPLAY']
        chunk = body[b.start():branches[i+1].start() if i+1<len(branches) else len(body)]
        if pages == ['CP_DISPLAY']:
            subs = list(re.finditer(r'(?:if|else if)\s*\(\s*a->display_tab\s*==\s*(CP_\w+)\)', chunk))
            for j, sub in enumerate(subs):
                owner = {'CP_THEMES':'CP_DESKTOP_THEMES', 'CP_EFFECTS':'CP_VISUAL_EFFECTS', 'CP_WEB':'CP_DESKTOP_WEB'}.get(sub[1], 'CP_DISPLAY')
                add([owner], chunk[sub.start():subs[j+1].start() if j+1<len(subs) else len(chunk)])
        else:
            add(pages, chunk)
    # Stored English table labels and their Italian names are always indexed,
    # irrespective of the active locale. Shared arrays expand dynamic labels.
    catalog = (ROOT / 'apps/desktop/settings_catalog.h').read_text()
    for page, label in re.findall(r'\{(CP_\w+), CP_CAT_\w+, "[^"]+", "([^"]+)"', catalog):
        rows.add((page, label + ' | ' + translations.get((None, label), '')))
    for name, pages in [('sounds.c',['CP_SOUNDS']), ('l10n_shared.inc',['CP_DISPLAY','CP_DESKTOP_THEMES'])]:
        text=(ROOT / 'apps/desktop' / name).read_text()
        if name=='sounds.c':
            for label in re.findall(r'"([A-Za-z][^"\n]+)"',text[text.index('sound_labels'):text.index('void sound_defaults')]):
                rows.add(('CP_SOUNDS',label+' | '+translations.get((None,label),'')))
        else:
            add(pages,text[text.index('/* Appearance items'):text.index('/* Keyboard layouts')])
    header = ['/* SPDX-License-Identifier: MIT', ' * Generated by apps/control/setting_search.py; do not edit. */',
              '#ifndef CIUKI_CONTROL_SETTING_SEARCH_H', '#define CIUKI_CONTROL_SETTING_SEARCH_H',
              'struct cp_setting_name { int page; const char *names; };',
              'static const struct cp_setting_name cp_setting_search[] = {']
    for page, names in sorted(rows):
        header.append('    {' + page + ', ' + json.dumps(names, ensure_ascii=False) + '}, /* l10n-ignore: bilingual index from marked source text; never displayed */')
    return '\n'.join([*header, '};', '#endif', ''])

if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    args=parser.parse_args()
    path=ROOT / 'apps/control/setting_search.h'
    expected=generate()
    if args.check:
        if not path.exists() or path.read_text()!=expected:
            raise SystemExit('Control Panel search index is stale; run python3 apps/control/setting_search.py')
        print('PASS bilingual Control Panel search index')
    else:
        path.write_text(expected)
