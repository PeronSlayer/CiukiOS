# Mako 1.4.3 and MarkupSafe 3.0.4 — changes to upstream (fx-gpuplat)

Pure-Python packages copied byte for byte from the PyPI source archives
listed in `UPSTREAM.json` (SHA-256 checked against PyPI). Only the package
directories and licence files are vendored; MarkupSafe's optional C
accelerator (`_speedups.c`) is omitted, so its own pure-Python fallback
(`_native.py`) is used. No file is changed. `sdk/gallium/build.py` puts this
directory on `PYTHONPATH` for Mesa's generators only.
