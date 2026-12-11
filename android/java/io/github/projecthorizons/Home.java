// The app's first screen: asks for the game folder, checks it and starts the game (android.app.NativeActivity,
// libacnh.so). The APK holds no game: the folder is one prepared from the player's own copy, on the phone itself
// (Prepare.java, from the ExeFS and RomFS they extracted with their emulator, or from their NX, NUP, NSP or XCI
// files), by Project Horizons on a computer (game/android-arm64/libacnh_game.so, romfs.pak, spirv.pak, ...;
// docs/ANDROID.md). A folder holding exefs/ and romfs/ that is no game folder yet, or game files picked, open
// Prepare. The folder chosen is kept in
// <files>/data_root.txt, which platform_android.cpp reads; next time the game starts right away. The launcher icon's
// shortcut "Change game folder" (res/xml/shortcuts.xml) asks again.
package io.github.projecthorizons;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

import static io.github.projecthorizons.Screen.t;

public class Home extends Activity {
    // What this phone's processor lacks ("" when nothing): the app is built for armv8.2-a+crypto, and its atomic
    // instructions (ARMv8.1) stop it on an older one with an illegal instruction, already as it loads.
    private static final String CPU_MISSING = cpuMissing();

    static {
        if (CPU_MISSING.isEmpty()) System.loadLibrary("acnh");
    }

    // Only "atomics" is asked of /proc/cpuinfo: every kernel reports it and no ARMv8.0 processor has it. Other features
    // (lrcpc) are missing from older kernels' lists even when the processor has them. A list that cannot be read, or is
    // none of a 64-bit ARM's, refuses no phone.
    private static String cpuMissing() {
        try (BufferedReader r = new BufferedReader(new FileReader("/proc/cpuinfo"))) {
            for (String line; (line = r.readLine()) != null; ) {
                if (!line.startsWith("Features")) continue;
                List<String> have = Arrays.asList(line.substring(line.indexOf(':') + 1).trim().split("\\s+"));
                if (!have.contains("asimd")) return "";  // not the 64-bit list
                return have.contains("atomics") ? "" : "atomics";
            }
        } catch (Exception e) {
            // not readable here
        }
        return "";
    }

    // platform_android.cpp: "" when the game library in `folder` loads (copied into `files` first), else why not.
    private static native String nativeLoadGame(String folder, String files);

    private static final int PICK = 1, PICK_FILES = 2;
    private static final String GAME_LIB = "libacnh_game.so";

    private LinearLayout box;
    private TextView message;
    private String waitingForAccess;  // a folder picked before the all-files permission was given
    private Intent waitingFiles;      // game files picked before it: resolved to paths once it is given
    private boolean busy;

