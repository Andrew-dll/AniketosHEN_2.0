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

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <unistd.h>

#include <sys/ptrace.h>
#include <sys/syscall.h>
#include <sys/wait.h>

#include <ps5/kernel.h>

#include <aniketos/pt.h>

static uintptr_t
pt_private_entry_rsp(uintptr_t interrupted_rsp) {
  return (interrupted_rsp & ~(uintptr_t)0xf) - (uintptr_t)0x108;
}

static int
sys_ptrace(int request, pid_t pid, caddr_t addr, int data) {
  return (int)syscall(SYS_ptrace, request, pid, addr, data);
}

static int
pt_io(pid_t pid, struct ptrace_io_desc *iod) {
  int rc;

  do {
    rc = sys_ptrace(PT_IO, pid, (caddr_t)iod, 0);
  } while (rc == -1 && errno == EAGAIN);
  return rc;
}

static int
pt_restore_regs(pid_t pid, const struct reg *regs, int err) {
  (void)pt_setregs(pid, regs);
  errno = err;
  return -1;
}

static int
pt_step_until_return(pid_t pid, struct reg *regs, uintptr_t entry_rsp) {
  while ((uintptr_t)regs->r_rsp <= entry_rsp) {
    if (pt_step(pid)) {
      return -1;
    }
    if (pt_getregs(pid, regs)) {
      return -1;
    }
  }
  return 0;
}

intptr_t
pt_resolve(pid_t pid, const char *nid) {
  intptr_t addr = kernel_dynlib_resolve(pid, 0x1, nid);
  if (addr) {
    return addr;
  }
  return kernel_dynlib_resolve(pid, 0x2001, nid);
}

int
pt_attach(pid_t pid) {
  int status = 0;

  if (sys_ptrace(PT_ATTACH, pid, 0, 0) == -1) {
    return -1;
  }
  if (waitpid(pid, &status, WUNTRACED) == -1) {
    return -1;
  }
  if (!WIFSTOPPED(status)) {
    errno = ESRCH;
    return -1;
  }
  return 0;
}

int
pt_detach(pid_t pid, int sig) {
  if (sys_ptrace(PT_DETACH, pid, 0, sig) == -1) {
    return -1;
  }
  return 0;
}

int
pt_step(pid_t pid) {
  if (sys_ptrace(PT_STEP, pid, (caddr_t)1, 0) == -1) {
    return -1;
  }
  if (waitpid(pid, 0, 0) < 0) {
    return -1;
  }
  return 0;
}

int
pt_continue(pid_t pid, int sig) {
  if (sys_ptrace(PT_CONTINUE, pid, (caddr_t)1, sig) == -1) {
    return -1;
  }
  return 0;
}

int
pt_getregs(pid_t pid, struct reg *r) {
  return sys_ptrace(PT_GETREGS, pid, (caddr_t)r, 0);
}

int
pt_setregs(pid_t pid, const struct reg *r) {
  return sys_ptrace(PT_SETREGS, pid, (caddr_t)r, 0);
}

int
pt_copyin(pid_t pid, const void *buf, intptr_t addr, size_t len) {
  struct ptrace_io_desc iod = {
    .piod_op = PIOD_WRITE_D,
    .piod_offs = (void *)addr,
    .piod_addr = (void *)buf,
    .piod_len = len
  };
  return pt_io(pid, &iod);
}

int
pt_copyout(pid_t pid, intptr_t addr, void *buf, size_t len) {
  struct ptrace_io_desc iod = {
    .piod_op = PIOD_READ_D,
    .piod_offs = (void *)addr,
    .piod_addr = buf,
    .piod_len = len
  };
  return pt_io(pid, &iod);
}

int
pt_setchar(pid_t pid, intptr_t addr, char val) {
  return pt_copyin(pid, &val, addr, sizeof(val));
}

int
pt_setshort(pid_t pid, intptr_t addr, short val) {
  return pt_copyin(pid, &val, addr, sizeof(val));
}

int
pt_setint(pid_t pid, intptr_t addr, int val) {
  return sys_ptrace(PT_WRITE_D, pid, (caddr_t)addr, val);
}

int
pt_setlong(pid_t pid, intptr_t addr, long val) {
  return pt_copyin(pid, &val, addr, sizeof(val));
}

char
pt_getchar(pid_t pid, intptr_t addr) {
  char val = 0;

  pt_copyout(pid, addr, &val, sizeof(val));
  return val;
}

short
pt_getshort(pid_t pid, intptr_t addr) {
  short val = 0;

  pt_copyout(pid, addr, &val, sizeof(val));
  return val;
}

int
pt_getint(pid_t pid, intptr_t addr) {
  return sys_ptrace(PT_READ_D, pid, (caddr_t)addr, 0);
}

