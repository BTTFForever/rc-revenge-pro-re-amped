package io.github.bttfforever.rcreamped;

import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.IOException;
import org.libsdl.app.SDLActivity;

/**
 * SDL's activity with one game version's library (librc_usa.so, librc_eu.so), in the process ":game". The library reads
 * the environment while it loads, so everything the Windows launcher sets for a start (launcher/main.cpp, play) is set
 * here first.
 */
public class GameActivity extends SDLActivity {
    static final String RELEASE = "release";

    private Release release;

    @Override
    protected void onCreate(Bundle state) {
        release = Release.byId(getIntent().getStringExtra(RELEASE));
        if (release == null) {
            release = Release.USA;
        }
        super.onCreate(state);
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "rc_" + release.id};
    }

    @Override
    protected String[] getArguments() {
        return new String[] {release.elfFile(this).getPath()};
    }

    @Override
    public void loadLibraries() {
        try {
            setEnvironment();
        } catch (ErrnoException | IOException | RuntimeException e) {
            Log.e(StartActivity.TAG, "the game's start", e);
        }
        super.loadLibraries();
    }

    private static void set(String name, String value) throws ErrnoException {
        Os.setenv(name, value, true);
    }

    private void setEnvironment() throws ErrnoException, IOException {
        File app = Release.appFolder(this), shaders = new File(getCacheDir(), release.id + "/shaders");
        shaders.mkdirs();
        set("RC_ANDROID_DATA", release.folder(this).getPath());
        set("HOME", app.getPath());
        set("XDG_CONFIG_HOME", app.getPath()); // rc-revenge-pro/settings.ini, shared by both versions as on Windows
        set("TMPDIR", getCacheDir().getPath());
        String[][] defaults = {
            {"PS2X_DEBUG_PANEL", "0"}, {"PS2X_GS_GPU", "1"}, {"PS2X_GS_HW", "1"}, {"PS2X_GS_THREAD", "1"}, {"PS2X_MTVU", "1"},
            {"PS2X_VU1_TIMING", "0"}, {"PS2X_EE_HOST_PACING", "1"}, {"PS2X_GS_SHADER_PRELOAD", "0"}, {"PS2X_GS_SHADER_CACHE", "1"},
            {"PS2X_GS_SHADER_CACHE_DIR", shaders.getPath()}, {"RC_TRACK_SHADER", "1"}, {"RC_VU1_REF", "0"},
            {"ICO_VK_PREROTATE", "0"}, // the system turns the picture: platform/vk_host.cpp draws it upright
        };
        for (String[] d : defaults) {
            set(d[0], d[1]);
        }
        // Steam Controllers: SDL looks once, when its first gamepad part starts, so before the game sets the same hint. "0"
        // without one, or SDL asks every player for the Bluetooth permission.
        boolean steam = StartActivity.mayUseBluetooth(this) || StartActivity.valveController();
        set("SDL_JOYSTICK_HIDAPI_STEAM", steam ? "1" : "0");
        // Tests: NAME=value lines in the app's folder, the switches a Windows run gets from its environment.
        File extra = new File(app, "env.txt");
        if (extra.isFile()) {
            try (BufferedReader in = new BufferedReader(new FileReader(extra))) {
                for (String line; (line = in.readLine()) != null; ) {
                    int equals = line.indexOf('=');
                    if (equals > 0 && line.charAt(0) != '#') {
                        set(line.substring(0, equals).trim(), line.substring(equals + 1).trim());
                    }
                }
            }
        }
        // The picked file, kept open for the game (runtime/ps2_disc_file.h): the picker grants the file, not its path.
        Uri disc = getIntent().getData();
        ParcelFileDescriptor fd = disc == null ? null : getContentResolver().openFileDescriptor(disc, "r");
        if (fd != null) {
            set("RC_DISC_IMAGE", "/rc-disc-fd/" + fd.detachFd());
        }
    }
}
