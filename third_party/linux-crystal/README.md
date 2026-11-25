# Crystal upstream inputs

See `UPSTREAM.json` for exact versions, per-file SHA-256/Git blob IDs and
primary-source links; `SHA256SUMS` covers pristine inputs, build copies and
the two deterministic source snapshot archives. These archives contain the
complete selected driver directories and firmware inputs, rather than a
repackaged full Linux/ALSA release. Direct network downloads were unavailable;
source blobs were retrieved with the GitHub connector.

`PATCHES.md` and `ciuki.patch` enumerate every source change. The private
adapter and build recipe live in `src/kernel/drivers/crystal/`. The runtime
uses the five NEW_DSP images and verifies their hashes. The original ALSA
conversion executable is the independent byte oracle in host tests.

Read `NOTICE.txt`: firmware provenance and its missing individual licence
grant must not be confused with the GPL host driver's licence. Publication
qualification remains with the lead.