long
pt_getlong(pid_t pid, intptr_t addr) {
  long val = 0;

  pt_copyout(pid, addr, &val, sizeof(val));
  return val;
}

long
pt_call(pid_t pid, intptr_t addr, ...) {
  struct reg saved;
  struct reg call;
  uintptr_t entry_rsp;
  va_list ap;

  if (pt_getregs(pid, &saved)) {
    return -1;
  }

  call = saved;
  call.r_rip = addr;
  entry_rsp = pt_private_entry_rsp((uintptr_t)saved.r_rsp);
  call.r_rsp = entry_rsp;

  va_start(ap, addr);
  call.r_rdi = va_arg(ap, uint64_t);
  call.r_rsi = va_arg(ap, uint64_t);
  call.r_rdx = va_arg(ap, uint64_t);
  call.r_rcx = va_arg(ap, uint64_t);
  call.r_r8 = va_arg(ap, uint64_t);
  call.r_r9 = va_arg(ap, uint64_t);
  va_end(ap);

  if (pt_setregs(pid, &call)) {
    return -1;
  }

  if (pt_step_until_return(pid, &call, entry_rsp)) {
    return pt_restore_regs(pid, &saved, errno);
  }

  if (pt_setregs(pid, &saved)) {
    return -1;
  }
  return call.r_rax;
}

long
pt_call2(pid_t pid, intptr_t addr, ...) {
  struct reg saved;
  struct reg call;
  struct reg stopped;
  uintptr_t entry_rsp;
  va_list ap;

  if (pt_getregs(pid, &saved)) {
    return -1;
  }

  call = saved;
  call.r_rip = addr;
  entry_rsp = pt_private_entry_rsp((uintptr_t)saved.r_rsp);
  call.r_rsp = entry_rsp;

  va_start(ap, addr);
  call.r_rdi = va_arg(ap, uint64_t);
  call.r_rsi = va_arg(ap, uint64_t);
  call.r_rdx = va_arg(ap, uint64_t);
  call.r_rcx = va_arg(ap, uint64_t);
  call.r_r8 = va_arg(ap, uint64_t);
  call.r_r9 = va_arg(ap, uint64_t);
  va_end(ap);

  if (pt_setregs(pid, &call)) {
    return -1;
  }
  if (pt_continue(pid, 0) != 0) {
    return pt_restore_regs(pid, &saved, errno);
  }

  for (int stops = 0; ; ++stops) {
    int status = 0;
    if (waitpid(pid, &status, 0) == -1) {
      return pt_restore_regs(pid, &saved, errno);
    }
    if (!WIFSTOPPED(status)) {
      return pt_restore_regs(pid, &saved, ESRCH);
    }

    int sig = WSTOPSIG(status);
    if (sig == SIGTRAP) {
      if (pt_getregs(pid, &stopped) == 0 &&
          (uintptr_t)stopped.r_rip > (uintptr_t)addr &&
          (uintptr_t)stopped.r_rip <= (uintptr_t)addr + 0x4000) {
        call = stopped;
        break;
      }
      sig = 0;
    } else if (sig == SIGSTOP) {
      sig = 0;
    }

    if (stops >= 256) {
      return pt_restore_regs(pid, &saved, EPROTO);
    }
    if (pt_continue(pid, sig) != 0) {
      return pt_restore_regs(pid, &saved, errno);
    }
  }

  if (pt_setregs(pid, &saved) != 0) {
    return -1;
  }
  return call.r_rax;
}

long
pt_syscall(pid_t pid, int sysno, ...) {
  intptr_t addr = pt_resolve(pid, "HoLVWNanBBc");
  struct reg saved;
  struct reg call;
  uintptr_t entry_rsp;
  va_list ap;

  if (!addr) {
    return -1;
  }
  addr += 0xa;

  if (pt_getregs(pid, &saved)) {
    return -1;
  }

  call = saved;
  call.r_rip = addr;
  call.r_rax = sysno;
  entry_rsp = pt_private_entry_rsp((uintptr_t)saved.r_rsp);
  call.r_rsp = entry_rsp;

  va_start(ap, sysno);
  call.r_rdi = va_arg(ap, uint64_t);
  call.r_rsi = va_arg(ap, uint64_t);
  call.r_rdx = va_arg(ap, uint64_t);
  call.r_r10 = va_arg(ap, uint64_t);
  call.r_r8 = va_arg(ap, uint64_t);
  call.r_r9 = va_arg(ap, uint64_t);
  va_end(ap);

  if (pt_setregs(pid, &call)) {
    return -1;
  }

  if (pt_step_until_return(pid, &call, entry_rsp)) {
    return pt_restore_regs(pid, &saved, errno);
  }

  if (pt_setregs(pid, &saved)) {
    return -1;
  }
  return call.r_rax;
}

