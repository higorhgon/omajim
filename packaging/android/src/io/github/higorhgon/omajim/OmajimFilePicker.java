package io.github.higorhgon.omajim;

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;

public final class OmajimFilePicker {
    public static final int REQUEST_CODE = 0x0A11;

    private OmajimFilePicker() {}

    public static boolean openFile(Activity activity) {
        if (activity == null) {
            return false;
        }
        activity.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.setType("*/*");
                activity.startActivityForResult(intent, REQUEST_CODE);
            } catch (Exception e) {
                nativeOnFailed(e.getMessage() != null ? e.getMessage() : "Couldn't open file picker.");
            }
        });
        return true;
    }

    public static boolean handleActivityResult(Activity activity, int requestCode, int resultCode, Intent data) {
        if (requestCode != REQUEST_CODE) {
            return false;
        }
        if (resultCode != Activity.RESULT_OK || data == null || data.getData() == null) {
            nativeOnPicked("");
            return true;
        }
        Uri uri = data.getData();
        new Thread(() -> {
            try {
                String name = resolveName(activity, uri);
                File dir = new File(activity.getCacheDir(), "picked");
                if (!dir.exists()) {
                    dir.mkdirs();
                }
                File outFile = new File(dir, name);
                try (InputStream in = activity.getContentResolver().openInputStream(uri);
                     FileOutputStream out = new FileOutputStream(outFile)) {
                    if (in == null) {
                        nativeOnFailed("Couldn't read the chosen file.");
                        return;
                    }
                    byte[] buf = new byte[16384];
                    int n;
                    while ((n = in.read(buf)) > 0) {
                        out.write(buf, 0, n);
                    }
                }
                nativeOnPicked(outFile.getAbsolutePath());
            } catch (Exception e) {
                nativeOnFailed(e.getMessage() != null ? e.getMessage() : "Couldn't read the chosen file.");
            }
        }).start();
        return true;
    }

    private static String resolveName(Activity activity, Uri uri) {
        String name = null;
        try (Cursor cursor = activity.getContentResolver().query(uri, null, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int idx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (idx >= 0) {
                    name = cursor.getString(idx);
                }
            }
        } catch (Exception ignored) {
        }
        if (name == null || name.isEmpty()) {
            name = "attachment";
        }
        return name.replace('/', '_').replace('\\', '_');
    }

    private static native void nativeOnPicked(String path);
    private static native void nativeOnFailed(String error);
}
