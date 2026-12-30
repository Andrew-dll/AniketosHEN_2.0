# Embedded ELFs

The build puts these files into `AniketosHEN.elf`. They replace the ones that
used to be fetched by hand into `.cache/dependencies/`. Check them with
`sha256sum -c SHA256SUMS`.

| File | Source | Local change |
|---|---|---|
| `ftpsrv.elf` | [ps5-payload-dev/ftpsrv](https://github.com/ps5-payload-dev/ftpsrv) `0bda5c6` | [patch](patches/ftpsrv-no-self-decryption-14.10.patch) |
| `gdbsrv.elf` | [ps5-payload-dev/gdbsrv](https://github.com/ps5-payload-dev/gdbsrv) `7d36409` | none |
| `klogsrv.elf` | [ps5-payload-dev/klogsrv](https://github.com/ps5-payload-dev/klogsrv) `c1b64bd` | none |
| `rpcsrv.elf` | [ps-payload-dev/rpcsrv](https://github.com/ps-payload-dev/rpcsrv) `b5d0aa2` | none |
| `shsrv.elf` | [ps5-payload-dev/shsrv](https://github.com/ps5-payload-dev/shsrv) `6f32063` | none |
| `websrv.elf` | [ps5-payload-dev/websrv](https://github.com/ps5-payload-dev/websrv) `7748df9` | [patch](patches/websrv-14xx.patch) |
| `kstuff.elf` | [kstuff-ng v1.05](https://github.com/EchoStretch/kstuff-ng/releases/tag/v1.05) `kstuff.elf`, unmodified | none |
| `kstuff-14xx.elf` | [kstuff-ng v1.06](https://github.com/EchoStretch/kstuff-ng/releases/tag/v1.06) `kstuff-14xx.elf`, unmodified | none |

The services were built with a PS5 Payload SDK that knows firmware 14.00 to
14.42.

The two kstuff files are not interchangeable and neither checks the firmware
itself. The bootstrapper picks one: `kstuff.elf` up to 13.60, `kstuff-14xx.elf`
from 14.00 to 14.42. It loads kstuff only when autoload is on and none is
running yet.

To build with other files, set `ANIKETOSHEN_SERVICE_ELF_DIR`,
`ANIKETOSHEN_KSTUFF_ELF` or `ANIKETOSHEN_KSTUFF_14XX_ELF`.
