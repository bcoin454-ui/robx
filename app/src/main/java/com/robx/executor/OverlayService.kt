package com.robx.executor

import android.app.Service
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.PixelFormat
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.os.IBinder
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
import android.widget.TextView

class OverlayService : Service() {
    private lateinit var wm: WindowManager
    private lateinit var root: FrameLayout
    private lateinit var panel: LinearLayout
    private var expanded = false

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onCreate() {
        super.onCreate()
        if (!Settings.canDrawOverlays(this)) {
            stopSelf()
            return
        }
        wm = getSystemService(Context.WINDOW_SERVICE) as WindowManager
        buildOverlay()
    }

    private fun buildOverlay() {
        root = FrameLayout(this)

        val bubble = TextView(this).apply {
            text = "R"
            setTextColor(Color.parseColor("#00E5FF"))
            textSize = 20f
            gravity = Gravity.CENTER
            background = GradientDrawable().apply {
                shape = GradientDrawable.OVAL
                setColor(Color.parseColor("#12151F"))
                setStroke(3, Color.parseColor("#00E5FF"))
            }
        }

        panel = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            visibility = View.GONE
            setPadding(28, 24, 28, 24)
            background = GradientDrawable().apply {
                cornerRadius = 28f
                setColor(Color.parseColor("#E60E1118"))
                setStroke(2, Color.parseColor("#2EE0FF"))
            }
            addView(TextView(this@OverlayService).apply {
                text = "ROBX  ·  execute"
                setTextColor(Color.parseColor("#7CFFCB"))
                textSize = 14f
                setPadding(0, 0, 0, 12)
            })
            val editor = EditText(this@OverlayService).apply {
                hint = "print('hello from robx')"
                setHintTextColor(Color.parseColor("#55607A"))
                setTextColor(Color.parseColor("#E6ECFF"))
                textSize = 12f
                inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_MULTI_LINE
                minLines = 4
                setBackgroundColor(Color.parseColor("#101521"))
            }
            addView(editor)
            addView(Button(this@OverlayService).apply {
                text = "EXECUTE"
                setTextColor(Color.parseColor("#0A0C12"))
                background = GradientDrawable().apply {
                    cornerRadius = 18f
                    setColor(Color.parseColor("#00E5FF"))
                }
                setOnClickListener {
                    val code = editor.text.toString()
                    if (code.isNotBlank()) {
                        Injector.execute(code)
                        expanded = false
                        panel.visibility = View.GONE
                    }
                }
            })
        }

        root.addView(bubble, FrameLayout.LayoutParams(130, 130))
        root.addView(panel, FrameLayout.LayoutParams(720, FrameLayout.LayoutParams.WRAP_CONTENT))

        val lp = WindowManager.LayoutParams(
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
            x = 30
            y = 220
        }
        wm.addView(root, lp)

        var lastX = 0
        var lastY = 0
        var downX = 0f
        var downY = 0f
        bubble.setOnTouchListener { _, event ->
            when (event.action) {
                MotionEvent.ACTION_DOWN -> {
                    lastX = lp.x
                    lastY = lp.y
                    downX = event.rawX
                    downY = event.rawY
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    lp.x = lastX + (event.rawX - downX).toInt()
                    lp.y = lastY + (event.rawY - downY).toInt()
                    wm.updateViewLayout(root, lp)
                    true
                }
                MotionEvent.ACTION_UP -> {
                    val moved = kotlin.math.abs(event.rawX - downX) +
                        kotlin.math.abs(event.rawY - downY)
                    if (moved < 12f) {
                        expanded = !expanded
                        panel.visibility = if (expanded) View.VISIBLE else View.GONE
                        lp.flags = if (expanded) 0
                        else WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                        wm.updateViewLayout(root, lp)
                    }
                    true
                }
                else -> false
            }
        }
    }

    override fun onDestroy() {
        super.onDestroy()
        runCatching { wm.removeView(root) }
    }
}
