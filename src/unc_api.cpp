#include "unc_api.h"
#include "executor.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <lua.h>
#include <lualib.h>
#include <luacode.h>

namespace fs = std::filesystem;

// Implemented in loader.cpp (JNI-backed).
extern "C" bool robx_set_clipboard(const char* text);
extern "C" bool robx_http_request(const char* url, const char* method,
                                  const char* body, std::string* out,
                                  long* statusCode);

namespace robx {
namespace {

Executor* g_exec = nullptr;
std::string g_namecall = "namecall";

// ---- path sandbox ---------------------------------------------------------

bool safePath(const std::string& in, std::string& out) {
    const std::string& root = g_exec ? g_exec->workspace() : std::string();
    if (root.empty()) return false;
    fs::path p = fs::absolute(fs::path(root) / in);
    fs::path canonicalRoot = fs::weakly_canonical(root);
    fs::path canonicalOut = fs::weakly_canonical(p);
    auto r = canonicalRoot.string();
    auto o = canonicalOut.string();
    if (o.size() < r.size() || o.compare(0, r.size(), r) != 0) return false;
    out = o;
    return true;
}

// ---- misc helpers ---------------------------------------------------------

int l_error(lua_State* L, const char* msg) {
    luaL_error(L, "%s", msg);
    return 0; // luaL_error does not return
}

std::string httpRequest(const std::string& url, const std::string& body,
                        const std::string& method, long& code) {
    std::string response;
    code = -1;
    if (!robx_http_request(url.c_str(), method.c_str(), body.c_str(),
                           &response, &code)) {
        return response.empty() ? std::string("http request failed") : response;
    }
    return response;
}

// ---- reference-replacement hook (used by hookfunction) --------------------

bool replaceRefs(lua_State* L, int targetIdx, int replIdx, int depth) {
    if (depth > 12) return false;
    bool changed = false;

    lua_pushnil(L);
    while (lua_next(L, -2) != 0) {
        // key at -2, value at -1
        if (lua_rawequal(L, -1, targetIdx)) {
            lua_pop(L, 1);
            lua_pushvalue(L, replIdx);
            lua_pushvalue(L, -3);       // key
            lua_pushvalue(L, -2);       // value (replacement)
            lua_rawset(L, -5);
            changed = true;
            // re-push key for next iteration
            lua_pop(L, 1);
            lua_pushvalue(L, -1);
        } else {
            if (lua_istable(L, -1)) {
                lua_pushvalue(L, -1);
                if (replaceRefs(L, targetIdx, replIdx, depth + 1)) changed = true;
            }
            lua_pop(L, 1);
        }
    }
    return changed;
}

bool hookInTable(lua_State* L, int tableIdx, int targetIdx, int replIdx) {
    // Normalize to absolute index for the table.
    if (tableIdx < 0) tableIdx = lua_gettop(L) + tableIdx + 1;
    lua_pushvalue(L, tableIdx);
    bool changed = replaceRefs(L, targetIdx, replIdx, 0);
    lua_pop(L, 1);
    return changed;
}

// ---- C: file API ----------------------------------------------------------

int f_readfile(lua_State* L) {
    std::string path, full;
    path = luaL_checkstring(L, 1);
    if (!safePath(path, full)) return l_error(L, "readfile: path escapes workspace");
    std::ifstream f(full, std::ios::binary);
    if (!f) return l_error(L, "readfile: cannot open");
    std::stringstream ss;
    ss << f.rdbuf();
    lua_pushlstring(L, ss.str().data(), ss.str().size());
    return 1;
}

int f_writefile(lua_State* L) {
    std::string path, full;
    path = luaL_checkstring(L, 1);
    size_t len = 0;
    const char* data = luaL_checklstring(L, 2, &len);
    if (!safePath(path, full)) return l_error(L, "writefile: path escapes workspace");
    std::ofstream f(full, std::ios::binary | std::ios::trunc);
    if (!f) return l_error(L, "writefile: cannot open");
    f.write(data, (std::streamsize)len);
    return 0;
}

int f_appendfile(lua_State* L) {
    std::string path, full;
    path = luaL_checkstring(L, 1);
    size_t len = 0;
    const char* data = luaL_checklstring(L, 2, &len);
    if (!safePath(path, full)) return l_error(L, "appendfile: path escapes workspace");
    std::ofstream f(full, std::ios::binary | std::ios::app);
    if (!f) return l_error(L, "appendfile: cannot open");
    f.write(data, (std::streamsize)len);
    return 0;
}

int f_isfile(lua_State* L) {
    std::string full;
    lua_pushboolean(L, safePath(luaL_checkstring(L, 1), full) &&
                           fs::is_regular_file(full));
    return 1;
}

int f_isfolder(lua_State* L) {
    std::string full;
    lua_pushboolean(L, safePath(luaL_checkstring(L, 1), full) &&
                           fs::is_directory(full));
    return 1;
}

int f_makefolder(lua_State* L) {
    std::string full;
    if (!safePath(luaL_checkstring(L, 1), full)) return l_error(L, "makefolder: invalid");
    std::error_code ec;
    fs::create_directories(full, ec);
    if (ec) return l_error(L, "makefolder: failed");
    return 0;
}

int f_delfile(lua_State* L) {
    std::string full;
    if (!safePath(luaL_checkstring(L, 1), full)) return l_error(L, "delfile: invalid");
    std::error_code ec;
    fs::remove_all(full, ec);
    if (ec) return l_error(L, "delfile: failed");
    return 0;
}

int f_listfiles(lua_State* L) {
    std::string full;
    if (!safePath(luaL_checkstring(L, 1), full)) return l_error(L, "listfiles: invalid");
    lua_newtable(L);
    int i = 1;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(full, ec)) {
        std::string name = e.path().filename().string();
        lua_pushlstring(L, name.data(), name.size());
        lua_rawseti(L, -2, i++);
    }
    return 1;
}

// ---- C: environment / introspection --------------------------------------

int f_getgenv(lua_State* L) {
    if (g_exec) g_exec->pushGlobalEnv();
    else lua_newtable(L);
    return 1;
}

int f_getrenv(lua_State* L) {
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    return 1;
}

int f_getreg(lua_State* L) {
    lua_getglobal(L, "debug");
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "getregistry");
        if (lua_isfunction(L, -1)) {
            lua_pcall(L, 0, 1, 0);
            return 1;
        }
    }
    lua_newtable(L);
    return 1;
}

