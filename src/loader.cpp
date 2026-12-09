#include "executor.h"

#include <android/log.h>
#include <jni.h>

#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <lua.h>

#define LOG_TAG "robx"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

// ban_shield.cpp
extern "C" void robx_install_shield();

namespace {
JavaVM* g_jvm = nullptr;
robx::Executor* g_executor = nullptr;

// Attaches the calling thread to the JVM for the duration of a JNI call.
struct ScopedEnv {
    JNIEnv* env = nullptr;
    bool attached = false;
    ScopedEnv() {
        if (!g_jvm) return;
        jint r = g_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
        if (r == JNI_EDETACHED) {
            g_jvm->AttachCurrentThread(&env, nullptr);
            attached = true;
        } else if (r != JNI_OK) {
            env = nullptr;
        }
    }
    ~ScopedEnv() {
        if (attached) g_jvm->DetachCurrentThread();
    }
};

jobject currentActivity(JNIEnv* env) {
    if (!env) return nullptr;

    jclass activityThread = env->FindClass("android/app/ActivityThread");
    if (!activityThread) return nullptr;
    jmethodID current = env->GetStaticMethodID(
        activityThread, "currentActivityThread", "()Landroid/app/ActivityThread;");
    if (!current) return nullptr;
    jobject at = env->CallStaticObjectMethod(activityThread, current);
    if (!at) return nullptr;
    jmethodID getApp = env->GetMethodID(
        activityThread, "getApplication", "()Landroid/app/Application;");
    if (!getApp) return nullptr;
    jobject app = env->CallObjectMethod(at, getApp);
    env->DeleteLocalRef(activityThread);
    env->DeleteLocalRef(at);
    return app;
}

// IPC root lives inside the Roblox package data dir so the injected process
// (Roblox uid, own SELinux label) can read/write it without crossing into
// shell_data_file. Derived from our own cmdline.
// The app data dir is not always /data/user/0 (work profiles, cloned apps,
// secondary users). Find the dir for our package that is owned by our uid.
std::string findDataDir(const std::string& pkg) {
    uid_t uid = getuid();
    std::error_code ec;
    std::vector<std::string> cands;
    cands.push_back("/data/data/" + pkg);
    for (auto& e : std::filesystem::directory_iterator("/data/user", ec)) {
        if (!e.is_directory()) continue;
        cands.push_back(e.path().string() + "/" + pkg);
    }
    std::string firstExisting;
    for (const auto& c : cands) {
        struct stat st{};
        if (stat(c.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        if (firstExisting.empty()) firstExisting = c;
        if (st.st_uid == uid) return c;
    }
    return firstExisting;
}

std::string ipcRoot() {
    std::ifstream cmdline("/proc/self/cmdline", std::ios::binary);
    std::string pkg;
    if (cmdline && std::getline(cmdline, pkg, '\0') && !pkg.empty()) {
        auto colon = pkg.find(':');
        if (colon != std::string::npos) pkg = pkg.substr(0, colon);
        std::string dir = findDataDir(pkg);
        if (!dir.empty()) return dir + "/robx";
    }
    return "/data/local/tmp/robx";
}

void appendExecLog(const std::string& name, bool ok, const std::string& err) {
    // Result file so the companion app can show real outcomes.
    std::string path = ipcRoot() + "/exec.log";
    FILE* fp = std::fopen(path.c_str(), "a");
    if (!fp) return;
    if (ok)
        std::fprintf(fp, "OK %s\n", name.c_str());
    else
        std::fprintf(fp, "ERR %s: %s\n", name.c_str(), err.c_str());
    std::fflush(fp);
    fchmod(fileno(fp), 0666);
    std::fclose(fp);
}

void runScriptFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) {
        appendExecLog(path, false, "cannot open script");
        return;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    std::string err;
    std::string name = std::filesystem::path(path).filename().string();
    if (!g_executor->run(ss.str(), err)) {
        LOGE("script %s failed: %s", path.c_str(), err.c_str());
        appendExecLog(name, false, err);
    } else {
        LOGI("script %s ran clean", path.c_str());
        appendExecLog(name, true, "");
    }
}
} // namespace

extern "C" bool robx_set_clipboard(const char* text) {
    ScopedEnv scope;
    JNIEnv* env = scope.env;
    if (!env) return false;

    jobject context = currentActivity(env);
    if (!context) return false;

    jclass ctxClass = env->GetObjectClass(context);
    jmethodID getService = env->GetMethodID(
        ctxClass, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
    if (!getService) return false;

    jstring svc = env->NewStringUTF("clipboard");
    jobject manager = env->CallObjectMethod(context, getService, svc);
    if (!manager) return false;

    jclass mgrClass = env->GetObjectClass(manager);
    jmethodID setText = env->GetMethodID(
        mgrClass, "setText", "(Ljava/lang/CharSequence;)V");
    if (!setText) return false;

    jstring jtext = env->NewStringUTF(text);
    env->CallVoidMethod(manager, setText, jtext);

    env->DeleteLocalRef(jtext);
    env->DeleteLocalRef(mgrClass);
    env->DeleteLocalRef(manager);
    env->DeleteLocalRef(svc);
    env->DeleteLocalRef(ctxClass);
    env->DeleteLocalRef(context);
    return !env->ExceptionCheck();
}

// Reads an InputStream fully into a std::string. Returns false on exception.
static bool readStream(JNIEnv* env, jobject stream, std::string& out) {
    if (!stream) return false;
    jclass isc = env->GetObjectClass(stream);
    jmethodID read = env->GetMethodID(isc, "read", "([B)I");
    if (!read) {
        env->DeleteLocalRef(isc);
        return false;
    }
    jbyteArray buf = env->NewByteArray(8192);
    while (true) {
        jint n = env->CallIntMethod(stream, read, buf);
        if (env->ExceptionCheck() || n <= 0) break;
        jbyte* p = env->GetByteArrayElements(buf, nullptr);
        if (p) {
            out.append(reinterpret_cast<char*>(p), static_cast<size_t>(n));
            env->ReleaseByteArrayElements(buf, p, JNI_ABORT);
        }
    }
    env->DeleteLocalRef(buf);
    env->DeleteLocalRef(isc);
    return !env->ExceptionCheck();
}

// JNI-backed HTTP so no external TLS/curl dependency ships. Runs on whatever
// thread the script called from; ScopedEnv attaches it.
extern "C" bool robx_http_request(const char* url, const char* method,
                                  const char* body, std::string* out,
                                  long* statusCode) {
    ScopedEnv scope;
    JNIEnv* env = scope.env;
    if (!env || !url) return false;
    *statusCode = -1;

    jclass urlClass = env->FindClass("java/net/URL");
    jmethodID urlCtor = env->GetMethodID(urlClass, "<init>", "(Ljava/lang/String;)V");
    jstring jurl = env->NewStringUTF(url);
    jobject u = env->NewObject(urlClass, urlCtor, jurl);
    if (env->ExceptionCheck() || !u) {
        env->ExceptionClear();
        return false;
    }

    jmethodID open = env->GetMethodID(urlClass, "openConnection",
                                      "()Ljava/net/URLConnection;");
    jobject conn = env->CallObjectMethod(u, open);
    jclass hc = env->FindClass("java/net/HttpURLConnection");
    if (env->ExceptionCheck() || !conn) {
        env->ExceptionClear();
        return false;
    }

    jmethodID setMethod = env->GetMethodID(hc, "setRequestMethod",
                                           "(Ljava/lang/String;)V");
    jstring jmethod = env->NewStringUTF(method ? method : "GET");
    env->CallVoidMethod(conn, setMethod, jmethod);

    jmethodID setUA = env->GetMethodID(hc, "setRequestProperty",
                                       "(Ljava/lang/String;Ljava/lang/String;)V");
    jstring uaKey = env->NewStringUTF("User-Agent");
    jstring uaVal = env->NewStringUTF("robx/1.0");
    env->CallVoidMethod(conn, setUA, uaKey, uaVal);

    env->CallVoidMethod(conn, env->GetMethodID(hc, "setConnectTimeout", "(I)V"), 15000);
    env->CallVoidMethod(conn, env->GetMethodID(hc, "setReadTimeout", "(I)V"), 15000);

    bool isPost = method && (std::strcmp(method, "POST") == 0 ||
                             std::strcmp(method, "PUT") == 0);
    if (isPost) {
        env->CallVoidMethod(conn, env->GetMethodID(hc, "setDoOutput", "(Z)V"), JNI_TRUE);
        jobject os = env->CallObjectMethod(conn,
            env->GetMethodID(hc, "getOutputStream", "()Ljava/io/OutputStream;"));
        if (os) {
            jclass osc = env->GetObjectClass(os);
            jmethodID write = env->GetMethodID(osc, "write", "([B)V");
            jstring jbody = env->NewStringUTF(body ? body : "");
            jmethodID getBytes = env->GetMethodID(
                env->FindClass("java/lang/String"), "getBytes", "()[B");
            auto arr = reinterpret_cast<jbyteArray>(
                env->CallObjectMethod(jbody, getBytes));
            env->CallVoidMethod(os, write, arr);
            env->DeleteLocalRef(arr);
            env->DeleteLocalRef(jbody);
            env->DeleteLocalRef(osc);
            env->DeleteLocalRef(os);
        }
    }

    jint code = env->CallIntMethod(conn, env->GetMethodID(hc, "getResponseCode", "()I"));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return false;
    }
    *statusCode = code;

    jmethodID getInput = env->GetMethodID(hc, "getInputStream",
                                          "()Ljava/io/InputStream;");
    jmethodID getErr = env->GetMethodID(hc, "getErrorStream",
                                        "()Ljava/io/InputStream;");
    jobject stream = (code >= 400)
        ? env->CallObjectMethod(conn, getErr)
        : env->CallObjectMethod(conn, getInput);
    // A 204/304 has no body; getInputStream may be empty but valid.
    if (stream) readStream(env, stream, *out);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    env->CallVoidMethod(conn, env->GetMethodID(hc, "disconnect", "()V"));
    env->DeleteLocalRef(stream);
    env->DeleteLocalRef(u);
    env->DeleteLocalRef(conn);
    env->DeleteLocalRef(jurl);
    env->DeleteLocalRef(jmethod);
    env->DeleteLocalRef(uaKey);
    env->DeleteLocalRef(uaVal);
    env->DeleteLocalRef(hc);
    env->DeleteLocalRef(urlClass);
    return true;
}

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
    g_jvm = vm;
    LOGI("JNI_OnLoad");
    return JNI_VERSION_1_6;
}

