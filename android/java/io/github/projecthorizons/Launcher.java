// The app's first screen: the launcher's pages (launcher/), drawn by its own library in SDL's activity, as on a
// computer. This class is what only Java can do for them: the system's pickers and permissions, the keyboard's and
// the bars' sizes, starting the game (android.app.NativeActivity, libacnh.so) and the preparation's service. The other
// side is launcher/android.cpp; text crosses as UTF-8 bytes.
package io.github.projecthorizons;

import android.Manifest;
import android.content.Intent;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

import org.libsdl.app.SDLActivity;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

public class Launcher extends SDLActivity {
    private static final int PAGE = 0xFFF5F7E1;  // as the pages' background: what shows before the first of them
    private static final int PICK = 0x1000, ACCESS = 0x2000;  // requests; PICK holds the kind and the target
    private static final String[] KINDS = {"folder", "files", "keys", "copy"};
    private static final int FOLDER = 0, FILES = 1, KEYS = 2, COPY = 3;
    private static final int MAX_KEYS = 1 << 20;

    static native byte[] nativeText(byte[] key);
    private static native void nativePicked(int target, byte[] paths);
    private static native void nativeRefused(byte[] key, byte[] arg);
    private static native void nativeInsets(int top, int bottom, int left, int right, int keyboard);
    private static native void nativePickFolder();  // as Settings' "Change game folder"
    static native void nativePrepareRun(byte[] error, byte[] zigLib, byte[] cache);
    static native void nativePrepareCancel();
    static native boolean nativePrepareCancelled();
    static native byte[] nativePrepareStatus();

    private View cover;       // over the drawing surface, black until something is drawn
    private Runnable waiting;  // what goes on once the all-files access is given
    private boolean opened;

    static byte[] bytes(String s) { return s.getBytes(StandardCharsets.UTF_8); }
    static String text(byte[] b) { return new String(b, StandardCharsets.UTF_8); }