int collectGc(lua_State* L, int idx, lua_State* out, int depth) {
    if (depth > 8 || lua_gettop(out) > 100000) return 0;
    if (lua_istable(L, idx)) {
        // push into out
        lua_pushvalue(L, idx);
        int n = lua_objlen(out, -1);
        lua_rawseti(out, -2, n + 1);

        lua_pushnil(L);
        while (lua_next(L, idx) != 0) {
            if (lua_istable(L, -1) || lua_isfunction(L, -1)) {
                // recurse into values only
                if (lua_istable(L, -1)) collectGc(L, lua_gettop(L), out, depth + 1);
            }
            lua_pop(L, 1);
        }
    }
    return 0;
}

int f_getgc(lua_State* L) {
    lua_newtable(L);
    lua_getglobal(L, "debug");
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "getregistry");
        if (lua_isfunction(L, -1)) {
            lua_pcall(L, 0, 1, 0);
            if (lua_istable(L, -1)) collectGc(L, lua_gettop(L), L, 0);
            lua_pop(L, 1);
        } else lua_pop(L, 1);
    } else lua_pop(L, 1);
    lua_pop(L, 1);
    return 1;
}

int f_getinstances(lua_State* L) { lua_newtable(L); return 1; }
int f_getnilinstances(lua_State* L) { lua_newtable(L); return 1; }
int f_getscripts(lua_State* L) { lua_newtable(L); return 1; }
int f_getloadedmodules(lua_State* L) { lua_newtable(L); return 1; }
int f_getconnections(lua_State* L) { lua_newtable(L); return 1; }

int f_getrawmetatable(lua_State* L) {
    if (!lua_getmetatable(L, 1)) return 0;
    return 1;
}

