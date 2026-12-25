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
            # fx-pagergrow: may_wait only without a caller's pin (map_area's own range);
            # pinned callers wait after releasing it (test_address_space_waits_without_its_pins).
            'src/kernel/proc/uaddr.c': r'ledger_admit\(MM_USER_PRIVATE,\s*pages,\s*!deficit\)',
            'src/kernel/proc/win32/sections.c': r'ledger_admit\(owner,\s*pages,\s*true\)',
            'src/kernel/vm/dosvm_pool.c': r'ledger_admit\(MM_VM_POOL,\s*pages,\s*true\)',
            'src/kernel/net/lwip/stack.c': r'ledger_admit\(MM_NET,\s*1024,\s*true\)',
            # Round 2 (review F1): the platform takes the caller's choice; kmod_bind waits
            # only before kmod_lock (test_module_load_admits_before_its_lock).
            'src/kernel/core/kmod_platform.c': r'ledger_admit\(MM_MODULE,\s*pages,\s*wait\)',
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
                                'static int paged_commit(struct section_data *s, unsigned index, uint32_t *out, '
                                'enum paged_wait mode)'))
        # Under s->lock only the non-sleeping form is used ...
        self.assertNotRegex(b, r'ledger_admit\([^)]*,\s*true\)')
        # ... and the growth wait runs with the lock released, then rechecks.
        self.assertRegex(b, r'kmutex_unlock\(&s->lock\);\s*bool grew = ledger_admit_wait\(1\);\s*'
                            r'kmutex_lock\(&s->lock\);\s*if \(s->pages\[index\]\)')
        self.assertIn('file_image_backing_attached(s->backing)', b)
        # Round 2 (review F3): a view fault returns before waiting ...
        self.assertRegex(b, r'if \(mode == PAGED_DEFER\)\s*return PAGED_GROW;')
        # (upd13u merge with fx-safedisc round 8: view_access/view_access_once
        # carry the 'own' flag of w32_view_private; same structure.)
        once = strip_comments(body('src/kernel/proc/win32/sections.c',
                                   'static int view_access_once(struct uaddr *u, uint32_t va, bool write, '
                                   'bool own, enum paged_wait mode)\n{'))
        # ... after it released the section lock and the view's active count,
        self.assertRegex(once, r'if \(err == PAGED_GROW\) \{\s*kmutex_unlock\(&s->lock\);\s*v->active--;\s*'
                               r'return PAGED_GROW;')
        # and the fault waits, then starts again from the view lookup.
        access = strip_comments(body('src/kernel/proc/win32/sections.c',
                                     'static int view_access(struct uaddr *u, uint32_t va, bool write, bool own)\n{'))
        self.assertIn('view_access_once(u, va, write, own, mode)', access)
        self.assertIn('ledger_admit_wait(1)', access)

    def test_module_load_admits_before_its_lock(self):
        # Round 2 (review F1): kmod_bind admits the load's commitment, which may wait for the
        # pagefile, before kmod_lock; under the lock only the non-sleeping form is used.
        b = strip_comments(body('src/kernel/core/kmod.c', 'int kmod_bind(uint32_t provider'))
        first_lock = b.index('kmod_plat_lock();')
        waits = [m.start() for m in re.finditer(r'kmod_plat_commit\(need,\s*true\)', b)]
        self.assertEqual(len(waits), 2)
        self.assertLess(waits[0], first_lock)
        self.assertRegex(b[waits[1] - 80:waits[1]], r'kmod_plat_unlock\(\);')
        self.assertRegex(b, r'kmod_plat_commit\(need,\s*false\)')
        self.assertRegex(b, r'unlock:\s*if \(precommitted\) kmod_plat_uncommit\(precommitted\);')

    def test_shared_rule_waits_only_where_it_may(self):
        b = strip_comments(body('src/kernel/include/ciuki/commit.h',
                                'static inline bool ledger_admit(enum mm_owner owner, uint32_t pages, bool may_wait)'))
        self.assertRegex(b, r'for \(unsigned round = 0; !ok && may_wait && round < LEDGER_ADMIT_ROUNDS && '
                            r'pager_commit_wait &&\s*pager_commit_wait\(pages\); round\+\+\)\s*'
                            r'ok = ledger_commit\(owner, pages\);')
        # Round 2 (review F8): an owner ledger_commit always refuses is refused before any wait.
        self.assertRegex(b, r'\(unsigned\)owner >= MM_OWNERS\)\s*return false;')
        self.assertIn('pager_anticipate()', b)
        wait = strip_comments(body('src/kernel/core/pager.c', 'bool pager_commit_wait(uint32_t pages)'))
        self.assertIn('g_current->preempt_holds', wait)
        self.assertIn('pager_order_check(PAGER_ORDER_MANAGER, SITE)', wait)

    def test_address_space_waits_without_its_pins(self):
        # fx-pagergrow: on the T23 (boot 187) Half-Life's VirtualAlloc slept in the growth
        # wait under its whole-space mutation pin, and the VirtualAlloc/VirtualFree calls
        # of its three other threads waited for that pin (wait_metadata). A caller holding
        # a pin admits without sleeping, reports the deficit, and its wrapper waits with
        # every pin released, then repeats the whole operation (bounded).
        admit = strip_comments(body('src/kernel/proc/uaddr.c',
                                    'static bool commit_admit(uint32_t pages, uint32_t *deficit)'))
        self.assertRegex(admit, r'if \(deficit\) \*deficit=pages;')
        retry = strip_comments(body('src/kernel/proc/uaddr.c',
                                    'static bool commit_retry(uint32_t deficit, unsigned *round)'))
        self.assertRegex(retry, r'\(\*round\)\+\+<LEDGER_ADMIT_ROUNDS && ledger_admit_wait\(deficit\)')
        for signature, once in (
                ('int ua_w32_change(struct uaddr *u, uint32_t base, uint32_t bytes,', 'w32_change_once('),
                ('int ua_mprotect(struct uaddr *u, uint32_t base, uint32_t bytes, uint32_t prot)\n{',
                 'mprotect_once('),
                ('int32_t ua_alias(struct uaddr *dst,struct uaddr *src,', 'alias_once(')):
            b = strip_comments(body('src/kernel/proc/uaddr.c', signature))
            self.assertIn(once, b, signature)
            self.assertRegex(b, r'&deficit\)', signature)
            self.assertRegex(b, r'commit_retry\(deficit,\s*&round\)', signature)
            self.assertNotIn('ledger_admit', b, signature)

    def test_refusal_is_named(self):
        loader = strip_comments((ROOT / 'src/kernel/proc/win32/loader.c').read_text())
        for literal in ('failure ? failure : load_failure(err, refusals)', 'commit_refused(refusals) ? "commit"',
                        'im->failure ? im->failure : load_failure(err, refusals)'):
            self.assertTrue(literal in loader, 'loader.c: no ' + literal)
        # Round 2 (review F4): relocation-base-collision only for a base that is taken.
        self.assertEqual(loader.count('"relocation-base-collision"'), 1)
        self.assertRegex(loader, r'err == -EEXIST \? "relocation-base-collision"')
        cache = strip_comments((ROOT / 'src/kernel/proc/win32/imagecache.c').read_text())
        for step in ('"commit"', '"copy"', '"map"', '"relocate"', '"process"', '"source"'):
            self.assertTrue(step in cache, 'imagecache.c: no failure name ' + step)
        self.assertRegex(cache, r'step = err == -EEXIST \? "relocation-base-collision" : "map";')

    def test_resource_status_counts_growable_swap(self):
        devices = strip_comments((ROOT / 'src/kernel/core/devices.c').read_text())
        self.assertTrue(re.search(r'\.commit_available_pages=ledger_commit_headroom\(\)\+growable', devices),
                        'devices.c: commit_available_pages without the growable pagefile')
        self.assertTrue('pager_growable_pages()' in devices, 'devices.c: no pager_growable_pages()')


if __name__ == '__main__':
    unittest.main()
