package com.robx.executor

data class HubScript(val title: String, val desc: String, val code: String)

object Hub {
    val scripts = listOf(
        HubScript(
            "Hello", "verify the VM",
            "print('hello from robx', identifyexecutor())"
        ),
        HubScript(
            "Unc report", "count what's exposed",
            "local env=getgenv(); local p,f=0,0\n" +
                "for _,k in ipairs({'getgenv','getrenv','getreg','getgc','getrawmetatable','setreadonly','hookfunction','hookmetamethod','newcclosure','loadstring','request','HttpGet','readfile','writefile','isfile','listfiles','getconnections','firesignal','setclipboard','identifyexecutor'}) do\n" +
                "  if type(env[k])=='function' then p+=1 else f+=1 end end\n" +
                "print(('UNC %d/%d'):format(p,p+f))"
        ),
        HubScript(
            "FPS cap", "lift frame limit",
            "pcall(function() setfpscap(240); print('fps 240') end)"
        ),
        HubScript(
            "Walk speed", "set local walkspeed",
            "local lp=game:GetService('Players').LocalPlayer\n" +
                "local ch=lp and lp.Character\n" +
                "local hum=ch and ch:FindFirstChildOfClass('Humanoid')\n" +
                "if hum then hum.WalkSpeed=64; print('walkspeed 64') else warn('no character') end"
        )
    )
}
