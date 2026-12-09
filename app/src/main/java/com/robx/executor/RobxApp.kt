package com.robx.executor

import android.app.Application
import java.io.File
import java.io.PrintWriter
import java.io.StringWriter

class RobxApp : Application() {
    override fun onCreate() {
        super.onCreate()
        val prev = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { thread, error ->
            runCatching {
                val sw = StringWriter()
                error.printStackTrace(PrintWriter(sw))
                File(filesDir, "crash.log").writeText("${error}\n$sw")
            }
            prev?.uncaughtException(thread, error)
        }
    }
}
