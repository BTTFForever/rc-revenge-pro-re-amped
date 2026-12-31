package io.github.bttfforever.rcreamped;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.util.Log;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.List;
import java.util.Locale;

/**
 * The start screen: pick the disc image once, then play. What the Windows launcher does (launcher/main.cpp): the image is
 * checked, its version found and the game file taken out of it; the image itself is read where it is.
 *
 * An .iso put into the app's own folder (Android/data/.../files) by hand is found too.
 */
public class StartActivity extends Activity {
    static final String TAG = "rcreamped";
    private static final int PICK = 1;
    private static final int BLUETOOTH = 2;

    private TextView message;
    private LinearLayout buttons;
    private boolean busy;
    private long gameStarted;
    private Release waiting; // started once the Bluetooth question is answered

    private SharedPreferences choices() {
        return getSharedPreferences("discs", MODE_PRIVATE);
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        int gap = (int) (16 * getResources().getDisplayMetrics().density);
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setGravity(Gravity.CENTER);
        page.setPadding(gap * 2, gap, gap * 2, gap);
        page.setFitsSystemWindows(true);
        TextView title = new TextView(this);
        title.setText(R.string.app_name);
        title.setTextSize(28);
        title.setGravity(Gravity.CENTER);
        title.setTextColor(0xffffffff);
        message = new TextView(this);
        message.setTextSize(16);
        message.setGravity(Gravity.CENTER);
        message.setPadding(0, gap, 0, gap);
        buttons = new LinearLayout(this);
        buttons.setGravity(Gravity.CENTER);
        page.addView(title);
        page.addView(message);
        page.addView(buttons);
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.addView(page);
        setContentView(scroll);
        if (state != null) {
            gameStarted = state.getLong("gameStarted");
        }
        show(null);
        adoptOwnFolder();
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        state.putLong("gameStarted", gameStarted);
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (gameStarted != 0) {
            String why = whyItEnded(gameStarted);
            if (why != null) {
                gameStarted = 0;
                show(why);
            }
        }
    }

    // ---- the page

