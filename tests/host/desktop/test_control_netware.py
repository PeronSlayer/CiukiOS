#!/usr/bin/env python3
"""fx-pointprint round c26: the NetWare client pages and Change Other Passwords in the production Control Panel and toolkit (control_netware_test.c). No guest, no image.
Frames are pinned in control-completion-goldens.json like the other Control Panel fixtures (CIUKI_RECORD_NETWARE_GOLDENS=1 records them)."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import importlib.util, os, unittest

ROOT = Path(__file__).resolve().parents[3]


class ControlNetWare(unittest.TestCase):
    def test_netware_pages(self):
        spec = importlib.util.spec_from_file_location('cp_completion', ROOT / 'tests/host/desktop/test_control_completion.py')
        m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
        m.RECORD = os.environ.get('CIUKI_RECORD_NETWARE_GOLDENS') == '1'
        m.BASELINE = False
        m.ControlCompletionTests().harness('netware', 'tests/host/desktop/control_netware_test.c',
                                           ['apps/libprint/netware_config.c', 'apps/libprint/pointprint_nds.c', 'apps/libprint/pointprint_nds_name.c', 'apps/libprint/pointprint_ncp_ipx.c', 'apps/libprint/pointprint_ncp.c',
                                            'apps/libprint/pointprint_ncp_login.c', 'apps/libprint/pointprint_ncp_sign.c'])


if __name__ == '__main__':
    unittest.main()
