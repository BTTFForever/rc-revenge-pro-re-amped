package io.github.bttfforever.rcreamped;

import android.content.Context;
import java.io.File;

/** The two game versions, as the Windows launcher has them (launcher/main.cpp, kReleases). */
enum Release {
    USA("usa", "USA", "SLUS-20153", "SLUS_201.53", "a3f472d489e688525ea5e5513ce4c9dc6e6acd93"),
    EUROPE("eu", "Europe", "SLES-50077", "SLES_500.77", "6957407aeb69c89f614a8a675bfcaae92dca83b3");

    final String id, label, code, elf, sha1;

    Release(String id, String label, String code, String elf, String sha1) {
        this.id = id;
        this.label = label;
        this.code = code;
        this.elf = elf;
        this.sha1 = sha1;
    }

    static Release byId(String id) {
        for (Release r : values()) {
            if (r.id.equals(id)) {
                return r;
            }
        }
        return null;
    }

    /** The app's folder in the phone's storage (Android/data/.../files), which a computer can read; else its private one. */
    static File appFolder(Context context) {
        File shared = context.getExternalFilesDir(null);
        return shared != null ? shared : context.getFilesDir();
    }

    /** This version's folder: game/ (the game file and the memory cards) and logs/. */
    File folder(Context context) {
        return new File(appFolder(context), id);
    }

    File elfFile(Context context) {
        return new File(new File(folder(context), "game"), elf);
    }
}
