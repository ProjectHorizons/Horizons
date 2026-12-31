// Java from C++ in both of the app's libraries: the game's (libacnh.so, in NativeActivity) and the launcher's
// (libacnh_launcher.so, in SDL's activity). Each names its activity as it starts.
#pragma once

#include <jni.h>

namespace nx::plat {

void set_java_activity(JavaVM* vm, jobject activity);  // nullptr: it ended

// This thread's JNIEnv: attached for the scope when it was not already, and detached again at its end. A thread that
// ends while attached aborts the app (ART: "Native thread exited without calling DetachCurrentThread"), which is what
// the short-lived threads of Rustendo's sign-in and requests are.
struct JniScope {
    JNIEnv* env = nullptr;
    jobject activity = nullptr;  // for the scope: the activity can end meanwhile
    bool attached = false;
    JniScope();
    ~JniScope();
    JniScope(const JniScope&) = delete;
    JniScope& operator=(const JniScope&) = delete;
};

}  // namespace nx::plat
