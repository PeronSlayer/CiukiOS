#!/usr/bin/env python3
"""fx-l10n: set the machine UI language of a CiukiOS trial image, as Setup's
language page does on an installation (docs/design/localization.md 6).

  ciuki_language_setup.py --image <trial image> [--language it] [--region auto|it_IT|en_US|keep] [--keyboard it|us|keep]
  ciuki_language_setup.py --stage build/f0/trial-stage [same options]

It merges into System/Settings/desktop.cfg (the machine default every user
starts from; a user's own choice in Control Panel > Regional Settings >
Display language wins at the next logon):
  ui_language=<it|en>        the UI language (English removes the line)
  regional_locale=<it_IT|en_US>  the regional formats (--region overrides the language's default)
  keyboard=<it|us>           with --keyboard (default: the language's layout; keep = untouched)
With --image the file is read and written with mtools in the FAT32 volume
(partition at LBA 2048) of the trial image the lead's chain produced, never
the canonical build/f0/ciukios.img (refused) and never by copying an image.
Run it beside scripts/ciuki_ssh_setup.py; both only merge their own keys.
SPDX-License-Identifier: GPL-2.0-only"""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PART_OFFSET = 2048 * 512
SETTINGS = "System/Settings/desktop.cfg"
LANGUAGES = {"it": ("it", "it_IT", "it"), "en": (None, "en_US", "us")}


def merge(existing: str, values: dict) -> str:
    """Replace or append key=value lines; None removes the key. Other lines
    keep their order. regional_locale stays first: changing it resets the
    regional fields that follow it (sdk/libciuki/regional_model.h)."""
    lines, seen = [], set()
    for raw in existing.splitlines():
        line = raw.rstrip("\r")
        key = line.split("=", 1)[0].strip() if "=" in line and not line.lstrip().startswith(("#", ";")) else None
        if key in values:
            if key not in seen and values[key] is not None:
                lines.append(f"{key}={values[key]}")
            seen.add(key)
        else:
            lines.append(line)
    if "regional_locale" in values and "regional_locale" not in seen:
        lines.insert(0, f"regional_locale={values['regional_locale']}")
        seen.add("regional_locale")
    for key, value in values.items():
        if key not in seen and value is not None:
            lines.append(f"{key}={value}")
    return "\n".join(lines) + "\n" if lines else ""


def values_for(language: str, keyboard: str, region: str = "auto") -> dict:
    ui, regional, layout = LANGUAGES[language]
    values = {"ui_language": ui, "regional_locale": regional}
    if region == "keep":
        del values["regional_locale"]
    elif region != "auto":
        values["regional_locale"] = region
    if keyboard != "keep":
        values["keyboard"] = layout if keyboard == "auto" else keyboard
    return values


def mtools(image: Path, *args, check=True, capture=False):
    return subprocess.run([args[0], "-i", f"{image}@@{PART_OFFSET}", *args[1:]], check=check,
                          capture_output=capture, text=True)


def write_image(image: Path, values: dict) -> str:
    if image.resolve() == (ROOT / "build/f0/ciukios.img").resolve():
        raise SystemExit("refused: the canonical image is evidence; write the trial image the chain produced")
    for tool in ("mcopy", "mmd"):
        if not shutil.which(tool):
            raise SystemExit(f"{tool} (mtools) is required for --image")
    existing = mtools(image, "mcopy", "-n", "::/" + SETTINGS, "-", check=False, capture=True)
    text = merge(existing.stdout if existing.returncode == 0 else "", values)
    with tempfile.TemporaryDirectory(prefix="ciuki-lang-", dir=image.parent) as temp:
        path = Path(temp) / "desktop.cfg"
        path.write_text(text, encoding="ascii")
        mtools(image, "mmd", "::/System", check=False, capture=True)
        mtools(image, "mmd", "::/System/Settings", check=False, capture=True)
        mtools(image, "mcopy", "-o", str(path), "::/System/Settings/")
    return text


def write_stage(stage: Path, values: dict) -> str:
    path = stage / SETTINGS
    path.parent.mkdir(parents=True, exist_ok=True)
    text = merge(path.read_text(encoding="ascii") if path.exists() else "", values)
    path.write_text(text, encoding="ascii")
    return text


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--language", choices=sorted(LANGUAGES), default="it")
    parser.add_argument("--region", choices=("auto", "it_IT", "en_US", "keep"), default="auto",
                        help="regional formats and initial zone; independent of UI language (auto: language's region)")
    parser.add_argument("--keyboard", choices=("auto", "it", "us", "keep"), default="auto",
                        help="auto: the language's layout (it -> Italian 142, en -> US)")
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--image", type=Path)
    target.add_argument("--stage", type=Path)
    args = parser.parse_args(argv)
    values = values_for(args.language, args.keyboard, args.region)
    text = write_image(args.image, values) if args.image else write_stage(args.stage, values)
    print(f"machine language {args.language}: {SETTINGS}")
    sys.stdout.write("".join(f"  {line}\n" for line in text.splitlines() if line.split("=", 1)[0] in values))
    return 0


if __name__ == "__main__":
    sys.exit(main())
