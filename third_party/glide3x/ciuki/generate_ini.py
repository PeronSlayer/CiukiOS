#!/usr/bin/env python3
"""Whole-function views of the pinned non-Linux SST-1/CVG INI parsers.

Original algorithms and notices stay intact. Listed safety/platform changes
are checked replacements; source hashes are verified before generation.
"""
from pathlib import Path
import hashlib
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
FUNCTIONS = ('sst1_isspace', 'sst1InitFgetc', 'sst1InitFgets', 'sst1InitToLower',
             'sst1InitParseFieldCfg', 'sst1InitParseDacRdWr', 'sst1InitParseDacRdWrString',
             'sst1InitParseSetVideoString', 'sst1InitParseSetMemClkString',
             'sst1InitParseSetVideoModeString', 'sst1InitParseFieldDac')


def read(path):
    sums = dict((line.split(None, 1)[1].lstrip('*'), line.split()[0])
                for line in (ROOT / 'SHA256SUMS').read_text().splitlines())
    data = (ROOT / path).read_bytes()
    if hashlib.sha256(data).hexdigest() != sums[path]:
        raise ValueError('changed original source: ' + path)
    return data.decode('latin-1')


def function(text, name):
    found = re.search(r'(?m)^(?:(?:static|__inline|FX_ENTRY|FX_EXPORT)\s+)*'
                      r'(?:int|void|FxBool|FxU32)\s+(?:FX_CSTYLE\s+)?' + name + r'\s*\([^;]*?\)\s*\{', text)
    if not found:
        raise ValueError('missing body: ' + name)
    end = text.index('\n}', found.end()) + 2
    return text[found.start():end] + '\n'


def replace(body, old, new):
    if old not in body:
        raise ValueError('missing adaptation: ' + old)
    return body.replace(old, new)


