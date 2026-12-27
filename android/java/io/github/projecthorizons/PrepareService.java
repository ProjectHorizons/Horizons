// The game folder's preparation on the phone, as a foreground service (type specialUse): it takes an hour or more, and
// a plain background app would be stopped long before. It holds a partial wake lock, shows the progress in a
// notification (with Cancel) and gets the compiler ready; the preparation itself runs in the launcher's library
// (launcher/prepare_job.cpp), whose page shows the same status.
//
// The tools are the APK's native libraries, the only files Android lets an app run (tools/android/build_android.sh):
// libzig.so (zig for aarch64-linux) and libspirv_harness.so (the shader tool, NativeAOT for linux-bionic-arm64), in
// the app's native library folder; zig's lib folder, assets/zig-lib.zip, goes to <files>/zig-lib once per app version
// and zig's cache to <cache>/zig-cache (the app's own storage, off the FUSE of the shared one), removed once done.
package io.github.projecthorizons;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.graphics.drawable.Icon;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.file.Files;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

import static io.github.projecthorizons.Launcher.bytes;
import static io.github.projecthorizons.Launcher.text;

public class PrepareService extends Service {
    private static final String CHANNEL = "prepare", ACTION_CANCEL = "io.github.projecthorizons.PREPARE_CANCEL";
    private static final int NOTE_RUNNING = 1, NOTE_DONE = 2;
    // From begin() to the end. False in a process Android started for a notification alone, where the launcher's library
    // is not loaded.
    private static volatile boolean active;
    private static Thread worker;

    private PowerManager.WakeLock wake;

    private static String t(String key) { return text(Launcher.nativeText(bytes(key))); }

    // launcher/prepare_job.cpp has the options, and counts the preparation as running from here on.
    static void begin(Context c) {
        active = true;
        try {
            clearDone(c);
            c.startForegroundService(new Intent(c, PrepareService.class));
        } catch (Exception e) {  // Android refusing a foreground service now (the app not in front)
            active = false;
            Launcher.nativePrepareRun(bytes(String.valueOf(e.getMessage())), bytes(""), bytes(""));
        }
    }

    static void clearDone(Context c) { c.getSystemService(NotificationManager.class).cancel(NOTE_DONE); }

    @Override
    public IBinder onBind(Intent intent) { return null; }

    @Override
    public int onStartCommand(Intent intent, int flags, int id) {
        if (intent != null && ACTION_CANCEL.equals(intent.getAction())) {
            if (active) Launcher.nativePrepareCancel();
            else stopSelf();
            return START_NOT_STICKY;
        }
        if (!active) {
            stopSelf();
            return START_NOT_STICKY;
        }
        // Android asks for startForeground() soon after startForegroundService(), also when one is running already
        Notification n = running(t("launcher.prep.running_title"), "", 0);
        if (Build.VERSION.SDK_INT >= 34) startForeground(NOTE_RUNNING, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        else startForeground(NOTE_RUNNING, n);
        if (worker != null) return START_NOT_STICKY;  // ended() sees the new request
        wake = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "projecthorizons:prepare");
        wake.setReferenceCounted(false);
        wake.acquire();
        work();
        return START_NOT_STICKY;
    }

    private void work() {
        worker = new Thread(this::run, "prepare");
        worker.start();
    }

    // On the UI thread, as begin() and onStartCommand(): "Try again" pressed before run() saw the end is not lost.
    private void ended() {
        if (text(Launcher.nativePrepareStatus()).startsWith("waiting\n")) {
            work();
            return;
        }
        worker = null;
        active = false;
        wake.release();
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
    }

