# Period code-signing trust anchors for Point and Print (fx-pointprint)

`apps/libprint/pointprint_roots.inc` is generated from the files here by `generate_roots.py` (deterministic;
`--check` is run by `tests/host/net/test_pointprint.py`). The anchors let the Authenticode verifier
(`apps/libprint/pointprint_trust.c`) judge a Windows 95/98-era printer driver against the roots of its time; they
are not the roots of the TLS store in `third_party/cacert/`.

| File | Source | SHA-256 |
| --- | --- | --- |
| `nss-3.4-certdata.txt` | Mozilla NSS tag `NSS_3_4_RTM` (2001), `security/nss/lib/ckfw/builtins/certdata.txt`, fetched from <https://hg.mozilla.org/projects/nss/raw-file/NSS_3_4_RTM/security/nss/lib/ckfw/builtins/certdata.txt> | `4770a4ac760bd11c3c2bf8fdb0a0cfbd044e7e9931190c8adca949a7d9bcef77` |
| `MicrosoftRootAuthority.crt` | Microsoft PKI repository, <https://www.microsoft.com/pki/certs/MicrosoftRootAuthority.crt> ("Microsoft Root Authority", 1997-2020, SHA-1 `a43489159a520f0d93d032ccaf37e7fe20a8b419`) | `f38406e540d7a9d90cb4a9479299640ffb6df9e224ecc7a01c0d9558d8dad77d` |
| `MicrosoftRootCertificateAuthority.crt` | <https://www.microsoft.com/pki/certs/MicrosoftRootCert.crt> ("Microsoft Root Certificate Authority", 2001-2021, SHA-1 `cdd4eeae6000ac7f40c3802c171e30148030c072`) | `885de64c340e3ea70658f01e1145f957fcda27aabeea1ab9faa9fdb0102d4077` |

Selection rule: the certificates of the NSS 3.4 file whose trust object (matched by `CKA_CERT_SHA1_HASH`) has
`CKA_TRUST_CODE_SIGNING = CKT_NETSCAPE_TRUSTED_DELEGATOR` (70 certificates), then the two Microsoft roots: 72
anchors. This is Mozilla's historical list standing in for the Windows 98 root store, which the repository does not
hold: the exact Windows 98 list needs the owner's period installation (see the report, "Owner material").
Anchors are trusted by identity; a changed list changes which signed drivers a policy-1/2 install accepts.

Licences: `certdata.txt` carries its own MPL 1.1 / GPL 2 or later header (Netscape Communications Corporation,
"The Original Code is the Netscape security libraries"); keep it verbatim. The Microsoft certificates are public
trust anchors published by Microsoft; no private key material is involved. `generate_roots.py` and the C sources
are MIT like the rest of Point and Print.
