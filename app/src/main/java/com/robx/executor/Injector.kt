package com.robx.executor

import android.content.Context
import java.io.File
import kotlin.concurrent.thread

object Injector {
    // Preferred package; discovery overrides it if Roblox is installed under a
    // variant id (region/beta builds, renamed clients, etc.).
    private const val DEFAULT_PKG = "com.roblox.client"

    private fun ensureAssets(ctx: Context) {
        val dir = File(ctx.filesDir, "native").apply { mkdirs() }
        for (name in listOf("librobx.so", "robx-inject", "blocklist.txt")) {
            val out = File(dir, name)
            if (!out.exists() || out.length() == 0L) {
                ctx.assets.open(name).use { input ->
                    out.outputStream().use { output -> input.copyTo(output) }
                }
            }
            out.setReadable(true)
        }
    }

    // Resolve the real Roblox package + its data dir. This is why a hardcoded
    // path can fail: the installed id is not always com.roblox.client.
    private fun prelude(): String = """
        PM=${'$'}(command -v pm 2>/dev/null || echo /system/bin/pm)
        PIDOF=${'$'}(command -v pidof 2>/dev/null || echo /system/bin/pidof)
        MONKEY=${'$'}(command -v monkey 2>/dev/null || echo /system/bin/monkey)
        DUMPSYS=${'$'}(command -v dumpsys 2>/dev/null || echo /system/bin/dumpsys)
        PKG=${'$'}("${'$'}PM" list packages 2>/dev/null | sed 's/^package://' | grep -i roblox | grep -i client | head -1)
        [ -n "${'$'}PKG" ] || PKG=${'$'}("${'$'}PM" list packages 2>/dev/null | sed 's/^package://' | grep -i roblox | head -1)
        [ -n "${'$'}PKG" ] || PKG=$DEFAULT_PKG
        DATA=${'$'}("${'$'}DUMPSYS" package "${'$'}PKG" 2>/dev/null | sed -n 's/.*dataDir=\([^ ]*\).*/\1/p' | head -1)
        if [ -z "${'$'}DATA" ] || [ ! -d "${'$'}DATA" ]; then
            DATA=""
            for d in /data/user/*/"${'$'}PKG" /data/data/"${'$'}PKG"; do
                [ -d "${'$'}d" ] && DATA="${'$'}d" && break
            done
        fi
        APP="${'$'}DATA"
        if [ -z "${'$'}APP" ] || [ ! -d "${'$'}APP" ]; then
            echo "roblox data dir not found for '${'$'}PKG'"
            echo "probing:"
            ls -d /data/user/*/"${'$'}PKG" /data/data/"${'$'}PKG" 2>/dev/null
            "${'$'}PM" list packages 2>/dev/null | sed 's/^package://' | grep -i roblox
            exit 4
        fi
        APPUID=${'$'}(stat -c %u "${'$'}APP")
        echo "target ${'$'}PKG @ ${'$'}APP (uid ${'$'}APPUID)"
    """.trimIndent()

    private fun appSetup(ctx: Context): String {
        val dir = File(ctx.filesDir, "native").absolutePath
        return """
            ${prelude()}
            IPC="${'$'}APP/robx"
            mkdir -p "${'$'}IPC/queue" "${'$'}IPC/done"
            R=${'$'}(cat /proc/sys/kernel/random/uuid | tr -d '-')
            LIB="${'$'}APP/robx_${'$'}R.so"
            INJ="${'$'}APP/robx_i_${'$'}R"
            cp '$dir/librobx.so' "${'$'}LIB"
            cp '$dir/robx-inject' "${'$'}INJ"
            cp '$dir/blocklist.txt' "${'$'}IPC/blocklist.txt" 2>/dev/null || true
            chown "${'$'}APPUID:${'$'}APPUID" "${'$'}LIB" "${'$'}IPC/blocklist.txt" "${'$'}IPC" "${'$'}IPC/queue" "${'$'}IPC/done" 2>/dev/null || true
            chmod 700 "${'$'}INJ"
            chmod 600 "${'$'}LIB"
            chmod 777 "${'$'}IPC" "${'$'}IPC/queue" "${'$'}IPC/done"
            chmod 600 "${'$'}IPC/blocklist.txt" 2>/dev/null || true
            restorecon "${'$'}LIB" "${'$'}IPC" 2>/dev/null || true
            rm -f "${'$'}IPC/alive" "${'$'}IPC/exec.log"
        """.trimIndent()
    }