intptr_t
pt_mmap(pid_t pid, intptr_t addr, size_t len, int prot, int flags,
        int fd, off_t off) {
  return (intptr_t)pt_syscall(pid, SYS_mmap, (uint64_t)addr, (uint64_t)len,
                              (uint64_t)prot, (uint64_t)flags, (uint64_t)fd,
                              (uint64_t)off);
}

int
pt_msync(pid_t pid, intptr_t addr, size_t len, int flags) {
  return (int)pt_syscall(pid, SYS_msync, (uint64_t)addr, (uint64_t)len,
                         (uint64_t)flags, (uint64_t)0, (uint64_t)0,
                         (uint64_t)0);
}

int
pt_munmap(pid_t pid, intptr_t addr, size_t len) {
  return (int)pt_syscall(pid, SYS_munmap, (uint64_t)addr, (uint64_t)len,
                         (uint64_t)0, (uint64_t)0, (uint64_t)0,
                         (uint64_t)0);
}

int
pt_mprotect(pid_t pid, intptr_t addr, size_t len, int prot) {
  return (int)pt_syscall(pid, SYS_mprotect, (uint64_t)addr, (uint64_t)len,
                         (uint64_t)prot, (uint64_t)0, (uint64_t)0,
                         (uint64_t)0);
}

int
pt_socket(pid_t pid, int domain, int type, int protocol) {
  return (int)pt_syscall(pid, SYS_socket, (uint64_t)domain, (uint64_t)type,
                         (uint64_t)protocol, (uint64_t)0, (uint64_t)0,
                         (uint64_t)0);
}

int
pt_setsockopt(pid_t pid, int fd, int level, int optname, intptr_t optval,
              uint32_t optlen) {
  return (int)pt_syscall(pid, SYS_setsockopt, (uint64_t)fd, (uint64_t)level,
                         (uint64_t)optname, (uint64_t)optval,
                         (uint64_t)optlen, (uint64_t)0);
}

int
pt_close(pid_t pid, int fd) {
  return (int)pt_syscall(pid, SYS_close, (uint64_t)fd, (uint64_t)0,
                         (uint64_t)0, (uint64_t)0, (uint64_t)0,
                         (uint64_t)0);
}

int
pt_bind(pid_t pid, int sockfd, intptr_t addr, uint32_t addrlen) {
  return (int)pt_syscall(pid, SYS_bind, (uint64_t)sockfd, (uint64_t)addr,
                         (uint64_t)addrlen, (uint64_t)0, (uint64_t)0,
                         (uint64_t)0);
}

ssize_t
pt_recvmsg(pid_t pid, int fd, intptr_t msg, int flags) {
  return (ssize_t)pt_syscall(pid, SYS_recvmsg, (uint64_t)fd, (uint64_t)msg,
                             (uint64_t)flags, (uint64_t)0, (uint64_t)0,
                             (uint64_t)0);
}

int
pt_dup2(pid_t pid, int oldfd, int newfd) {
  return (int)pt_syscall(pid, SYS_dup2, (uint64_t)oldfd, (uint64_t)newfd,
                         (uint64_t)0, (uint64_t)0, (uint64_t)0,
                         (uint64_t)0);
}

int
pt_rdup(pid_t pid, pid_t other_pid, int fd) {
  return (int)pt_syscall(pid, 0x25b, (uint64_t)other_pid, (uint64_t)fd,
                         (uint64_t)0, (uint64_t)0, (uint64_t)0,
                         (uint64_t)0);
}

int
pt_pipe(pid_t pid, intptr_t pipefd) {
  intptr_t faddr = pt_resolve(pid, "-Jp7F+pXxNg");
  if (!faddr) {
    return -1;
  }
  return (int)pt_call(pid, faddr, (uint64_t)pipefd, (uint64_t)0, (uint64_t)0,
                      (uint64_t)0, (uint64_t)0, (uint64_t)0);
}

int
pt_errno(pid_t pid) {
  intptr_t faddr = pt_resolve(pid, "9BcDykPmo1I");
  intptr_t addr;

  if (!faddr) {
    return -1;
  }
  addr = pt_call(pid, faddr, (uint64_t)0, (uint64_t)0, (uint64_t)0,
                 (uint64_t)0, (uint64_t)0, (uint64_t)0);
  if (addr <= 0) {
    return -1;
  }
  return pt_getint(pid, addr);
}

intptr_t
pt_sceKernelGetProcParam(pid_t pid) {
  intptr_t faddr = pt_resolve(pid, "959qrazPIrg");
  if (!faddr) {
    return 0;
  }
  return pt_call(pid, faddr, (uint64_t)0, (uint64_t)0, (uint64_t)0,
                 (uint64_t)0, (uint64_t)0, (uint64_t)0);
}
