#include "executor.h"
#include "unc_api.h"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include <lua.h>
#include <lualib.h>
#include <luacode.h>

namespace fs = std::filesystem;

// Defined in unc_api.cpp
namespace robx {
void registerUnc(lua_State* L, Executor* exec);
void registerRobloxStubs(lua_State* L);
}

namespace robx {

Executor::~Executor() {
    if (L_) {
        if (envRef_ >= 0) {
            lua_unref(L_, envRef_);
            envRef_ = -1;
        }
        lua_close(L_);
        L_ = nullptr;
    }
}

bool Executor::initialize() {
    L_ = luaL_newstate();
    if (!L_) return false;

    luaL_openlibs(L_);

    // Workspace: /data/data/<pkg>/files/robx — writable, survives restarts.
    if (const char* home = std::getenv("HOME")) {
        workspace_ = std::string(home) + "/robx";
    } else {
        workspace_ = "/data/local/tmp/robx";
    }
    std::error_code ec;
    fs::create_directories(workspace_, ec);
    if (ec) workspace_.clear();

    createEnvironment();
    installGlobals();

    registerUnc(L_, this);
    registerRobloxStubs(L_);

    // Strip dangerous-but-useless globals from scripts' view.
    lua_pushnil(L_);
    lua_setglobal(L_, "dofile");
    lua_pushnil(L_);
    lua_setglobal(L_, "loadfile");

    return true;
}

void Executor::createEnvironment() {
    lua_newtable(L_);

    // env.__index = env so reads of missing keys fall through cleanly.
    lua_pushvalue(L_, -1);
    lua_setfield(L_, -2, "__index");

    // Seed the shared env with the sandbox globals the game exposes.
    const char* passthrough[] = {
        "game", "workspace", "script", "shared", "Instance", "Vector3",
        "Vector2", "CFrame", "Color3", "BrickColor", "UDim", "UDim2",
        "Ray", "Region3", "Rect", "NumberRange", "NumberSequence",
        "ColorSequence", "TweenInfo", "Enum", "task", "typeof", "tick",
        "time", "warn", "print", "pairs", "ipairs", "next", "select",
        "tostring", "tonumber", "unpack", "os", "math", "string", "table",
        "bit32", "coroutine", "utf8", "debug", "require",
    };
    for (const char* name : passthrough) {
        lua_getglobal(L_, name);
        if (!lua_isnil(L_, -1)) lua_setfield(L_, -3, name);
        else lua_pop(L_, 1);
    }

    // getgenv() points at the same table, so identity is stable.
    lua_pushvalue(L_, -1);
    lua_setglobal(L_, "_ROBX_ENV");

    envRef_ = lua_ref(L_, -1);
    lua_pop(L_, 1);
}

void Executor::installGlobals() {
    // No-op hook point: register process-wide globals here if the game's own
    // globals are reachable via a shared address space in future builds.
}

int Executor::pushGlobalEnv() {
    if (envRef_ < 0) {
        lua_newtable(L_);
        return 1;
    }
    lua_getref(L_, envRef_);
    return 1;
}

bool Executor::run(const std::string& source, std::string& outError) {
    if (!L_) {
        outError = "executor not initialized";
        return false;
    }

    lua_CompileOptions options{};
    options.optimizationLevel = 1;
    options.debugLevel = 1;

    size_t bytecodeSize = 0;
    char* bytecode = luau_compile(source.data(), source.size(), &options, &bytecodeSize);
    if (!bytecode) {
        outError = "compiler out of memory";
        return false;
    }

    int loadStatus = luau_load(L_, "=robx", bytecode, bytecodeSize, 0);
    std::free(bytecode);
    if (loadStatus != 0) {
        const char* msg = lua_tostring(L_, -1);
        outError = msg ? msg : "compile error";
        lua_pop(L_, 1);
        return false;
    }

    // Run with the shared env as _ENV so scripts see the same globals.
    lua_getref(L_, envRef_);
    lua_setupvalue(L_, -2, 1);

    int status = lua_pcall(L_, 0, 0, 0);
    if (status != 0) {
        const char* msg = lua_tostring(L_, -1);
        outError = msg ? msg : "runtime error";
        lua_pop(L_, 1);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------

void* getCFunction(lua_State* L, int idx) {
    if (!lua_iscfunction(L, idx)) return nullptr;
    return reinterpret_cast<void*>(
        reinterpret_cast<uintptr_t>(lua_tocfunction(L, idx)));
}

bool swapUpvalue(lua_State* L, int funcIdx, int upvalueIdx, int valueIdx) {
    const char* name = lua_getupvalue(L, funcIdx, upvalueIdx);
    if (!name) return false;
    lua_pushvalue(L, valueIdx);
    auto written = lua_setupvalue(L, funcIdx, upvalueIdx);
    return !!written;
}

} // namespace robx
