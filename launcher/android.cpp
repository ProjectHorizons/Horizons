// android.h, the calls Java makes (Launcher.java, PrepareService.java), and Android's answers to what desktop.cpp and
// pipeline.cpp do on a computer.
#include "android.h"

#include <SDL3/SDL.h>
#include <jni.h>
#include <sys/stat.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <thread>

#include "platform/android_java.h"
#include "pages.h"
#include "prepare_job.h"
#include "saves/save_log.h"
#include "touch.h"
#include "ui/i18n.h"

namespace nx::plat {
void set_window_icon(SDL_Window*) {}  // the app's own
}  // namespace nx::plat

namespace launcher {

namespace {

using nx::plat::JniScope;

// Text as UTF-8 bytes: JNI's own strings are "modified UTF-8", wrong for a file name with an emoji.
jbyteArray to_java(JNIEnv* env, const std::string& s) {
    jbyteArray a = env->NewByteArray(jsize(s.size()));
    if (a) env->SetByteArrayRegion(a, 0, jsize(s.size()), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

std::string from_java(JNIEnv* env, jbyteArray a) {
    std::string s(a ? size_t(env->GetArrayLength(a)) : 0, '\0');
    if (a) env->GetByteArrayRegion(a, 0, jsize(s.size()), reinterpret_cast<jbyte*>(s.data()));
    return s;
}

// Launcher.<method>(byte[]) -> byte[]
std::string java(const char* method, const std::string& arg = "") {
    JniScope jni;
    if (!jni.env || !jni.activity) return "";
    jclass c = jni.env->GetObjectClass(jni.activity);
    jmethodID m = jni.env->GetMethodID(c, method, "([B)[B");
    jbyteArray a = to_java(jni.env, arg);
    std::string out;
    if (m && a) {
        auto r = static_cast<jbyteArray>(jni.env->CallObjectMethod(jni.activity, m, a));
        if (!jni.env->ExceptionCheck()) out = from_java(jni.env, r);
        if (r) jni.env->DeleteLocalRef(r);
    }
    if (jni.env->ExceptionCheck()) jni.env->ExceptionDescribe(), jni.env->ExceptionClear();
    if (a) jni.env->DeleteLocalRef(a);
    jni.env->DeleteLocalRef(c);
    return out;
}

std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    for (size_t a = 0; a < text.size();) {
        const size_t b = std::min(text.find('\n', a), text.size());
        if (b > a) out.push_back(text.substr(a, b - a));
        a = b + 1;
    }
    return out;
}

void wake() {  // the frame loop sleeps while nothing happens
    SDL_Event e{};
    e.type = SDL_EVENT_USER;
    SDL_PushEvent(&e);
}

std::string data_root_file() { return std::string(SDL_GetAndroidInternalStoragePath()) + "/data_root.txt"; }

std::mutex g_launch_lock;
bool g_launch_failed = false;
std::string g_launch_error;

std::mutex g_insets_lock;
Insets g_insets;

}  // namespace

void android_start() {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    JavaVM* vm = nullptr;
    env->GetJavaVM(&vm);
    nx::plat::set_java_activity(vm, activity);
    env->DeleteLocalRef(activity);
    // The app's process outlives this activity while a preparation runs: SDL ends it by default instead.
    SDL_SetHint(SDL_HINT_ANDROID_ALLOW_RECREATE_ACTIVITY, "1");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");  // Back is a key (main.cpp)
    setenv("HOME", SDL_GetAndroidInternalStoragePath(), 1);
    const std::string tmp = std::string(SDL_GetAndroidCachePath()) + "/launcher";
    mkdir(tmp.c_str(), 0700);
    setenv("TMPDIR", tmp.c_str(), 1);
}

void android_end() { nx::plat::set_java_activity(nullptr, nullptr); }
void android_first_frame() { java("firstFrame"); }
std::string android_opened_for() { return java("openedFor"); }

std::string saved_game_folder() {
    std::ifstream f(data_root_file());
    std::string folder;
    std::getline(f, folder);
    while (!folder.empty() && (folder.back() == '\r' || folder.back() == ' ')) folder.pop_back();
    return folder;
}

void save_game_folder(const std::string& folder) {
    if (folder == saved_game_folder()) return;
    std::ofstream f(data_root_file(), std::ios::trunc);
    f << folder << "\n";
}

bool can_read(const std::string& path) { return java("canRead", path) == "1"; }
std::vector<std::string> app_folders() { return lines(java("appFolders")); }

void android_pick(int t, PickKind kind) {
    static const char* const kNames[] = {"folder", "files", "keys", "copy"};
    java("pick", std::to_string(t) + "\n" + kNames[int(kind)]);
}

void android_use(int t, const std::string& path) { java("use", std::to_string(t) + "\n" + path); }

bool launch_failed(std::string& why) {
    std::lock_guard lk(g_launch_lock);
    if (!g_launch_failed) return false;
    g_launch_failed = false;
    why = g_launch_error;
    return true;
}

void to_background() { java("toBackground"); }
void prepare_begin() { java("prepareBegin"); }

Insets insets() {
    std::lock_guard lk(g_insets_lock);
    return g_insets;
}

// ---- desktop.cpp's and pipeline.cpp's -------------------------------------------------------------------------

DesktopResult add_to_desktop() { return {}; }
std::string current_version() { return NX_VERSION_STRING; }
bool updated_elsewhere() { return false; }
void update_check_start() {}
UpdateInfo update_info() {
    UpdateInfo u;
    u.done = true;
    return u;
}
bool update_can_install() { return false; }
void update_install_start() {}
UpdateProgress update_progress() { return {}; }
bool update_busy() { return false; }
void update_restart() {}
void update_cleanup() {}
bool register_discord_url(const std::string&) { return false; }

bool setup_supported() { return false; }
bool setup_start(const SetupArgs&, std::string&) { return false; }
void setup_cancel() {}
SetupState setup_state() { return {}; }
float setup_progress(const SetupState&) { return 0; }
void setup_lines(size_t, std::vector<std::string>&) {}
std::string setup_log_path() { return ""; }

bool launch_game(const Build& build, std::string&, SDL_Window*) {
    std::thread([folder = build.data] {
        const std::string why = java("play", folder);
        if (why.empty()) return;  // the game starts
        {
            std::lock_guard lk(g_launch_lock);
            g_launch_failed = true, g_launch_error = why;
        }
        wake();
    }).detach();
    return true;
}
bool shader_build_start(const Build&, std::string&) { return false; }
ShaderBuild shader_build_state() { return {}; }
void shader_build_cancel() {}
bool game_window_shown() { return false; }
void start_sound_play() {}
bool start_sound_playing() { return false; }
void open_folder(const std::string&) {}

}  // namespace launcher

// ---- the calls Java makes -------------------------------------------------------------------------------------

#define LAUNCHER_JNI(result, name) extern "C" JNIEXPORT result JNICALL Java_io_github_projecthorizons_Launcher_##name

LAUNCHER_JNI(jbyteArray, nativeText)(JNIEnv* env, jclass, jbyteArray key) {
    return launcher::to_java(env, nx::ui::tr(launcher::from_java(env, key).c_str()));
}

LAUNCHER_JNI(void, nativePicked)(JNIEnv* env, jclass, jint target, jbyteArray paths) {
    launcher::picked(target, launcher::lines(launcher::from_java(env, paths)));
    launcher::wake();
}

LAUNCHER_JNI(void, nativeRefused)(JNIEnv* env, jclass, jbyteArray key, jbyteArray arg) {
    launcher::pick_refused(nx::ui::trf(launcher::from_java(env, key).c_str(), launcher::from_java(env, arg)));
    launcher::wake();
}

// The icon's "Change game folder", with the launcher already open.
LAUNCHER_JNI(void, nativePickFolder)(JNIEnv*, jclass) {
    if (!launcher::prepare_running()) launcher::pick(launcher::kPickBuild);
}

LAUNCHER_JNI(void, nativeInsets)(JNIEnv*, jclass, jint top, jint bottom, jint left, jint right, jint keyboard) {
    {
        std::lock_guard lk(launcher::g_insets_lock);
        launcher::g_insets = {float(top), float(bottom), float(left), float(right), float(keyboard)};
    }
    launcher::wake();
}

LAUNCHER_JNI(void, nativePrepareRun)(JNIEnv* env, jclass, jbyteArray error, jbyteArray zig_lib, jbyteArray cache) {
    launcher::prepare_run(launcher::from_java(env, error), launcher::from_java(env, zig_lib), launcher::from_java(env, cache));
}

LAUNCHER_JNI(void, nativePrepareCancel)(JNIEnv*, jclass) { launcher::prepare_cancel(); }
LAUNCHER_JNI(jboolean, nativePrepareCancelled)(JNIEnv*, jclass) { return launcher::prepare_cancelled(); }

// The notification's lines: "running", "waiting" (for nativePrepareRun), "done" or "stopped"; the title; the text; per mille done; the game folder.
LAUNCHER_JNI(jbyteArray, nativePrepareStatus)(JNIEnv* env, jclass) {
    const launcher::PrepareState s = launcher::prepare_state();
    const bool done = s.finished && s.rc == 0;
    std::string text = done ? nx::ui::tr("launcher.prep.tap_to_play") : launcher::prepare_summary(s);
    for (char& c : text)
        if (c == '\n') c = ' ';
    const char* title = nx::ui::tr(done              ? "launcher.done.title"
                                   : !s.finished     ? "launcher.prep.running_title"
                                   : s.rc == 4       ? "launcher.prep.stopped_title"
                                                     : "launcher.prep.failed_title");
    return launcher::to_java(env, std::string(launcher::prepare_waiting() ? "waiting" : s.running ? "running" : done ? "done" : "stopped") + "\n" + title + "\n" + text +
                                      "\n" + std::to_string(int(s.overall * 1000)) + "\n" + s.out);
}
