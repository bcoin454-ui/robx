package com.robx.executor

import kotlinx.coroutines.flow.MutableStateFlow

object ExecutorBridge {
    data class Line(val id: Long, val text: String, val level: Int)

    private var seq = 0L

    val logs = MutableStateFlow<List<Line>>(emptyList())
    val injecting = MutableStateFlow(false)
    val injected = MutableStateFlow(false)

    fun log(text: String, level: Int = 0) {
        seq += 1
        val next = (logs.value + Line(seq, text, level)).takeLast(2000)
        logs.value = next
        if (text.contains("injected", ignoreCase = true)) injected.value = true
    }

    fun clear() {
        logs.value = emptyList()
    }
}
