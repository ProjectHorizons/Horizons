// android_java.h. The declarations of the calls are platform.h's.
#include "platform/android_java.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "platform/platform.h"
#include "saves/save_log.h"

namespace nx::plat {

namespace {
std::mutex g_lock;
JavaVM* g_vm = nullptr;
jobject g_activity = nullptr;  // a global reference
}  // namespace

JniScope::JniScope() {
    std::lock_guard lk(g_lock);
    if (!g_vm) return;
    if (g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        env = nullptr;
        if (g_vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) {
            env = nullptr;
            return;
        }
        attached = true;
    }
    if (g_activity) activity = env->NewLocalRef(g_activity);
}

JniScope::~JniScope() {
    if (activity) env->DeleteLocalRef(activity);
    if (attached) g_vm->DetachCurrentThread();
}

void set_java_activity(JavaVM* vm, jobject activity) {
    if (vm) {  // kept for good: another thread's JniScope may still have to detach
        std::lock_guard lk(g_lock);
        g_vm = vm;
    }
    JniScope jni;
    if (!jni.env) return;
    std::lock_guard lk(g_lock);
    if (g_activity) jni.env->DeleteGlobalRef(g_activity);
    g_activity = activity ? jni.env->NewGlobalRef(activity) : nullptr;
}

bool open_url_in_app(const std::string& url, const char* package) {
    JniScope jni;  // Rustendo's sign-in thread opens the browser and then ends
    JNIEnv* env = jni.env;
    if (!env || !jni.activity) return false;
    jobject act = jni.activity;
    jclass actc = env->GetObjectClass(act);
    jclass uric = env->FindClass("android/net/Uri");
    jobject uri = env->CallStaticObjectMethod(uric, env->GetStaticMethodID(uric, "parse", "(Ljava/lang/String;)Landroid/net/Uri;"),
                                              env->NewStringUTF(url.c_str()));
    jclass ic = env->FindClass("android/content/Intent");
    jmethodID start = env->GetMethodID(actc, "startActivity", "(Landroid/content/Intent;)V");
    // ACTION_VIEW in the app first (startActivity throws ActivityNotFoundException when it is not installed), then in
    // whatever opens links (the browser). FLAG_ACTIVITY_NEW_TASK: the game stays as it is behind it.
    for (const char* pkg : {package, static_cast<const char*>(nullptr)}) {
        jobject intent = env->NewObject(ic, env->GetMethodID(ic, "<init>", "(Ljava/lang/String;Landroid/net/Uri;)V"),
                                        env->NewStringUTF("android.intent.action.VIEW"), uri);
        env->CallObjectMethod(intent, env->GetMethodID(ic, "addFlags", "(I)Landroid/content/Intent;"), 0x10000000);
        if (pkg)
            env->CallObjectMethod(intent, env->GetMethodID(ic, "setPackage", "(Ljava/lang/String;)Landroid/content/Intent;"),
                                  env->NewStringUTF(pkg));
        env->CallVoidMethod(act, start, intent);
        if (!env->ExceptionCheck()) {
            nx::log("app: opened %s%s%s", url.c_str(), pkg ? " in " : "", pkg ? pkg : "");
            return true;
        }
        env->ExceptionClear();
        if (!pkg) break;
    }
    nx::log("app: nothing opens %s", url.c_str());
    return false;
}

bool open_sign_in(const std::string& url) {
    {
        JniScope jni;  // Rustendo's sign-in thread, which then waits for the redirect
        JNIEnv* env = jni.env;
        if (!env || !jni.activity) return false;
        jobject act = jni.activity;
        jclass actc = env->GetObjectClass(act);
        jclass ic = env->FindClass("android/content/Intent");
        if (!env->ExceptionCheck() && ic) {
            jobject intent = env->NewObject(ic, env->GetMethodID(ic, "<init>", "()V"));
            jobject pkg = env->CallObjectMethod(act, env->GetMethodID(actc, "getPackageName", "()Ljava/lang/String;"));
            env->CallObjectMethod(intent, env->GetMethodID(ic, "setClassName", "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;"),
                                  pkg, env->NewStringUTF("io.github.projecthorizons.SignIn"));
            env->CallObjectMethod(intent, env->GetMethodID(ic, "putExtra", "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;"),
                                  env->NewStringUTF("url"), env->NewStringUTF(url.c_str()));
            // No FLAG_ACTIVITY_NEW_TASK: the screen goes on top of the game, in its task, and closing it returns there.
            if (!env->ExceptionCheck())
                env->CallVoidMethod(act, env->GetMethodID(actc, "startActivity", "(Landroid/content/Intent;)V"), intent);
            if (!env->ExceptionCheck()) {
                nx::log("app: Rustendo's sign-in page opened in the app");
                return true;
            }
        }
        env->ExceptionClear();
    }
    nx::log("app: the sign-in screen did not start: the browser instead");
    return open_url_in_app(url, nullptr);
}

// rustendo_http.cpp on Android, where there is no curl: java.net.HttpURLConnection, so Android's own TLS and its
// certificate store check rustendo.network. Redirects are followed (same protocol); errors read the error stream.
bool https_request(const std::string& method, const std::string& url,
                   const std::vector<std::pair<std::string, std::string>>& headers, const std::string& body,
                   int& status, std::string& out, std::string& error) {
    status = 0, out.clear(), error.clear();
    JniScope jni;
    JNIEnv* env = jni.env;
    if (!env) {
        error = "no Java VM";
        return false;
    }
    std::vector<jobject> refs;  // local references, released at the end (a request can run on a long-lived thread)
    auto keep = [&](jobject o) { if (o) refs.push_back(o); return o; };
    auto failed = [&](const char* what) {
        if (!env->ExceptionCheck()) return false;
        jthrowable t = env->ExceptionOccurred();
        env->ExceptionClear();
        error = what;
        if (t) {
            // The exception's class (java.net.SocketTimeoutException), never its message: this text goes into the log,
            // which players post, and a connection's message can have the phone's own address.
            jclass tc = env->GetObjectClass(t), cc = env->GetObjectClass(tc);
            if (jmethodID name = env->GetMethodID(cc, "getName", "()Ljava/lang/String;")) {
                if (jstring m = static_cast<jstring>(env->CallObjectMethod(tc, name)); m && !env->ExceptionCheck()) {
                    const char* c = env->GetStringUTFChars(m, nullptr);
                    if (c) error += std::string(": ") + c, env->ReleaseStringUTFChars(m, c);
                    env->DeleteLocalRef(m);
                }
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(cc), env->DeleteLocalRef(tc), env->DeleteLocalRef(t);
        }
        return true;
    };
    auto done = [&](bool ok) {
        for (jobject o : refs) env->DeleteLocalRef(o);
        return ok;
    };
    jclass urlc = static_cast<jclass>(keep(env->FindClass("java/net/URL")));
    jclass connc = static_cast<jclass>(keep(env->FindClass("java/net/HttpURLConnection")));
    jclass osc = static_cast<jclass>(keep(env->FindClass("java/io/OutputStream")));
    jclass isc = static_cast<jclass>(keep(env->FindClass("java/io/InputStream")));
    if (failed("Java classes") || !urlc || !connc || !osc || !isc) return done(false);
    jobject u = keep(env->NewObject(urlc, env->GetMethodID(urlc, "<init>", "(Ljava/lang/String;)V"),
                                    keep(env->NewStringUTF(url.c_str()))));
    if (failed("bad URL")) return done(false);
    jobject conn = keep(env->CallObjectMethod(u, env->GetMethodID(urlc, "openConnection", "()Ljava/net/URLConnection;")));
    if (failed("could not open the connection") || !conn) return done(false);
    // Every call that may throw is checked before the next one: JNI must not be called with an exception pending.
    env->CallVoidMethod(conn, env->GetMethodID(connc, "setRequestMethod", "(Ljava/lang/String;)V"),
                        keep(env->NewStringUTF(method.c_str())));
    if (failed("bad method")) return done(false);
    env->CallVoidMethod(conn, env->GetMethodID(connc, "setConnectTimeout", "(I)V"), jint(15000));  // as curl's
    env->CallVoidMethod(conn, env->GetMethodID(connc, "setReadTimeout", "(I)V"), jint(45000));
    env->CallVoidMethod(conn, env->GetMethodID(connc, "setInstanceFollowRedirects", "(Z)V"), jboolean(JNI_TRUE));
    env->CallVoidMethod(conn, env->GetMethodID(connc, "setUseCaches", "(Z)V"), jboolean(JNI_FALSE));
    if (failed("could not set up the connection")) return done(false);
    jmethodID setp = env->GetMethodID(connc, "setRequestProperty", "(Ljava/lang/String;Ljava/lang/String;)V");
    for (const auto& [k, v] : headers) {
        env->CallVoidMethod(conn, setp, keep(env->NewStringUTF(k.c_str())), keep(env->NewStringUTF(v.c_str())));
        if (failed("bad request header")) return done(false);
    }
    if (!body.empty()) {
        env->CallVoidMethod(conn, env->GetMethodID(connc, "setDoOutput", "(Z)V"), jboolean(JNI_TRUE));
        jobject os = keep(env->CallObjectMethod(conn, env->GetMethodID(connc, "getOutputStream", "()Ljava/io/OutputStream;")));
        if (failed("could not connect") || !os) return done(false);
        jbyteArray b = static_cast<jbyteArray>(keep(env->NewByteArray(jsize(body.size()))));
        if (failed("out of memory") || !b) return done(false);
        env->SetByteArrayRegion(b, 0, jsize(body.size()), reinterpret_cast<const jbyte*>(body.data()));
        env->CallVoidMethod(os, env->GetMethodID(osc, "write", "([B)V"), b);
        if (failed("could not send the request")) return done(false);
        env->CallVoidMethod(os, env->GetMethodID(osc, "close", "()V"));
        if (failed("could not send the request")) return done(false);
    }
    status = env->CallIntMethod(conn, env->GetMethodID(connc, "getResponseCode", "()I"));
    if (failed("no response") || status <= 0) {  // -1: not a valid HTTP response
        if (status <= 0 && error.empty()) error = "not a valid HTTP response";
        status = 0;
        return done(false);
    }
    jobject in = keep(env->CallObjectMethod(conn, env->GetMethodID(connc, status >= 400 ? "getErrorStream" : "getInputStream",
                                                                    "()Ljava/io/InputStream;")));
    if (env->ExceptionCheck()) env->ExceptionClear(), in = nullptr;  // no body (a 204, or an error without one)
    if (in) {
        jbyteArray buf = static_cast<jbyteArray>(keep(env->NewByteArray(16384)));
        if (failed("out of memory") || !buf) return done(false);
        jmethodID rd = env->GetMethodID(isc, "read", "([B)I");
        for (;;) {
            const jint n = env->CallIntMethod(in, rd, buf);
            if (failed("the response was cut off")) return done(false);
            if (n < 0) break;
            const size_t at = out.size();
            out.resize(at + size_t(n));
            env->GetByteArrayRegion(buf, 0, n, reinterpret_cast<jbyte*>(out.data() + at));
            if (out.size() > (16u << 20)) {  // the account API's answers are small
                error = "response too large";
                break;
            }
        }
        env->CallVoidMethod(in, env->GetMethodID(isc, "close", "()V"));
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    env->CallVoidMethod(conn, env->GetMethodID(connc, "disconnect", "()V"));
    if (env->ExceptionCheck()) env->ExceptionClear();
    return done(error.empty());
}

}  // namespace nx::plat
