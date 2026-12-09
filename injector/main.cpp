// robx-inject — root-only, module-free injector for Android arm64.
//
// Attaches with ptrace, allocates a RW scratch page + private stack in the
// target, and performs remote dlopen()/dlsym()/call to load librobx.so and
// invoke robx_init(). No Magisk/Zygisk, no repackaged APK.
//
// Symbol resolution is dladdr-based: each local symbol's owning module is
// found, the same module's base is located in the target via /proc/pid/maps,
// and the offset is transplanted. This survives libdl-vs-linker differences.

#include <asm/ptrace.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

namespace {

struct user_pt_regs g_saved{};
uintptr_t g_stackTop = 0;

long getRegs(pid_t pid, user_pt_regs& regs) {
    iovec iov{&regs, sizeof(regs)};
    return ptrace(PTRACE_GETREGSET, pid, (void*)NT_PRSTATUS, &iov);
}
long setRegs(pid_t pid, const user_pt_regs& regs) {
    iovec iov{const_cast<user_pt_regs*>(&regs), sizeof(regs)};
    return ptrace(PTRACE_SETREGSET, pid, (void*)NT_PRSTATUS, &iov);
}

std::string baseName(const char* path) {
    if (!path) return "";
    const char* s = std::strrchr(path, '/');
    return s ? std::string(s + 1) : std::string(path);
}

uintptr_t moduleBase(pid_t pid, const std::string& needle) {
    std::ifstream maps("/proc/" + std::to_string(pid) + "/maps");
    std::string line;
    while (std::getline(maps, line)) {
        if (line.find(needle) == std::string::npos) continue;
        unsigned long start = 0, end = 0, offset = 0;
        char perms[8]{};
        if (std::sscanf(line.c_str(), "%lx-%lx %7s %lx", &start, &end, perms,
                        &offset) != 4)
            continue;
        return static_cast<uintptr_t>(start - offset);
    }
    return 0;
}

// Resolve `<sym>` in the target by transplanting our own module-relative addr.
uintptr_t resolveRemote(pid_t pid, const char* sym, const char** where = nullptr) {
    void* local = dlsym(RTLD_DEFAULT, sym);
    if (!local) return 0;
    Dl_info di{};
    if (!dladdr(local, &di) || !di.dli_fname) return 0;
    std::string mod = baseName(di.dli_fname);
    uintptr_t tBase = moduleBase(pid, mod);
    if (!tBase) return 0;
    uintptr_t addr = tBase + (reinterpret_cast<uintptr_t>(local) -
                              reinterpret_cast<uintptr_t>(di.dli_fbase));
    if (where) *where = di.dli_fname;
    return addr;
}

// Continue until the target stops, then read x0. lr is set to 0 so the callee
// faults on return; that fault is our completion signal. A fresh private stack
// keeps the call from clobbering the target's own stack.
bool remoteCall(pid_t pid, uintptr_t func, const uintptr_t* args, int nargs,
                uintptr_t* ret) {
    user_pt_regs regs = g_saved;
    for (int i = 0; i < nargs; ++i) regs.regs[i] = args[i];
    if (g_stackTop) regs.sp = g_stackTop;
    regs.regs[29] = 0;
    regs.regs[30] = 0;
    regs.pc = func;

    if (setRegs(pid, regs) != 0) return false;

    int status = 0;
    for (int spins = 0; spins < 3; ++spins) {
        if (ptrace(PTRACE_CONT, pid, 0, 0) != 0) return false;
        if (waitpid(pid, &status, 0) < 0) return false;
        if (WIFSTOPPED(status) && WSTOPSIG(status) == SIGSEGV) break;
        if (WIFSTOPPED(status) && WSTOPSIG(status) == SIGTRAP) break;
        if (!WIFSTOPPED(status)) return false;
    }

    user_pt_regs out{};
    if (getRegs(pid, out) != 0) return false;
    if (ret) *ret = out.regs[0];
    return true;
}

bool writeRemote(pid_t pid, uintptr_t dst, const void* src, size_t len) {
    const auto* p = static_cast<const unsigned char*>(src);
    for (size_t off = 0; off < len; off += sizeof(long)) {
        long word = 0;
        size_t n = (len - off < sizeof(long)) ? (len - off) : sizeof(long);
        std::memcpy(&word, p + off, n);
        if (ptrace(PTRACE_POKEDATA, pid, (void*)(dst + off), (void*)word) != 0)
            return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    bool probe = false;
    int argn = 1;
    if (argc > 1 && std::strcmp(argv[1], "--probe") == 0) { probe = true; argn = 2; }

    if (argc != argn + 2) {
        std::fprintf(stderr, "usage: %s [--probe] <pid> <librobx.so path>\n", argv[0]);
        return 2;
    }
    pid_t pid = static_cast<pid_t>(std::atoi(argv[argn]));
    const char* libPath = argv[argn + 1];
    if (pid <= 0) { std::fprintf(stderr, "bad pid\n"); return 2; }

    uintptr_t rMmap = resolveRemote(pid, "mmap");
    uintptr_t rDlopen = resolveRemote(pid, "dlopen");
    uintptr_t rDlsym = resolveRemote(pid, "dlsym");

    std::fprintf(stderr, "resolve: mmap=%lx dlopen=%lx dlsym=%lx\n",
                 (unsigned long)rMmap, (unsigned long)rDlopen,
                 (unsigned long)rDlsym);
    if (!rMmap || !rDlopen || !rDlsym) {
        std::fprintf(stderr, "symbol resolution failed\n");
        return 3;
    }
    if (probe) {
        std::fprintf(stderr, "probe ok\n");
        return 0;
    }

    if (ptrace(PTRACE_ATTACH, pid, 0, 0) != 0) {
        std::perror("PTRACE_ATTACH (need root / CAP_SYS_PTRACE)");
        return 4;
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (getRegs(pid, g_saved) != 0) {
        std::perror("PTRACE_GETREGSET");
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return 5;
    }

    // RW scratch (strings) + a private stack. RW only: no W^X issues.
    uintptr_t args0[6] = {0, 0x30000, PROT_READ | PROT_WRITE,
                          MAP_PRIVATE | MAP_ANONYMOUS, (uintptr_t)-1, 0};
    uintptr_t mem = 0;
    remoteCall(pid, rMmap, args0, 6, &mem);
    if (!mem || mem == (uintptr_t)-1) {
        std::fprintf(stderr, "remote mmap failed\n");
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return 6;
    }
    g_stackTop = (mem + 0x2f000) & ~(uintptr_t)0xf;
    uintptr_t strSlot = mem;
    uintptr_t symSlot = mem + 0x1000;
    std::fprintf(stderr, "remote mem=%lx stack=%lx\n",
                 (unsigned long)mem, (unsigned long)g_stackTop);

    if (!writeRemote(pid, strSlot, libPath, std::strlen(libPath) + 1)) {
        std::fprintf(stderr, "write path failed\n");
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return 7;
    }

    uintptr_t handle = 0;
    uintptr_t a1[2] = {strSlot, RTLD_NOW};
    remoteCall(pid, rDlopen, a1, 2, &handle);
    std::fprintf(stderr, "dlopen handle=%lx\n", (unsigned long)handle);
    if (!handle) {
        std::fprintf(stderr, "remote dlopen failed\n");
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return 8;
    }

    const char* entry = "robx_init";
    writeRemote(pid, symSlot, entry, std::strlen(entry) + 1);
    uintptr_t initFn = 0;
    uintptr_t a2[2] = {handle, symSlot};
    remoteCall(pid, rDlsym, a2, 2, &initFn);
    std::fprintf(stderr, "dlsym robx_init=%lx\n", (unsigned long)initFn);
    if (!initFn) {
        std::fprintf(stderr, "remote dlsym(robx_init) failed\n");
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return 9;
    }

    remoteCall(pid, initFn, nullptr, 0, nullptr);
    std::fprintf(stderr, "robx_init returned\n");

    setRegs(pid, g_saved);
    ptrace(PTRACE_DETACH, pid, 0, 0);
    std::printf("injected %s into pid %d\n", libPath, pid);
    return 0;
}