int f_setreadonly(lua_State* L) {
    lua_setreadonly(L, 1, lua_toboolean(L, 2));
    return 0;
}

int f_isreadonly(lua_State* L) {
    lua_pushboolean(L, lua_getreadonly(L, 1));
    return 1;
}

int f_makewriteable(lua_State* L) {
    lua_setreadonly(L, 1, false);
    return 0;
}

int f_checkcaller(lua_State* L) {
    lua_pushboolean(L, false);
    return 1;
}

int f_islclosure(lua_State* L) {
    lua_pushboolean(L, lua_isfunction(L, 1) && !lua_iscfunction(L, 1));
    return 1;
}

int f_iscclosure(lua_State* L) {
    lua_pushboolean(L, lua_iscfunction(L, 1));
    return 1;
}

int f_isexecutorclosure(lua_State* L) {
    // Every closure defined inside this VM is executor-owned.
    lua_pushboolean(L, lua_isfunction(L, 1));
    return 1;
}

int f_getnamecallmethod(lua_State* L) {
    lua_pushlstring(L, g_namecall.data(), g_namecall.size());
    return 1;
}

int f_setnamecallmethod(lua_State* L) {
    if (lua_gettop(L) >= 1) g_namecall = luaL_checkstring(L, 1);
    return 0;
}

int f_identify(lua_State* L) {
    lua_pushstring(L, "robx");
    return 1;
}

// ---- C: hooking -----------------------------------------------------------

