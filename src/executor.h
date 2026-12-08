#pragma once

#include <string>

struct lua_State;

namespace robx {

// Owns a single Luau VM that mirrors the game's Roblox environment as closely
// as the shared globals allow. One Executor per injected process.
class Executor {
public:
    Executor() = default;
    ~Executor();

    Executor(const Executor&) = delete;
    Executor& operator=(const Executor&) = delete;

    // Builds the sandbox, registers UNC + Roblox API. Returns false only if the
    // VM itself could not be created (OOM). Everything else is non-fatal.
    bool initialize();

    // Compiles and runs `source` at optimization level 1. On failure writes a
    // human-readable traceback into `outError` and returns false. The VM stays
    // usable after an error (state is durable).
    bool run(const std::string& source, std::string& outError);

    // Shared env table returned by getgenv(). Created once in initialize().
    int pushGlobalEnv();

    lua_State* state() const { return L_; }

    // Absolute workspace root used by readfile/writefile/listfiles. Created if
    // missing. Empty string disables the filesystem API (fails closed).
    const std::string& workspace() const { return workspace_; }

private:
    void installGlobals();
    void createEnvironment();
    lua_State* L_ = nullptr;
    int envRef_ = -1;
    std::string workspace_;
};

// Helpers shared with unc_api.cpp --------------------------------------------

// Raises a Lua error if `idx` is not a function. Returns the C closure to detour.
void* getCFunction(lua_State* L, int idx);

// Copies the first upvalue of the closure at `idx` (used by hookfunction).
bool swapUpvalue(lua_State* L, int funcIdx, int upvalueIdx, int valueIdx);

} // namespace robx
