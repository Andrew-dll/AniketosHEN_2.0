/* Copyright (C) 2024 John Törnblom

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sys/event.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>

#include <ps5/kernel.h>

#include <aniketos/elfldr.h>
#include <aniketos/pt.h>

#ifndef IPV6_2292PKTOPTIONS
#define IPV6_2292PKTOPTIONS 25
#endif

#define ROUND_PG(x) (((x) + (PAGE_SIZE - 1)) & ~(PAGE_SIZE - 1))
#define TRUNC_PG(x) ((x) & ~(PAGE_SIZE - 1))
#define PFLAGS(x) ((((x) & PF_R) ? PROT_READ : 0) | \
                   (((x) & PF_W) ? PROT_WRITE : 0) | \
                   (((x) & PF_X) ? PROT_EXEC : 0))

typedef struct {
  uint8_t *elf;
  pid_t pid;
  intptr_t map_addr;
  intptr_t load_bias;
  size_t min_vaddr;
  size_t base_size;
  void *base_mirror;
} elfldr_ctx_t;

static const char *const donor_eboot_path =
  "/system/vsh/app/NPXS40112/eboot.bin";

static int
size_add_overflow(size_t a, size_t b, size_t *out) {
  if (!out) {
    return -1;
  }
  if (a > (size_t)-1 - b) {
    return -1;
  }
  *out = a + b;
  return 0;
}

static int
size_mul_overflow(size_t a, size_t b, size_t *out) {
  if (!out) {
    return -1;
  }
  if (a != 0 && b > (size_t)-1 / a) {
    return -1;
  }
  *out = a * b;
  return 0;
}

static int
range_end_overflow(size_t off, size_t len, size_t *end) {
  return size_add_overflow(off, len, end);
}

static int
range_count_end_overflow(size_t off, size_t count, size_t elem_size,
                         size_t *end) {
  size_t len;

  if (size_mul_overflow(count, elem_size, &len)) {
    return -1;
  }
  return range_end_overflow(off, len, end);
}

void *
elfldr_buf_alloc(size_t size) {
  void *p = mmap(NULL, size, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  return p == MAP_FAILED ? NULL : p;
}

void
elfldr_buf_free(void *p, size_t size) {
  if (p) {
    munmap(p, size);
  }
}

int
elfldr_sanity_check(uint8_t *elf, size_t elf_size) {
  Elf64_Ehdr *ehdr;
  Elf64_Phdr *phdr;
  Elf64_Shdr *shdr;
  size_t end = 0;

  if (!elf || elf_size < sizeof(Elf64_Ehdr)) {
    return -1;
  }

  ehdr = (Elf64_Ehdr *)elf;
  if (ehdr->e_ident[0] != 0x7f || ehdr->e_ident[1] != 'E' ||
      ehdr->e_ident[2] != 'L' || ehdr->e_ident[3] != 'F') {
    return -1;
  }
  if (ehdr->e_phentsize != sizeof(Elf64_Phdr) ||
      ehdr->e_shentsize != sizeof(Elf64_Shdr)) {
    return -1;
  }

  if (range_count_end_overflow(ehdr->e_phoff, ehdr->e_phnum,
                               sizeof(Elf64_Phdr), &end) ||
      end > elf_size) {
    return -1;
  }
  if (range_count_end_overflow(ehdr->e_shoff, ehdr->e_shnum,
                               sizeof(Elf64_Shdr), &end) ||
      end > elf_size) {
    return -1;
  }

  phdr = (Elf64_Phdr *)(elf + ehdr->e_phoff);
  for (int i = 0; i < ehdr->e_phnum; i++) {
    if (range_end_overflow(phdr[i].p_offset, phdr[i].p_filesz, &end) ||
        end > elf_size) {
      return -1;
    }
    if (phdr[i].p_type == PT_LOAD &&
        phdr[i].p_filesz > phdr[i].p_memsz) {
      return -1;
    }
  }

  shdr = (Elf64_Shdr *)(elf + ehdr->e_shoff);
  for (int i = 0; i < ehdr->e_shnum; i++) {
    if (shdr[i].sh_type == SHT_NOBITS) {
      continue;
    }
    if (range_end_overflow(shdr[i].sh_offset, shdr[i].sh_size, &end) ||
        end > elf_size) {
      return -1;
    }
  }

  return 0;
}

static int
r_relative(elfldr_ctx_t *ctx, const Elf64_Rela *rela) {
  intptr_t *loc;
  size_t offset;

  if (rela->r_offset < ctx->min_vaddr) {
    return -1;
  }
  offset = (size_t)(rela->r_offset - ctx->min_vaddr);
  if (offset > ctx->base_size - sizeof(intptr_t)) {
    return -1;
  }
  loc = (intptr_t *)((uint8_t *)ctx->base_mirror + offset);
  *loc = ctx->load_bias + rela->r_addend;
  return 0;
}

static void
data_load(elfldr_ctx_t *ctx, const Elf64_Phdr *phdr) {
  size_t offset;

  if (!phdr->p_memsz || !phdr->p_filesz) {
    return;
  }
  offset = (size_t)(phdr->p_vaddr - ctx->min_vaddr);
  memcpy((uint8_t *)ctx->base_mirror + offset,
         ctx->elf + phdr->p_offset, phdr->p_filesz);
}

intptr_t
elfldr_load(pid_t pid, uint8_t *elf) {
  Elf64_Ehdr *ehdr = (Elf64_Ehdr *)elf;
  Elf64_Phdr *phdr = (Elf64_Phdr *)(elf + ehdr->e_phoff);
  Elf64_Shdr *shdr = (Elf64_Shdr *)(elf + ehdr->e_shoff);
  elfldr_ctx_t ctx = { .elf = elf, .pid = pid };
  size_t min_vaddr = (size_t)-1;
  size_t max_vaddr = 0;
  int flags = MAP_PRIVATE | MAP_ANONYMOUS;
  int prot = PROT_READ | PROT_WRITE;
  int error = 0;

  for (int i = 0; i < ehdr->e_phnum; i++) {
    size_t seg_end;
    if (phdr[i].p_type != PT_LOAD) {
      continue;
    }
    if (phdr[i].p_filesz > phdr[i].p_memsz ||
        size_add_overflow(phdr[i].p_vaddr, phdr[i].p_memsz, &seg_end)) {
      return 0;
    }
    if (phdr[i].p_vaddr < min_vaddr) {
      min_vaddr = phdr[i].p_vaddr;
    }
    if (max_vaddr < seg_end) {
      max_vaddr = seg_end;
    }
  }
  if (min_vaddr == (size_t)-1) {
    return 0;
  }

  if (max_vaddr > (size_t)-1 - (PAGE_SIZE - 1)) {
    return 0;
  }
  min_vaddr = TRUNC_PG(min_vaddr);
  max_vaddr = ROUND_PG(max_vaddr);
  ctx.min_vaddr = min_vaddr;
  ctx.base_size = max_vaddr - min_vaddr;

  if (ehdr->e_type == ET_DYN) {
    ctx.map_addr = 0;
  } else if (ehdr->e_type == ET_EXEC) {
    ctx.map_addr = (intptr_t)min_vaddr;
    flags |= MAP_FIXED;
  } else {
    return 0;
  }

  if (!(ctx.base_mirror = elfldr_buf_alloc(ctx.base_size))) {
    return 0;
  }

  if ((ctx.map_addr = pt_mmap(pid, ctx.map_addr, ctx.base_size, prot,
                              flags, -1, 0)) == -1) {
    elfldr_buf_free(ctx.base_mirror, ctx.base_size);
    return 0;
  }

  ctx.load_bias = ehdr->e_type == ET_DYN
                    ? ctx.map_addr - (intptr_t)min_vaddr
                    : 0;

  for (int i = 0; i < ehdr->e_phnum; i++) {
    if (phdr[i].p_type == PT_LOAD) {
      data_load(&ctx, &phdr[i]);
    }
  }

  for (int i = 0; i < ehdr->e_shnum && !error; i++) {
    Elf64_Rela *rela;
    size_t rela_count;

    if (shdr[i].sh_type != SHT_RELA) {
      continue;
    }
    rela = (Elf64_Rela *)(elf + shdr[i].sh_offset);
    rela_count = shdr[i].sh_size / sizeof(Elf64_Rela);
    for (size_t j = 0; j < rela_count && !error; j++) {
      switch (rela[j].r_info & 0xffffffffUL) {
      case R_X86_64_RELATIVE:
        error = r_relative(&ctx, &rela[j]);
        break;
      }
    }
  }

  if (!error && pt_copyin(ctx.pid, ctx.base_mirror, ctx.map_addr,
                          ctx.base_size)) {
    error = 1;
  }

  for (int i = 0; i < ehdr->e_phnum && !error; i++) {
    intptr_t seg_addr;
    size_t seg_len;
    int seg_prot;

    if (phdr[i].p_type != PT_LOAD || phdr[i].p_memsz == 0) {
      continue;
    }
    seg_addr = ctx.load_bias + (intptr_t)TRUNC_PG(phdr[i].p_vaddr);
    seg_len = ROUND_PG(phdr[i].p_vaddr + phdr[i].p_memsz) -
              TRUNC_PG(phdr[i].p_vaddr);
    seg_prot = PFLAGS(phdr[i].p_flags);
    if (phdr[i].p_flags & PF_X) {
      if (kernel_mprotect(pid, seg_addr, seg_len, seg_prot)) {
        error = 1;
      }
    } else if (pt_mprotect(pid, seg_addr, seg_len, seg_prot)) {
      error = 1;
    }
  }

  if (!error && pt_msync(pid, ctx.map_addr, ctx.base_size, MS_SYNC)) {
    error = 1;
  }

  elfldr_buf_free(ctx.base_mirror, ctx.base_size);

  if (error) {
    pt_munmap(pid, ctx.map_addr, ctx.base_size);
    return 0;
  }
  return ctx.load_bias + (intptr_t)ehdr->e_entry;
}

intptr_t
elfldr_payload_args(pid_t pid) {
  int victim_sock;
  int master_sock;
  intptr_t buf;
  int pipe0;
  int pipe1;
  intptr_t args;
  intptr_t rwpipe;
  intptr_t rwpair;
  intptr_t kpipe_addr;
  intptr_t payloadout;
  intptr_t getpid_addr;

  if ((buf = pt_mmap(pid, 0, PAGE_SIZE, PROT_READ | PROT_WRITE,
                     MAP_ANONYMOUS | MAP_PRIVATE, -1, 0)) == -1) {
    return 0;
  }

  if ((master_sock = pt_socket(pid, AF_INET6, SOCK_DGRAM, IPPROTO_UDP)) < 0) {
    return 0;
  }

  pt_setint(pid, buf + 0x00, 20);
  pt_setint(pid, buf + 0x04, IPPROTO_IPV6);
  pt_setint(pid, buf + 0x08, IPV6_TCLASS);
  pt_setint(pid, buf + 0x0c, 0);
  pt_setint(pid, buf + 0x10, 0);
  pt_setint(pid, buf + 0x14, 0);
  if (pt_setsockopt(pid, master_sock, IPPROTO_IPV6, IPV6_2292PKTOPTIONS,
                    buf, 24)) {
    return 0;
  }

  if ((victim_sock = pt_socket(pid, AF_INET6, SOCK_DGRAM, IPPROTO_UDP)) < 0) {
    return 0;
  }

  pt_setint(pid, buf + 0x00, 0);
  pt_setint(pid, buf + 0x04, 0);
  pt_setint(pid, buf + 0x08, 0);
  pt_setint(pid, buf + 0x0c, 0);
  pt_setint(pid, buf + 0x10, 0);
  if (pt_setsockopt(pid, victim_sock, IPPROTO_IPV6, IPV6_PKTINFO, buf, 20)) {
    return 0;
  }

  if (kernel_overlap_sockets(pid, master_sock, victim_sock)) {
    return 0;
  }

  if (pt_pipe(pid, buf)) {
    return 0;
  }
  pipe0 = pt_getint(pid, buf);
  pipe1 = pt_getint(pid, buf + 4);

  args = buf;
  rwpipe = buf + 0x100;
  rwpair = buf + 0x200;
  kpipe_addr = kernel_get_proc_file(pid, pipe0);
  payloadout = buf + 0x300;
  getpid_addr = pt_resolve(pid, "HoLVWNanBBc");

  pt_setlong(pid, args + 0x00, getpid_addr);
  pt_setlong(pid, args + 0x08, rwpipe);
  pt_setlong(pid, args + 0x10, rwpair);
  pt_setlong(pid, args + 0x18, kpipe_addr);
  pt_setlong(pid, args + 0x20, KERNEL_ADDRESS_DATA_BASE);
  pt_setlong(pid, args + 0x28, payloadout);
  pt_setint(pid, rwpipe + 0, pipe0);
  pt_setint(pid, rwpipe + 4, pipe1);
  pt_setint(pid, rwpair + 0, master_sock);
  pt_setint(pid, rwpair + 4, victim_sock);
  pt_setint(pid, payloadout, 0);

  return args;
}

static int
elfldr_prepare_exec(pid_t pid, uint8_t *elf) {
  intptr_t entry;
  intptr_t args;
  struct reg r;

  if (pt_getregs(pid, &r)) {
    return -1;
  }
  if (!(entry = elfldr_load(pid, elf))) {
    return -1;
  }
  if (!(args = elfldr_payload_args(pid))) {
    return -1;
  }
  if (pt_setlong(pid, r.r_rsp - 8, r.r_rip)) {
    return -1;
  }

  r.r_rsp -= 8;
  r.r_rip = entry;
  r.r_rdi = args;

  if (pt_setregs(pid, &r)) {
    return -1;
  }
  return 0;
}

int
elfldr_set_procname(pid_t pid, const char *name) {
  intptr_t buf;
  size_t len;
  int result = 0;

  if (!name || !name[0]) {
    name = "payload.elf";
  }
  len = strlen(name) + 1;
  if (len > PAGE_SIZE) {
    return -1;
  }

  if ((buf = pt_mmap(pid, 0, PAGE_SIZE, PROT_READ | PROT_WRITE,
                     MAP_ANONYMOUS | MAP_PRIVATE, -1, 0)) == -1) {
    return -1;
  }

  if (pt_copyin(pid, name, buf, len)) {
    result = -1;
  } else if (pt_syscall(pid, SYS_thr_set_name, (uint64_t)-1, (uint64_t)buf,
                        (uint64_t)0, (uint64_t)0, (uint64_t)0,
                        (uint64_t)0)) {
    result = -1;
  }
  pt_msync(pid, buf, PAGE_SIZE, MS_SYNC);
  pt_munmap(pid, buf, PAGE_SIZE);

  return result;
}

int
elfldr_exec(pid_t pid, int stdio, uint8_t *elf) {
  uint8_t caps[16];
  intptr_t jaildir;
  intptr_t rootdir;
  uint64_t authid;
  uid_t uid;
  int error = 0;

  if (pid <= 1 || !elf) {
    return -1;
  }

  jaildir = kernel_get_proc_jaildir(pid);
  if (!(rootdir = kernel_get_proc_rootdir(pid))) {
    pt_detach(pid, 0);
    return -1;
  }
  if (kernel_get_ucred_caps(pid, caps)) {
    pt_detach(pid, 0);
    return -1;
  }
  if (!(authid = kernel_get_ucred_authid(pid))) {
    pt_detach(pid, 0);
    return -1;
  }
  uid = kernel_get_ucred_uid(pid);
  if (elfldr_raise_privileges(pid)) {
    error = -1;
  }

  if (!error && stdio > 0) {
    int dup_fd = pt_rdup(pid, getpid(), stdio);
    if (dup_fd < 0) {
      error = -1;
    } else {
      pt_close(pid, STDERR_FILENO);
      pt_close(pid, STDOUT_FILENO);
      pt_close(pid, STDIN_FILENO);
      pt_dup2(pid, dup_fd, STDIN_FILENO);
      pt_dup2(pid, dup_fd, STDOUT_FILENO);
      pt_dup2(pid, dup_fd, STDERR_FILENO);
      pt_close(pid, dup_fd);
    }
  }

  if (!error && elfldr_prepare_exec(pid, elf)) {
    error = -1;
  }

  if (error && kernel_set_ucred_uid(pid, uid)) {
    error = -1;
  }
  if (kernel_set_proc_jaildir(pid, jaildir)) {
    error = -1;
  }
  if (kernel_set_proc_rootdir(pid, rootdir)) {
    error = -1;
  }
  if (kernel_set_ucred_caps(pid, caps)) {
    error = -1;
  }
  if (kernel_set_ucred_authid(pid, authid)) {
    error = -1;
  }
  if (pt_detach(pid, 0)) {
    error = -1;
  }
  return error;
}

static int
elfldr_set_heap_size(pid_t pid, ssize_t size) {
  intptr_t sce_libc_heap_size;
  intptr_t sce_libc_param;
  intptr_t sce_proc_param;
  intptr_t need_sce_libc;

  if (!(sce_proc_param = pt_sceKernelGetProcParam(pid))) {
    return -1;
  }
  if (pt_copyout(pid, sce_proc_param + 56, &sce_libc_param,
                 sizeof(sce_libc_param))) {
    return -1;
  }
  if (pt_copyout(pid, sce_libc_param + 16, &sce_libc_heap_size,
                 sizeof(sce_libc_heap_size))) {
    return -1;
  }
  if (pt_setlong(pid, sce_libc_heap_size, size)) {
    return -1;
  }
  if (size != -1) {
    return 0;
  }
  if (pt_copyout(pid, sce_libc_param + 72, &need_sce_libc,
                 sizeof(need_sce_libc))) {
    return -1;
  }
  return pt_setlong(pid, sce_libc_param + 32, need_sce_libc);
}

static int
sys_budget_set(long budget) {
  return __syscall(0x23b, budget);
}

static int
elfldr_rfork_entry(void *argv) {
  if (sys_budget_set(0)) {
    return -1;
  }
  if (open("/dev/deci_stdin", O_RDONLY) < 0) {
    return -1;
  }
  if (open("/dev/deci_stdout", O_WRONLY) < 0) {
    return -1;
  }
  if (open("/dev/deci_stderr", O_WRONLY) < 0) {
    return -1;
  }
  if (ptrace(PT_TRACE_ME, 0, 0, 0)) {
    return -1;
  }
  execve(donor_eboot_path, argv, 0);
  return -1;
}

static int
elfldr_break_at(pid_t pid, intptr_t addr) {
  uint8_t int3instr = 0xcc;
  uint8_t orginstr;

  if (kernel_mprotect(pid, addr, PAGE_SIZE,
                      PROT_READ | PROT_WRITE | PROT_EXEC) ||
      pt_copyout(pid, addr, &orginstr, sizeof(orginstr)) ||
      pt_copyin(pid, &int3instr, addr, sizeof(int3instr)) ||
      pt_continue(pid, SIGCONT) || waitpid(pid, 0, 0) == -1 ||
      pt_copyin(pid, &orginstr, addr, sizeof(orginstr))) {
    return -1;
  }
  return 0;
}

pid_t
elfldr_spawn(int stdio, char *const argv[], uint8_t *elf, size_t payload_size) {
  const int fw14 = kernel_get_fw_version() >= 0x14000000;
  struct kevent evt;
  intptr_t libkernel_entry;
  intptr_t brkpoint;
  void *stack;
  pid_t pid;
  int kq;
  int status;

  if (!argv || !argv[0] || !elf || payload_size < sizeof(Elf64_Ehdr) ||
      elfldr_sanity_check(elf, payload_size)) {
    return -1;
  }
  if ((kq = kqueue()) < 0) {
    return -1;
  }
  if (!(stack = malloc(PAGE_SIZE))) {
    close(kq);
    return -1;
  }
  if ((pid = rfork_thread(RFPROC | RFCFDG | RFMEM,
                          (uint8_t *)stack + PAGE_SIZE - 8,
                          elfldr_rfork_entry, (void *)argv)) < 0) {
    free(stack);
    close(kq);
    return -1;
  }

  EV_SET(&evt, pid, EVFILT_PROC, EV_ADD, NOTE_EXEC | NOTE_EXIT, 0, 0);
  if (kevent(kq, &evt, 1, &evt, 1, 0) <= 0 ||
      !(evt.fflags & NOTE_EXEC)) {
    kill(pid, SIGKILL);
    waitpid(pid, 0, 0);
    free(stack);
    close(kq);
    return -1;
  }
  if (waitpid(pid, &status, 0) < 0 || !WIFSTOPPED(status)) {
    kill(pid, SIGKILL);
    waitpid(pid, 0, 0);
    free(stack);
    close(kq);
    return -1;
  }

  free(stack);
  close(kq);

  if (fw14) {
    // 14.xx: injecting syscall 599 breaks startup; run libkernel's own
    // relocation instead and stop just past it.
    if (!(libkernel_entry = kernel_dynlib_entry_addr(pid, 1)) ||
        elfldr_break_at(pid, libkernel_entry + 15)) {
      pt_detach(pid, SIGKILL);
      return -1;
    }
  } else if (pt_syscall(pid, 599, (uint64_t)0, (uint64_t)0, (uint64_t)0,
                        (uint64_t)0, (uint64_t)0, (uint64_t)0)) {
    pt_detach(pid, SIGKILL);
    return -1;
  }
  elfldr_set_heap_size(pid, -1);

  // The eboot entry's call to main moved by 5 bytes on 14.xx.
  if (!(brkpoint = kernel_dynlib_entry_addr(pid, 0)) ||
      elfldr_break_at(pid, brkpoint + (fw14 ? 63 : 58))) {
    pt_detach(pid, SIGKILL);
    return -1;
  }

  elfldr_set_procname(pid, argv[0]);
  if (elfldr_exec(pid, stdio, elf)) {
    kill(pid, SIGKILL);
    return -1;
  }
  return pid;
}

int
elfldr_read(int fd, uint8_t **elf, size_t *elf_size) {
  Elf64_Ehdr ehdr;
  Elf64_Shdr *shdr;
  uint8_t *buf;
  uint8_t *resized;
  size_t size;
  size_t shend;
  size_t rem;

  if (!elf || !elf_size) {
    return -1;
  }
  *elf = NULL;
  *elf_size = 0;

  if (recv(fd, &ehdr, sizeof(ehdr), MSG_WAITALL) != sizeof(ehdr)) {
    return -1;
  }
  if (ehdr.e_ident[0] != 0x7f || ehdr.e_ident[1] != 'E' ||
      ehdr.e_ident[2] != 'L' || ehdr.e_ident[3] != 'F' ||
      ehdr.e_shentsize != sizeof(Elf64_Shdr)) {
    errno = ENOEXEC;
    return -1;
  }

  if (range_count_end_overflow(ehdr.e_shoff, ehdr.e_shnum,
                               sizeof(Elf64_Shdr), &size) ||
      size < sizeof(ehdr)) {
    errno = ENOEXEC;
    return -1;
  }

  if (!(buf = (uint8_t *)elfldr_buf_alloc(size))) {
    return -1;
  }

  memcpy(buf, &ehdr, sizeof(ehdr));
  rem = size - sizeof(ehdr);
  if (recv(fd, buf + sizeof(ehdr), rem, MSG_WAITALL) != (ssize_t)rem) {
    elfldr_buf_free(buf, size);
    return -1;
  }

  shend = 0;
  shdr = (Elf64_Shdr *)(buf + ehdr.e_shoff);
  for (int i = 0; i < ehdr.e_shnum; i++) {
    size_t end = 0;
    if (shdr[i].sh_type == SHT_NOBITS) {
      continue;
    }
    if (range_end_overflow(shdr[i].sh_offset, shdr[i].sh_size, &end)) {
      elfldr_buf_free(buf, size);
      errno = ENOEXEC;
      return -1;
    }
    if (end > shend) {
      shend = end;
    }
  }

  if (shend > size) {
    if (!(resized = (uint8_t *)elfldr_buf_alloc(shend))) {
      elfldr_buf_free(buf, size);
      return -1;
    }
    memcpy(resized, buf, size);
    elfldr_buf_free(buf, size);
    buf = resized;
    rem = shend - size;
    if (recv(fd, buf + size, rem, MSG_WAITALL) != (ssize_t)rem) {
      elfldr_buf_free(buf, shend);
      return -1;
    }
    size = shend;
  }

  if (elfldr_sanity_check(buf, size)) {
    elfldr_buf_free(buf, size);
    errno = ENOEXEC;
    return -1;
  }

  *elf = buf;
  *elf_size = size;
  return 0;
}

int
elfldr_raise_privileges(pid_t pid) {
  static const uint8_t caps[16] = {
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff
  };
  intptr_t vnode;

  if (!(vnode = kernel_get_root_vnode())) {
    return -1;
  }
  if (kernel_set_proc_rootdir(pid, vnode)) {
    return -1;
  }
  if (kernel_set_proc_jaildir(pid, 0)) {
    return -1;
  }
  if (kernel_set_ucred_uid(pid, 0)) {
    return -1;
  }
  if (kernel_set_ucred_caps(pid, caps)) {
    return -1;
  }
  return 0;
}
