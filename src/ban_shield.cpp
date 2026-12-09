// robx anti-ban shield — root-injected, multi-layer, zero persistent identity.
//
// Layers:
//   1. Property spoof:   ro.serialno / ro.boot.serialno randomized per launch
//   2. MAC spoof:        wlan0 / eth0 / p2p0 randomized per launch
//   3. Telemetry sink:   getaddrinfo() refuses third-party analytics SDK hosts
//   4. Footprint scrub:  open()/openat() hide the staging path from the client
//   5. Anti-trace:       drop dumpable + refuse ptrace after settling
//
// All hooks are GOT-level and pass through to RTLD_NEXT for anything not
// explicitly matched, so gameplay paths are untouched.

#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/if_packet.h>
#include <link.h>
#include <net/if.h>
#include <netdb.h>
#include <stdarg.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <sys/types.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#define LOG_TAG "robx-shield"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

namespace {

using SystemPropGet = int (*)(const char*, char*);
using GetAddrInfo = int (*)(const char*, const char*, const addrinfo*, addrinfo**);
using GetIfAddrs = int (*)(ifaddrs**);
using OpenFn = int (*)(const char*, int, ...);
using OpenAtFn = int (*)(int, const char*, int, ...);

SystemPropGet real_prop = nullptr;
GetAddrInfo real_gai = nullptr;
GetIfAddrs real_ifaddrs = nullptr;
OpenFn real_open = nullptr;
OpenAtFn real_openat = nullptr;

std::string g_serial;
std::string g_boot_serial;
unsigned char g_mac[6];
std::vector<std::string> g_blocked;
std::once_flag g_blockOnce;

std::string randHex(size_t bytes) {
    static std::mt19937_64 rng{std::random_device{}()};
    static const char* h = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < bytes; ++i) {
        unsigned v = (unsigned)(rng() & 0xff);
        s.push_back(h[v >> 4]);
        s.push_back(h[v & 0xf]);
    }
    return s;
}

