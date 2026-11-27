# Upstream preservation

No upstream bytes change. The complete original DMA unit and matching headers
are compiled through `src/kernel/drivers/video/historical/build.py`; the old
templated core/registration unit is not compiled. Original DDX sources are in
`third_party/historical-dri1-ddx/s3v/`.

The checked temporary build view makes these platform/security adaptations:

1. Replace the five Linux service includes and `drmP.h` with the common DRI1
   ownership/wait/map vocabulary. Keep original init, send, status, reset,
   dispatch, lock, polling and cleanup functions and register order.
2. Compile the original external `inline` status helper as an ordinary external
   C definition. Localize all original module globals/helpers after compilation;
   export only the six private `gpuhist_s3v_dma_*` entry points. No standalone
   compilation duplicates the included `.c` unit; `nm` checks both compositions.
3. Replace FIFO spins and timer sleeps by the shared deadline/poll budget.
   Propagate ignored semaphore failures; leave wait loops on a latched fault.
   Remove the timer's automatic engine reset while DMA is unproven busy.
4. Clear `dev->dev_private` on original cleanup; complete/retire the previous
   pending buffer through shared ownership bookkeeping. Do not read element
   zero of an empty buffer-grant result. Preserve all other original code.
5. The wrapper copies outer/nested requests, staging commands and client SAREA;
   validates indices/counts/owner/size; requires a verifier; rechecks generation
   before DMA publication; rolls back failed grant outputs. The platform creates
   SHM containing the lock, DMA storage and a kernel-only physical table. Client
   mappings expose separate staging. Reset and cleanup require idle proof.
   The provider's required logger receives original printk/error/status lines;
   upstream's disabled debug stream stays disabled. The three `current->pid`
   log arguments use the authenticated kernel owner's ID. HW-context
   authentication is a separate required provider callback: HW context and
   buffer owner are never assumed to be the same number. Only the included
   original unit's historical warnings are suppressed, keeping the frame
   limit; the adapter and common services retain strict warnings.

Host tests compile the whole unit, compare the actual dispatch register trace,
exercise hostile input/faults/quarantine/reclaim, retain all sections and check
canonical i686 objects. This is not a registered runtime backend: the full D5
state/resource grammar, display-owner binding and historical X-server module
remain open. ViRGE upstream explicitly has no DMA IRQ handler; no invented IRQ
hook or second PCI owner is supplied.

Round 12 adds no change to original source or the temporary compilation view.
The DMA host gate's required verifier now calls the CiukiOS
`gpuhist_s3v_verify_stream`, which requires complete owned colour-target
state before original primitive words. The six original dispatch writes and
shared immutable command/SAREA-copy boundary remain exercised. This is not
production owner binding or full family D5 admission.

The next Round 12 continuation adds a private native-server INIT/CLEANUP
handshake outside the original inclusion. It snapshots the owner-validated
INIT passed to the original DMA module. Native DDX INIT must match all
18 words and the exact record length; CLEANUP accepts only the zeroed
original cleanup record and proves idle without freeing shared module/DMA
state. The existing owner still closes the original module after server
unbind. The generated upstream DMA view is unchanged. The recipe exposes
the additional `gpuhist_s3v_dma_server_command` symbol, permits the kernel's
memcmp import and retains its nm localization/duplicate/import checks.

The following Round 12 continuation leaves the original inclusion/view
unchanged too. The shared DMA service requires coherent allocations and an
explicit provider publication barrier for the verified copied extent, then
rechecks generation before entering the original dispatch. Shared reclaim
requires idle and per-owner alias revocation before scrubbing/recycling.
Partial grant-output failures likewise revoke before rollback and retain
all grants on failure. Final family close shuts admission, proves idle and
revokes every alias before destroying original module state. The shared
core consumes that stable proof without a second fallible drain. A rejected
INIT retains the same reachable family close authority if cleanup fails.
These are private owner-service obligations; no default-success provider,
new DMA core, client ABI or production registration is added.

The next Round 12 continuation adds `gpuhist_s3v_dma_submit` outside the
unchanged original inclusion/view. One copied private transport record
contains the original 608-byte client SAREA, explicit untrusted dirty and
primitive values, hardware context, buffer index and extent. Field conversion
zeroes module padding and supplies a 616-byte kernel SAREA to the existing
shared DMA copy/verify/publication transaction. The whole original module
dispatches the resulting verified command copy; no shared SAREA is patched
or reread and no fallible client output follows dispatch. The real display
reservation must serialize this transaction. Native/i386 layout oracles
compare all private-client fields against both original headers. Host tests
cover post-copy mutation, all common fields/padding/sentinel, refusal/fault
paths and original register order. This is a private held service, not a
public client ABI or evidence of physical-owner/full-D5 runtime admission.

Round 13: `historical/build.py` has an `include_core=False` K2 mode. It builds
only the original included DMA unit and private family adapter for S3.CKM;
the common `dri1_dma.c` object is compiled once with the shared native server
in the kernel. The mode checks its exact shared-core imports, localizes all
original globals, and checks duplicate external definitions with nm. This
changes only the build recipe, not the retained original module bytes or
runtime physical admission.
