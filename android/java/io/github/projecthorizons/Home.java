// The game's code from the player's game folder, loaded before the game's screen opens (Launcher.java). The APK holds
// none: docs/ANDROID.md. The app's icon, its shortcut and platform_android.cpp's open_home know the launcher by this
// name (an activity-alias in the manifest): it was the first screen of earlier versions, and home screens keep it.
package io.github.projecthorizons;

import java.io.BufferedReader;
import java.io.FileReader;
import java.util.Arrays;
import java.util.List;

final class Home {
    // The app is built for armv8.2-a+crypto: on a processor without its atomic instructions (ARMv8.1) libacnh.so stops
    // with an illegal instruction, already as it loads. The launcher's own code does not need them.
    private static final boolean CPU_OK = cpuOk();

    static {
        if (CPU_OK) System.loadLibrary("acnh");
    }

    private Home() {}

    // Only "atomics" is asked of /proc/cpuinfo: every kernel reports it and no ARMv8.0 processor has it. Other features
    // (lrcpc) are missing from older kernels' lists even when the processor has them. A list that cannot be read, or is
    // none of a 64-bit ARM's, refuses no phone.
    private static boolean cpuOk() {
        try (BufferedReader r = new BufferedReader(new FileReader("/proc/cpuinfo"))) {
            for (String line; (line = r.readLine()) != null; ) {
                if (!line.startsWith("Features")) continue;
                List<String> have = Arrays.asList(line.substring(line.indexOf(':') + 1).trim().split("\\s+"));
                return !have.contains("asimd") || have.contains("atomics");
            }
        } catch (Exception e) {
            // not readable here
        }
        return true;
    }

    // platform_android.cpp: "" when the game library in `folder` loads (copied into `files` first, a few seconds the
    // first time), "restart" when this process has another folder's, else why not.
    private static native String nativeLoadGame(String folder, String files);

    static String load(String folder, String files) { return CPU_OK ? nativeLoadGame(folder, files) : "ARMv8.1 atomics"; }
}
