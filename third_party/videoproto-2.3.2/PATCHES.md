# videoproto 2.3.2

The four complete protocol headers are unmodified. UPSTREAM.json records
the pinned upstream tag, individual URLs, Git blob IDs and SHA-256 hashes;
SHA256SUMS covers their bytes. MIT/X11 copyright notices are retained in
Xv.h and Xvproto.h. Native include wrappers supply Xmd's empty B16/B32
annotations for the i386 protocol layout, without editing these files.
The guarded native Xv.h wrapper replaces the existing input/output mask
macros with the protocol header's identical bit values/token spelling,
avoiding duplicate macro definitions in strict host compositions.
