#pragma once

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-anonymous-struct"
#pragma clang diagnostic ignored "-Wnested-anon-types"
#pragma clang diagnostic ignored "-Wzero-length-array"
#endif

#include <stdint.h>
#include <sys/param.h>
#include <sys/priority.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/types.h>

#include "sparse.h"

#define KI_NSPARE_INT 4
#define KI_NSPARE_LONG 12
#define KI_NSPARE_PTR 6
#define WMESGLEN 8
#define LOCKNAMELEN 8
#define TDNAMLEN 16
#define COMMLEN 19
#define KI_EMULNAMELEN 16
#define KI_NGROUPS 16
#define LOGNAMELEN 17
#define LOGINCLASSLEN 17

#define KI_CRF_CAPABILITY_MODE 0x00000001
#define KI_CRF_GRP_OVERFLOW 0x80000000

#define EVENTHANDLER_PRI_PRE_FIRST -10000
#define EVENTHANDLER_PRI_LAST 20000

struct filedesc;
struct pargs;
struct pcb;
struct proc;
struct thread;
struct ucred;
struct user;
struct vmspace;
struct vnode;

#ifndef TRACEBUF
struct qm_trace {
    char* lastfile;
    int lastline;
    char* prevfile;
    int prevline;
};

#define TRACEBUF struct qm_trace trace;
#endif

#ifndef TAILQ_EMPTY
#define TAILQ_EMPTY(head) ((head)->tqh_first == NULL)
#endif

#ifndef TAILQ_FIRST
#define TAILQ_FIRST(head) ((head)->tqh_first)
#endif

#ifndef TAILQ_NEXT
#define TAILQ_NEXT(elm, field) ((elm)->field.tqe_next)
#endif

#ifndef TAILQ_HEAD
#define TAILQ_HEAD(name, type)       \
    struct name {                    \
        struct type* tqh_first;      \
        struct type** tqh_last;      \
        TRACEBUF                     \
    }
#endif

#ifndef TAILQ_ENTRY
#define TAILQ_ENTRY(type)            \
    struct {                         \
        struct type* tqe_next;       \
        struct type** tqe_prev;      \
        TRACEBUF                     \
    }
#endif

#ifndef LIST_ENTRY
#define LIST_ENTRY(type)             \
    struct {                         \
        struct type* le_next;        \
        struct type** le_prev;       \
    }
#endif

#ifndef TAILQ_FOREACH
#define TAILQ_FOREACH(var, head, field) \
    for ((var) = TAILQ_FIRST((head)); (var); (var) = TAILQ_NEXT((var), field))
#endif

struct lock_object {
    const char* lo_name;
    uint32_t lo_flags;
    uint32_t lo_data;
    void* lo_witness;
};

struct sx {
    struct lock_object lock_object;
    volatile uintptr_t sx_lock;
};

struct mtx {
    struct lock_object lock_object;
    volatile void* mtx_lock;
};

typedef uint64_t vm_offset_t;

enum uio_rw {
    UIO_READ,
    UIO_WRITE
};

enum uio_seg {
    UIO_USERSPACE,
    UIO_SYSSPACE,
    UIO_USERISPACE
};

TYPE_BEGIN(struct vm_map_entry, 0x167);
    TYPE_FIELD(struct vm_map_entry* prev, 0);
    TYPE_FIELD(struct vm_map_entry* next, 8);
    TYPE_FIELD(struct vm_map_entry* left, 0x10);
    TYPE_FIELD(struct vm_map_entry* right, 0x18);
    TYPE_FIELD(vm_offset_t start, 0x20);
    TYPE_FIELD(vm_offset_t end, 0x28);
    TYPE_FIELD(vm_offset_t offset, 0x50);
    TYPE_FIELD(uint8_t prot, 0x5C);
    TYPE_FIELD(char name[32], 0x8D);
TYPE_END();

TYPE_BEGIN(struct vm_map, 0x178);
    TYPE_FIELD(struct vm_map_entry header, 0);
    TYPE_FIELD(struct sx lock, 0x168);
    TYPE_FIELD(struct mtx system_mtx, 0x188);
    TYPE_FIELD(int nentries, 0x1a8);
TYPE_END();

TYPE_BEGIN(struct vmspace, 0x250);
    TYPE_FIELD(struct vm_map vm_map, 0);
TYPE_END();

struct proc_vm_map_entry {
    char name[32];
    vm_offset_t start;
    vm_offset_t end;
    vm_offset_t offset;
    uint16_t prot;
};

