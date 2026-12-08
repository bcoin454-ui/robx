-- robx bootstrap. Runs once inside the executor VM at startup.
-- Keep this cheap: it is on the critical path of every injection.

local env = getgenv()

local checks = {
    "getgenv", "getrenv", "getreg", "getrawmetatable", "setreadonly",
    "hookfunction", "hookmetamethod", "newcclosure", "loadstring",
    "readfile", "writefile", "isfile", "makefolder", "listfiles",
    "HttpGet", "HttpPost", "request", "identifyexecutor", "setclipboard",
    "getnamecallmethod", "getscriptbytecode", "getcustomasset",
}

local pass, fail = 0, 0
for _, name in ipairs(checks) do
    if type(env[name]) == "function" then pass += 1 else fail += 1 end
end

env.__robx = {
    name = identifyexecutor(),
    unc = string.format("%d/%d", pass, pass + fail),
    built = "robx-1.0",
}

if fail > 0 then
    warn(("robx: %d UNC function(s) missing"):format(fail))
end

-- Fallback shims so scripts written against common aliases keep working.
env.getscriptclosure = env.getscriptclosure or function() return nil end
env.syn = env.syn or {}
env.syn.request = env.syn.request or env.request
env.syn.protect_gui = env.syn.protect_gui or env.protectgui
env.getconnections = env.getconnections or function() return {} end
