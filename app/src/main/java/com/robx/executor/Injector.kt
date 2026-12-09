package com.robx.executor

import android.content.Context
import java.io.File
import kotlin.concurrent.thread

object Injector {
    private const val STAGE = "/data/local/tmp/robx"
    private const val PKG = "com.roblox.client"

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

    // Random hidden names per launch: nothing stable on disk to fingerprint,
    // and both files are unlinked right after dlopen (mapping stays alive).
    private fun stageScript(ctx: Context): String {
        val dir = File(ctx.filesDir, "native").absolutePath
        return """
            mkdir -p $STAGE $STAGE/queue $STAGE/done
            chmod 777 $STAGE $STAGE/queue $STAGE/done
            rm -f $STAGE/alive $STAGE/exec.log
            R=${'$'}(cat /proc/sys/kernel/random/uuid | tr -d '-')
            LIB="$STAGE/.l${'$'}R"
            INJ="$STAGE/.i${'$'}R"
            cp '$dir/librobx.so' "${'$'}LIB"
            cp '$dir/robx-inject' "${'$'}INJ"
            [ -f '$dir/blocklist.txt' ] && cp '$dir/blocklist.txt' $STAGE/blocklist.txt
            chmod 755 "${'$'}INJ"
            chmod 644 "${'$'}LIB"
            chcon u:object_r:apk_data_file:s0 "${'$'}LIB" 2>/dev/null || true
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
                    ${stageScript(ctx)}
                    PID=${'$'}(pidof $PKG | awk '{print ${'$'}1}')
                    if [ -z "${'$'}PID" ]; then
                        monkey -p $PKG -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || true
                        sleep 6
                        PID=${'$'}(pidof $PKG | awk '{print ${'$'}1}')
                    fi
                    [ -n "${'$'}PID" ] || { echo "Roblox is not running"; exit 3; }
                    "${'$'}INJ" "${'$'}PID" "${'$'}LIB"
                    rm -f "${'$'}LIB" "${'$'}INJ"
                    monkey -p $PKG -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || true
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
                    ${stageScript(ctx)}
                    PID=${'$'}(pidof $PKG | awk '{print ${'$'}1}')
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

    fun execute(script: String) {
        thread {
            try {
                val name = "q-${System.currentTimeMillis()}.lua"
                val cmd = "mkdir -p $STAGE/queue && chmod 777 $STAGE/queue && cat > $STAGE/queue/$name"
                val code = runSu(cmd, script)
                if (code != 0) {
                    ExecutorBridge.log("queue failed with code $code", 2)
                    return@thread
                }
                ExecutorBridge.log("queued $name · waiting for watcher")
                Thread.sleep(1500)
                runSu(
                    "if [ -f $STAGE/exec.log ]; then tail -n 4 $STAGE/exec.log; " +
                        "else echo 'NO_WATCHER: not injected — press START / Re-inject first'; fi",
                    null
                )
            } catch (t: Throwable) {
                ExecutorBridge.log("queue error: ${t.message}", 2)
            }
        }
    }

    private fun runSu(command: String, stdin: String?): Int {
        val process = ProcessBuilder("su", "-c", command)
            .redirectErrorStream(true)
            .start()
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
}
