# Games edition physical paths

The upstream [Mtools manual](https://android.googlesource.com/platform/external/mtools/+/refs/tags/android-15.0.0_r36/mtools.info)
(sections 2.2, 4.3 and 4.7) specifies image access through `-i` and `::`,
attribute changes through `mattrib`, and recursive/attribute-preserving copies
through `mcopy -s -p`. These commands address FAT entries directly; they do
not implement CiukiOS's logical path views.

Repository comparison: `scripts/native_layout_image.py:plan` computes the
canonical placement. `scripts/build_image.py` records its moved entries in
`native_layout.placement`, keeps payload records logical, and passes temporary
physical-path records to `check_payloads`. `scripts/build_cd.py:stage_payloads`
already reads a Base manifest through that recorded map, using the logical
path when no entry exists.

The Games builder must consume the Base manifest's placement in the same way.
It must use mapped paths for nested DOS-image lookup, attribute restoration,
replacement matching, directory creation, file writes and final readback.
Output payload records and the inherited placement remain logical and
unchanged in form. No new layout rules or canonical-build changes are needed.

Host regressions retain the legacy fixture and add native placement, including
a moved read-only font and moved replacements. Synthetic FAT images establish
file bytes, attributes, manifest preservation and backup FSInfo consistency;
they do not qualify a bootable release. Exact results and the lead's candidate
build command are recorded in `build/codex/gamesnative-report.md`.