def render(chip):
    directory = 'glide3x/cvg/init' if chip == 'cvg' else 'glide3x/sst1/init/initvg'
    parse = read(directory + '/parse.c')
    dac = read(directory + '/dac.c')
    # CVG defines these same records for both chips; SST-1's are identical.
    types = read('glide3x/cvg/init/sst1init.h')
    types = types[types.index('typedef struct {\n    unsigned char type;'):types.index('FX_ENTRY FxU32 * FX_CALL sst1InitMapBoard')]
    constants = '\n'.join(line for line in read('glide3x/cvg/init/sst1init.h').splitlines()
                          if line.startswith('#define DACRDWR_'))
    parts = [parse[:parse.index('#undef FX_DLL_ENABLE')],
             '/* MODIFIED by CiukiOS on 2026-12-03, license section 3.2(d):\n'
             ' * complete original parser functions and DAC interpreter/search;\n'
             ' * private context, bounded memory/text, checked fields/stack/I/O.\n'
             ' * See ciuki/PATCHES.md. Original vendored bytes are unchanged. */\n',
             types, constants + '\n']
    bodies = []
    for name in FUNCTIONS + ('sst1InitExecuteDacRdWr', 'sst1InitDacDetectINI'):
        b = function(parse if name in FUNCTIONS else dac, name)
        b = re.sub(r'^(?:(?:static|__inline|FX_ENTRY|FX_EXPORT)\s+)*', 'static ', b)
        b = b.replace('FX_CSTYLE ', '')
        if name == 'sst1_isspace':
            b = re.sub(r'\bc\b', 'ch', b)
        if name == 'sst1InitFgetc':
            b = b.replace('    static int column = 0;\n', '').replace('    static int validChars = 0;\n', '')
            b = replace(b, 'fgetc(stream)', 'ini_fgetc(c, stream)')
            b = re.sub(r'\b(column|validChars)\b', r'c->\1', b)
        if name == 'sst1InitFgets':
            # Include the partial last line. Never write an unterminated line
            # or silently split a long sequence into multiple commands.
            b = replace(b, '        *ptr++ = (char) charRead;',
                        '        if (validChars >= c->line_bytes - 2) { c->error = -22; return 0; }\n'
                        '        *ptr++ = (char) charRead;')
            b = replace(b, '            *ptr++ = 0;', '            *ptr = 0;')
            b = replace(b, '    return(validChars);',
                        "    if (validChars && ptr[-1] != '\\n') *ptr++ = '\\n';\n"
                        '    *ptr = 0;\n    return(validChars);')
        if name == 'sst1InitParseFieldCfg':
            if chip == 'cvg':
                b = replace(b, '    sst1InitToLower(envName);', '    if (!c->sst1) sst1InitToLower(envName);')
            else:
                b = replace(b, '    sst1InitToLower(envVal);',
                            '    if (!c->sst1) sst1InitToLower(envName);\n    sst1InitToLower(envVal);')
            b = replace(b, '    if(envVarsBase == NULL)',
                        '    if (strlen(envName) >= kMaxEnvVarLen || strlen(envVal) >= kMaxEnvValLen) return 0;\n'
                        '    if(envVarsBase == NULL)')
        if name == 'sst1InitParseFieldDac':
            b = b.replace('    static sst1InitDacStruct *dacPtr = NULL;', '')
            b = re.sub(r'\bdacPtr\b', 'c->parse_dac', b)
            b = replace(b, '    } else if(!strcmp(dacFieldReference, "DEVICE"))',
                        '    } else if (!c->parse_dac) return 0;\n'
                        '    else if(!strcmp(dacFieldReference, "DEVICE"))')
            for field in ('dacManufacturer', 'dacDevice'):
                b = replace(b, f'        strcpy(c->parse_dac->{field}, dacFieldValue);',
                            f'        if (strlen(dacFieldValue) >= sizeof(c->parse_dac->{field})) return 0;\n'
                            f'        strcpy(c->parse_dac->{field}, dacFieldValue);')
            # Repeated detect replaces the complete list. The allocation
            # owner still frees the old nodes; no freed pointer is reused.
        if 'char stringCpy[2048];' in b:
            b = b.replace('char stringCpy[2048];', 'char *stringCpy = ini_scratch(c, string);\n'
                          '    if (!stringCpy) return 0;')
            # One temporary per invocation, released even on malformed input.
            b = re.sub(r'return\(([^;]+)\);', r'return ini_scratch_end(c, stringCpy, (\1));', b)
        if name == 'sst1InitParseDacRdWr':
            b = replace(b, '    strcpy(stringCpy, string);',
                        '    if (strlen(string) < 6) return ini_scratch_end(c, stringCpy, 0);\n'
                        '    strcpy(stringCpy, string);')
            for index in (7, 8, 9):
                b = b.replace(f'if(stringCpy[{index}]', f'if(strlen(string) > {index} && stringCpy[{index}]')
            # %i consumes complete tokens, not an overflowing scanf integer or
            # trailing junk; ')' is stripped for every one-argument command.
            for stmt in ('dacRdWrPtr->type = DACRDWR_TYPE_RDNOCHECK;',
                         'dacRdWrPtr->type = DACRDWR_TYPE_RDPUSH;'):
                b = replace(b, stmt, stmt + "\n            addr[strlen(addr)-1] = 0;")
            b = replace(b, '    return ini_scratch_end(c, stringCpy, (1));',
                        '    if (i1 < 0 || i1 > 3) return ini_scratch_end(c, stringCpy, 0);\n'
                        '    return ini_scratch_end(c, stringCpy, (1));')
        if name == 'sst1InitExecuteDacRdWr':
            b = replace(b, '    while(dacRdWrPtr) {',
                        '    FxU32 saved_stack[DACRDWR_MAX_PUSH];\n'
                        '    int saved_ptr = c->stack_ptr;\n'
                        '    memcpy(saved_stack, c->stack, sizeof(saved_stack));\n'
                        '    while(dacRdWrPtr && !c->error) {')
            b = replace(b, '            data = iniStack[--iniStackPtr];\n            if(iniStackPtr < 0) {',
                        '            if(iniStackPtr <= 0) {')
            b = replace(b, '            if(helper)\n                INIT_PRINTF(("dacWrModPop',
                        '            data = iniStack[--iniStackPtr];\n'
                        '            if(helper)\n                INIT_PRINTF(("dacWrModPop')
            b = replace(b, '            data = sst1InitDacRd(sstbase, dacRdWrPtr->addr);\n            iniStack[iniStackPtr++] = data;',
                        '            if (iniStackPtr >= DACRDWR_MAX_PUSH) { retVal = FXFALSE; break; }\n'
                        '            data = sst1InitDacRd(sstbase, dacRdWrPtr->addr);\n            iniStack[iniStackPtr++] = data;')
            # All 16 declared entries are usable; the next push fails before
            # access. Underflow was previously read before the bounds check.
            b = replace(b, '            if(iniStackPtr == DACRDWR_MAX_PUSH) {',
                        '            if(iniStackPtr > DACRDWR_MAX_PUSH) {')
            b = replace(b, '    return(retVal);',
                        '    if (!retVal || c->error) {\n'
                        '        memcpy(c->stack, saved_stack, sizeof(saved_stack));\n'
                        '        c->stack_ptr = saved_ptr;\n    }\n'
                        '    return(retVal && !c->error);')
        if name == 'sst1InitDacDetectINI':
            b = replace(b, '    dacPtr = dacStructBase;', '    iniDac = NULL;\n    dacPtr = dacStructBase;')
            b = replace(b, 'j<100', 'j<100 && !c->error')
            b = replace(b, '    while(dacPtr)', '    while(dacPtr && !c->error)')
        b = b.replace('malloc(', 'ini_alloc(c, ')
        b = b.replace('strtok(', 'ini_token(c, ')
        b = b.replace('SSCANF(', 'ini_scan(')
        b = b.replace('FILE *', 'struct ini_file *')
        for field in ('envVarsBase', 'dacStructBase', 'iniDac'):
            b = re.sub(r'\b' + field + r'\b', 'c->' + field, b)
        b = re.sub(r'\biniStackPtr\b', 'c->stack_ptr', b)
        b = re.sub(r'\biniStack\b', 'c->stack', b)
        # Every original function gets an explicit context parameter. Token
        # cursors, parse state and interpreter stacks are never process globals.
        for symbol in FUNCTIONS + ('sst1InitExecuteDacRdWr', 'sst1InitDacDetectINI'):
            b = re.sub(r'\b' + symbol + r'\s*\(', symbol + '(c, ', b)
        b = replace(b, name + '(c, ', name + '(struct cg_ini *c, ')
        if name in ('sst1_isspace', 'sst1InitToLower'):
            b = b.replace('{', '{\n    (void)c;', 1)
        b = b.replace('sst1InitDacWr(sstbase, ', 'ini_dac_write(c, ')
        b = b.replace('sst1InitDacRd(sstbase, ', 'ini_dac_read(c, ')
        b = b.replace('FxU32 *sstbase', 'void *sstbase').replace('FxU32 * sstbase', 'void *sstbase')
        if 'sstbase' in b:
            b = b.replace('{', '{\n    (void)sstbase;', 1)
        bodies.append(b)
    # Structs must precede platform state; implementation is included only by
    # ini.c, never an upstream translation unit. All original symbols static.
    parts.append('#include "../ini_platform.h"\n')
    # Prototypes are needed because the original order is forward-declared.
    parts.extend(b[:b.index('{')].rstrip() + ';\n' for b in bodies)
    parts.extend(bodies)
    return '\n'.join(line.rstrip() for line in '\n'.join(parts).splitlines()) + '\n'


def main():
    for chip in ('sst1', 'cvg'):
        path = ROOT / ('ciuki/gen/ini_' + chip + '_upstream.h')
        rendered = render(chip)
        if '--check' in sys.argv:
            if not path.exists() or path.read_text() != rendered:
                raise SystemExit('stale ' + str(path))
        else:
            path.write_text(rendered)


if __name__ == '__main__':
    main()
