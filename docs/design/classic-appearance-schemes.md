# Classic Appearance scheme data (fx-hicontrast round 2)

The catalogue uses published data, in the directive's preferred order:

- [ReactOS hivedef.inf, tag 0.4.15](https://github.com/reactos/reactos/blob/0.4.15/boot/bootdata/hivedef.inf),
  the `Control Panel\Appearance\New Schemes` records (GPL-2.0-or-later;
  upstream COPYING retained). This is the colour source for the named classic
  schemes and the four High Contrast families. ReactOS calls Desert `Sand`
  and Spruce `Green Olive`; the numeric mapping is recorded with the data.
- [ReactOS Appearance definitions](https://github.com/reactos/reactos/blob/0.4.15/dll/cpl/desk/appearance.h)
  and [scheme loader](https://github.com/reactos/reactos/blob/0.4.15/dll/cpl/desk/theme.c)
  define the COLOR_* order, six LOGFONT roles and nine size roles. Ignore the
  palette-relative high byte of COLORREF and convert BGR to native XRGB.
- [Wine winecfg/theme.c](https://github.com/wine-mirror/wine/blob/master/programs/winecfg/theme.c)
  (LGPL-2.1-or-later, consulted only) loads external themes and edits system
  parameters; it does not supply the missing Windows 98 catalogue here.
- [WinPaletter ClassicColorsSchemes.cs](https://github.com/Abdelrhman-AK/WinPaletter/blob/main/WinPaletter/Theme/Default/ClassicColorsSchemes.cs)
  supplies the explicitly labelled `Windows Classic (98)` colour record.
  ReactOS Classic instead has the later blue desktop. Preserve the 98 record
  rather than silently substituting that later desktop colour.
- [WinPaletter MetricsSchemes.cs](https://github.com/Abdelrhman-AK/WinPaletter/blob/main/WinPaletter/Theme/Default/MetricsSchemes.cs)
  supplies the published classic per-scheme metrics and normal/large/extra
  large records. Both WinPaletter data files are MIT (not its unrelated
  AnimatorNS component); retain its licence and source lines.
- Microsoft's Windows 98 Resource Kit appendix H, `wrkapph_3.htm` (local,
  read only), establishes 12 High Contrast selections and mentions 27 custom
  high-contrast schemes without enumerating their RGB data. Do not turn
  that sentence into 27 invented additional schemes.
- Microsoft's [NONCLIENTMETRICSA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-nonclientmetricsa),
  [ICONMETRICSA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-iconmetricsa)
  and [GetSystemMetrics](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsystemmetrics)
  define separate caption/menu widths and heights, status/tooltip font sharing,
  icon cell spacing and physical-pixel query results. These documentation
  pages supplement the historical records, rather than establishing their RGB
  values. They are consulted only (Microsoft documentation terms; no code copied).

The 33-entry Display catalogue consists of the named classic schemes,
the twelve High Contrast selections, Lilac/Rose large and Windows Standard
large/extra large. Ciuki Blue remains an additional project entry. No icons,
wallpapers or font binaries are imported. Source font faces are retained as
provenance; runtime maps the proportional source faces to the installed G23 UI font,
with rounded source point sizes and original bold/italic styles.
Large scheme records change per-item metrics/fonts at the current DPI;
they do not change the global display DPI. Both native and USER queries use
the same effective record. Disabling High Contrast restores saved appearance.

Six extra colour slots and four additional nonclient dimensions retain the distinct window frame, bevel and alternate face colours and separate
widths/heights that the old 20-item value could not express. The private
appearance serialization appends these slots and accepts old records with
their previous default bevels. It does not change a public ABI. Scheme name
storage must cover `High Contrast White (extra large)` including its NUL.
Tests compare all 29 colours of every selection to the retained source, test
round trips and selection bounds, and measure High Contrast text pairs.
Historical palettes are preserved even where disabled text fails modern WCAG
thresholds; such results must be reported rather than recoloured.

These upstream implementations and published data are evidence for the
implemented tables, not proof of byte-for-byte identity with every Windows 98
edition. Comparison with an original installed Windows 98 registry and the
Resource Kit's separately mentioned 27 custom accessibility records remains
an explicit qualification item. AC-4 must retain that limitation.
