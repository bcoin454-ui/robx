package com.robx.executor

import kotlinx.coroutines.flow.MutableStateFlow
import java.util.concurrent.CopyOnWriteArrayList

object ExecutorBridge {
    data class Line(val id: Long, val text: String, val level: Int)

    private var seq = 0L
    private val listeners = CopyOnWriteArrayList<(Line) -> Unit>()

    val logs = MutableStateFlow<List<Line>>(emptyList())
    val injecting = MutableStateFlow(false)
    val injected = MutableStateFlow(false)

    fun addListener(l: (Line) -> Unit) { listeners.add(l) }
    fun removeListener(l: (Line) -> Unit) { listeners.remove(l) }

    fun log(text: String, level: Int = 0) {
        seq += 1
        val line = Line(seq, text, level)
        logs.value = (logs.value + line).takeLast(2000)
        if (text.contains("injected", ignoreCase = true)) injected.value = true
        for (l in listeners) runCatching { l(line) }
    }

    fun clear() {
        logs.value = emptyList()
        for (l in listeners) runCatching { l(Line(-1, "", 0)) }
    }
}