    // The app started again in a new process (the chosen folder is saved: it opens straight into it). Android keeps a
    // closed app's process, with the game of the last folder still loaded.
    private void restartProcess() {
        Intent i = getPackageManager().getLaunchIntentForPackage(getPackageName());
        if (i != null) {
            i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
            startActivity(i);
        }
        finishAffinity();
        // as platform_android.cpp's restart_app (_exit): no atexit handlers or static destructors with native threads
        // still running
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (!CPU_MISSING.isEmpty()) {  // the native code cannot run here
            Screen.page(this, "Project Horizons").addView(Screen.text(this,
                    t("This phone's processor can't run the game: it needs a 64-bit ARMv8.2 processor (Snapdragon "
                                    + "845, 710 or newer, and most phones since 2019). Missing here: ",
                            "O processador deste celular não roda o jogo: ele precisa de um processador ARMv8.2 de 64 "
                                    + "bits (Snapdragon 845, 710 ou mais novo, e a maioria dos celulares desde 2019). "
                                    + "Falta neste: ") + CPU_MISSING + ".", 16, Screen.RED));
            return;
        }
        String error = getIntent().getStringExtra("error");
        if ("restart".equals(error)) {  // another folder than the game loaded in this process: a new process takes it
            restartProcess();
            return;
        }
        if (PrepareService.active()) {  // the game is being prepared: its screen
            startActivity(new Intent(this, Prepare.class));
            finish();
            return;
        }
        boolean ask = getIntent().getBooleanExtra("pick", false) || error != null;
        String saved = ask ? "" : readSaved();
        if (!saved.isEmpty() && hasPackage(new File(saved)) && canRead(saved)) {
            check(saved, true);  // the folder of last time: straight into the game
            return;
        }
        show(error != null ? explain(error) : null);
        if (error != null) offerAgain(readSaved(), error);
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (!CPU_MISSING.isEmpty()) return;
        // the game being prepared, or prepared and its end not seen yet: its screen (Android can bring this task to
        // the front with Home on top when the preparation's notification is tapped)
        if (PrepareService.active() || (PrepareService.phase == PrepareService.FINISHED && PrepareService.result != null)) {
            startActivity(new Intent(this, Prepare.class));
            return;
        }
        if (waitingForAccess != null && Environment.isExternalStorageManager()) {
            String f = waitingForAccess;
            waitingForAccess = null;
            check(f, false);
        }
        if (waitingFiles != null && Environment.isExternalStorageManager()) {
            Intent f = waitingFiles;
            waitingFiles = null;
            useFiles(f);
        }
    }

    // ---- the screen -------------------------------------------------------------------------------------------

    private void show(String note) {
        box = Screen.page(this, "Project Horizons");
        box.addView(Screen.text(this, t("Choose the game folder: one prepared before (on this phone or on a computer), "
                        + "or the folder holding the exefs and romfs you extracted from your own copy of the game with "
                        + "your emulator. Or choose the game files of your own copy: an NX or NUP file, or the NSP or "
                        + "XCI files of the game and its update 3.0.3 (with your keys). The app then prepares the game "
                        + "here.",
                "Escolha a pasta do jogo: uma preparada antes (neste celular ou num computador), ou a pasta com o "
                        + "exefs e o romfs que você extraiu da sua cópia do jogo com o seu emulador. Ou escolha os "
                        + "arquivos da sua cópia do jogo: um arquivo NX ou NUP, ou os arquivos NSP ou XCI do jogo e da "
                        + "atualização 3.0.3 (com as suas chaves). O app então prepara o jogo aqui."), 16, Screen.TEXT));
        message = Screen.text(this, note == null ? "" : note, 15, Screen.RED);
        message.setVisibility(note == null ? View.GONE : View.VISIBLE);
        box.addView(message);

        for (final String f : found())
            box.addView(Screen.button(this, t("Use the game found", "Usar o jogo encontrado") + " ("
                            + (f.startsWith("/storage/emulated") ? t("phone", "celular") : t("memory card", "cartão de memória"))
                            + ")", Screen.GREEN, v -> check(f, false)));
        box.addView(Screen.button(this, t("Choose the game folder", "Escolher a pasta do jogo"), Screen.BLUE, v -> pick()));
        box.addView(Screen.button(this, t("Choose game files (NX, NUP, NSP, XCI)", "Escolher arquivos do jogo (NX, NUP, NSP, XCI)"),
                Screen.WHITE, v -> pickFiles()));
    }

    private void say(String text, boolean error) {
        if (message == null) return;
        message.setTextColor(error ? Screen.RED : Screen.GREEN_TEXT);
        message.setText(text);
        message.setVisibility(View.VISIBLE);
    }

