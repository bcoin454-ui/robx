package com.robx.executor

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.provider.Settings
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Bolt
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import org.json.JSONObject

private val Bg0 = Color(0xFF0A0C12)
private val Bg1 = Color(0xFF0E1220)
private val CardBg = Color(0xFF141A2A)
private val Cyan = Color(0xFF00E5FF)
private val Purple = Color(0xFFB388FF)
private val Green = Color(0xFF7CFFCB)
private val Dim = Color(0xFF8A94AD)
private val Ink = Color(0xFFE6ECFF)

data class EngineInfo(val version: String, val sha: String, val buildId: String)

private fun readEngine(ctx: Context): EngineInfo = try {
    val text = ctx.assets.open("version.json").bufferedReader().use { it.readText() }
    val j = JSONObject(text)
    val e = j.getJSONObject("engine")
    EngineInfo(
        version = j.optString("version", "unknown"),
        sha = e.optString("sha256", "").take(12),
        buildId = e.optString("buildId", "").take(10)
    )
} catch (_: Throwable) {
    EngineInfo("not bundled", "", "")
}

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        runCatching {
            val f = java.io.File(filesDir, "crash.log")
            if (f.exists()) {
                val tail = f.readText().lineSequence().take(4).joinToString(" ")
                ExecutorBridge.log("last crash: ${tail.take(220)}", 2)
                f.delete()
            }
        }
        setContent {
            MaterialTheme(
                colorScheme = darkColorScheme(
                    primary = Cyan, secondary = Purple, background = Bg0,
                    surface = CardBg, onSurface = Ink
                )
            ) {
                LaunchScreen(applicationContext, onStart = { startFlow() })
            }
        }
    }

    // Delta-style: one tap, then the app drops to the background and the
    // floating menu lives over Roblox.
    private fun startFlow() {
        if (!Settings.canDrawOverlays(this)) {
            ExecutorBridge.log("grant 'draw over other apps' for the in-game menu", 1)
            runCatching {
                startActivity(
                    Intent(
                        Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
                        Uri.parse("package:$packageName")
                    )
                )
            }
        } else {
            runCatching { startService(Intent(this, OverlayService::class.java)) }
        }
        Injector.start(this) { ok ->
            runOnUiThread {
                if (ok) moveTaskToBack(true)
                else ExecutorBridge.log("tap START again once Roblox is open", 1)
            }
        }
    }
}

@Composable
private fun LaunchScreen(ctx: Context, onStart: () -> Unit) {
    val engine = remember { readEngine(ctx) }
    val injecting by ExecutorBridge.injecting.collectAsState()
    val injected by ExecutorBridge.injected.collectAsState()
    val logs by ExecutorBridge.logs.collectAsState()

    Box(
        Modifier
            .fillMaxSize()
            .background(Brush.verticalGradient(listOf(Bg0, Bg1)))
            .padding(28.dp)
    ) {
        Column(
            Modifier.fillMaxSize(),
            verticalArrangement = Arrangement.Center,
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Box(
                Modifier
                    .size(92.dp)
                    .background(
                        Brush.linearGradient(listOf(Cyan, Purple)), CircleShape
                    ),
                contentAlignment = Alignment.Center
            ) {
                Box(
                    Modifier
                        .size(84.dp)
                        .background(Bg0, CircleShape),
                    contentAlignment = Alignment.Center
                ) {
                    Text("R", fontSize = 44.sp, fontWeight = FontWeight.Black, color = Cyan)
                }
            }

            Spacer(Modifier.height(22.dp))
            Text("ROBX", fontSize = 44.sp, fontWeight = FontWeight.Black,
                color = Ink, letterSpacing = 8.sp)
            Text("luau executor · arm64 · root", color = Dim, fontSize = 12.sp)

            Spacer(Modifier.height(28.dp))

            Card(
                Modifier
                    .fillMaxWidth()
                    .border(1.dp, Color(0x33B388FF), RoundedCornerShape(20.dp)),
                shape = RoundedCornerShape(20.dp),
                colors = CardDefaults.cardColors(containerColor = CardBg)
            ) {
                Column(Modifier.padding(18.dp)) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Box(Modifier.size(9.dp).background(
                            if (injected) Green else if (injecting) Cyan else Dim,
                            CircleShape))
                        Spacer(Modifier.width(10.dp))
                        Text(
                            if (injecting) "Starting..." else if (injected) "Injected" else "Ready",
                            color = Ink, fontWeight = FontWeight.SemiBold
                        )
                    }
                    Spacer(Modifier.height(10.dp))
                    Text("target  Roblox ${engine.version}", color = Purple, fontSize = 13.sp)
                    Text("engine  ${engine.sha}", color = Dim,
                        fontSize = 11.sp, fontFamily = FontFamily.Monospace)
                    Text("build   ${engine.buildId}", color = Dim,
                        fontSize = 11.sp, fontFamily = FontFamily.Monospace)
                }
            }

            Spacer(Modifier.height(24.dp))

            Box(
                Modifier
                    .fillMaxWidth()
                    .height(64.dp)
                    .background(
                        Brush.horizontalGradient(listOf(Cyan, Purple)),
                        RoundedCornerShape(22.dp)
                    )
                    .clickable(enabled = !injecting) { onStart() },
                contentAlignment = Alignment.Center
            ) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Icon(Icons.Filled.Bolt, null, tint = Bg0)
                    Spacer(Modifier.width(8.dp))
                    Text(
                        if (injecting) "STARTING" else "START ROBLOX",
                        color = Bg0, fontWeight = FontWeight.Black,
                        fontSize = 17.sp, letterSpacing = 2.sp
                    )
                }
            }

            Spacer(Modifier.height(14.dp))
            Text(
                "tap start → robx injects with root and opens the game with the menu on top",
                color = Dim, fontSize = 11.sp
            )

            if (logs.isNotEmpty()) {
                Spacer(Modifier.height(18.dp))
                logs.takeLast(2).forEach { line ->
                    Text("› ${line.text}",
                        color = if (line.level == 2) Color(0xFFFF7A90) else Green,
                        fontSize = 11.sp, fontFamily = FontFamily.Monospace)
                }
            }
        }
    }
}
