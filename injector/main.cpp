// robx-inject — root-only, module-free injector for Android arm64.
//
// Attaches to the target process with ptrace, allocates a page in the target,
// and performs remote dlopen()/dlsym()/call to load librobx.so and invoke its
// robx_init() entrypoint. Runs the injected library inside the live Roblox
// process. No Magisk/Zygisk, no repackaged APK.
//
// Usage (as root):
//   robx-inject <pid> <absolute path to librobx.so>

#include <asm/ptrace.h>
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace {

struct user_pt_regs g_saved{};

long ptraceGetRegs(pid_t pid, user_pt_regs& regs) {
    iovec iov{&regs, sizeof(regs)};
    return ptrace(PTRACE_GETREGSET, pid, (void*)NT_PRSTATUS, &iov);
}

long ptraceSetRegs(pid_t pid, const user_pt_regs& regs) {
    iovec iov{const_cast<user_pt_regs*>(&regs), sizeof(regs)};
    return ptrace(PTRACE_SETREGSET, pid, (void*)NT_PRSTATUS, &iov);
}

// Returns the load base of a module whose path contains `needle`.
uintptr_t moduleBase(pid_t pid, const std::string& needle) {
    std::string mapsPath = "/proc/" + std::to_string(pid) + "/maps";
    std::ifstream maps(mapsPath);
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

uintptr_t localAddr(const char* sym) {
    return reinterpret_cast<uintptr_t>(dlsym(RTLD_DEFAULT, sym));
}

// Continues the target until it stops, then reads x0 as the return value.
bool remoteCall(pid_t pid, uintptr_t func, const uintptr_t* args, int nargs,
                uintptr_t* ret) {
    user_pt_regs regs = g_saved;
    for (int i = 0; i < nargs; ++i) regs.regs[i] = args[i];
    regs.regs[30] = 0;          // lr = 0 -> fault on return, we catch it
    regs.pc = func;

    if (ptraceSetRegs(pid, regs) != 0) return false;

    int status = 0;
    do {
        if (ptrace(PTRACE_CONT, pid, 0, 0) != 0) return false;
        if (waitpid(pid, &status, 0) < 0) return false;
    } while (WIFSTOPPED(status) && WSTOPSIG(status) == SIGSTOP);

    user_pt_regs out{};
    if (ptraceGetRegs(pid, out) != 0) return false;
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

uintptr_t resolveRemote(pid_t pid, const char* module, const char* localModule,
                        const char* sym) {
    uintptr_t tBase = moduleBase(pid, module);
    uintptr_t lBase = moduleBase(getpid(), localModule);
    uintptr_t lAddr = localAddr(sym);
    if (!tBase || !lBase || !lAddr) return 0;
    return tBase + (lAddr - lBase);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <pid> <librobx.so path>\n", argv[0]);
        return 2;
    }
    pid_t pid = static_cast<pid_t>(std::atoi(argv[1]));
    const char* libPath = argv[2];
    if (pid <= 0) {
        std::fprintf(stderr, "bad pid\n");
        return 2;
    }

    // Resolve remote addresses from our own libc/linker offsets (same build).
    uintptr_t rMmap  = resolveRemote(pid, "libc.so", "libc.so", "mmap");
    uintptr_t rDlopen = resolveRemote(pid, "linker64", "linker64", "dlopen");
    uintptr_t rDlsym  = resolveRemote(pid, "linker64", "linker64", "dlsym");
    if (!rMmap || !rDlopen || !rDlsym) {
        std::fprintf(stderr,
                     "symbol resolution failed (mmap=%lx dlopen=%lx dlsym=%lx)\n",
                     (unsigned long)rMmap, (unsigned long)rDlopen,
                     (unsigned long)rDlsym);
        return 3;
    }

    if (ptrace(PTRACE_ATTACH, pid, 0, 0) != 0) {
        std::perror("PTRACE_ATTACH (need root / CAP_SYS_PTRACE)");
        return 4;
    }
    int status = 0;
    waitpid(pid, &status, 0);

    if (ptraceGetRegs(pid, g_saved) != 0) {
        std::perror("PTRACE_GETREGSET");
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return 5;
    }

    // Reserve one page in the target for strings + scratch.
    uintptr_t mmapArgs[6] = {0, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC,
                             MAP_PRIVATE | MAP_ANONYMOUS, (uintptr_t)-1, 0};
    uintptr_t remoteMem = 0;
    remoteCall(pid, rMmap, mmapArgs, 6, &remoteMem);
    if (!remoteMem || remoteMem == (uintptr_t)-1) {
        std::fprintf(stderr, "remote mmap failed\n");
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return 6;
    }

    uintptr_t strSlot = remoteMem;
    uintptr_t symSlot = remoteMem + 0x400;
    if (!writeRemote(pid, strSlot, libPath, std::strlen(libPath) + 1)) {
        std::fprintf(stderr, "write path failed\n");
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return 7;
    }

    uintptr_t handle = 0;
    uintptr_t dlArgs[2] = {strSlot, RTLD_NOW};
    remoteCall(pid, rDlopen, dlArgs, 2, &handle);
    if (!handle) {
        std::fprintf(stderr, "remote dlopen failed\n");
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return 8;
    }

    const char* entry = "robx_init";
    writeRemote(pid, symSlot, entry, std::strlen(entry) + 1);
    uintptr_t initFn = 0;
    uintptr_t dsArgs[2] = {handle, symSlot};
    remoteCall(pid, rDlsym, dsArgs, 2, &initFn);
    if (!initFn) {
        std::fprintf(stderr, "remote dlsym(robx_init) failed\n");
        ptrace(PTRACE_DETACH, pid, 0, 0);
        return 9;
    }

    remoteCall(pid, initFn, nullptr, 0, nullptr);

    // Restore the stopped thread exactly as we found it.
    ptraceSetRegs(pid, g_saved);
    ptrace(PTRACE_DETACH, pid, 0, 0);

    std::printf("injected %s into pid %d\n", libPath, pid);
    return 0;
}