TYPE_BEGIN(struct uio, 0x30);
    TYPE_FIELD(uint64_t uio_iov, 0);
    TYPE_FIELD(uint32_t uio_iovcnt, 8);
    TYPE_FIELD(uint64_t uio_offset, 0x10);
    TYPE_FIELD(uint64_t uio_resid, 0x18);
    TYPE_FIELD(uint32_t uio_segflg, 0x20);
    TYPE_FIELD(uint32_t uio_rw, 0x24);
    TYPE_FIELD(struct thread* uio_td, 0x28);
TYPE_END();

TYPE_BEGIN(struct proc, 0x800);
    TYPE_FIELD(struct proc* p_forw, 0);
    TYPE_FIELD(TAILQ_HEAD(, thread) p_threads, 0x10);
    TYPE_FIELD(struct ucred* p_ucred, 0x40);
    TYPE_FIELD(struct filedesc* p_fd, 0x48);
    TYPE_FIELD(int pid, 0xBC);
    TYPE_FIELD(struct vmspace* p_vmspace, 0x200);
    TYPE_FIELD(char p_comm[32], 0x59C);
    TYPE_FIELD(char title_id[10], 0x470);
TYPE_END();

struct kinfo_proc {
    int ki_structsize;
    int ki_layout;
    struct pargs* ki_args;
    struct proc* ki_paddr;
    struct user* ki_addr;
    struct vnode* ki_tracep;
    struct vnode* ki_textvp;
    struct filedesc* ki_fd;
    struct vmspace* ki_vmspace;
    void* ki_wchan;
    pid_t ki_pid;
    pid_t ki_ppid;
    pid_t ki_pgid;
    pid_t ki_tpgid;
    pid_t ki_sid;
    pid_t ki_tsid;
    short ki_jobc;
    short ki_spare_short1;
    dev_t ki_tdev;
    sigset_t ki_siglist;
    sigset_t ki_sigmask;
    sigset_t ki_sigignore;
    sigset_t ki_sigcatch;
    uid_t ki_uid;
    uid_t ki_ruid;
    uid_t ki_svuid;
    gid_t ki_rgid;
    gid_t ki_svgid;
    short ki_ngroups;
    short ki_spare_short2;
    gid_t ki_groups[KI_NGROUPS];
    vm_size_t ki_size;
    segsz_t ki_rssize;
    segsz_t ki_swrss;
    segsz_t ki_tsize;
    segsz_t ki_dsize;
    segsz_t ki_ssize;
    u_short ki_xstat;
    u_short ki_acflag;
    fixpt_t ki_pctcpu;
    u_int ki_estcpu;
    u_int ki_slptime;
    u_int ki_swtime;
    u_int ki_cow;
    u_int64_t ki_runtime;
    struct timeval ki_start;
    struct timeval ki_childtime;
    long ki_flag;
    long ki_kiflag;
    int ki_traceflag;
    char ki_stat;
    signed char ki_nice;
    char ki_lock;
    char ki_rqindex;
    u_char ki_oncpu_old;
    u_char ki_lastcpu_old;
    char ki_tdname[TDNAMLEN + 1];
    char ki_wmesg[WMESGLEN + 1];
    char ki_login[LOGNAMELEN + 1];
    char ki_lockname[LOCKNAMELEN + 1];
    char ki_comm[COMMLEN + 1];
    char ki_emul[KI_EMULNAMELEN + 1];
    char ki_loginclass[LOGINCLASSLEN + 1];
    char ki_moretdname[MAXCOMLEN - TDNAMLEN + 1];
    char ki_sparestrings[46];
    int ki_spareints[KI_NSPARE_INT];
    int ki_oncpu;
    int ki_lastcpu;
    int ki_tracer;
    int ki_flag2;
    int ki_fibnum;
    u_int ki_cr_flags;
    int ki_jid;
    int ki_numthreads;
    lwpid_t ki_tid;
    struct priority ki_pri;
    struct rusage ki_rusage;
    struct rusage ki_rusage_ch;
    struct pcb* ki_pcb;
    void* ki_kstack;
    void* ki_udata;
    struct thread* ki_tdaddr;
    void* ki_spareptrs[KI_NSPARE_PTR];
    long ki_sparelongs[KI_NSPARE_LONG];
    long ki_sflag;
    long ki_tdflags;
};

#if defined(__clang__)
#pragma clang diagnostic pop
#endif