    fun start(ctx: Context, onFinished: (Boolean) -> Unit = {}) {
        if (ExecutorBridge.injecting.value) return
        ExecutorBridge.injecting.value = true
        thread {
            var ok = false
            try {
                ensureAssets(ctx)
                val script = """
                    set -e
                    ${appSetup(ctx)}
                    PID=${'$'}("${'$'}PIDOF" "${'$'}PKG" | awk '{print ${'$'}1}')
                    if [ -z "${'$'}PID" ]; then
                        "${'$'}MONKEY" -p "${'$'}PKG" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || true
                        sleep 6
                        PID=${'$'}("${'$'}PIDOF" "${'$'}PKG" | awk '{print ${'$'}1}')
                    fi
                    [ -n "${'$'}PID" ] || { echo "Roblox is not running"; exit 3; }
                    "${'$'}INJ" "${'$'}PID" "${'$'}LIB"
                    rm -f "${'$'}LIB" "${'$'}INJ"
                    "${'$'}MONKEY" -p "${'$'}PKG" -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || true
                """.trimIndent()
                ExecutorBridge.log("starting robx · requesting root")
                val code = runSu(script, null)
                ok = code == 0
                ExecutorBridge.log(if (ok) "injected · opening Roblox" else "start failed ($code)", if (ok) 0 else 2)
            } catch (t: Throwable) {
                ExecutorBridge.log("start error: ${t.message}", 2)
            } finally {
                ExecutorBridge.injecting.value = false
                onFinished(ok)
            }
        }
    }

    fun reinject(ctx: Context, onFinished: (Boolean) -> Unit = {}) {
        if (ExecutorBridge.injecting.value) return
        ExecutorBridge.injecting.value = true
        thread {
            var ok = false
            try {
                ensureAssets(ctx)
                val script = """
                    set -e
                    ${appSetup(ctx)}
                    PID=${'$'}("${'$'}PIDOF" "${'$'}PKG" | awk '{print ${'$'}1}')
                    [ -n "${'$'}PID" ] || { echo "Roblox is not running"; exit 3; }
                    "${'$'}INJ" "${'$'}PID" "${'$'}LIB"
                    rm -f "${'$'}LIB" "${'$'}INJ"
                """.trimIndent()
                val code = runSu(script, null)
                ok = code == 0
                ExecutorBridge.log(if (ok) "re-injected" else "re-inject failed ($code)", if (ok) 0 else 2)
            } catch (t: Throwable) {
                ExecutorBridge.log("re-inject error: ${t.message}", 2)
            } finally {
                ExecutorBridge.injecting.value = false
                onFinished(ok)
            }
        }
    }

    fun checkRoot() {
        thread {
            val code = runSu(
                "echo uid=${'$'}(id -u); echo selinux=${'$'}(getenforce 2>/dev/null); echo root-ok",
                null
            )
            if (code != 0) ExecutorBridge.log("root check failed ($code)", 2)
        }
    }

    fun execute(script: String) {
        thread {
            try {
                val name = "q-${System.currentTimeMillis()}.lua"
                val cmd = """
                    ${prelude()}
                    IPC="${'$'}APP/robx"
                    mkdir -p "${'$'}IPC/queue"
                    chmod 777 "${'$'}IPC" "${'$'}IPC/queue" 2>/dev/null || true
                    cat > "${'$'}IPC/queue/$name"
                """.trimIndent()
                val code = runSu(cmd, script)
                if (code != 0) {
                    ExecutorBridge.log("queue failed with code $code", 2)
                    return@thread
                }
                ExecutorBridge.log("queued $name · waiting for watcher")
                Thread.sleep(1500)
                runSu(
                    """
                    ${prelude()}
                    IPC="${'$'}APP/robx"
                    if [ -f "${'$'}IPC/exec.log" ]; then tail -n 4 "${'$'}IPC/exec.log";
                    else echo 'NO_WATCHER: not injected — press START / Re-inject first'; fi
                    """.trimIndent(),
                    null
                )
            } catch (t: Throwable) {
                ExecutorBridge.log("queue error: ${t.message}", 2)
            }
        }
    }

    private val suCandidates = listOf(
        "/system/bin/su",
        "/system/xbin/su",
        "/sbin/su",
        "/debug_ramdisk/su",
        "/data/adb/ksu/bin/su",
        "/data/adb/ksud/su",
        "/data/adb/magisk/su",
        "/data/adb/ap/bin/su",
        "su"
    )

    private fun runSu(command: String, stdin: String?): Int {
        for (bin in suCandidates) {
            if (bin != "su" && !File(bin).exists()) continue
            val process = try {
                ProcessBuilder(bin, "-c", command).redirectErrorStream(true).start()
            } catch (_: Throwable) {
                continue
            }
            if (stdin != null) {
                process.outputStream.use { it.write(stdin.toByteArray()); it.flush() }
            } else {
                runCatching { process.outputStream.close() }
            }
            process.inputStream.bufferedReader().forEachLine { line ->
                if (line.isNotBlank()) ExecutorBridge.log(line)
            }
            return process.waitFor()
        }
        ExecutorBridge.log(
            "root shell not found: no su binary. Grant root in Magisk/KernelSU " +
                "and allow R0BX, then retry.", 2
        )
        return -1
    }
}
