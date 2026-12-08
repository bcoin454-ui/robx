package com.robx.executor

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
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
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Bolt
import androidx.compose.material.icons.filled.Code
import androidx.compose.material.icons.filled.DeleteSweep
import androidx.compose.material.icons.filled.Home
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material.icons.filled.Terminal
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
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
        setContent {
            MaterialTheme(
                colorScheme = darkColorScheme(
                    primary = Cyan, secondary = Purple, background = Bg0,
                    surface = CardBg, onSurface = Ink
                )
            ) {
                RobxApp(applicationContext)
            }
        }
    }
}

@Composable
private fun RobxApp(ctx: Context) {
    var tab by remember { mutableIntStateOf(0) }
    val engine = remember { readEngine(ctx) }

    Scaffold(
        containerColor = Color.Transparent,
        bottomBar = {
            NavigationBar(containerColor = CardBg) {
                navItem(tab, 0, { tab = 0 }, Icons.Filled.Home, "Home")
                navItem(tab, 1, { tab = 1 }, Icons.Filled.Code, "Scripts")
                navItem(tab, 2, { tab = 2 }, Icons.Filled.Terminal, "Console")
                navItem(tab, 3, { tab = 3 }, Icons.Filled.Settings, "Settings")
            }
        }
    ) { pad ->
        Box(
            Modifier
                .fillMaxSize()
                .background(Brush.verticalGradient(listOf(Bg0, Bg1)))
                .padding(pad)
        ) {
            when (tab) {
                0 -> HomeScreen(ctx, engine)
                1 -> ScriptsScreen()
                2 -> ConsoleScreen()
                else -> SettingsScreen(ctx)
            }
        }
    }
}

@Composable
private fun androidx.compose.foundation.layout.RowScope.navItem(
    current: Int, index: Int, onClick: () -> Unit,
    icon: androidx.compose.ui.graphics.vector.ImageVector, label: String
) {
    NavigationBarItem(
        selected = current == index,
        onClick = onClick,
        icon = { Icon(icon, contentDescription = label) },
        label = { Text(label, fontSize = 11.sp) },
        colors = NavigationBarItemDefaults.colors(
            selectedIconColor = Cyan,
            selectedTextColor = Cyan,
            indicatorColor = Color(0xFF12283A),
            unselectedIconColor = Dim,
            unselectedTextColor = Dim
        )
    )
}

@Composable
private fun HomeScreen(ctx: Context, engine: EngineInfo) {
    val injecting by ExecutorBridge.injecting.collectAsState()
    val injected by ExecutorBridge.injected.collectAsState()
    val logs by ExecutorBridge.logs.collectAsState()

    Column(
        Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(20.dp)
    ) {
        Text("ROBX", fontSize = 34.sp, fontWeight = FontWeight.Black,
            color = Ink, letterSpacing = 4.sp)
        Text("android · arm64 · luau", color = Dim, fontSize = 12.sp)

        Spacer(Modifier.height(20.dp))

        Card(
            Modifier
                .fillMaxWidth()
                .border(1.dp, Color(0x33B388FF), RoundedCornerShape(22.dp)),
            shape = RoundedCornerShape(22.dp),
            colors = CardDefaults.cardColors(containerColor = CardBg)
        ) {
            Column(Modifier.padding(20.dp)) {
                Text("TARGET CLIENT", color = Purple, fontSize = 11.sp,
                    fontWeight = FontWeight.Bold, letterSpacing = 1.sp)
                Spacer(Modifier.height(6.dp))
                Text("Roblox ${engine.version}", color = Ink, fontSize = 20.sp,
                    fontWeight = FontWeight.SemiBold)
                Spacer(Modifier.height(8.dp))
                Row {
                    MetaChip("engine ${engine.sha}")
                    Spacer(Modifier.width(8.dp))
                    MetaChip("build ${engine.buildId}")
                }
            }
        }

        Spacer(Modifier.height(16.dp))

        Card(
            Modifier.fillMaxWidth(),
            shape = RoundedCornerShape(22.dp),
            colors = CardDefaults.cardColors(containerColor = CardBg)
        ) {
            Row(Modifier.padding(18.dp), verticalAlignment = Alignment.CenterVertically) {
                Box(Modifier.size(10.dp).background(
                    if (injected) Green else if (injecting) Cyan else Dim, CircleShape))
                Spacer(Modifier.width(12.dp))
                Column(Modifier.weight(1f)) {
                    Text(
                        if (injecting) "Injecting..."
                        else if (injected) "Injected"
                        else "Not attached",
                        color = Ink, fontWeight = FontWeight.SemiBold
                    )
                    Text(
                        if (injected) "queue is live, scripts will run in-client"
                        else "root required · attaches via ptrace",
                        color = Dim, fontSize = 12.sp
                    )
                }
            }
        }

        Spacer(Modifier.height(20.dp))

        Box(
            Modifier
                .fillMaxWidth()
                .height(62.dp)
                .background(
                    Brush.horizontalGradient(listOf(Cyan, Purple)),
                    RoundedCornerShape(20.dp)
                )
                .clickable(enabled = !injecting) { Injector.inject(ctx) },
            contentAlignment = Alignment.Center
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Filled.Bolt, null, tint = Bg0)
                Spacer(Modifier.width(8.dp))
                Text(
                    if (injecting) "INJECTING" else "INJECT",
                    color = Bg0, fontWeight = FontWeight.Black,
                    fontSize = 18.sp, letterSpacing = 2.sp
                )
            }
        }

        Spacer(Modifier.height(12.dp))

        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            GhostButton("Open Roblox", Modifier.weight(1f)) {
                ctx.packageManager.getLaunchIntentForPackage("com.roblox.client")?.let {
                    it.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                    ctx.startActivity(it)
                } ?: ExecutorBridge.log("Roblox is not installed", 2)
            }
            GhostButton("Overlay", Modifier.weight(1f)) { startOverlay(ctx) }
        }

        Spacer(Modifier.height(20.dp))

        if (logs.isNotEmpty()) {
            Text("LATEST", color = Dim, fontSize = 11.sp, letterSpacing = 1.sp)
            Spacer(Modifier.height(8.dp))
            logs.takeLast(4).forEach { line ->
                Text("› ${line.text}", color = if (line.level == 2) Color(0xFFFF7A90) else Green,
                    fontSize = 12.sp, fontFamily = FontFamily.Monospace,
                    modifier = Modifier.padding(vertical = 2.dp))
            }
        }
    }
}

