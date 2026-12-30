#ifndef ANIKETOSHEN_DAEMON_ELF
#define ANIKETOSHEN_DAEMON_ELF "../../bin/daemon.elf"
#endif
#ifndef ANIKETOSHEN_UTIL_ELF
#define ANIKETOSHEN_UTIL_ELF "../../bin/util.elf"
#endif
#ifndef ANIKETOSHEN_ELFLDR_ELF
#define ANIKETOSHEN_ELFLDR_ELF "../../bin/onion_elfldr.elf"
#endif
#ifndef ANIKETOSHEN_KSTUFF_ELF
#define ANIKETOSHEN_KSTUFF_ELF "../../prebuilt/kstuff.elf"
#endif
#ifndef ANIKETOSHEN_KSTUFF_14XX_ELF
#define ANIKETOSHEN_KSTUFF_14XX_ELF "../../prebuilt/kstuff-14xx.elf"
#endif
#ifndef ANIKETOSHEN_WEBSRV_ELF
#define ANIKETOSHEN_WEBSRV_ELF "../../prebuilt/websrv.elf"
#endif
#ifndef ANIKETOSHEN_SHSRV_ELF
#define ANIKETOSHEN_SHSRV_ELF "../../prebuilt/shsrv.elf"
#endif
#ifndef ANIKETOSHEN_GDBSRV_ELF
#define ANIKETOSHEN_GDBSRV_ELF "../../prebuilt/gdbsrv.elf"
#endif
#ifndef ANIKETOSHEN_RPCSRV_ELF
#define ANIKETOSHEN_RPCSRV_ELF "../../prebuilt/rpcsrv.elf"
#endif
#ifndef ANIKETOSHEN_FTPSRV_ELF
#define ANIKETOSHEN_FTPSRV_ELF "../../prebuilt/ftpsrv.elf"
#endif
#ifndef ANIKETOSHEN_KLOGSRV_ELF
#define ANIKETOSHEN_KLOGSRV_ELF "../../prebuilt/klogsrv.elf"
#endif
#ifndef ANIKETOSHEN_ICON_ASSET_DIR
#define ANIKETOSHEN_ICON_ASSET_DIR "../assets"
#endif

#define EMBED_ASSET(name, path) \
	".global " #name "_start\n" \
	".type   " #name "_start, @object\n" \
	".align  16\n" \
	#name "_start:\n" \
	".incbin \"" path "\"\n" \
	#name "_end:\n" \
	".global " #name "_size\n" \
	".type   " #name "_size, @object\n" \
	".align  4\n" \
	#name "_size:\n" \
	".int    " #name "_end - " #name "_start\n"

__asm__(
	".intel_syntax noprefix\n"
	".section .data\n"
	EMBED_ASSET(daemon, ANIKETOSHEN_DAEMON_ELF)
	EMBED_ASSET(util, ANIKETOSHEN_UTIL_ELF)
	EMBED_ASSET(aniketos_elfldr, ANIKETOSHEN_ELFLDR_ELF)
	EMBED_ASSET(sicon, "../assets/aniketoshen_sicon.png")
#include "icon_assets.inc"
	EMBED_ASSET(kstuff, ANIKETOSHEN_KSTUFF_ELF)
	EMBED_ASSET(kstuff_14xx, ANIKETOSHEN_KSTUFF_14XX_ELF)
	EMBED_ASSET(websrv_elf, ANIKETOSHEN_WEBSRV_ELF)
	EMBED_ASSET(shsrv_elf, ANIKETOSHEN_SHSRV_ELF)
	EMBED_ASSET(gdbsrv_elf, ANIKETOSHEN_GDBSRV_ELF)
	EMBED_ASSET(rpcsrv_elf, ANIKETOSHEN_RPCSRV_ELF)
	EMBED_ASSET(ftpsrv_elf, ANIKETOSHEN_FTPSRV_ELF)
	EMBED_ASSET(klogsrv_elf, ANIKETOSHEN_KLOGSRV_ELF)
);