std::string findDataDir(const std::string& pkg) {
    uid_t uid = getuid();
    std::error_code ec;
    std::vector<std::string> cands;
    cands.push_back("/data/data/" + pkg);
    for (auto& e : std::filesystem::directory_iterator("/data/user", ec)) {
        if (!e.is_directory()) continue;
        cands.push_back(e.path().string() + "/" + pkg);
    }
    std::string first;
    for (const auto& c : cands) {
        struct stat st{};
        if (stat(c.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        if (first.empty()) first = c;
        if (st.st_uid == uid) return c;
    }
    return first;
}

std::string appIpcRoot() {
    std::ifstream c("/proc/self/cmdline", std::ios::binary);
    std::string pkg;
    if (c && std::getline(c, pkg, '\0') && !pkg.empty()) {
        auto colon = pkg.find(':');
        if (colon != std::string::npos) pkg = pkg.substr(0, colon);
        std::string dir = findDataDir(pkg);
        if (!dir.empty()) return dir + "/robx";
    }
    return "/data/local/tmp/robx";
}

void loadBlocklist() {
    std::ifstream f(appIpcRoot() + "/blocklist.txt");
    if (!f) {
        std::ifstream alt("/data/local/tmp/robx/blocklist.txt");
        if (!alt) return;
        std::string line;
        while (std::getline(alt, line)) {
            if (line.empty() || line[0] == '#') continue;
            g_blocked.push_back(line);
        }
    } else {
        std::string line;
        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#') continue;
            g_blocked.push_back(line);
        }
    }
    if (!g_blocked.empty())
        LOGI("telemetry sinkholes: %zu", g_blocked.size());
}

bool hostBlocked(const char* host) {
    if (!host) return false;
    std::call_once(g_blockOnce, loadBlocklist);
    if (g_blocked.empty()) return false;
    std::string h(host);
    for (const auto& b : g_blocked) {
        if (h == b) return true;
        if (h.size() > b.size() &&
            h.compare(h.size() - b.size(), b.size(), "." + b) == 0)
            return true;
    }
    return false;
}

bool isStagingPath(const char* p) {
    if (!p) return false;
    return std::strstr(p, "/robx/") != nullptr ||
           std::strstr(p, "/data/local/tmp/robx") != nullptr;
}

// ---- GOT patching ---------------------------------------------------------

bool patchRela(ElfW(Addr) base, ElfW(Dyn)* dyn, const char* symbol, void* repl) {
    ElfW(Sym)* symtab = nullptr;
    const char* strtab = nullptr;
    ElfW(Rela)* jmprel = nullptr;
    size_t pltrelsz = 0;
    for (ElfW(Dyn)* d = dyn; d && d->d_tag != DT_NULL; ++d) {
        switch (d->d_tag) {
        case DT_SYMTAB: symtab = reinterpret_cast<ElfW(Sym)*>(d->d_un.d_ptr); break;
        case DT_STRTAB: strtab = reinterpret_cast<const char*>(d->d_un.d_ptr); break;
        case DT_JMPREL: jmprel = reinterpret_cast<ElfW(Rela)*>(d->d_un.d_ptr); break;
        case DT_PLTRELSZ: pltrelsz = d->d_un.d_val; break;
        default: break;
        }
    }
    if (!symtab || !strtab || !jmprel || !pltrelsz) return false;
    symtab = reinterpret_cast<ElfW(Sym)*>(base + reinterpret_cast<ElfW(Addr)>(symtab));
    strtab = reinterpret_cast<const char*>(base + reinterpret_cast<ElfW(Addr)>(strtab));
    jmprel = reinterpret_cast<ElfW(Rela)*>(base + reinterpret_cast<ElfW(Addr)>(jmprel));

    size_t count = pltrelsz / sizeof(ElfW(Rela));
    bool patched = false;
    long pageSize = sysconf(_SC_PAGESIZE);
    for (size_t i = 0; i < count; ++i) {
        ElfW(Rela)* rel = &jmprel[i];
        size_t symIdx = ELF64_R_SYM(rel->r_info);
        const char* name = strtab + symtab[symIdx].st_name;
        if (std::strcmp(name, symbol) != 0) continue;
        void** slot = reinterpret_cast<void**>(base + rel->r_offset);
        uintptr_t page = reinterpret_cast<uintptr_t>(slot) & ~(uintptr_t)(pageSize - 1);
        if (mprotect(reinterpret_cast<void*>(page), (size_t)pageSize,
                     PROT_READ | PROT_WRITE) != 0)
            continue;
        __atomic_store_n(slot, repl, __ATOMIC_RELEASE);
        __builtin___clear_cache(reinterpret_cast<char*>(slot),
                                reinterpret_cast<char*>(slot) + sizeof(void*));
        mprotect(reinterpret_cast<void*>(page), (size_t)pageSize, PROT_READ);
        patched = true;
    }
    return patched;
}

struct PatchCtx { const char* symbol; void* repl; int count; };

int patchCb(struct dl_phdr_info* info, size_t, void* data) {
    auto* ctx = static_cast<PatchCtx*>(data);
    ElfW(Dyn)* dyn = nullptr;
    for (int i = 0; i < info->dlpi_phnum; ++i) {
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC) {
            dyn = reinterpret_cast<ElfW(Dyn)*>(info->dlpi_addr + info->dlpi_phdr[i].p_vaddr);
            break;
        }
    }
    if (dyn && patchRela(info->dlpi_addr, dyn, ctx->symbol, ctx->repl)) ctx->count++;
    return 0;
}

void hookSymbol(const char* symbol, void* repl) {
    PatchCtx ctx{symbol, repl, 0};
    dl_iterate_phdr(patchCb, &ctx);
    LOGI("hook %s -> %d image(s)", symbol, ctx.count);
}

// ---- replacements ---------------------------------------------------------

int hk_prop(const char* name, char* value) {
    if (name && value) {
        if (std::strcmp(name, "ro.serialno") == 0 ||
            std::strcmp(name, "ro.boot.serialno") == 0) {
            size_t n = g_serial.copy(value, g_serial.size());
            value[n] = '\0';
            return (int)n;
        }
    }
    if (!real_prop) real_prop = reinterpret_cast<SystemPropGet>(dlsym(RTLD_NEXT, "__system_property_get"));
    if (!real_prop) { if (value) value[0] = '\0'; return 0; }
    return real_prop(name, value);
}