    @Override
    protected String[] getLibraries() { return new String[] {"SDL3", "acnh_launcher"}; }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (mSurface == null) return;  // SDL could not start, and says so itself
        mSurface.setDefaultFocusHighlightEnabled(false);
        getWindow().getDecorView().setBackgroundColor(PAGE);
        cover = new View(this);
        cover.setBackgroundColor(PAGE);
        mLayout.addView(cover, new android.widget.RelativeLayout.LayoutParams(-1, -1));
        // Nothing drawn: Android's start screen, with the icon, stays until there is a page (firstFrame)
        cover.getViewTreeObserver().addOnPreDrawListener(() -> cover == null);
        if (Build.VERSION.SDK_INT < 30) return;  // the system keeps the window clear of the bars and the keyboard
        getWindow().setDecorFitsSystemWindows(false);
        getWindow().setStatusBarColor(0);
        getWindow().setNavigationBarColor(0);
        int dark = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
        getWindow().getInsetsController().setSystemBarsAppearance(dark, dark);
        getWindow().getDecorView().setOnApplyWindowInsetsListener((v, i) -> {
            Insets b = i.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            nativeInsets(b.top, b.bottom, b.left, b.right, i.getInsets(WindowInsets.Type.ime()).bottom);
            return v.onApplyWindowInsets(i);
        });
    }

    // SDL waits here, up to half a second each time, for the resize of a window leaving full screen. This one is always
    // drawn under the bars and never resizes: SDL waits for a number alone, and takes none for 0.
    @Override
    protected boolean sendCommand(int command, Object data) {
        return super.sendCommand(command, command == COMMAND_CHANGE_WINDOW_STYLE && Integer.valueOf(0).equals(data) ? null : data);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        if (intent.hasExtra("pick")) nativePickFolder();
    }

    // ---- called by launcher/android.cpp, on its own threads ----------------------------------------------------

    public byte[] firstFrame(byte[] none) {
        runOnUiThread(() -> {
            if (cover != null) mLayout.removeView(cover);
            cover = null;
        });
        return none;
    }

    public byte[] openedFor(byte[] none) {
        Intent i = getIntent();
        String error = i.getStringExtra("error"), why = "";
        if (opened) return none;
        opened = true;
        if (i.hasExtra("play") || "restart".equals(error)) why = "play";
        else if (error != null) why = "error:" + error;
        else if (i.hasExtra("pick")) why = "pick";
        return bytes(why);
    }

    public byte[] canRead(byte[] path) { return bytes(readable(text(path)) ? "1" : ""); }

    public byte[] appFolders(byte[] none) {
        StringBuilder s = new StringBuilder();
        for (File f : getExternalFilesDirs(null)) if (f != null) s.append(f.getAbsolutePath()).append('\n');
        return bytes(s.toString());
    }

    public byte[] toBackground(byte[] none) {
        runOnUiThread(() -> moveTaskToBack(true));
        return none;
    }

    // "" when the game starts: this screen goes
    public byte[] play(byte[] path) {
        String why;
        try {
            why = Home.load(text(path), getFilesDir().getAbsolutePath());
        } catch (Throwable e) {  // a library that does not load
            why = e.toString();
        }
        if (why.equals("restart")) {
            runOnUiThread(this::restart);
            return new byte[0];
        }
        if (why.isEmpty()) runOnUiThread(() -> {
            PrepareService.clearDone(this);  // tapped later, it would open this screen over the game
            startActivity(new Intent().setClassName(getPackageName(), "android.app.NativeActivity"));
            finish();
        });
        return bytes(why);
    }

    // Android keeps a closed game's process, with its folder's code still loaded: another folder's needs a new one.
    private void restart() {
        startActivity(new Intent().setClassName(getPackageName(), "io.github.projecthorizons.Home").putExtra("play", true)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK));
        finishAffinity();
        // as platform_android.cpp's exit_process (_exit): no static destructors with native threads still running
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    public byte[] prepareBegin(byte[] none) {
        runOnUiThread(() -> {
            // a no only hides the notification
            if (Build.VERSION.SDK_INT >= 33) requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, 0);
            PrepareService.begin(this);
        });
        return none;
    }

    // ---- files and folders --------------------------------------------------------------------------------------

    public byte[] pick(byte[] arg) {
        String[] a = text(arg).split("\n");
        int target = Integer.parseInt(a[0]), kind = java.util.Arrays.asList(KINDS).indexOf(a[1]);
        Intent i = kind == FOLDER ? new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                // any type: the game's files and the keys have none of their own
                : new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
                          .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, kind != COPY);
        runOnUiThread(() -> {
            try {
                startActivityForResult(i, PICK | kind << 8 | target);
            } catch (Exception e) {
                refused("launcher.pick.none", "");
            }
        });
        return new byte[0];
    }

    public byte[] use(byte[] arg) {
        String[] a = text(arg).split("\n", 2);
        runOnUiThread(() -> withAccess(a[1], () -> nativePicked(Integer.parseInt(a[0]), bytes(a[1]))));
        return new byte[0];
    }

    private static void refused(String key, String arg) { nativeRefused(bytes(key), bytes(arg)); }

    private boolean readable(String path) {
        for (File f : getExternalFilesDirs(null))
            if (f != null && (path + "/").startsWith(f.getAbsolutePath() + "/")) return true;
        return (path + "/").startsWith(getFilesDir().getAbsolutePath() + "/") || allFiles();
    }

    private static boolean allFiles() { return Build.VERSION.SDK_INT >= 30 && Environment.isExternalStorageManager(); }

    // Reading the game's files where they are on the phone needs the all-files access: asked for when it is, then `go`.
    private void withAccess(String path, Runnable go) {
        if (path == null ? allFiles() : readable(path)) {
            go.run();
            return;
        }
        waiting = go;
        try {
            startActivityForResult(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName())), ACCESS);
        } catch (Exception e) {
            waiting = null;
            refused("launcher.pick.allow", "");
        }
    }

    @Override
    public void onActivityResult(int request, int result, Intent data) {
        if (request == ACCESS) {
            Runnable go = waiting;
            waiting = null;
            if (go != null && allFiles()) go.run();
            else if (go != null) refused("launcher.pick.allow", "");
            return;
        }
        if ((request & ~0xFFF) != PICK) {
            super.onActivityResult(request, result, data);
            return;
        }
        final int target = request & 0xFF, kind = request >> 8 & 0xF;
        final List<Uri> uris = new ArrayList<>();
        if (result == RESULT_OK && data != null) {
            if (data.getClipData() != null)
                for (int k = 0; k < data.getClipData().getItemCount(); k++) uris.add(data.getClipData().getItemAt(k).getUri());
            else if (data.getData() != null) uris.add(data.getData());
        }
        if (uris.isEmpty()) return;  // cancelled
        if (kind == FOLDER) {
            String path = Picker.pathOf(uris.get(0));
            withAccess(path, () -> nativePicked(target, bytes(path)));
        } else if (kind == FILES) {
            // asked before the paths are looked for: MediaStore lists Downloads' NSP and XCI files only with it
            withAccess(null, () -> paths(target, uris));
        } else {
            new Thread(() -> copies(target, kind, uris), "pick").start();  // maybe from a cloud
        }
    }

    // The preparation reads gigabytes from the files where they are, so each needs a path.
    private void paths(int target, List<Uri> uris) {
        StringBuilder all = new StringBuilder();
        for (Uri u : uris) {
            String p = Picker.pathOfDocument(this, u);
            if (p == null) {
                refused("launcher.pick.no_path", "");
                return;
            }
            String n = p.toLowerCase(Locale.ROOT);
            if (!n.endsWith(".nx") && !n.endsWith(".nup") && !n.endsWith(".nsp") && !n.endsWith(".xci")) {
                refused("launcher.pick.not_game", new File(p).getName());
                return;
            }
            all.append(p).append('\n');
        }
        nativePicked(target, bytes(all.toString()));
    }

    // Keys stay in the app's own folder; a zip in its cache, until it is imported.
    private void copies(int target, int kind, List<Uri> uris) {
        StringBuilder all = new StringBuilder();
        for (Uri u : uris) {
            String name = Picker.nameOf(this, u);
            if (name == null) name = "file";
            File to = new File(kind == KEYS ? getFilesDir() : getCacheDir(), kind == KEYS ? "keys" : name), tmp = new File(to + ".tmp");
            try (InputStream in = getContentResolver().openInputStream(u)) {
                if (kind == KEYS) {
                    byte[] keys = read(in);
                    // prod.keys names header_key; title.keys holds rights ids only
                    boolean prod = new String(keys, StandardCharsets.ISO_8859_1).toLowerCase(Locale.ROOT).contains("header_key");
                    to = new File(getFilesDir(), prod ? "prod.keys" : "title.keys");
                    Files.write(tmp.toPath(), keys);
                } else {
                    Files.copy(in, tmp.toPath(), StandardCopyOption.REPLACE_EXISTING);
                }
                Files.move(tmp.toPath(), to.toPath(), StandardCopyOption.REPLACE_EXISTING);
            } catch (Exception | OutOfMemoryError e) {
                tmp.delete();
                refused("launcher.pick.unreadable", name);
                return;
            }
            all.append(to).append('\n');
        }
        nativePicked(target, bytes(all.toString()));
    }

    private static byte[] read(InputStream in) throws java.io.IOException {
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        byte[] buf = new byte[1 << 16];
        for (int n; (n = in.read(buf)) > 0; ) {
            b.write(buf, 0, n);
            if (b.size() > MAX_KEYS) throw new java.io.IOException("too large to be keys");
        }
        return b.toByteArray();
    }
}