    private String explain(String why) {
        if (why.startsWith("abi"))
            return t("The game in this folder was prepared for another version of the app. Prepare it again (on this "
                            + "phone, below, or on a computer) or install the matching app.",
                    "O jogo desta pasta foi preparado para outra versão do app. Prepare de novo (neste celular, "
                            + "abaixo, ou num computador) ou instale o app da mesma versão.");
        if (why.startsWith("missing"))
            return t("This folder has neither a prepared game (" + GAME_LIB + ") nor the game's extracted files. "
                            + "Your NX or NUP file, or the NSP or XCI files of the game and its update 3.0.3, are "
                            + "chosen with \"Choose game files\" (NSP and XCI with your prod.keys). Or, with your "
                            + "emulator, extract the ExeFS and RomFS of your own copy of the game, with update 3.0.3 "
                            + "(Ryujinx: right-click the game, Extract Data; yuzu or Eden: Dump RomFS, and Dump ExeFS "
                            + "in the debug settings), into one folder as exefs and romfs, copy that folder to the "
                            + "phone and choose it here. The app prepares the game from them. A computer does that "
                            + "faster: Project Horizons's launcher there prepares a folder for Android too.",
                    "Esta pasta não tem nem o jogo preparado (" + GAME_LIB + ") nem os arquivos extraídos do jogo. "
                            + "O seu arquivo NX ou NUP, ou os arquivos NSP ou XCI do jogo e da atualização 3.0.3, são "
                            + "escolhidos em \"Escolher arquivos do jogo\" (NSP e XCI com o seu prod.keys). Ou, com o "
                            + "seu emulador, extraia o ExeFS e o RomFS da sua cópia do jogo, com a atualização 3.0.3 "
                            + "(Ryujinx: botão direito no jogo, Extract Data; yuzu ou Eden: Dump RomFS, e Dump ExeFS "
                            + "nas configurações de depuração), numa pasta como exefs e romfs, copie essa pasta para o "
                            + "celular e escolha-a aqui. O app prepara o jogo a partir deles. Um computador faz isso "
                            + "mais rápido: o launcher do Project Horizons nele também prepara uma pasta para Android.");
        if (why.contains("cannot locate symbol"))  // a library from ACNHRecomp-Importer before 1.0.4 (no DT_NEEDED)
            return t("The app can't load the game in this folder. Usually it was prepared by an older "
                            + "tool: prepare it again (on this phone, below, or on a "
                            + "computer), which keeps what was extracted and builds the library again. If it was "
                            + "prepared by something newer, update this app.\n\n" + why,
                    "O app não consegue carregar o jogo desta pasta. Normalmente ela foi preparada por uma "
                            + "ferramenta antiga: prepare de novo (neste celular, abaixo, "
                            + "ou num computador), o que reaproveita o que foi extraído e refaz a biblioteca. Se foi "
                            + "preparada por algo mais novo, atualize este app.\n\n" + why);
        if (why.equals("restart"))
            return t("Close the app and open it again to use another folder.",
                    "Feche o app e abra de novo para usar outra pasta.");
        return why;
    }

    // ---- folders ----------------------------------------------------------------------------------------------

    // The game's files as the player's emulator extracted them, not prepared yet: exefs/ and romfs/ (any case; or
    // extract/romfs/), or yuzu's and Eden's dump folder of the game (01006F8002326000/). prepare/io/inputs.h says it.
    static boolean extracted(File f) {
        if (f.getName().equalsIgnoreCase("01006F8002326000")) return true;
        boolean exefs = false, romfs = false;
        File[] in = f.listFiles();
        if (in == null) return false;
        for (File c : in) {
            if (!c.isDirectory()) continue;
            String n = c.getName();
            if (n.equalsIgnoreCase("exefs")) exefs = true;
            else if (n.equalsIgnoreCase("romfs") || n.equalsIgnoreCase("01006F8002326000")) romfs = true;
            else if (n.equalsIgnoreCase("extract") && new File(c, "romfs").isDirectory()) romfs = true;
            if (n.equalsIgnoreCase("01006F8002326000")) exefs = true;
        }
        return exefs && romfs;
    }

    private void openPrepare(String folder, String again) {
        Intent i = new Intent(this, Prepare.class).putExtra("source", folder);
        if (again != null) i.putExtra("out", again);
        startActivity(i);
    }