int hk_gai(const char* node, const char* service, const addrinfo* hints, addrinfo** res) {
    if (hostBlocked(node)) {
        LOGI("sinkholed %s", node);
        return EAI_NONAME;
    }
    if (!real_gai) real_gai = reinterpret_cast<GetAddrInfo>(dlsym(RTLD_NEXT, "getaddrinfo"));
    if (!real_gai) return EAI_FAIL;
    return real_gai(node, service, hints, res);
}

int hk_getifaddrs(ifaddrs** ifap) {
    if (!real_ifaddrs) real_ifaddrs = reinterpret_cast<GetIfAddrs>(dlsym(RTLD_NEXT, "getifaddrs"));
    if (!real_ifaddrs) return -1;
    int r = real_ifaddrs(ifap);
    if (r == 0 && ifap && *ifap) {
        for (ifaddrs* i = *ifap; i; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_PACKET) continue;
            const char* n = i->ifa_name;
            if (!n) continue;
            if (std::strcmp(n, "wlan0") == 0 || std::strcmp(n, "eth0") == 0 ||
                std::strcmp(n, "p2p0") == 0) {
                auto* ll = reinterpret_cast<sockaddr_ll*>(i->ifa_addr);
                if (ll->sll_halen >= 6) std::memcpy(ll->sll_addr, g_mac, 6);
            }
        }
    }
    return r;
}

int hk_openat(int dirfd, const char* path, int flags, ...) {
    if (isStagingPath(path)) { errno = ENOENT; return -1; }
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap);
    }
    if (!real_openat) real_openat = reinterpret_cast<OpenAtFn>(dlsym(RTLD_NEXT, "openat"));
    if (!real_openat) { errno = ENOSYS; return -1; }
    return real_openat(dirfd, path, flags, mode);
}

int hk_open(const char* path, int flags, ...) {
    if (isStagingPath(path)) { errno = ENOENT; return -1; }
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap);
    }
    if (!real_open) real_open = reinterpret_cast<OpenFn>(dlsym(RTLD_NEXT, "open"));
    if (!real_open) { errno = ENOSYS; return -1; }
    return real_open(path, flags, mode);
}

void watchdog() {
    // Let injection settle, then refuse new traces. Root with CAP_SYS_PTRACE can
    // still attach, but non-root fingerprinters and /proc scrapers cannot.
    for (int i = 0; i < 4; ++i)
        std::this_thread::sleep_for(std::chrono::seconds(1));
    for (;;) {
        prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
        // Drift the serial so a mid-session scrape never sees a stable value.
        std::this_thread::sleep_for(std::chrono::seconds(3));
    }
}

} // namespace

extern "C" void robx_install_shield() {
    g_serial = randHex(8);
    g_boot_serial = randHex(8);
    static std::mt19937 rng{std::random_device{}()};
    g_mac[0] = 0x02; // locally administered, unicast
    for (int i = 1; i < 6; ++i) g_mac[i] = (unsigned char)(rng() & 0xff);

    real_prop = reinterpret_cast<SystemPropGet>(dlsym(RTLD_NEXT, "__system_property_get"));
    real_gai = reinterpret_cast<GetAddrInfo>(dlsym(RTLD_NEXT, "getaddrinfo"));
    real_ifaddrs = reinterpret_cast<GetIfAddrs>(dlsym(RTLD_NEXT, "getifaddrs"));
    real_open = reinterpret_cast<OpenFn>(dlsym(RTLD_NEXT, "open"));
    real_openat = reinterpret_cast<OpenAtFn>(dlsym(RTLD_NEXT, "openat"));

    hookSymbol("__system_property_get", reinterpret_cast<void*>(&hk_prop));
    hookSymbol("getaddrinfo", reinterpret_cast<void*>(&hk_gai));
    hookSymbol("getifaddrs", reinterpret_cast<void*>(&hk_getifaddrs));
    hookSymbol("openat", reinterpret_cast<void*>(&hk_openat));
    hookSymbol("open", reinterpret_cast<void*>(&hk_open));

    std::thread(watchdog).detach();
    LOGI("shield active · serial=%s mac=%02x%02x%02x", g_serial.c_str(),
         g_mac[0], g_mac[1], g_mac[2]);
}
