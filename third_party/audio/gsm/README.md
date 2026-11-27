libgsm from Wine 10.0, libs/gsm (pinned repository Wine source).
Original authors and permissive licence: COPYRIGHT.
Only fixed point WAV49 coding is built. longword is explicitly 32 bits on
both the host and i686 target. Signed left shifts are converted to their
defined unsigned/two-complement equivalents; no codec arithmetic is replaced.
https://github.com/wine-mirror/wine/tree/wine-10.0/libs/gsm
https://quut.com/gsm/