    // A game folder this app cannot load (prepared for another version, or by an Importer before 1.0.4) but holding
    // the game's ExeFS: prepared again here, where it is.
    private void offerAgain(final String folder, String why) {
        if (folder.isEmpty() || !(why.startsWith("abi") || why.contains("cannot locate symbol"))
                || !new File(folder, "exefs").isDirectory() || box == null)
            return;
        box.addView(Screen.button(this, t("Prepare it again on this phone", "Preparar de novo neste celular"),
                Screen.GREEN, v -> openPrepare(folder, folder)));
    }

    private static boolean hasPackage(File f) {
        // the game folder ACNHRecomp-Importer prepares (game/android-arm64/), or one tools/android/android_install.sh filled
        return (new File(f, "game/android-arm64/" + GAME_LIB).isFile() || new File(f, GAME_LIB).isFile())
                && new File(f, "analysis/main.bin").isFile();
    }

    // The app's own folders (phone and memory card) where tools/android/android_install.sh puts the game: readable without
    // any permission, and not offered by the system's folder picker.
    private List<String> found() {
        List<String> out = new ArrayList<>();
        for (File f : getExternalFilesDirs(null))
            if (f != null && hasPackage(f)) out.add(f.getAbsolutePath());
        return out;
    }

    private boolean ownFolder(String path) {
        for (File f : getExternalFilesDirs(null))
            if (f != null && path.startsWith(f.getAbsolutePath())) return true;
        return false;
    }

    private boolean canRead(String path) { return ownFolder(path) || Environment.isExternalStorageManager(); }

    private String readSaved() {
        try {
            return new String(Files.readAllBytes(new File(getFilesDir(), "data_root.txt").toPath()),
                    StandardCharsets.UTF_8).trim();
        } catch (Exception e) {
            return "";
        }
    }

