"""img26: hold production mailbox locks while input and frames keep running."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from .test_memory_footprint import ROOT, build_footprint


class MailboxLatencyTests(unittest.TestCase):
    def test_preempted_mailbox_owners(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='mailbox-', dir=parent) as tmp:
            folder = Path(tmp)
            # Same sanitizer policy as the production desktop harness. Its
            # process-lifetime icon caches are intentionally retained.
            env = dict(os.environ, TMPDIR=tmp, ASAN_OPTIONS='detect_leaks=0')
            wrappers = {
                'apps/desktop/folder.c': '''
pthread_mutex_t *fx_t26_folder_lock(struct desktop *d) { return &d->sh.folder->worker->lock; }
int fx_t26_folder_polls(struct desktop *d) {
    struct folder_worker *w=d->sh.folder->worker;
    pthread_mutex_lock(&w->lock); int polls=w->pending || w->busy || w->ready; pthread_mutex_unlock(&w->lock);
    return polls;
}
void fx_t26_folder_result(struct desktop *d) {
    struct folder_worker *w=d->sh.folder->worker;
    pthread_mutex_lock(&w->lock);
    /* filesperf4: listings are fm_entries_resize arrays whose names live in the array's own pool. */
    w->result.entries=fm_entries_resize(NULL,1); assert(w->result.entries);
    memset(w->result.entries,0,sizeof(*w->result.entries));
    w->result.entries[0].name=fm_entries_name(w->result.entries,"from-worker.txt"); assert(w->result.entries[0].name);
    w->result.entries[0].meta.type=FM_FILE;
    w->result.count=w->result.capacity=1;
    w->revision=d->sh.folder->revision; w->ready=w->different=1;
    pthread_mutex_unlock(&w->lock);
}
''',
                'apps/desktop/compositor.c': '''
pthread_mutex_t *fx_t26_pointer_lock(struct desktop *d) { return &d->pointer_worker->lock; }
''',
                'apps/libdeskui/icons.c': '''
pthread_mutex_t *fx_t26_icons_lock(void) { return &A.lock; }
''',
                'apps/libdeskui/fileicon.c': '''
pthread_mutex_t *fx_t26_fileicons_lock(void) { return &C.lock; }
''',
            }
            overrides = {}
            for source, body in wrappers.items():
                wrapper = folder / (Path(source).stem + '-mailbox.c')
                wrapper.write_text('#include <assert.h>\n#include "' + str(ROOT / source) + '"\n' + body)
                overrides[ROOT / source] = wrapper
            binary = build_footprint(folder, env, overrides, ['-DDESK_MAILBOX_TEST'])
            result = subprocess.run([binary, '--mailbox-latency', 'review'], capture_output=True,
                                    text=True, env=env, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
            self.assertEqual(result.stdout.count('PASS fx-t26 review:'), 6, result.stdout)
            print(result.stdout, end='')
            for case in ('theme', 'input-settings', 'folder', 'links', 'pointer', 'icons', 'fileicons', 'wallpaper', 'media', 'launcher'):
                with self.subTest(case=case):
                    result = subprocess.run([binary, '--mailbox-latency', case], capture_output=True,
                                            text=True, env=env, timeout=30)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr[-4000:])
                    self.assertIn('bound_us=20000', result.stdout)
                    print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