int f_hookfunction(lua_State* L) {
    if (!lua_isfunction(L, 1) || !lua_isfunction(L, 2))
        return l_error(L, "hookfunction: expected two functions");
    lua_pushvalue(L, 1); // return the original

    // Replace references in the global table and the sandbox env.
    lua_pushboolean(L, false);
    lua_getglobal(L, "_G");
    if (lua_istable(L, -1)) {
        lua_pushvalue(L, -1);
        if (hookInTable(L, lua_gettop(L), 1, 2)) lua_pushboolean(L, true);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    if (g_exec) {
        g_exec->pushGlobalEnv();
        if (hookInTable(L, lua_gettop(L), 1, 2)) lua_pushboolean(L, true);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return 1;
}

int f_hookmetamethod(lua_State* L) {
    const char* mm = luaL_checkstring(L, 2);
    if (!lua_isfunction(L, 3)) return l_error(L, "hookmetamethod: expected function");
    if (!lua_getmetatable(L, 1)) return l_error(L, "hookmetamethod: no metatable");

    lua_getfield(L, -1, mm);
    lua_pushvalue(L, -2);
    lua_pushstring(L, mm);
    lua_pushvalue(L, 3);
    lua_rawset(L, -4);
    return 2; // [original, metatable]
}

int f_getscriptbytecode(lua_State* L) {
    lua_pushstring(L, "");
    return 1;
}

int f_getscripthash(lua_State* L) {
    lua_pushstring(L, "");
    return 1;
}

int f_decompile(lua_State* L) {
    (void)L;
    return l_error(L, "decompile: not available in this build");
}

// ---- C: closures ----------------------------------------------------------

int cclosureDispatch(lua_State* L) {
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_pcall(L, lua_gettop(L) - 1, LUA_MULTRET, 0);
    return lua_gettop(L);
}

int f_newcclosure(lua_State* L) {
    if (!lua_isfunction(L, 1)) return l_error(L, "newcclosure: expected function");
    lua_pushvalue(L, 1);
    lua_pushcclosurek(L, cclosureDispatch, "robx_cclosure", 1, nullptr);
    return 1;
}

// ---- C: loadstring --------------------------------------------------------

int f_loadstring(lua_State* L) {
    size_t len = 0;
    const char* src = luaL_checklstring(L, 1, &len);
    lua_CompileOptions opt{};
    opt.optimizationLevel = 1;
    size_t bcSize = 0;
    char* bc = luau_compile(src, len, &opt, &bcSize);
    if (!bc) return l_error(L, "loadstring: compile failed");
    int st = luau_load(L, "=loadstring", bc, bcSize, 0);
    std::free(bc);
    if (st != 0) {
        const char* e = lua_tostring(L, -1);
        lua_pushnil(L);
        lua_pushstring(L, e ? e : "compile error");
        return 2;
    }
    return 1;
}

// ---- C: getcustomasset ----------------------------------------------------

int f_getcustomasset(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    lua_pushfstring(L, "rbxasset://%s", p);
    return 1;
}

// ---- C: hint UI -----------------------------------------------------------

int f_gethui(lua_State* L) { lua_newtable(L); return 1; }
int f_protectgui(lua_State* L) { (void)L; return 0; }

// ---- C: clipboard ---------------------------------------------------------

int f_setclipboard(lua_State* L) {
    const char* text = luaL_checkstring(L, 1);
    lua_pushboolean(L, robx_set_clipboard(text));
    return 1;
}

// ---- C: http --------------------------------------------------------------

int f_http_get(lua_State* L) {
    std::string url = luaL_checkstring(L, 1);
    long code = 0;
    std::string body = httpRequest(url, "", "GET", code);
    lua_pushlstring(L, body.data(), body.size());
    return 1;
}

int f_http_post(lua_State* L) {
    std::string url = luaL_checkstring(L, 1);
    std::string data = luaL_checkstring(L, 2);
    long code = 0;
    std::string body = httpRequest(url, data, "POST", code);
    lua_pushlstring(L, body.data(), body.size());
    return 1;
}

int f_request(lua_State* L) {
    if (!lua_istable(L, 1)) return l_error(L, "request: expected table");
    lua_getfield(L, 1, "Url");
    std::string url = luaL_checkstring(L, -1);
    lua_getfield(L, 1, "Method");
    std::string method = lua_isnil(L, -1) ? "GET" : luaL_checkstring(L, -1);
    lua_getfield(L, 1, "Body");
    std::string body = lua_isnil(L, -1) ? "" : luaL_checkstring(L, -1);
    lua_settop(L, 0);

    long code = 0;
    std::string resp = httpRequest(url, body, method, code);

    lua_newtable(L);
    lua_pushinteger(L, code);
    lua_setfield(L, -2, "StatusCode");
    lua_pushlstring(L, resp.data(), resp.size());
    lua_setfield(L, -2, "Body");
    lua_pushboolean(L, code >= 200 && code < 300);
    lua_setfield(L, -2, "Success");
    return 1;
}

// ---- C: misc engine / input surface --------------------------------------

int g_fpscap = 240;

int f_setfpscap(lua_State* L) {
    g_fpscap = (int)luaL_checknumber(L, 1);
    lua_pushnumber(L, g_fpscap);
    return 1;
}

int f_getcallingscript(lua_State* L) {
    lua_pushnil(L);
    return 1;
}

int f_getsenv(lua_State* L) {
    if (g_exec) g_exec->pushGlobalEnv();
    else lua_newtable(L);
    return 1;
}

int f_null0(lua_State* L) { (void)L; return 0; }

// ---- C: base64 ------------------------------------------------------------

const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string b64encode(const std::string& in) {
    std::string out;
    size_t i = 0;
    unsigned char a3[3];
    while (i < in.size()) {
        size_t n = 0;
        for (; n < 3 && i < in.size(); ++n) a3[n] = (unsigned char)in[i++];
        unsigned v = (unsigned)a3[0] << 16;
        if (n > 1) v |= (unsigned)a3[1] << 8;
        if (n > 2) v |= (unsigned)a3[2];
        out.push_back(kB64[(v >> 18) & 0x3f]);
        out.push_back(kB64[(v >> 12) & 0x3f]);
        out.push_back(n > 1 ? kB64[(v >> 6) & 0x3f] : '=');
        out.push_back(n > 2 ? kB64[v & 0x3f] : '=');
    }
    return out;
}

std::string b64decode(const std::string& in) {
    int rev[256];
    for (int i = 0; i < 256; ++i) rev[i] = -1;
    for (int i = 0; i < 64; ++i) rev[(unsigned char)kB64[i]] = i;
    std::string out;
    int buf = 0, bits = 0;
    for (char c : in) {
        if (c == '=') break;
        int d = rev[(unsigned char)c];
        if (d < 0) continue;
        buf = (buf << 6) | d;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((char)((buf >> bits) & 0xff));
        }
    }
    return out;
}

int f_b64encode(lua_State* L) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, 1, &n);
    std::string r = b64encode(std::string(s, n));
    lua_pushlstring(L, r.data(), r.size());
    return 1;
}

