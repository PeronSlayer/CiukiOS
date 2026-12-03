"""fx-cardbus: the Linux v6.12 PC Card / CardBus port (docs/design/pccard-cardbus.md).

The donors in third_party/linux-pcmcia-6.12 are complete, unchanged upstream
files; prepare() verifies each against UPSTREAM.json and generates, into the
build directory only:
  setup_bus_cardbus.inc  the setup-bus.c paths the port runs, extracted
                         from drivers/pci/setup-bus.c in file order (with
                         the nonfatal sort-OOM adaptation below): the
                         CardBus window sizing and programming
                         (pci_bus_size_cardbus, pci_setup_cardbus) and, since
                         round 2, what cardbus.c cb_alloc runs below a card:
                         pci_bus_size_bridges (pbus_size_io/pbus_size_mem for
                         a PCI-PCI bridge on the card), pci_bus_assign_resources
                         (pbus_assign_resources_sorted and its lists) and
                         pci_setup_bridge;
  cis_firmware.c         the linux-firmware CIS replacement files the 16-bit
                         drivers request by name (cis/*.cis), as byte arrays.
No donor byte is edited. The generated allocation-failure adaptation is
listed in third_party/linux-pcmcia-6.12/PATCHES.md."""
from pathlib import Path
import hashlib
import json

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
DONOR = ROOT / 'third_party/linux-pcmcia-6.12'

UNITS = ('up_cs', 'up_cardbus', 'up_socket_sysfs', 'up_rsrc_nonstatic', 'up_rsrc_mgr',
         'up_pcmcia_resource', 'up_cistpl', 'up_ds', 'up_pcmcia_cis', 'up_yenta_socket')
# round 2: the 16-bit client drivers (unchanged donors) and their glue
DRIVERS = ('up_serial_cs', 'serial8250', 'up_pata_pcmcia', 'libata')
GLUE = ('linux_core', 'pci_core', 'pccard', 'pccard_drivers', 'pccard_client')
KERNEL = ('kernel_platform', 'kernel_hooks', 'kernel_syscall')


def verify():
    manifest = json.loads((DONOR / 'UPSTREAM.json').read_text())
    for record in manifest['files']:
        data = (DONOR / record['path']).read_bytes()
        if hashlib.sha256(data).hexdigest() != record['sha256']:
            raise ValueError(f'changed PC Card donor: {record["path"]}')
    return manifest


def function_text(source, signature):
    """The complete definition that starts with `signature` (a line start)."""
    start = source.index('\n' + signature) + 1
    end = source.index('\n}\n', start) + 3
    if source.count('\n' + signature) != 1:
        raise ValueError(f'setup-bus.c: {signature!r} is not unique')
    return source[start:end]