@Composable
private fun MetaChip(text: String) {
    Box(
        Modifier
            .background(Color(0xFF1B2236), RoundedCornerShape(10.dp))
            .padding(horizontal = 10.dp, vertical = 5.dp)
    ) {
        Text(text, color = Dim, fontSize = 11.sp, fontFamily = FontFamily.Monospace)
    }
}

@Composable
private fun GhostButton(label: String, modifier: Modifier = Modifier, onClick: () -> Unit) {
    Box(
        modifier
            .height(50.dp)
            .border(1.dp, Color(0x33E6ECFF), RoundedCornerShape(16.dp))
            .clickable(onClick = onClick),
        contentAlignment = Alignment.Center
    ) {
        Text(label, color = Ink, fontSize = 14.sp, fontWeight = FontWeight.Medium)
    }
}

private data class SampleScript(val title: String, val desc: String, val code: String)

private val samples = listOf(
    SampleScript(
        "Hello world", "confirm the VM is live",
        "print('hello from robx', identifyexecutor())"
    ),
    SampleScript(
        "Environment dump", "list what the executor exposes",
        "local env = getgenv()\nlocal n = 0\nfor k in pairs(env) do n += 1 end\nprint('globals:', n)"
    ),
    SampleScript(
        "FPS unlocker", "lift the client frame cap",
        "pcall(function()\n  setfpscap(999)\n  print('fps unlocked')\nend)"
    )
)

@Composable
private fun ScriptsScreen() {
    var editing by remember { mutableStateOf(false) }
    var draft by remember { mutableStateOf("") }

    Column(Modifier.fillMaxSize().padding(20.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("Scripts", fontSize = 26.sp, fontWeight = FontWeight.Bold, color = Ink)
            Spacer(Modifier.weight(1f))
            Box(
                Modifier
                    .size(46.dp)
                    .background(Color(0xFF12283A), CircleShape)
                    .clickable { draft = ""; editing = true },
                contentAlignment = Alignment.Center
            ) { Icon(Icons.Filled.Add, "New script", tint = Cyan) }
        }
        Spacer(Modifier.height(16.dp))
        LazyColumn(verticalArrangement = Arrangement.spacedBy(12.dp)) {
            items(samples) { s ->
                Card(
                    Modifier.fillMaxWidth(),
                    shape = RoundedCornerShape(18.dp),
                    colors = CardDefaults.cardColors(containerColor = CardBg)
                ) {
                    Row(Modifier.padding(16.dp), verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text(s.title, color = Ink, fontWeight = FontWeight.SemiBold)
                            Text(s.desc, color = Dim, fontSize = 12.sp)
                        }
                        Box(
                            Modifier
                                .size(42.dp)
                                .background(Color(0xFF1B2236), CircleShape)
                                .clickable {
                                    Injector.execute(s.code)
                                },
                            contentAlignment = Alignment.Center
                        ) { Icon(Icons.Filled.PlayArrow, "Run", tint = Green) }
                    }
                }
            }
        }
    }

    if (editing) {
        Dialog(onDismissRequest = { editing = false }) {
            Card(shape = RoundedCornerShape(22.dp),
                colors = CardDefaults.cardColors(containerColor = CardBg)) {
                Column(Modifier.padding(18.dp)) {
                    Text("New script", color = Ink, fontWeight = FontWeight.Bold)
                    Spacer(Modifier.height(10.dp))
                    OutlinedTextField(
                        value = draft, onValueChange = { draft = it },
                        modifier = Modifier.fillMaxWidth().height(220.dp),
                        textStyle = MaterialTheme.typography.bodySmall.copy(
                            fontFamily = FontFamily.Monospace, color = Ink),
                        placeholder = { Text("print('hi')", color = Dim) }
                    )
                    Spacer(Modifier.height(10.dp))
                    Row(horizontalArrangement = Arrangement.End,
                        modifier = Modifier.fillMaxWidth()) {
                        TextButton(onClick = { editing = false }) {
                            Text("Cancel", color = Dim)
                        }
                        Spacer(Modifier.width(8.dp))
                        Button(
                            onClick = {
                                if (draft.isNotBlank()) Injector.execute(draft)
                                editing = false
                            },
                            colors = ButtonDefaults.buttonColors(
                                containerColor = Cyan, contentColor = Bg0)
                        ) { Text("Execute") }
                    }
                }
            }
        }
    }
}

