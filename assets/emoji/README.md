# Twemoji colour emoji

Twemoji 16.0.1, copyright Twitter, Inc. and other contributors.
Source: https://github.com/jdecked/twemoji/tree/v16.0.1
Graphics are licensed under CC-BY 4.0 (LICENSE-GRAPHICS). Upstream code is
MIT (LICENSE); no JavaScript is used by CiukiOS.
https://creativecommons.org/licenses/by/4.0/

CiukiOS resizes the original SVG graphics into 16, 20 and 24 pixel bitmap
atlases using librsvg, preserving colour and alpha. This conversion is a
modification. The SVG subset archive retains every upstream SVG, unchanged;
UPSTREAM.json pins the release commit, original Git blob IDs, source URLs
and SHA-256 of each imported file and the deterministic source archive.

Unicode Emoji 16.0 test/property data and CLDR 46 English/Italian annotations
and derived annotations are copyright Unicode, Inc. and distributed under
the Unicode licence in UNICODE-LICENSE. CLDR tts annotations supply picker
names, other annotations supply keywords. An absent translation falls back
to the English annotation, then the Unicode test-data name.

Run `python3 scripts/build_emoji.py` to verify all source hashes, regenerate
the compiled index and build the three ECA1 atlases. Conversion requires
Pillow and rsvg-convert. `--check` verifies both index and cached atlas
outputs. The normal desktop build and image payload recipe call this same
converter; the image carries atlases and these attribution/licence notices
in /System/Fonts. About CiukiOS lists Twemoji and Unicode/CLDR separately.

To import a pristine release archive, use
`python3 scripts/build_emoji.py --import-source /path/to/twemoji-16.0.1.tar.gz`.
This checks every SVG against the pinned upstream Git blob and size before
writing the deterministic SVG-only archive and its SHA-256 to UPSTREAM.json.
It also accepts a directory containing all 3,846 original SVG files. An
incomplete source set is rejected; no substitute graphics are generated.
