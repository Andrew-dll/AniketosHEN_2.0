#ifndef ANIKETOSHEN_SHELLUI_ELF
#define ANIKETOSHEN_SHELLUI_ELF "../assets/shellui.elf"
#endif
#ifndef ANIKETOSHEN_UTIL_ELF
#define ANIKETOSHEN_UTIL_ELF "../../bin/util.elf"
#endif
#ifndef ANIKETOSHEN_ELFLDR_ELF
#define ANIKETOSHEN_ELFLDR_ELF "../../bin/onion_elfldr.elf"
#endif

__asm__(
	".pushsection .rodata\n"
	".global shellui_elf_start\n"
	".type   shellui_elf_start, @object\n"
	".align  16\n"
	"shellui_elf_start:\n"
	".incbin \"" ANIKETOSHEN_SHELLUI_ELF "\"\n"
	"shellui_elf_end:\n"
	".global shellui_elf_size\n"
	".type   shellui_elf_size, @object\n"
	".align  4\n"
	"shellui_elf_size:\n"
	".int    shellui_elf_end - shellui_elf_start\n"

	".global util_elf_start\n"
	".type   util_elf_start, @object\n"
	".align  16\n"
	"util_elf_start:\n"
	".incbin \"" ANIKETOSHEN_UTIL_ELF "\"\n"
	"util_elf_end:\n"
	".global util_elf_size\n"
	".type   util_elf_size, @object\n"
	".align  4\n"
	"util_elf_size:\n"
	".int    util_elf_end - util_elf_start\n"

	".global aniketos_elfldr_elf_start\n"
	".type   aniketos_elfldr_elf_start, @object\n"
	".align  16\n"
	"aniketos_elfldr_elf_start:\n"
	".incbin \"" ANIKETOSHEN_ELFLDR_ELF "\"\n"
	"aniketos_elfldr_elf_end:\n"
	".global aniketos_elfldr_elf_size\n"
	".type   aniketos_elfldr_elf_size, @object\n"
	".align  4\n"
	"aniketos_elfldr_elf_size:\n"
	".int    aniketos_elfldr_elf_end - aniketos_elfldr_elf_start\n"
	".popsection\n"
);