int f_b64decode(lua_State* L) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, 1, &n);
    std::string r = b64decode(std::string(s, n));
    lua_pushlstring(L, r.data(), r.size());
    return 1;
}

// ---- registration ---------------------------------------------------------

struct Reg {
    const char* name;
    lua_CFunction fn;
};

const Reg kFunctions[] = {
    {"getgenv", f_getgenv},
    {"getrenv", f_getrenv},
    {"getreg", f_getreg},
    {"getgc", f_getgc},
    {"getinstances", f_getinstances},
    {"getnilinstances", f_getnilinstances},
    {"getscripts", f_getscripts},
    {"getloadedmodules", f_getloadedmodules},
    {"getconnections", f_getconnections},
    {"getrawmetatable", f_getrawmetatable},
    {"setreadonly", f_setreadonly},
    {"isreadonly", f_isreadonly},
    {"make_writeable", f_makewriteable},
    {"make_writeable_l", f_makewriteable},
    {"checkcaller", f_checkcaller},
    {"islclosure", f_islclosure},
    {"iscclosure", f_iscclosure},
    {"isexecutorclosure", f_isexecutorclosure},
    {"getnamecallmethod", f_getnamecallmethod},
    {"setnamecallmethod", f_setnamecallmethod},
    {"hookfunction", f_hookfunction},
    {"hookmetamethod", f_hookmetamethod},
    {"newcclosure", f_newcclosure},
    {"loadstring", f_loadstring},
    {"getcustomasset", f_getcustomasset},
    {"gethui", f_gethui},
    {"protectgui", f_protectgui},
    {"setclipboard", f_setclipboard},
    {"HttpGet", f_http_get},
    {"HttpGetAsync", f_http_get},
    {"HttpPost", f_http_post},
    {"HttpPostAsync", f_http_post},
    {"request", f_request},
    {"http_request", f_request},
    {"readfile", f_readfile},
    {"writefile", f_writefile},
    {"appendfile", f_appendfile},
    {"isfile", f_isfile},
    {"isfolder", f_isfolder},
    {"makefolder", f_makefolder},
    {"delfile", f_delfile},
    {"listfiles", f_listfiles},
    {"identifyexecutor", f_identify},
    {"getexecutorname", f_identify},
    {"getscriptbytecode", f_getscriptbytecode},
    {"getscripthash", f_getscripthash},
    {"decompile", f_decompile},
    {"getcallingscript", f_getcallingscript},
    {"getsenv", f_getsenv},
    {"setfpscap", f_setfpscap},
    {"mouse1click", f_null0},
    {"mouse1press", f_null0},
    {"mouse1release", f_null0},
    {"mousemoverel", f_null0},
    {"mousemoveabs", f_null0},
    {"firesignal", f_null0},
    {"fireclickdetector", f_null0},
    {"firetouchinterest", f_null0},
    {"base64_encode", f_b64encode},
    {"base64_decode", f_b64decode},
};

} // namespace

void registerUnc(lua_State* L, Executor* exec) {
    g_exec = exec;
    g_exec->pushGlobalEnv();
    for (const auto& r : kFunctions) {
        lua_pushcclosurek(L, r.fn, r.name, 0, nullptr);
        lua_setfield(L, -2, r.name);
    }
    // Also expose on the raw global table so classic scripts find them.
    for (const auto& r : kFunctions) {
        lua_pushcclosurek(L, r.fn, r.name, 0, nullptr);
        lua_setglobal(L, r.name);
    }
    lua_pop(L, 1);
}

void registerRobloxStubs(lua_State* L) {
    // Reserved for host-provided Roblox API augmentation. Kept as a stable hook
    // so the loader can register additional globals after the VM is created.
    (void)L;
}

} // namespace robx
