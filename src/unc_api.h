#pragma once

struct lua_State;

namespace robx {
class Executor;
void registerUnc(lua_State* L, Executor* exec);
void registerRobloxStubs(lua_State* L);
}