# setup-bus.c (v6.12) definitions the port takes, by the text their
# definition starts with, emitted in file order (static helpers before use).
SETUP_BUS = (
    'struct pci_dev_resource {',
    'static void free_list(struct list_head *head)',
    'static int add_to_list(struct list_head *head, struct pci_dev *dev,',
    'static void remove_from_list(struct list_head *head, struct resource *res)',
    'static struct pci_dev_resource *res_to_dev_res(struct list_head *head,',
    'static resource_size_t get_res_add_size(struct list_head *head,',
    'static resource_size_t get_res_add_align(struct list_head *head,',
    'static void pdev_sort_resources(struct pci_dev *dev, struct list_head *head)',
    'static void __dev_sort_resources(struct pci_dev *dev, struct list_head *head)',
    'static inline void reset_resource(struct resource *res)',
    'static void reassign_resources_sorted(struct list_head *realloc_head,',
    'static void assign_requested_resources_sorted(struct list_head *head,',
    'static unsigned long pci_fail_res_type_mask(struct list_head *fail_head)',
    'static bool pci_need_to_release(unsigned long mask, struct resource *res)',
    'static void __assign_resources_sorted(struct list_head *head,',
    'static void pbus_assign_resources_sorted(const struct pci_bus *bus,',
    'void pci_setup_cardbus(struct pci_bus *bus)',
    'static void pci_setup_bridge_io(struct pci_dev *bridge)',
    'static void pci_setup_bridge_mmio(struct pci_dev *bridge)',
    'static void pci_setup_bridge_mmio_pref(struct pci_dev *bridge)',
    'static void __pci_setup_bridge(struct pci_bus *bus, unsigned long type)',
    'void __weak pcibios_setup_bridge(struct pci_bus *bus, unsigned long type)',
    'void pci_setup_bridge(struct pci_bus *bus)',
    'static void pci_bridge_check_ranges(struct pci_bus *bus)',
    'static struct resource *find_bus_resource_of_type(struct pci_bus *bus,',
    'static resource_size_t calculate_iosize(resource_size_t size,',
    'static resource_size_t calculate_memsize(resource_size_t size,',
    'resource_size_t __weak pcibios_window_alignment(struct pci_bus *bus,',
    '#define PCI_P2P_DEFAULT_MEM_ALIGN',
    'static resource_size_t window_alignment(struct pci_bus *bus, unsigned long type)',
    'static void pbus_size_io(struct pci_bus *bus, resource_size_t min_size,',
    'static inline resource_size_t calculate_mem_align(resource_size_t *aligns,',
    'static bool pbus_upstream_space_available(struct pci_bus *bus, unsigned long mask,',
    'static int pbus_size_mem(struct pci_bus *bus, unsigned long mask,',
    'unsigned long pci_cardbus_resource_alignment(struct resource *res)',
    'static void pci_bus_size_cardbus(struct pci_bus *bus,',
    'void __pci_bus_size_bridges(struct pci_bus *bus, struct list_head *realloc_head)',
    'void pci_bus_size_bridges(struct pci_bus *bus)',
    'static void assign_fixed_resource_on_bus(struct pci_bus *b, struct resource *r)',
    'static void pdev_assign_fixed_resources(struct pci_dev *dev)',
    'void __pci_bus_assign_resources(const struct pci_bus *bus,',
    'void pci_bus_assign_resources(const struct pci_bus *bus)',
)


def definition_text(source, start):
    """The complete definition that starts with `start` at a line start: a
    function or struct up to its closing brace at column 0, or the run of
    #define lines that starts there."""
    if source.count('\n' + start) != 1:
        raise ValueError(f'setup-bus.c: {start!r} is not unique')
    first = source.index('\n' + start) + 1
    if start.startswith('#define'):
        end = first
        while source.startswith('#define', end):
            end = source.index('\n', end) + 1
        return source[first:end]
    end = source.index('\n}', first)
    end = source.index('\n', end + 1) + 1
    return source[first:end]


def function_text(source, signature):
    """The complete definition that starts with `signature` (a line start)."""
    return definition_text(source, signature)


def adapt_setup_bus(parts):
    """Keep the donor pinned; replace its fatal sort OOM with a bridge
    assignment refusal. Exact replacements fail closed if upstream changes.
    See PATCHES.md for every generated-source change."""
    text = '\n'.join(parts)
    changes = (
        ('static void pdev_sort_resources(', 'static int pdev_sort_resources('),
        ('\t\tif (!tmp)\n\t\t\tpanic("%s: kzalloc() failed!\\n", __func__);',
         '\t\tif (!tmp)\n\t\t\treturn -ENOMEM;'),
        ('\t\tlist_add_tail(&tmp->list, n);\n\t}\n}',
         '\t\tlist_add_tail(&tmp->list, n);\n\t}\n\treturn 0;\n}'),
        ('static void __dev_sort_resources(', 'static int __dev_sort_resources('),
        ('\t\treturn;\n\n\t/* Don\'t touch IOAPIC', '\t\treturn 0;\n\n\t/* Don\'t touch IOAPIC'),
        ('\t\t\treturn;\n\t}\n\n\tpdev_sort_resources(dev, head);',
         '\t\t\treturn 0;\n\t}\n\n\treturn pdev_sort_resources(dev, head);'),
        ('static void pbus_assign_resources_sorted(', 'static int pbus_assign_resources_sorted('),
        ('\tlist_for_each_entry(dev, &bus->devices, bus_list)\n\t\t__dev_sort_resources(dev, &head);\n\n'
         '\t__assign_resources_sorted(&head, realloc_head, fail_head);',
         '\tlist_for_each_entry(dev, &bus->devices, bus_list) {\n'
         '\t\tif (__dev_sort_resources(dev, &head)) {\n'
         '\t\t\tfree_list(&head);\n'
         '\t\t\t((struct pci_bus *)bus)->pcl_assign_failed = true;\n'
         '\t\t\tpci_warn(dev, "resource assignment refused: out of memory\\n");\n'
         '\t\t\treturn -ENOMEM;\n\t\t}\n\t}\n\n'
         '\t__assign_resources_sorted(&head, realloc_head, fail_head);\n\treturn 0;'),
        ('\tpbus_assign_resources_sorted(bus, realloc_head, fail_head);',
         '\t((struct pci_bus *)bus)->pcl_assign_failed = false;\n'
         '\tif (pbus_assign_resources_sorted(bus, realloc_head, fail_head))\n\t\treturn;'),
    )
    for before, after in changes:
        if text.count(before) != 1:
            raise ValueError(f'changed setup-bus OOM adaptation anchor: {before!r}')
        text = text.replace(before, after)
    if 'panic(' in text:
        raise ValueError('fatal path in extracted setup-bus code')
    return text


