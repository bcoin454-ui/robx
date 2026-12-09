package com.robx.executor

import android.app.Service
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.PixelFormat
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.provider.Settings
import android.text.InputType
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.WindowManager
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView

class OverlayService : Service() {
    private lateinit var wm: WindowManager
    private lateinit var root: FrameLayout
    private lateinit var bubble: TextView
    private lateinit var panel: LinearLayout
    private lateinit var content: FrameLayout
    private lateinit var lp: WindowManager.LayoutParams

    private val tabViews = arrayOfNulls<View>(4)
    private val tabButtons = ArrayList<TextView>()
    private var consoleText: TextView? = null
    private val consoleBuf = StringBuilder()
    private val main = Handler(Looper.getMainLooper())

    private val logListener: (ExecutorBridge.Line) -> Unit = { line ->
        main.post { appendConsole(line) }
    }

    private val cyan = Color.parseColor("#00E5FF")
    private val purple = Color.parseColor("#B388FF")
    private val green = Color.parseColor("#7CFFCB")
    private val ink = Color.parseColor("#E6ECFF")
    private val dim = Color.parseColor("#8A94AD")
    private val card = Color.parseColor("#12151F")
    private val danger = Color.parseColor("#FF7A90")

    override fun onBind(intent: Intent?): IBinder? = null

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    override fun onCreate() {
        super.onCreate()
        if (!Settings.canDrawOverlays(this)) {
            stopSelf()
            return
        }
        wm = getSystemService(Context.WINDOW_SERVICE) as WindowManager
        ExecutorBridge.addListener(logListener)
        buildOverlay()
    }

    private fun rounded(color: Int, radius: Int, stroke: Int = 0, strokeColor: Int = 0) =
        GradientDrawable().apply {
            cornerRadius = radius.toFloat()
            setColor(color)
            if (stroke > 0) setStroke(stroke, strokeColor)
        }

    private fun buildOverlay() {
        root = FrameLayout(this)

        bubble = TextView(this).apply {
            text = "R"
            setTextColor(cyan)
            textSize = 20f
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = rounded(Color.parseColor("#E612151F"), dp(32), dp(3), cyan)
        }

        panel = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            visibility = View.GONE
            background = rounded(Color.parseColor("#F00E1118"), dp(22), dp(2), Color.parseColor("#2EE0FF"))
        }

        panel.addView(buildHeader())
        panel.addView(buildTabs())

        content = FrameLayout(this)
        panel.addView(
            content,
            LinearLayout.LayoutParams(dp(320), dp(360))
        )

