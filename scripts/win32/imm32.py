"""IMM32 forwards to USER's bounded context/lifetime implementation."""
# SPDX-License-Identifier: LGPL-2.1-or-later
NAMES = (
    'ImmAssociateContext', 'ImmCreateContext', 'ImmDestroyContext',
    'ImmGetContext', 'ImmReleaseContext', 'ImmGetOpenStatus', 'ImmSetOpenStatus',
    'ImmNotifyIME', 'ImmIsIME', 'ImmGetDefaultIMEWnd',
    'ImmGetCompositionStringA', 'ImmGetCompositionStringW',
    'ImmSetCompositionFontA', 'ImmSetCompositionFontW', 'ImmSetCompositionWindow',
    'ImmIsUIMessageA', 'ImmIsUIMessageW',
)
FORWARDERS = {name: 'user32.'+name for name in NAMES}