    private void pick() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        try {
            startActivityForResult(i, PICK);
        } catch (Exception e) {
            say(t("This phone has no folder picker.", "Este celular não tem seletor de pastas."), true);
        }
    }

    // The base game and its update together: several files at once. Any type: NX, NUP, NSP and XCI have no MIME type
    // of their own.
    private void pickFiles() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
                .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try {
            startActivityForResult(i, PICK_FILES);
        } catch (Exception e) {
            say(t("This phone has no file picker.", "Este celular não tem seletor de arquivos."), true);
        }
    }

    // A file's name the preparation takes as the game's files (archive.h is_archive and is_package).
    static boolean gameFile(String path) {
        String n = path.toLowerCase(java.util.Locale.ROOT);
        return n.endsWith(".nx") || n.endsWith(".nup") || n.endsWith(".nsp") || n.endsWith(".xci");
    }

    private void useFiles(Intent data) {
        String files = filesPicked(data);
        if (files.isEmpty()) return;
        if (files.startsWith("!")) say(files.substring(1), true);
        else openPrepare(files, null);
    }

    // The files picked, one path a line, or why not (an error starting with "!").
    private String filesPicked(Intent data) {
        List<Uri> uris = new ArrayList<>();
        if (data.getClipData() != null)
            for (int k = 0; k < data.getClipData().getItemCount(); k++) uris.add(data.getClipData().getItemAt(k).getUri());
        else if (data.getData() != null)
            uris.add(data.getData());
        StringBuilder out = new StringBuilder();
        for (Uri u : uris) {
            String p = Picker.pathOfDocument(this, u);
            if (p == null)
                return "!" + t("The app can't find where this file is. In the file picker, open the menu and choose "
                                + "the phone's storage or the memory card, then go to the file from there (not from "
                                + "Recent, an app or a cloud).",
                        "O app não consegue achar onde este arquivo está. No seletor de arquivos, abra o menu e escolha o "
                                + "armazenamento do celular ou o cartão de memória, e vá até o arquivo a partir dali (não "
                                + "de Recentes, de um app ou de uma nuvem).");
            if (!gameFile(p))
                return "!" + new File(p).getName() + t(" is not an NX, NUP, NSP or XCI file. An extracted ExeFS and RomFS "
                                + "are chosen with \"Choose the game folder\".",
                        " não é um arquivo NX, NUP, NSP ou XCI. Um ExeFS e um RomFS extraídos são escolhidos em \"Escolher a "
                                + "pasta do jogo\".");
            if (out.length() > 0) out.append('\n');
            out.append(p);
        }
        return out.toString();
    }

    // A folder from the system picker as a path: "primary:Games/ACNH" is the phone's storage, "7EFF-EC74:ACNH" a
    // memory card (/storage/7EFF-EC74).
    private static String pathOf(Uri tree) {
        String id = DocumentsContract.getTreeDocumentId(tree);
        int colon = id.indexOf(':');
        String volume = colon < 0 ? id : id.substring(0, colon), rest = colon < 0 ? "" : id.substring(colon + 1);
        String base = volume.equals("primary") ? Environment.getExternalStorageDirectory().getAbsolutePath()
                                               : "/storage/" + volume;
        return rest.isEmpty() ? base : base + "/" + rest;
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == PICK_FILES && result == RESULT_OK && data != null) {
            if (message == null) show(null);
            // Asked before the paths are looked for: MediaStore lists Downloads' NSP and XCI files only with it.
            if (!Environment.isExternalStorageManager()) {
                waitingFiles = data;
                say(t("Allow access to all files for Project Horizons, then come back.",
                        "Permita o acesso a todos os arquivos para o Project Horizons e volte."), false);
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
                return;
            }
            useFiles(data);
            return;
        }
        if (request != PICK || result != RESULT_OK || data == null || data.getData() == null) return;
        String path = pathOf(data.getData());
        if (message == null) show(null);
        if (!canRead(path)) {
            // Reading the game's files from a folder of the phone's storage needs the all-files permission.
            waitingForAccess = path;
            say(t("Allow access to all files for Project Horizons, then come back.",
                    "Permita o acesso a todos os arquivos para o Project Horizons e volte."), false);
            Intent i = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName()));
            startActivity(i);
            return;
        }
        check(path, false);
    }

    // Loads the game library from the folder (in the background: the first time it is copied, a few seconds) and
    // starts the game, or says why not.
    private void check(final String folder, final boolean quiet) {
        if (busy) return;
        if (!hasPackage(new File(folder))) {
            if (extracted(new File(folder))) {  // the game's extracted files: prepared on the phone
                if (message == null) show(null);
                openPrepare(folder, null);
                return;
            }
            if (message == null) show(null);
            say(explain("missing") + "\n" + folder, true);
            return;
        }
        busy = true;
        if (!quiet) {
            if (message == null) show(null);
            say(t("Preparing the game...", "Preparando o jogo..."), false);
            ProgressBar p = new ProgressBar(this);
            p.setTag("progress");
            box.addView(p);
        }
        new Thread(() -> {
            final String why = nativeLoadGame(folder, getFilesDir().getAbsolutePath());
            runOnUiThread(() -> {
                busy = false;
                if (box != null) {
                    View p = box.findViewWithTag("progress");
                    if (p != null) box.removeView(p);
                }
                if (!why.isEmpty() && !why.equals("restart")) {
                    if (message == null) show(null);
                    say(explain(why), true);
                    offerAgain(folder, why);
                    return;
                }
                boolean saved = true;
                try (FileOutputStream o = new FileOutputStream(new File(getFilesDir(), "data_root.txt"))) {
                    o.write((folder + "\n").getBytes(StandardCharsets.UTF_8));
                } catch (Exception e) {
                    saved = false;  // the game still starts; next time the folder is asked for again
                }
                if (why.equals("restart")) {  // this process has another folder's game loaded: a new one takes this folder
                    if (saved) restartProcess();
                    else say(explain(why), true);  // not saved: a new process would not know the folder
                    return;
                }
                Intent game = new Intent();
                game.setClassName(getPackageName(), "android.app.NativeActivity");
                startActivity(game);
                finish();
            });
        }).start();
    }
}
