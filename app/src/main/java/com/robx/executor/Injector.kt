package com.robx.executor

import android.content.Context
import java.io.File
import kotlin.concurrent.thread

object Injector {
    private const val STAGE = "/data/local/tmp/robx"
    private const val PKG = "com.roblox.client"

    private fun ensureAssets(ctx: Context) {
        val dir = File(ctx.filesDir, "native").apply { mkdirs() }
        for (name in listOf("librobx.so", "robx-inject")) {
            val out = File(dir, name)
            if (!out.exists() || out.length() == 0L) {
                ctx.assets.open(name).use { input ->
                    out.outputStream().use { output -> input.copyTo(output) }
                }
            }
            out.setReadable(true)
        }
    }

    fun inject(ctx: Context) {
        if (ExecutorBridge.injecting.value) return
        ExecutorBridge.injecting.value = true
        thread {
            try {
                ensureAssets(ctx)
                val dir = File(ctx.filesDir, "native").absolutePath
                val script = """
                    set -e
                    mkdir -p $STAGE
                    cp '$dir/librobx.so' $STAGE/librobx.so
                    cp '$dir/robx-inject' $STAGE/robx-inject
                    chmod 755 $STAGE/robx-inject
                    chmod 644 $STAGE/librobx.so
                    chcon u:object_r:apk_data_file:s0 $STAGE/librobx.so 2>/dev/null || true
                    PID=${'$'}(pidof $PKG | awk '{print ${'$'}1}')
                    if [ -z "${'$'}PID" ]; then
                        monkey -p $PKG -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1 || true
                        sleep 6
                        PID=${'$'}(pidof $PKG | awk '{print ${'$'}1}')
                    fi
                    [ -n "${'$'}PID" ] || { echo "Roblox is not running"; exit 3; }
                    $STAGE/robx-inject "${'$'}PID" $STAGE/librobx.so
                """.trimIndent()
                ExecutorBridge.log("requesting root, staging payloads...")
                val code = runSu(script, null)
                if (code == 0) {
                    ExecutorBridge.log("injection complete")
                } else {
                    ExecutorBridge.log("injection exited with code $code", 2)
                }
            } catch (t: Throwable) {
                ExecutorBridge.log("inject error: ${t.message}", 2)
            } finally {
                ExecutorBridge.injecting.value = false
            }
        }
    }

    fun execute(script: String) {
        thread {
            try {
                val name = "q-${System.currentTimeMillis()}.lua"
                val cmd = "mkdir -p $STAGE/queue && cat > $STAGE/queue/$name"
                val code = runSu(cmd, script)
                if (code == 0) ExecutorBridge.log("queued $name")
                else ExecutorBridge.log("queue failed with code $code", 2)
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
