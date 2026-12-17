# CiukiOS release signing key

`ciukios-release-key.asc` is the public OpenPGP key that signs the
`SHA256SUMS` files of CiukiOS releases (RSA 4096, expires 13 December 2029).

Fingerprint: `3ED8 11E6 B0F7 A9A8 629F 05F9 5228 562F 1CA9 E303`

The same key and fingerprint are published on https://ciukios.com/ (Download
page). Check that both copies match before you import the key:

```bash
gpg --show-keys --with-fingerprint ciukios-release-key.asc
gpg --import ciukios-release-key.asc
gpg --verify ciukios-1.0.0-beta.1-base-SHA256SUMS.asc
sha256sum --ignore-missing -c ciukios-1.0.0-beta.1-base-SHA256SUMS
```

The private key is not in this repository.
