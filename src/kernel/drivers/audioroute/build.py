"""Complete pinned controller units with explicit bounded platform adaptations.

Original bytes stay in third_party; generated units contain every source line
except the six exact replacements recorded in PATCHES.md. No build variant.
"""
from pathlib import Path
import hashlib
import json

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BASE = ROOT / 'third_party/linux-audioroute'


def sources():
    return [HERE / (name + '.c') for name in ('intel8x0', 'via82xx', 'services', 'codec', 'native')]


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError('upstream adaptation anchor changed: ' + old)
    return text.replace(old, new)


def prepare(output):
    output = Path(output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    pins = json.loads((BASE / 'UPSTREAM.json').read_text())['files']
    for unit in ('intel8x0', 'via82xx'):
        path = f'upstream/sound/pci/{unit}.c'
        data = (BASE / path).read_bytes()
        if hashlib.sha256(data).hexdigest() != pins[path]:
            raise ValueError('upstream source hash changed: ' + path)
        text = data.decode()
        if unit == 'intel8x0':
            # STOP may be called in atomic context. Use a fixed read budget,
            # never scheduler sleeps, and never reset after an unproved stop.
            text = replace_once(text,
                'while (!(igetbyte(chip, port + ichdev->roff_sr) & ICH_DCH)) ;',
                'if (audioroute_wait8(chip->bmaddr + port + ichdev->roff_sr, ICH_DCH, ICH_DCH)) return -EIO;')
            text = replace_once(text, '#define ICH_ALI_SC_RESET\t(1<<31)', '#define ICH_ALI_SC_RESET\t(1u<<31)')
            first = text.index('static int snd_intel8x0_ali_trigger(')
            last = text.index('static int snd_intel8x0_hw_params(', first)
            body = replace_once(text[first:last],
                'while (igetbyte(chip, port + ICH_REG_OFF_CR))\n\t\t\t;',
                'if (audioroute_wait8(chip->bmaddr + port + ICH_REG_OFF_CR, 0xff, 0)) return -EIO;')
            text = text[:first] + body + text[last:]
            text = replace_once(text,
                'while (igetbyte(chip, port + ICH_REG_OFF_CR))\n\t\t\t;',
                'if (audioroute_wait8(chip->bmaddr + port + ICH_REG_OFF_CR, 0xff, 0)) { spin_unlock_irq(&chip->reg_lock); return; }')
            text = replace_once(text,
                'while (!(igetbyte(chip, port + ichdev->roff_sr) & ICH_DCH))\n\t\t\t;',
                'if (audioroute_wait8(chip->bmaddr + port + ichdev->roff_sr, ICH_DCH, ICH_DCH)) { spin_unlock_irq(&chip->reg_lock); return; }')
        else:
            text = replace_once(text,
                'static void snd_via82xx_channel_reset(struct via82xx *chip, struct viadev *viadev)\n{',
                'static void snd_via82xx_channel_reset(struct via82xx *chip, struct viadev *viadev)\n{\n\tif (!viadev->port) return; /* optional, uninstantiated SPDIF channel */')
        dest = output / (unit + '.inc')
        dest.write_text(text)
    return ['-I', str(HERE / 'compat'), '-I', str(HERE.parents[1] / 'include'),
            '-DCIUKI_AUDIOROUTE_INTEL_SOURCE="' + str(output / 'intel8x0.inc') + '"',
            '-DCIUKI_AUDIOROUTE_VIA_SOURCE="' + str(output / 'via82xx.inc') + '"']


if __name__ == '__main__':
    import sys
    prepare(sys.argv[1])
