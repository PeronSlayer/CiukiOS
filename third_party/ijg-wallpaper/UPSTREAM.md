# Wallpaper IJG decoder provenance

This software is based in part on the work of the Independent JPEG Group.

IJG **9f**, as distributed in Wine **10.0**, `libs/jpeg/`:
https://gitlab.winehq.org/wine/wine/-/tree/wine-10.0/libs/jpeg
(upstream IJG: https://www.ijg.org/). Copied from the existing local Wine
10.0 source distribution; no private image, log or other trial material.
`README` is Wine's unchanged IJG `LICENSE` notice. Encoder, stdio/error,
arithmetic, float/fast IDCT and quantizer implementations are omitted.

CiukiOS changes:

- Header guards added for the private amalgamation; `jerror.h` retains its
  upstream repeated-inclusion convention.
- `jmorecfg.h`: disable float/fast DCT, arithmetic decode and palette output.
- File-local function and type names have `wall_<unit>_` prefixes. Member
  names in public controller records retain their original spelling.
- `jdhuff.c`: unsigned-long entropy bit reservoir; negative progressive
  coefficient shifts use multiplication by a positive power of two.
- `jidctint.c`: left shifts use `WALL_IJG_SHIFT`, an unsigned-long shift
  converted back to INT32, preserving the intended two's-complement result
  without signed-left-shift undefined behavior. Sanitizers stay enabled.
- `apps/desktop/image_jpeg.inc` includes only the decompressor units, prefixes
  **all** external definitions `wall_ijg_`, and supplies the memory source,
  error recovery and bounded allocator. It performs reduced integer IDCT via
  `scale_num/scale_denom` before allocating the output. The allocator caps
  library-owned allocations at 96 MiB and never uses backing files or exits.
  CMYK/YCCK and ordinary full-size decodes retain the existing stb path.

Each original file below is from the Wine tag linked above. `README` maps to
its `LICENSE`; other names are unchanged. The local hashes include the changes.

| File | Original SHA-256 | Local SHA-256 |
| --- | --- | --- |
| README | 1cb448f5e2e6d3aca60943f4eee1a04675628dc0266a074a42bc1560ebc28d61 | 1cb448f5e2e6d3aca60943f4eee1a04675628dc0266a074a42bc1560ebc28d61 |
| jcomapi.c | 4818c5d799a230bbd5a640ccbd91c4cccbc7c3aa0aa32c657379aa057c4fc5c2 | 4818c5d799a230bbd5a640ccbd91c4cccbc7c3aa0aa32c657379aa057c4fc5c2 |
| jconfig.h | 8e24b39be034e73c8febfc49b11280cedabffe29e74a24d1d38d8aaa5c6acda2 | 539d5bf468580d05718d09f4dd611fd8247cb75976da445283a4317276d49f7a |
| jdapimin.c | 08f1cbc2fa0ee52bdc51bccf8235b5716aed3956493d2ba00a2ea95b1e23a9d5 | 666a1bc008fbcc6f6f2561bc9e40699bf2a9e3e11b5a95e5639495830397c288 |
| jdapistd.c | 7ab72726314f327f0bff4db02e8d496177252822d892c277d1e2867bf318222e | 8adcc1b361b365966df2dee1c79e04e86b21f7e0c6f271c9b6667e8751cd5b6f |
| jdcoefct.c | b939f037f3b3803003cdaf7b13ee67a98e202452ea04d79209f44401f1e072e6 | 13b566f6e528fa7a656255df93e6250eb54c9b34615eabb8a2f50b0fdc8afc2d |
| jdcolor.c | 4b485f73c397275d817802dc1509ea275e03ea383348d3acbd380d5701f0a8dd | 7fb31deee4b720e944e357525fe93258512bbd027ee73a698b0a8067b0c2fe8c |
| jdct.h | 03aa49a92773968f1c51a1c1798969e0824bcf1a989047bf37ffc8bb35d78da1 | a2317cc6a893e1507eec07aa4b838de658a505a0eba66eaf2670ea12df9b3e79 |
| jddctmgr.c | dc45631065d1b3d287b6d9f03917bab5330fd8e2f26ca914e07b3a0c34dd8bb8 | 2f6286a75543646656dc75fea99ffb772ac9d8f9976668aa259c74c8fcacedf4 |
| jdhuff.c | 4cb60a0543d371135a70f83412f0b7a531772c1280a9e8117cd9e712454098b8 | 4047e56fdcfdc32bc07e660e34defe7b716eaf66dee7a6d2e095da3285d37cec |
| jdinput.c | e393d18d28d0d1ad62c5808eda4fdcd27b042ee6dccac168bdd0584c91e9f76a | 6b795f6343f1ffdbe9baf6fc4425280d508bf8a3a5e9bcea32b6efe967143bc6 |
| jdmainct.c | cc53a86cf6667b4c2e12d9e57d9d0a046e6c2a382e9e6709ccd26f54cd5005a3 | 0f7ab721558e5dc71342802f2287ac3629aa5808e869d5813033b021905793fb |
| jdmarker.c | 5b1e5937083de4dbfc9c785627a47d33a8b34a40f7adcfdf42ddd4c886af0259 | d15cf401887ecb9978730f1d9f89516f4848cd94ba97fe218030720ff99b8dc2 |
| jdmaster.c | f22d56f50b15eda4c229ee48de3caef519e987f9996aac68ad908bb379327a2f | 13bdbed463ccec825ae59adc7013d63b10aa9417e1b968711ff99044c300c590 |
| jdmerge.c | 98e5880511e6718890f3e2de0b0c04182c79d4a8fdc7dd770a6d9136bcac4ed3 | ce398802219a6282aa439bd82ee42a5fdd761d751b090e7e66697b1030f74c06 |
| jdpostct.c | f873dd3a08eedee9a32c1e343cfbdc3380d2e245e1eab2c416d4e1a62cc9586e | 976db5deb3dbe56b5c58fc31349a6cd737ba9bde9456e284998db1eb346f1db1 |
| jdsample.c | 63f827be8f5ad4450980823786804a7282eb5034e66ad1227f6f026680b99ef0 | 344b139f1df9b38fc31f769a0bcc62919db1b0a007fa6bbd19c5a76bc4b2a6e5 |
| jerror.h | 7cda61a9413f996ace004b3523381170905be368b8e56067e33f15f178c96319 | 7cda61a9413f996ace004b3523381170905be368b8e56067e33f15f178c96319 |
| jidctint.c | 5d2cb947a19ada7a0ff2d5ece852ca8ca17c4ce3c9bd33e11b6c40e83deb361b | 2f6d26373037a639bece9e083174686bb4440b35e8ef9126840584e56e0be514 |
| jinclude.h | d08bb20611f3ce02a090a6a60a8e59ec0236c6563d9dde2ee8c5060bce395e48 | 53947c28cc9f2a00dbfa7613f8d1097ceb0ddb654d24ed6ab89a2b2eef4e23db |
| jmemmgr.c | e2a05715f0134dbc54bf6155f2b4daaa7fd296e278b532d712841c916dbb537c | 544c64bc4d766512c936074f3cacbb9a601c8e0e13495b3bbf84709eeb8c4ed8 |
| jmemsys.h | dbe87b534bc93f9ea54492589e69307b492aff8a377fa3c9c8b54a54de488397 | 91d50c2fa22430051db3fee13ddbbecfcc4097999972347342a04a7314759ead |
| jmorecfg.h | cd3c5e77ef5c97e4c5834db61cf569c10c407a2b3718a14a0f17b5c8de2339a9 | 4fcc1011c00ef9f1233bd067222ec9844856fbb1f97a34249cdaa4f9486bf738 |
| jpegint.h | 43d711c8fd4a877d18a19af895974234fae71ec7331a6676d06be7759ce2c01d | b9566320488a9b09a46c65c51f62a75515b1fe686927144b7bbb2ff584e57676 |
| jpeglib.h | 3596bf2a4b586e9d103a80abc77acbc30bb5984494106510ff3e2f01e0bd7d79 | 15ff6084d813667fd3aa34da4b368b202e0586e3de9e7b20dd7bbd52e1ff8e79 |
| jutils.c | c07b9997e3638fc45998e14f8a7050c000500f3dc12f8fdfce2e87fa55adcc22 | c07b9997e3638fc45998e14f8a7050c000500f3dc12f8fdfce2e87fa55adcc22 |
| jversion.h | 21c74877f3328e55740c0fb6ca6cb476c0e40a4d9c3ac5b7da52ab97d11b9f46 | 913cbb5d16c84a2749e9189384a834a7beed32e0aae3b6f09dc528870aa6c0ca |
