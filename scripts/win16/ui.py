"""Generate the typed Win16 adapter table from reviewed ABI annotations.

This uses checked-in metadata, never a host Wine installation or network.
SPDX-License-Identifier: MIT
"""
import argparse
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DIRECTORY = ROOT / 'sdk/win16/ui'
SOURCES = ('core.c', 'records.c', 'messages.c', 'reverse.c', 'callback.c', 'resources.c', 'native.c', 'exports.c', 'special.c', 'buffers.c', 'gdi.c', 'dialogs.c', 'version.c', 'images.c', 'kernel.c', 'gdi_extra.c', 'shell.c', 'multimedia.c', 'print.c', 'find.c', 'multimedia_extra.c', 'format.c', 'dde.c', 'transfer.c', 'compat31.c', 'inst16.c', 'win98api.c', 'win31api.c', 'comm16.c', 'ole1.c')


def generated():
    rows = json.loads((DIRECTORY/'exports.json').read_text())['entries']
    fields = {'w': 'unsigned', 's': 'int', 'b': 'int', 'l': 'uint32_t',
              'z': 'const char *', 'a': 'const char *', 'r': 'RECT *',
              'q': 'POINT *', 'P': 'PAINTSTRUCT *', 'M': 'MSG *',
              'o': 'char *', 'O': 'char *', 'v': 'uint32_t *'}
    header = '/* Generated from exports.json. SPDX-License-Identifier: MIT */\n'
    table, calls, symbols, special = [], [], [], []
    for i, row in enumerate(rows):
        table.append('{"%(module)s","%(name)s","%(arguments)s",%(ordinal)d,%(stack_bytes)d,\'%(result)s\',"%(backend)s"},\n' % row)
        symbols.append('W16_SYMBOL('+json.dumps(row['symbol'])+')\n')
        is_special = row.get('strategy') == 'special'
        special.append(str(int(is_special))+',\n')
        if is_special:
            calls.append(f'case {i}: ok = w16ui_special(c,entry,original,&scope,&value); break;\n')
            continue

        def native_type(code):
            if code in 'WDGINCHT':
                return 'uint32_t' if row['module'] == 'GDI' else 'void *'
            return fields[code]

        result_type = 'void' if row['result'] == 'v' else native_type(row['result'])
        prototype = ','.join(native_type(code) for code in row['arguments']) or 'void'
        # Two Win32 exports return WORD/SHORT, rather than UINT/INT.
        if row['name'] in ('GetWindowWord', 'SetWindowWord'):
            result_type = 'uint16_t'
        if row['name'] == 'GetFileTitle':
            result_type = 'int16_t'
        argument_types = [native_type(code) for code in row['arguments']]
        if row['name'] == 'SetWindowWord':
            argument_types[2] = 'uint16_t'
            prototype = ','.join(argument_types)
        arguments = ','.join(f'({kind})args[{j}]' for j, kind in enumerate(argument_types))
        call = f'((function)address)({arguments})'
        invocation = f'{call}; value = 0;' if row['result'] == 'v' else f'value = (uintptr_t){call};'
        calls.append(f'case {i}: {{\n    typedef {result_type} (W32API *function)({prototype});\n    {invocation}\n    break; }}\n')
    return {name: header+''.join(lines) for name, lines in (
        ('export_table.inc', table), ('native_calls.inc', calls),
        ('export_symbols.inc', symbols), ('export_special.inc', special))}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    for name, text in generated().items():
        path = DIRECTORY/name
        if args.check:
            if path.read_text() != text:
                raise SystemExit(f'stale Win16 adapter: {path}')
        else:
            path.write_text(text)


if __name__ == '__main__':
    main()
