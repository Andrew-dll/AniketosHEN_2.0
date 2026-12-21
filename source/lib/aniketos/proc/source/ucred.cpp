extern "C" {
#include <aniketos/ucred.h>
}

#include <cstdint>
#include <cstdlib>
#include <unistd.h>

namespace {

constexpr size_t kUcredSize = 0x200;
constexpr uintptr_t kUidOffset = 0x04;
constexpr uintptr_t kRuidOffset = 0x08;
constexpr uintptr_t kSvuidOffset = 0x0C;
constexpr uintptr_t kNgroupsOffset = 0x10;
constexpr uintptr_t kRgidOffset = 0x14;
constexpr uintptr_t kAuthIdOffset = 0x58;
constexpr uintptr_t kSceCaps0Offset = 0x60;
constexpr uintptr_t kSceCaps1Offset = 0x68;
constexpr uintptr_t kSceAttrOffset = 0x83;

bool write_ucred_field(uintptr_t ucred, uintptr_t offset, const void *value,
                       size_t size)
{
    return kernel_copyin(value, static_cast<intptr_t>(ucred + offset), size) ==
           0;
}

}

extern "C" uintptr_t set_ucred_to_ptrace(void)
{
    return set_proc_authid(getpid(), PTRACE_AUTHID);
}

extern "C" uintptr_t set_proc_authid(pid_t pid, uintptr_t new_authid)
{
    if (pid <= 0)
        return 0;
    struct proc *proc = get_proc_by_pid(pid);
    if (proc == nullptr)
        return 0;

    const uintptr_t ucred = reinterpret_cast<uintptr_t>(proc->p_ucred);
    if (ucred == 0) {
        std::free(proc);
        return 0;
    }

    uintptr_t authid = 0;
    const bool read_ok =
        kernel_copyout(static_cast<intptr_t>(ucred + kAuthIdOffset), &authid,
                       sizeof(authid)) == 0;
    const bool write_ok =
        read_ok && write_ucred_field(ucred, kAuthIdOffset, &new_authid,
                                     sizeof(new_authid));
    std::free(proc);
    return (read_ok && write_ok) ? authid : 0;
}

extern "C" uint8_t *jailbreak_process(pid_t pid)
{
    if (pid <= 0)
        return nullptr;
    const uintptr_t ucred =
        static_cast<uintptr_t>(kernel_get_proc_ucred(pid));
    if (ucred == 0)
        return nullptr;

    auto *backup_ucred = static_cast<uint8_t *>(std::malloc(kUcredSize));
    if (backup_ucred == nullptr)
        return nullptr;

    if (kernel_copyout(static_cast<intptr_t>(ucred), backup_ucred, kUcredSize) !=
        0) {
        std::free(backup_ucred);
        return nullptr;
    }

    constexpr uint32_t kZeroId = 0;
    constexpr uint32_t kZeroGroups = 0;
    constexpr uint64_t kFullAuthId = 0x4801000000000013ULL;
    constexpr int64_t kFullCapabilities = -1;
    constexpr uint8_t kSceAttrEnabled = 0x80;

    const bool updated =
        write_ucred_field(ucred, kUidOffset, &kZeroId, sizeof(kZeroId)) &&
        write_ucred_field(ucred, kRuidOffset, &kZeroId, sizeof(kZeroId)) &&
        write_ucred_field(ucred, kSvuidOffset, &kZeroId, sizeof(kZeroId)) &&
        write_ucred_field(ucred, kNgroupsOffset, &kZeroGroups,
                          sizeof(kZeroGroups)) &&
        write_ucred_field(ucred, kRgidOffset, &kZeroId, sizeof(kZeroId)) &&
        write_ucred_field(ucred, kAuthIdOffset, &kFullAuthId,
                          sizeof(kFullAuthId)) &&
        write_ucred_field(ucred, kSceCaps0Offset, &kFullCapabilities,
                          sizeof(kFullCapabilities)) &&
        write_ucred_field(ucred, kSceCaps1Offset, &kFullCapabilities,
                          sizeof(kFullCapabilities)) &&
        write_ucred_field(ucred, kSceAttrOffset, &kSceAttrEnabled,
                          sizeof(kSceAttrEnabled));
    if (!updated) {
        kernel_copyin(backup_ucred, static_cast<intptr_t>(ucred), kUcredSize);
        std::free(backup_ucred);
        return nullptr;
    }
    return backup_ucred;
}

extern "C" void jail_process(pid_t pid, uint8_t *old_ucred)
{
    if (pid <= 0 || old_ucred == nullptr)
        return;
    const uintptr_t ucred =
        static_cast<uintptr_t>(kernel_get_proc_ucred(pid));
    if (ucred == 0)
        return;
    kernel_copyin(old_ucred, static_cast<intptr_t>(ucred), kUcredSize);
}
