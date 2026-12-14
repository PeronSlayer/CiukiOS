"""Build the production installed-input consumer in a private ELF namespace."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import modules
ROOT=Path(__file__).resolve().parents[3]
sources=['tests/host/isodevices/desktop_consumer.c','tests/host/desktop/fake.c',
         *('apps/desktop/'+n+'.c' for n in ('client','protocol','input','compositor','theme',
            'shell','autoplay','autoplay_content','settings','power_policy','settings_io','wallpaper','keymap','folder')),
         'apps/files/model.c','apps/files/transfer.c',
         *('apps/libdeskui/'+n+'.c' for n in ('draw','widgets','list','menu','dialog','controls',
            'commdlg','textarea','icons','icon_map','iconx','fileicon'))]
def build():
    return modules.module('desktop',sources,flags=['-include',str(ROOT/'tests/host/desktop/replay_base.h'),
                                                 '-I',str(ROOT/'apps/desktop')])
if __name__=='__main__':build()