    private Button button(String text, View.OnClickListener action) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextSize(18);
        b.setEnabled(!busy);
        b.setOnClickListener(action);
        buttons.addView(b);
        return b;
    }

    private void show(String text) {
        buttons.removeAllViews();
        int known = 0;
        for (Release r : Release.values()) {
            if (choices().getString(r.id, null) != null && r.elfFile(this).isFile()) {
                Button play = button("Play " + r.label, v -> play(r));
                if (known++ == 0) {
                    play.requestFocus();
                }
            }
        }
        button(known == 0 ? "Pick your disc image" : "Pick another disc image", v -> pick());
        message.setText(text != null ? text : known == 0
                ? "The game needs an image (.iso) of your own RC Revenge Pro disc, USA or Europe, on this phone.\n"
                  + "It is read where it is: nothing is copied but the small game file."
                : "A gamepad is needed: there are no touch controls yet.");
    }

    // ---- the disc image

    private void pick() {
        Intent open = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        // The Downloads folder first; the picker's own first page is a list of recent files.
        open.putExtra(DocumentsContract.EXTRA_INITIAL_URI,
                DocumentsContract.buildDocumentUri("com.android.externalstorage.documents", "primary:Download"));
        try {
            startActivityForResult(open, PICK);
        } catch (ActivityNotFoundException e) {
            show("This phone has no file picker. Copy the .iso into the folder\n" + Release.appFolder(this) + "\nand start the game again.");
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK || result != RESULT_OK || data == null || data.getData() == null) {
            return;
        }
        Uri uri = data.getData();
        try {
            getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException e) {
            Log.w(TAG, "the file's app gives no lasting permission", e); // works until the app is closed
        }
        check(uri, true);
    }

    /** The first .iso of each version lying in the app's folder, when that version has none picked. */
    private void adoptOwnFolder() {
        File[] files = Release.appFolder(this).listFiles((folder, name) -> name.toLowerCase(Locale.ROOT).endsWith(".iso"));
        if (files == null) {
            return;
        }
        for (File f : files) {
            Uri uri = Uri.fromFile(f);
            boolean known = false;
            for (Release r : Release.values()) {
                known |= uri.toString().equals(choices().getString(r.id, null)) && r.elfFile(this).isFile();
            }
            if (!known) {
                check(uri, false);
            }
        }
    }

    private void check(Uri uri, boolean picked) {
        busy = true;
        show("Checking the disc image…");
        new Thread(() -> {
            String text;
            Release found = null;
            try (ParcelFileDescriptor fd = getContentResolver().openFileDescriptor(uri, "r")) {
                if (fd == null) {
                    throw new IOException("no file");
                }
                try (FileInputStream in = new FileInputStream(fd.getFileDescriptor())) {
                    byte[][] elf = new byte[1][];
                    found = new DiscImage(in.getChannel()).identify(elf);
                    save(found, elf[0]);
                }
                text = "Found: RC Revenge Pro, " + found.label + " (" + found.code + "). Ready to play with a gamepad.";
            } catch (DiscImage.Problem e) {
                text = e.getMessage();
            } catch (IOException | RuntimeException e) {
                Log.w(TAG, "disc check", e);
                text = "The file could not be read: " + e.getMessage()
                        + "\nIf it is in cloud storage, download it to the phone first.";
            }
            final Release release = found;
            final String shown = text;
            runOnUiThread(() -> {
                busy = false;
                if (release != null && (picked || choices().getString(release.id, null) == null)) {
                    choices().edit().putString(release.id, uri.toString()).apply();
                }
                show(shown);
            });
        }, "disc check").start();
    }

    private void save(Release r, byte[] elf) throws IOException {
        File target = r.elfFile(this), part = new File(target.getPath() + ".part");
        File folder = target.getParentFile();
        if (!folder.isDirectory() && !folder.mkdirs()) {
            throw new IOException("cannot make the folder " + folder);
        }
        try (FileOutputStream out = new FileOutputStream(part)) {
            out.write(elf);
            out.getFD().sync();
        }
        if (!part.renameTo(target)) {
            throw new IOException("cannot write " + target);
        }
    }

    // ---- the game

    private void play(Release r) {
        Uri uri = Uri.parse(choices().getString(r.id, ""));
        try (ParcelFileDescriptor fd = getContentResolver().openFileDescriptor(uri, "r")) {
            if (fd == null) {
                throw new IOException("no file");
            }
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "disc image", e);
            choices().edit().remove(r.id).apply();
            show("The " + r.label + " disc image is not where it was (moved, renamed or deleted). Please pick it again.");
            return;
        }
        if (valveController() && !mayUseBluetooth(this)) {
            waiting = r;
            requestPermissions(new String[] {BLUETOOTH_CONNECT}, BLUETOOTH);
            return;
        }
        start(r, uri);
    }

    private static final String BLUETOOTH_CONNECT = "android.permission.BLUETOOTH_CONNECT"; // Android 12's

    static boolean mayUseBluetooth(Context context) {
        return Build.VERSION.SDK_INT < 31 || context.checkSelfPermission(BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED;
    }

    /** A Steam Controller is connected: to Android it is a keyboard and a mouse; SDL reads the rest of it itself. */
    static boolean valveController() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device != null && device.getVendorId() == 0x28de) {
                return true;
            }
        }
        return false;
    }

    @Override
    public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        Release r = waiting;
        waiting = null;
        if (request == BLUETOOTH && r != null) {
            start(r, Uri.parse(choices().getString(r.id, ""))); // whatever the answer: another gamepad may be there
        }
    }

    private void start(Release r, Uri uri) {
        gameStarted = System.currentTimeMillis();
        startActivity(new Intent(this, GameActivity.class).setData(uri).putExtra(GameActivity.RELEASE, r.id));
    }

    /** The game's last end in words; empty text for a normal one is null's place: the usual page. Null: it still runs. */
    private String whyItEnded(long since) {
        final String usual = "A gamepad is needed: there are no touch controls yet.";
        if (Build.VERSION.SDK_INT < 30) {
            return usual;
        }
        List<ApplicationExitInfo> ends = getSystemService(ActivityManager.class).getHistoricalProcessExitReasons(null, 0, 8);
        for (ApplicationExitInfo end : ends) {
            if (end.getTimestamp() < since || !end.getProcessName().endsWith(":game")) {
                continue;
            }
            Log.i(TAG, "the game ended: " + end);
            switch (end.getReason()) {
                case ApplicationExitInfo.REASON_EXIT_SELF:
                    return end.getStatus() == 0 ? usual : "The game stopped because of an error (status " + end.getStatus() + ").";
                case ApplicationExitInfo.REASON_CRASH:
                case ApplicationExitInfo.REASON_CRASH_NATIVE:
                case ApplicationExitInfo.REASON_INITIALIZATION_FAILURE:
                    return "The game stopped unexpectedly. Its log is in the app's folder (usa or eu, logs).";
                case ApplicationExitInfo.REASON_ANR:
                    return "The game stopped answering and was closed.";
                case ApplicationExitInfo.REASON_LOW_MEMORY:
                    return "The phone ran out of memory and closed the game.";
                default:
                    return usual;
            }
        }
        return null;
    }
}