@Composable
private fun ConsoleScreen() {
    val logs by ExecutorBridge.logs.collectAsState()
    Column(Modifier.fillMaxSize().padding(20.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("Console", fontSize = 26.sp, fontWeight = FontWeight.Bold, color = Ink)
            Spacer(Modifier.weight(1f))
            Box(
                Modifier.size(44.dp).background(Color(0xFF12283A), CircleShape)
                    .clickable { ExecutorBridge.clear() },
                contentAlignment = Alignment.Center
            ) { Icon(Icons.Filled.DeleteSweep, "Clear", tint = Dim) }
        }
        Spacer(Modifier.height(12.dp))
        if (logs.isEmpty()) {
            Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                Text("no output yet", color = Dim, fontFamily = FontFamily.Monospace)
            }
        } else {
            LazyColumn(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                items(logs, key = { it.id }) { line ->
                    Text(
                        line.text,
                        color = if (line.level == 2) Color(0xFFFF7A90) else Green,
                        fontSize = 12.sp, fontFamily = FontFamily.Monospace
                    )
                }
            }
        }
    }
}

@Composable
private fun SettingsScreen(ctx: Context) {
    var overlay by remember { mutableStateOf(false) }
    Column(Modifier.fillMaxSize().padding(20.dp)) {
        Text("Settings", fontSize = 26.sp, fontWeight = FontWeight.Bold, color = Ink)
        Spacer(Modifier.height(16.dp))
        Card(Modifier.fillMaxWidth(), shape = RoundedCornerShape(18.dp),
            colors = CardDefaults.cardColors(containerColor = CardBg)) {
            Column(Modifier.padding(16.dp)) {
                SettingRow("Floating overlay", "in-game bubble with quick execute") {
                    Switch(checked = overlay, onCheckedChange = {
                        overlay = it
                        if (it) startOverlay(ctx) else ctx.stopService(
                            Intent(ctx, OverlayService::class.java))
                    })
                }
            }
        }
        Spacer(Modifier.height(16.dp))
        Text(
            "robx runs scripts through a root-injected Luau VM. " +
                "Grant root (su) when prompted. Payloads live in /data/local/tmp/robx.",
            color = Dim, fontSize = 12.sp
        )
        Spacer(Modifier.height(24.dp))
        Box(Modifier.fillMaxWidth().height(54.dp)
            .background(Brush.horizontalGradient(listOf(Cyan, Purple)), RoundedCornerShape(16.dp))
            .clickable { stopOverlayAndLog(ctx) }, contentAlignment = Alignment.Center) {
            Text("RUN DIAGNOSTICS", color = Bg0, fontWeight = FontWeight.Bold)
        }
    }
}

@Composable
private fun SettingRow(title: String, sub: String, trailing: @Composable () -> Unit) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(title, color = Ink, fontWeight = FontWeight.Medium)
            Text(sub, color = Dim, fontSize = 12.sp)
        }
        trailing()
    }
}

private fun startOverlay(ctx: Context) {
    if (!Settings.canDrawOverlays(ctx)) {
        val intent = Intent(
            Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
            Uri.parse("package:${ctx.packageName}")
        ).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        ctx.startActivity(intent)
        ExecutorBridge.log("grant 'draw over other apps', then tap Overlay again")
        return
    }
    ctx.startService(Intent(ctx, OverlayService::class.java))
    ExecutorBridge.log("overlay started")
}

private fun stopOverlayAndLog(ctx: Context) {
    val engine = readEngine(ctx)
    ExecutorBridge.log("robx ${Build.VERSION.RELEASE} · target ${engine.version} · ${engine.buildId}")
    Injector.execute("print('diagnostics', identifyexecutor())")
}