// Called by the patched library bootstrap after the process is up. Safe to
// call once; later calls are ignored.
extern "C" JNIEXPORT void robx_init() {
    if (g_executor) return;

    robx_install_shield();

    g_executor = new robx::Executor();
    if (!g_executor->initialize()) {
        LOGE("executor init failed");
        delete g_executor;
        g_executor = nullptr;
        return;
    }
    LOGI("executor ready, workspace=%s", g_executor->workspace().c_str());

    std::thread([] {
        // Footprint scrub: the mapping survives unlink, the on-disk artifact
        // does not. Re-staging happens on every launch.
        const std::string stage = ipcRoot();
        unlink((stage + "/robx.so").c_str());
        unlink("/data/local/tmp/robx/librobx.so");
        unlink("/data/local/tmp/robx/robx-inject");

        const std::string ws = g_executor->workspace();
        runScriptFile(ws + "/init.lua");

        const std::string dir = ws + "/autoexec";
        std::error_code ec;
        std::vector<std::string> scripts;
        for (auto& e : std::filesystem::directory_iterator(dir, ec)) {
            if (e.is_regular_file() && e.path().extension() == ".lua")
                scripts.push_back(e.path().string());
        }
        std::sort(scripts.begin(), scripts.end());
        for (const auto& s : scripts) runScriptFile(s);

        // Queue watcher: the companion app drops .lua files here (as root);
        // we execute them in the live VM and archive to done/. Everything is
        // inside our own data dir, so no shell_data_file cross-domain access.
        const std::string queue = stage + "/queue";
        const std::string done = stage + "/done";
        std::filesystem::create_directories(queue, ec);
        std::filesystem::create_directories(done, ec);
        chmod(stage.c_str(), 0777);
        chmod(queue.c_str(), 0777);
        chmod(done.c_str(), 0777);
        // Heartbeat: proves the watcher is alive to the companion app.
        {
            FILE* hb = std::fopen((stage + "/alive").c_str(), "w");
            if (hb) { std::fputs("1", hb); std::fflush(hb); fchmod(fileno(hb), 0666); std::fclose(hb); }
        }
        int tick = 0;
        for (;;) {
            if (++tick % 8 == 0) {
                FILE* hb = std::fopen((stage + "/alive").c_str(), "w");
                if (hb) { std::fputs("1", hb); std::fflush(hb); fchmod(fileno(hb), 0666); std::fclose(hb); }
            }
            std::vector<std::string> pending;
            std::error_code e2;
            for (auto& e : std::filesystem::directory_iterator(queue, e2)) {
                if (e.is_regular_file() && e.path().extension() == ".lua")
                    pending.push_back(e.path().string());
            }
            std::sort(pending.begin(), pending.end());
            for (const auto& p : pending) {
                runScriptFile(p);
                std::error_code e3;
                std::filesystem::rename(p, done + "/" + std::filesystem::path(p).filename().string(), e3);
                if (e3) std::filesystem::remove(p, e3);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }).detach();
}