    private void run() {
        File lib = new File(getFilesDir(), "zig-lib"), cache = new File(getCacheDir(), "zig-cache");
        String error = "";
        try {
            unpack(lib);
            cache.mkdirs();
        } catch (Exception e) {
            error = String.valueOf(e.getMessage());
        }
        Launcher.nativePrepareRun(bytes(error), bytes(lib.getPath()), bytes(cache.getPath()));
        NotificationManager nm = getSystemService(NotificationManager.class);
        for (;;) {
            // running|waiting|done|stopped, title, text, per mille
            String[] s = text(Launcher.nativePrepareStatus()).split("\n", -1);
            if (s[0].equals("waiting")) break;  // for the next run()
            if (!s[0].equals("running")) {
                if (s[0].equals("done")) delete(cache);
                nm.notify(NOTE_DONE, builder().setContentTitle(s[1]).setContentText(s[2]).setAutoCancel(true)
                        .setStyle(new Notification.BigTextStyle().bigText(s[2])).build());
                break;
            }
            nm.notify(NOTE_RUNNING, running(s[1], s[2], Integer.parseInt(s[3])));
            try {
                Thread.sleep(1000);
            } catch (InterruptedException e) {
                // asked again
            }
        }
        getMainExecutor().execute(this::ended);
    }

    // zig's lib folder, when this version of the app has not unpacked it yet.
    private void unpack(File lib) throws Exception {
        File mark = new File(getFilesDir(), "zig-lib.version"), tmp = new File(getFilesDir(), "zig-lib.tmp");
        String version = String.valueOf(getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime);
        if (lib.isDirectory() && mark.isFile() && version.equals(text(Files.readAllBytes(mark.toPath())).trim())) return;
        getSystemService(NotificationManager.class).notify(NOTE_RUNNING,
                running(t("launcher.prep.running_title"), t("launcher.prep.unpacking"), 0));
        mark.delete();
        delete(tmp);
        delete(lib);
        unzip("zig-lib.zip", tmp);
        if (Launcher.nativePrepareCancelled()) return;
        if (!tmp.renameTo(lib)) throw new IOException("cannot rename " + tmp + " to " + lib);
        Files.write(mark.toPath(), bytes(version));
    }

    private void unzip(String asset, File to) throws IOException {
        String root = to.getCanonicalPath() + File.separator;
        byte[] buf = new byte[1 << 16];
        try (ZipInputStream z = new ZipInputStream(getAssets().open(asset))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null && !Launcher.nativePrepareCancelled(); ) {
                File f = new File(to, e.getName());
                if (!f.getCanonicalPath().startsWith(root)) continue;  // no entry outside the folder
                if (e.isDirectory()) {
                    f.mkdirs();
                    continue;
                }
                f.getParentFile().mkdirs();
                try (OutputStream o = new FileOutputStream(f)) {
                    for (int n; (n = z.read(buf)) > 0; ) o.write(buf, 0, n);
                }
            }
        }
    }

    private static void delete(File f) {
        File[] in = f.isDirectory() ? f.listFiles() : null;
        if (in != null)
            for (File c : in) delete(c);
        f.delete();
    }

    private Notification.Builder builder() {
        getSystemService(NotificationManager.class).createNotificationChannel(
                new NotificationChannel(CHANNEL, t("launcher.stage.prepare"), NotificationManager.IMPORTANCE_LOW));
        Intent open = new Intent(this, Launcher.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        return new Notification.Builder(this, CHANNEL)
                .setSmallIcon(android.R.drawable.stat_sys_download)
                .setContentIntent(PendingIntent.getActivity(this, 0, open,
                        PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT));
    }

    private Notification running(String title, String text, int permille) {
        Intent stop = new Intent(this, PrepareService.class).setAction(ACTION_CANCEL);
        return builder().setContentTitle(title).setContentText(text)
                .setProgress(1000, permille, false)
                .setOngoing(true)
                .setOnlyAlertOnce(true)
                .setCategory(Notification.CATEGORY_PROGRESS)
                .addAction(new Notification.Action.Builder(
                        Icon.createWithResource(this, android.R.drawable.ic_menu_close_clear_cancel), t("common.cancel"),
                        PendingIntent.getService(this, 1, stop, PendingIntent.FLAG_IMMUTABLE)).build())
                .build();
    }
}
