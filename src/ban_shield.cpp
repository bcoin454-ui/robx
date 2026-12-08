// Passive anti-ban shield: identifier spoofing + telemetry host blocking.
//
// Strategy: patch the GOT entries of already-resolved libc calls inside the
// host process (arm64 uses RELA / JUMP_SLOT). Calls issued after robx_init()
// are redirected; the real libc functions stay callable via RTLD_NEXT.

#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <netdb.h>
#include <sys/mman.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#define LOG_TAG "robx-shield"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

extern char __ehdr_start; // page-align helper for our own image

namespace {

using SystemPropGet = int (*)(const char*, char*);
using GetAddrInfo = int (*)(const char*, const char*, const addrinfo*, addrinfo**);

SystemPropGet real_system_property_get = nullptr;
GetAddrInfo real_getaddrinfo = nullptr;

std::string g_spoof_serial;
std::string g_spoof_boot_serial;
std::vector<std::string> g_blocked_hosts;
std::once_flag g_blockOnce;

std::string randomHex(size_t bytes) {
    static std::mt19937_64 rng{std::random_device{}()};
    static const char* hex = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < bytes; ++i) {
        unsigned v = (unsigned)(rng() & 0xff);
        s.push_back(hex[v >> 4]);
        s.push_back(hex[v & 0xf]);
    }
    return s;
}

void loadBlocklist() {
    const char* home = std::getenv("HOME");
    std::string path = home ? std::string(home) + "/robx/blocklist.txt"
                            : "/data/local/tmp/robx/blocklist.txt";
    std::ifstream f(path);
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        g_blocked_hosts.push_back(line);
    }
    if (!g_blocked_hosts.empty())
        LOGI("telemetry blocklist loaded: %zu hosts", g_blocked_hosts.size());
}

bool hostBlocked(const char* host) {
    if (!host) return false;
    std::call_once(g_blockOnce, loadBlocklist);
    std::string h(host);
    for (const auto& b : g_blocked_hosts) {
        if (h.size() >= b.size() && h.compare(h.size() - b.size(), b.size(), b) == 0)
            return true;
    }
    return false;
}

// ---- GOT patching ---------------------------------------------------------

bool patchRela(ElfW(Addr) base, ElfW(Dyn) * dyn, const char* symbol,
               void* replacement) {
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

    // Android's dynamic section stores pre-relocated addresses; if not, fix up.
    symtab = reinterpret_cast<ElfW(Sym)*>(base + reinterpret_cast<ElfW(Addr)>(symtab));
    strtab = reinterpret_cast<const char*>(base + reinterpret_cast<ElfW(Addr)>(strtab));
    jmprel = reinterpret_cast<ElfW(Rela)*>(base + reinterpret_cast<ElfW(Addr)>(jmprel));

    size_t count = pltrelsz / sizeof(ElfW(Rela));
    bool patched = false;
    for (size_t i = 0; i < count; ++i) {
        ElfW(Rela)* rel = &jmprel[i];
        size_t symIdx = ELF64_R_SYM(rel->r_info);
        const char* name = strtab + symtab[symIdx].st_name;
        if (std::strcmp(name, symbol) != 0) continue;

        void** slot = reinterpret_cast<void**>(base + rel->r_offset);
        long pageSize = sysconf(_SC_PAGESIZE);
        uintptr_t page = reinterpret_cast<uintptr_t>(slot) & ~(uintptr_t)(pageSize - 1);
        if (mprotect(reinterpret_cast<void*>(page), (size_t)pageSize,
                     PROT_READ | PROT_WRITE) != 0)
            continue;
        __atomic_store_n(slot, replacement, __ATOMIC_RELEASE);
        __builtin___clear_cache(reinterpret_cast<char*>(slot),
                                reinterpret_cast<char*>(slot) + sizeof(void*));
        mprotect(reinterpret_cast<void*>(page), (size_t)pageSize,
                 PROT_READ);
        patched = true;
        LOGI("patched %s in %s", symbol, "loaded image");
    }
    return patched;
}

struct PatchCtx {
    const char* symbol;
    void* replacement;
    int patched;
};

int patchCallback(struct dl_phdr_info* info, size_t, void* data) {
    auto* ctx = static_cast<PatchCtx*>(data);
    ElfW(Dyn)* dyn = nullptr;
    for (int i = 0; i < info->dlpi_phnum; ++i) {
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC) {
            dyn = reinterpret_cast<ElfW(Dyn)*>(
                info->dlpi_addr + info->dlpi_phdr[i].p_vaddr);
            break;
        }
    }
    if (!dyn) return 0;
    // Symbols in the dynamic string table are runtime-relocated by ld.so for
    // the main image; for shared objects the raw base is correct.
    if (patchRela(info->dlpi_addr, dyn, ctx->symbol, ctx->replacement))
        ctx->patched++;
    return 0;
}

void hookSymbol(const char* symbol, void* replacement) {
    PatchCtx ctx{symbol, replacement, 0};
    dl_iterate_phdr(patchCallback, &ctx);
    LOGI("hookSymbol(%s): %d image(s) patched", symbol, ctx.patched);
}

// ---- replacement implementations -----------------------------------------

int hk_system_property_get(const char* name, char* value) {
    if (name && value) {
        if (std::strcmp(name, "ro.serialno") == 0 ||
            std::strcmp(name, "ro.boot.serialno") == 0) {
            size_t n = g_spoof_serial.copy(value, g_spoof_serial.size());
            value[n] = '\0';
            return (int)n;
        }
        if (std::strcmp(name, "ro.build.fingerprint") == 0) {
            // Leave fingerprint alone: changing it breaks device attestation
            // paths the game uses for legitimate graphics/feature selection.
        }
    }
    if (!real_system_property_get)
        real_system_property_get =
            reinterpret_cast<SystemPropGet>(dlsym(RTLD_NEXT, "__system_property_get"));
    if (!real_system_property_get) {
        if (value) value[0] = '\0';
        return 0;
    }
    return real_system_property_get(name, value);
}

int hk_getaddrinfo(const char* node, const char* service,
                   const addrinfo* hints, addrinfo** res) {
    if (hostBlocked(node)) {
        LOGI("blocked telemetry host: %s", node);
        return EAI_NONAME;
    }
    if (!real_getaddrinfo)
        real_getaddrinfo =
            reinterpret_cast<GetAddrInfo>(dlsym(RTLD_NEXT, "getaddrinfo"));
    if (!real_getaddrinfo) return EAI_FAIL;
    return real_getaddrinfo(node, service, hints, res);
}

} // namespace

extern "C" void robx_install_shield() {
    g_spoof_serial = randomHex(8);
    g_spoof_boot_serial = randomHex(8);

    // Resolve the real symbols before patching so recursion cannot occur.
    real_system_property_get =
        reinterpret_cast<SystemPropGet>(dlsym(RTLD_NEXT, "__system_property_get"));
    real_getaddrinfo = reinterpret_cast<GetAddrInfo>(dlsym(RTLD_NEXT, "getaddrinfo"));

    hookSymbol("__system_property_get",
               reinterpret_cast<void*>(&hk_system_property_get));
    hookSymbol("getaddrinfo", reinterpret_cast<void*>(&hk_getaddrinfo));

    LOGI("shield active, serial=%s", g_spoof_serial.c_str());
}
