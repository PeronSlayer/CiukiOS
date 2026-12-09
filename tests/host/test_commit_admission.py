"""fx-commitwait: one commit admission rule for every task-context site.

Windows 98 grows its dynamic swap file on demand before it refuses a commit
(Windows 98 Resource Kit, chapter 26 "Optimizing the Swap File"; Microsoft
KB Q128327). In CiukiOS that rule is ledger_admit (ciuki/commit.h): try the
M1 ledger, and when it refuses and the caller may sleep, wait for the f0-49
pager to grow and retry. The trial's Half-Life load failed because the Win32
section sites called ledger_commit directly and never waited; this test pins
the class: no kernel source outside the ledger and the helper calls
ledger_commit, the audited sites use the helper, the paged page-in drops its
section lock across the wait, and the refusal is named "commit" in the log.
The behaviour is exercised by pager_test.c, devices_test.c and the Win32
kernel harness (kernel_commitwait_test.inc)."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
KERNEL = ROOT / 'src/kernel'


def body(path, signature):
    text = (ROOT / path).read_text()
    start = text.index(signature)
    depth, i = 0, text.index('{', start)
    for j in range(i, len(text)):
        depth += {'{': 1, '}': -1}.get(text[j], 0)
        if depth == 0:
            return text[i:j + 1]
    raise AssertionError('unterminated ' + signature)


def strip_comments(text):
    return re.sub(r'//[^\n]*', '', re.sub(r'/\*.*?\*/', '', text, flags=re.S))


class CommitAdmissionTests(unittest.TestCase):
    def test_no_direct_ledger_commit(self):
        allowed = {KERNEL / 'core/ledger.c', KERNEL / 'include/ciuki/commit.h', KERNEL / 'include/ciuki/ledger.h'}
        offenders = []
        for path in sorted(KERNEL.rglob('*')):
            if path.suffix not in ('.c', '.h', '.inc') or path in allowed:
                continue
            for n, line in enumerate(strip_comments(path.read_text(errors='replace')).splitlines(), 1):
                if re.search(r'\bledger_commit\s*\(', line):
                    offenders.append(f'{path.relative_to(ROOT)}:{n}: {line.strip()}')
        self.assertEqual(offenders, [], 'commit admissions go through ledger_admit (ciuki/commit.h)')

    def test_audited_sites_use_the_shared_rule(self):
        sites = {
            'src/kernel/proc/uaddr.c': r'ledger_admit\(MM_USER_PRIVATE,\s*pages,\s*true\)',
            'src/kernel/proc/win32/sections.c': r'ledger_admit\(owner,\s*pages,\s*true\)',
            'src/kernel/vm/dosvm_pool.c': r'ledger_admit\(MM_VM_POOL,\s*pages,\s*true\)',
            'src/kernel/net/lwip/stack.c': r'ledger_admit\(MM_NET,\s*1024,\s*true\)',
            'src/kernel/core/kmod_platform.c': r'ledger_admit\(MM_MODULE,\s*pages,\s*true\)',
        }
        for path, pattern in sites.items():
            text = strip_comments((ROOT / path).read_text())
            self.assertTrue('#include <ciuki/commit.h>' in (ROOT / path).read_text(), path + ': no ciuki/commit.h')
            self.assertTrue(re.search(pattern, text), path + ': no ' + pattern)
        sections = strip_comments((ROOT / 'src/kernel/proc/win32/sections.c').read_text())
        # Non-paged sections (CreateFileMapping, image clones), view credits
        # (MapViewOfFile COPY, image views) and VirtualProtect credits.
        self.assertGreaterEqual(len(re.findall(r'section_admit\(MM_USER_SHARED,\s*s->count\)', sections)), 1)
        self.assertGreaterEqual(len(re.findall(r'section_admit\(MM_USER_PRIVATE,\s*wanted\)', sections)), 2)

    def test_paged_page_in_waits_without_its_section_lock(self):
        b = strip_comments(body('src/kernel/proc/win32/sections.c',
                                'static int paged_commit(struct section_data *s, unsigned index, uint32_t *out)'))
        # Under s->lock only the non-sleeping form is used ...
        self.assertNotRegex(b, r'ledger_admit\([^)]*,\s*true\)')
        # ... and the growth wait runs with the lock released, then rechecks.
        self.assertRegex(b, r'kmutex_unlock\(&s->lock\);\s*bool grew = ledger_admit_wait\(1\);\s*'
                            r'kmutex_lock\(&s->lock\);\s*if \(s->pages\[index\]\)')
        self.assertIn('file_image_backing_attached(s->backing)', b)

    def test_shared_rule_waits_only_where_it_may(self):
        b = strip_comments(body('src/kernel/include/ciuki/commit.h',
                                'static inline bool ledger_admit(enum mm_owner owner, uint32_t pages, bool may_wait)'))
        self.assertRegex(b, r'while \(!ok && may_wait && pager_commit_wait && pager_commit_wait\(pages\)\)\s*'
                            r'ok = ledger_commit\(owner, pages\);')
        self.assertIn('pager_anticipate()', b)
        wait = strip_comments(body('src/kernel/core/pager.c', 'bool pager_commit_wait(uint32_t pages)'))
        self.assertIn('g_current->preempt_holds', wait)
        self.assertIn('pager_order_check(PAGER_ORDER_MANAGER, SITE)', wait)

    def test_refusal_is_named(self):
        loader = strip_comments((ROOT / 'src/kernel/proc/win32/loader.c').read_text())
        for literal in ('failure ? failure : "relocation-base-collision"', 'commit_refused(refusals) ? "commit"'):
            self.assertTrue(literal in loader, 'loader.c: no ' + literal)
        cache = strip_comments((ROOT / 'src/kernel/proc/win32/imagecache.c').read_text())
        for step in ('"commit"', '"copy"', '"map"', '"relocate"'):
            self.assertTrue(step in cache, 'imagecache.c: no failure name ' + step)

    def test_resource_status_counts_growable_swap(self):
        devices = strip_comments((ROOT / 'src/kernel/core/devices.c').read_text())
        self.assertTrue(re.search(r'\.commit_available_pages=ledger_commit_headroom\(\)\+growable', devices),
                        'devices.c: commit_available_pages without the growable pagefile')
        self.assertTrue('pager_growable_pages()' in devices, 'devices.c: no pager_growable_pages()')


if __name__ == '__main__':
    unittest.main()