def prepare(output):
    verify()
    out = Path(output)
    out.mkdir(parents=True, exist_ok=True)
    setup_bus = (DONOR / 'drivers/pci/setup-bus.c').read_text()
    order = sorted(SETUP_BUS, key=lambda start: setup_bus.index('\n' + start))
    parts = [definition_text(setup_bus, start) for start in order]
    text = ('/* Generated by src/kernel/drivers/pcmcia/build.py from the unchanged\n'
            ' * third_party/linux-pcmcia-6.12/drivers/pci/setup-bus.c (Linux v6.12):\n'
            ' * definitions in file order; sort OOM returns a bridge failure.\n'
            ' * Generated changes: third_party/linux-pcmcia-6.12/PATCHES.md. */\n' + adapt_setup_bus(parts))
    target = out / 'setup_bus_cardbus.inc'
    if not target.exists() or target.read_text() != text:
        target.write_text(text)
    lines = ['/* Generated by src/kernel/drivers/pcmcia/build.py: the linux-firmware',
             ' * CIS files (third_party/linux-pcmcia-6.12/firmware/cis, GPL-2.0-only OR',
             ' * MPL-1.1, WHENCE) the 16-bit drivers request as "cis/<name>". */',
             '#include <stddef.h>', '#include <stdint.h>',
             'struct pcl_firmware_file { const char *name; const uint8_t *data; size_t size; };']
    files = sorted((DONOR / 'firmware/cis').glob('*.cis'))
    for i, path in enumerate(files):
        data = path.read_bytes()
        lines.append(f'static const uint8_t cis_{i}[{len(data)}] = {{' +
                     ','.join(str(b) for b in data) + '};')
    lines.append('const struct pcl_firmware_file pcl_firmware_files[] = {')
    for i, path in enumerate(files):
        lines.append(f'    {{ "cis/{path.name}", cis_{i}, sizeof(cis_{i}) }},')
    lines.append('};')
    lines.append(f'const unsigned pcl_firmware_count = {len(files)};')
    text = '\n'.join(lines) + '\n'
    target = out / 'cis_firmware.c'
    if not target.exists() or target.read_text() != text:
        target.write_text(text)
    return out


def includes(generated):
    return ['-I', str(HERE / 'compat'), '-I', str(DONOR / 'include'), '-I', str(Path(generated)),
            '-I', str(HERE.parents[1] / 'include')]


def sources(generated, kernel=True):
    """The kernel build compiles everything; the host tests leave out the
    two CiukiOS platform files (tests/host/pcmcia/sim.c stands in)."""
    names = list(UNITS) + list(GLUE) + list(DRIVERS) + (list(KERNEL) if kernel else [])
    return [HERE / (n + '.c') for n in names] + [Path(generated) / 'cis_firmware.c']
