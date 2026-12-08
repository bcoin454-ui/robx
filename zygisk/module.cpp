#include <android/log.h>
#include <dlfcn.h>

#include <string>

#include "zygisk.hpp"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "robx-zygisk", __VA_ARGS__)

namespace {

constexpr const char* kTargetPackage = "com.roblox.client";
constexpr const char* kExecutorLib =
    "/data/adb/modules/robx/lib/arm64/librobx.so";

class RobxModule : public zygisk::ModuleBase {
public:
    void onLoad(zygisk::Api* api, JNIEnv* env) override {
        api_ = api;
        env_ = env;
    }

    void preAppSpecialize(zygisk::AppSpecializeArgs* args) override {
        const char* niceName = nullptr;
        if (args->nice_name) {
            niceName = env_->GetStringUTFChars(args->nice_name, nullptr);
        }
        if (niceName && std::string(niceName) == kTargetPackage) {
            isTarget_ = true;
        }
        if (niceName) env_->ReleaseStringUTFChars(args->nice_name, niceName);

        if (!isTarget_) {
            api_->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
        }
    }

    void postAppSpecialize(const zygisk::AppSpecializeArgs*) override {
        if (!isTarget_) return;
        void* lib = dlopen(kExecutorLib, RTLD_NOW | RTLD_GLOBAL);
        if (!lib) {
            LOGI("dlopen failed: %s", dlerror());
            return;
        }
        auto init = reinterpret_cast<void (*)()>(dlsym(lib, "robx_init"));
        if (!init) {
            LOGI("robx_init missing");
            return;
        }
        LOGI("injecting executor into %s", kTargetPackage);
        init();
    }

private:
    zygisk::Api* api_ = nullptr;
    JNIEnv* env_ = nullptr;
    bool isTarget_ = false;
};

} // namespace

REGISTER_ZYGISK_MODULE(RobxModule)