        root.addView(bubble, FrameLayout.LayoutParams(dp(58), dp(58)))
        root.addView(
            panel,
            FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT
            )
        )

        lp = WindowManager.LayoutParams(
            WindowManager.LayoutParams.WRAP_CONTENT,
            WindowManager.LayoutParams.WRAP_CONTENT,
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O)
                WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY
            else
                @Suppress("DEPRECATION") WindowManager.LayoutParams.TYPE_PHONE,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE,
            PixelFormat.TRANSLUCENT
        ).apply {
            gravity = Gravity.TOP or Gravity.START
            x = dp(24)
            y = dp(160)
        }
        wm.addView(root, lp)

        wireDrag(bubble) { togglePanel(true) }
        showTab(0)
    }

    private fun buildHeader(): View {
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(16), dp(12), dp(10), dp(8))
        }
        header.addView(TextView(this).apply {
            text = "ROBX"
            setTextColor(ink)
            textSize = 17f
            typeface = Typeface.DEFAULT_BOLD
            letterSpacing = 0.14f
        })
        header.addView(TextView(this).apply {
            text = "  luau"
            setTextColor(purple)
            textSize = 11f
        })
        header.addView(View(this), LinearLayout.LayoutParams(0, 0, 1f))

        val collapse = TextView(this).apply {
            text = "–"
            setTextColor(dim)
            textSize = 22f
            gravity = Gravity.CENTER
            setPadding(dp(12), 0, dp(12), 0)
            setOnClickListener { togglePanel(false) }
        }
        val close = TextView(this).apply {
            text = "✕"
            setTextColor(danger)
            textSize = 16f
            gravity = Gravity.CENTER
            setPadding(dp(8), 0, dp(6), 0)
            setOnClickListener { stopSelf() }
        }
        header.addView(collapse)
        header.addView(close)

        wireDrag(header) { }
        return header
    }

    private fun buildTabs(): View {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(dp(10), 0, dp(10), dp(8))
        }
        val names = listOf("Loader", "Editor", "Console", "Settings")
        names.forEachIndexed { i, name ->
            val tv = TextView(this).apply {
                text = name
                textSize = 12f
                gravity = Gravity.CENTER
                setPadding(dp(10), dp(7), dp(10), dp(7))
                setOnClickListener { showTab(i) }
            }
            tabButtons.add(tv)
            row.addView(tv, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        }
        return row
    }

    private fun showTab(index: Int) {
        if (tabViews[index] == null) {
            tabViews[index] = when (index) {
                0 -> buildLoader()
                1 -> buildEditor()
                2 -> buildConsole()
                else -> buildSettings()
            }
            content.addView(tabViews[index])
        }
        for (i in tabViews.indices) {
            tabViews[i]?.visibility = if (i == index) View.VISIBLE else View.GONE
        }
        tabButtons.forEachIndexed { i, tv ->
            val active = i == index
            tv.setTextColor(if (active) cyan else dim)
            tv.background = if (active)
                rounded(Color.parseColor("#1A2334"), dp(12)) else null
        }
    }

    private fun buildLoader(): View {
        val scroll = ScrollView(this)
        val list = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(10), dp(4), dp(10), dp(10))
        }
        for (s in Hub.scripts) {
            val cardView = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(dp(14), dp(10), dp(14), dp(10))
                background = rounded(card, dp(14), dp(1), Color.parseColor("#1E2A40"))
                setOnClickListener {
                    Injector.execute(s.code)
                    ExecutorBridge.log("run · ${s.title}")
                }
            }
            cardView.addView(TextView(this).apply {
                text = s.title
                setTextColor(ink)
                textSize = 14f
                typeface = Typeface.DEFAULT_BOLD
            })
            cardView.addView(TextView(this).apply {
                text = s.desc
                setTextColor(dim)
                textSize = 11f
            })
            list.addView(cardView, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = dp(8) })
        }
        scroll.addView(list)
        return scroll
    }

    private fun buildEditor(): View {
        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(10), dp(4), dp(10), dp(10))
        }
        val editor = EditText(this).apply {
            hint = "print('hello from robx')"
            setHintTextColor(dim)
            setTextColor(ink)
            textSize = 12f
            typeface = Typeface.MONOSPACE
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE
            setBackgroundColor(Color.parseColor("#0C1018"))
            setPadding(dp(10), dp(8), dp(10), dp(8))
            minLines = 8
        }
        col.addView(editor, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(250)))
        val run = Button(this).apply {
            text = "EXECUTE"
            setTextColor(Color.parseColor("#0A0C12"))
            background = rounded(cyan, dp(14))
            setOnClickListener {
                val code = editor.text.toString()
                if (code.isNotBlank()) Injector.execute(code)
            }
        }
        col.addView(run, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(46)).apply { topMargin = dp(10) })
        return col
    }

    private fun buildConsole(): View {
        val scroll = ScrollView(this)
        val tv = TextView(this).apply {
            setTextColor(green)
            textSize = 11f
            typeface = Typeface.MONOSPACE
            setPadding(dp(12), dp(8), dp(12), dp(10))
            setTextIsSelectable(true)
        }
        consoleText = tv
        scroll.addView(tv)
        synchronized(consoleBuf) { tv.text = consoleBuf.toString() }
        return scroll
    }

    private fun appendConsole(line: ExecutorBridge.Line) {
        if (line.id == -1L) {
            synchronized(consoleBuf) { consoleBuf.setLength(0) }
            consoleText?.text = ""
            return
        }
        synchronized(consoleBuf) {
            consoleBuf.append(line.text).append('\n')
            if (consoleBuf.length > 40000) consoleBuf.delete(0, 20000)
        }
        consoleText?.text = consoleBuf.toString()
    }

    private fun buildSettings(): View {
        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(12), dp(6), dp(12), dp(12))
        }
        col.addView(action("Check root", "verify su + SELinux state", cyan) {
            Injector.checkRoot()
        })
        col.addView(action("Re-inject", "attach to the running client", green) {
            Injector.reinject(this)
        })
        col.addView(action("Bring Roblox", "return to the game", cyan) {
            packageManager.getLaunchIntentForPackage("com.roblox.client")?.let {
                it.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                startActivity(it)
            }
        })
        col.addView(action("Clear console", "wipe the buffer", dim) {
            synchronized(consoleBuf) { consoleBuf.setLength(0) }
            consoleText?.text = ""
        })
        col.addView(action("Hide menu", "keep the bubble", purple) { togglePanel(false) })
        return col
    }

    private fun action(title: String, sub: String, accent: Int, onClick: () -> Unit): View {
        return LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(14), dp(10), dp(14), dp(10))
            background = rounded(card, dp(14), dp(1), Color.parseColor("#1E2A40"))
            setOnClickListener { onClick() }
            addView(TextView(this@OverlayService).apply {
                text = title; setTextColor(accent); textSize = 14f
                typeface = Typeface.DEFAULT_BOLD
            })
            addView(TextView(this@OverlayService).apply {
                text = sub; setTextColor(dim); textSize = 11f
            })
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = dp(8) }
        }
    }

    private fun togglePanel(open: Boolean) {
        panel.visibility = if (open) View.VISIBLE else View.GONE
        bubble.visibility = if (open) View.GONE else View.VISIBLE
        lp.flags = if (open) 0 else WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
        runCatching { wm.updateViewLayout(root, lp) }
    }

    private fun wireDrag(handle: View, onTap: () -> Unit) {
        var lastX = 0
        var lastY = 0
        var downX = 0f
        var downY = 0f
        handle.setOnTouchListener { _, event ->
            when (event.action) {
                MotionEvent.ACTION_DOWN -> {
                    lastX = lp.x; lastY = lp.y
                    downX = event.rawX; downY = event.rawY
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    lp.x = lastX + (event.rawX - downX).toInt()
                    lp.y = lastY + (event.rawY - downY).toInt()
                    runCatching { wm.updateViewLayout(root, lp) }
                    true
                }
                MotionEvent.ACTION_UP -> {
                    val moved = kotlin.math.abs(event.rawX - downX) +
                        kotlin.math.abs(event.rawY - downY)
                    if (moved < 12f) onTap()
                    true
                }
                else -> false
            }
        }
    }

    override fun onDestroy() {
        super.onDestroy()
        ExecutorBridge.removeListener(logListener)
        runCatching { wm.removeView(root) }
    }
}
