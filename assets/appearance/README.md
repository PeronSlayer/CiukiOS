# Classic Appearance source records

Runtime data: `apps/desktop/classic_schemes_data.h`, reproduced by
`python3 assets/appearance/generate.py`. The generator is offline; retained
records are independently decoded in `tests/host/desktop/test_classic_schemes.py`.

`reactos-classic.inf` is the complete colour-scheme section (including the
source fonts and metrics) from [ReactOS 0.4.15 hivedef.inf](https://github.com/reactos/reactos/blob/0.4.15/boot/bootdata/hivedef.inf),
Git blob `0aa38716ffd4572d7188f688b515fc0bf1ec418a`.
Copyright ReactOS contributors, GPL version 2 or later; preserve
`COPYING.ReactOS` with derived data. Original registry lines are unchanged.
ReactOS's `Sand` and `Green Olive` records correspond to the classic Desert
and Spruce colours. The generator's explicit IDs document these mappings.
ReactOS Standard, Sky and its default-size duplicates are not silently added
as Windows 98 schemes.

`winpaletter-classic.txt` retains the relevant original lines from
[WinPaletter ClassicColorsSchemes.cs](https://github.com/Abdelrhman-AK/WinPaletter/blob/main/WinPaletter/Theme/Default/ClassicColorsSchemes.cs)
(blob `8150746fb55bb8c3adb64891ddc36b6a7c4652cd`) and
[MetricsSchemes.cs](https://github.com/Abdelrhman-AK/WinPaletter/blob/main/WinPaletter/Theme/Default/MetricsSchemes.cs)
(blob `a52b454dd9dfc867f4bdb377514c54d53f24cf57`).
Only trailing whitespace is normalized; all source data fields are retained.
Copyright (c) 2022–2026 Abdelrhman-AK, MIT; full notice retained in
`LICENSE.WinPaletter.md`. Its separate CPOL component is not imported.
The Windows Classic (98) record supplies Windows Standard's specified colours;
unspecified AlternateFace and HotTrackingColor retain the ReactOS Classic
values. Sizes and font styles come from the explicitly labelled normal,
large and extra large metric records. All family names remain available in
the generated provenance; no Microsoft font, icon, cursor or binary is copied.

The compiled colour data retains ReactOS's GPL-2.0-or-later licence; it is
not relicensed as MIT by the surrounding private headers. The MIT metric
data keeps its own notice. No upstream executable code or `.c` inclusion
has been vendored.

The 33 historical selector names include size and VGA/high-color suffixes.
They are additional Appearance choices, not replacements for Ciuki Blue or
the approved Ciuki portrait. The first six G23 selector indices and first
four High Contrast snapshot indices remain stable. Source proportional font
faces map to G23 Inter, preserving rounded point sizes and bold/italic; they
are not redistributed or claimed to be identical glyphs. Metric records
are specified at 96 DPI and scaled with the user's saved G23 DPI. A Large
scheme does not change global DPI.

See [the implementation decision](../../docs/design/classic-appearance-schemes.md)
for the limits of historical qualification and the Resource Kit's separate
mention of 27 custom accessibility schemes.
