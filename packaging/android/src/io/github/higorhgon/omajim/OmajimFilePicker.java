package io.github.higorhgon.omajim;

import android.app.Activity;
import android.content.ClipData;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

public final class OmajimFilePicker {
    public static final int REQUEST_CODE = 0x0A11;
    public static final int REQUEST_CODE_STICKERS = 0x0A12;
    public static final int REQUEST_CODE_MULTIPLE = 0x0A13;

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

    public static boolean openFiles(Activity activity) {
        if (activity == null) {
            return false;
        }
        activity.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
                intent.setType("*/*");
                activity.startActivityForResult(intent, REQUEST_CODE_MULTIPLE);
            } catch (Exception e) {
                nativeOnFailed(e.getMessage() != null ? e.getMessage() : "Couldn't open file picker.");
            }
        });
        return true;
    }

    public static boolean openWhatsAppStickers(Activity activity) {
        if (activity == null) {
            return false;
        }
        activity.runOnUiThread(() -> {
            try {
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                intent.addCategory(Intent.CATEGORY_OPENABLE);
                intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
                intent.setType("*/*");
                intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{
                        "image/webp", "image/png", "image/gif", "application/zip", "application/octet-stream"});
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    Uri initial = DocumentsContract.buildDocumentUri(
                            "com.android.externalstorage.documents",
                            "primary:Android/media/com.whatsapp/WhatsApp/Media/WhatsApp Stickers");
                    intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, initial);
                }
                activity.startActivityForResult(intent, REQUEST_CODE_STICKERS);
            } catch (Exception e) {
                nativeOnStickersPicked("");
            }
        });
        return true;
    }

    public static boolean handleActivityResult(Activity activity, int requestCode, int resultCode, Intent data) {
        if (requestCode == REQUEST_CODE_STICKERS) {
            if (resultCode != Activity.RESULT_OK || data == null) {
                nativeOnStickersPicked("");
                return true;
            }
            List<Uri> uris = new ArrayList<>();
            ClipData clip = data.getClipData();
            if (clip != null) {
                for (int i = 0; i < clip.getItemCount(); ++i) {
                    Uri u = clip.getItemAt(i).getUri();
                    if (u != null) {
                        uris.add(u);
                    }
                }
            } else if (data.getData() != null) {
                uris.add(data.getData());
            }
            if (uris.isEmpty()) {
                nativeOnStickersPicked("");
                return true;
            }
            new Thread(() -> {
                File dir = new File(activity.getCacheDir(), "wa_stickers");
                if (!dir.exists()) {
                    dir.mkdirs();
                }
                StringBuilder joined = new StringBuilder();
                int idx = 0;
                for (Uri uri : uris) {
                    try {
                        String rawName = resolveName(activity, uri);
                        String lower = rawName.toLowerCase(Locale.ROOT);
                        if (lower.endsWith(".zip") || lower.endsWith(".wastickers")) {
                            try (InputStream in = activity.getContentResolver().openInputStream(uri);
                                 ZipInputStream zis = in != null ? new ZipInputStream(in) : null) {
                                if (zis == null) {
                                    continue;
                                }
                                ZipEntry entry;
                                while ((entry = zis.getNextEntry()) != null) {
                                    if (entry.isDirectory()) {
                                        continue;
                                    }
                                    String eName = new File(entry.getName()).getName();
                                    String eLower = eName.toLowerCase(Locale.ROOT);
                                    if (!(eLower.endsWith(".webp") || eLower.endsWith(".png") || eLower.endsWith(".gif"))) {
                                        continue;
                                    }
                                    File outFile = new File(dir, (++idx) + "_" + eName.replace('/', '_').replace('\\', '_'));
                                    try (FileOutputStream out = new FileOutputStream(outFile)) {
                                        byte[] buf = new byte[16384];
                                        int n;
                                        while ((n = zis.read(buf)) > 0) {
                                            out.write(buf, 0, n);
                                        }
                                    }
                                    if (joined.length() > 0) {
                                        joined.append('\n');
                                    }
                                    joined.append(outFile.getAbsolutePath());
                                }
                            }
                            continue;
                        }
                        String name = (++idx) + "_" + rawName;
                        File outFile = new File(dir, name);
                        try (InputStream in = activity.getContentResolver().openInputStream(uri);
                             FileOutputStream out = new FileOutputStream(outFile)) {
                            if (in == null) {
                                continue;
                            }
                            byte[] buf = new byte[16384];
                            int n;
                            while ((n = in.read(buf)) > 0) {
                                out.write(buf, 0, n);
                            }
                        }
                        if (joined.length() > 0) {
                            joined.append('\n');
                        }
                        joined.append(outFile.getAbsolutePath());
                    } catch (Exception ignored) {
                    }
                }
                nativeOnStickersPicked(joined.toString());
            }).start();
            return true;
        }
        if (requestCode == REQUEST_CODE_MULTIPLE) {
            if (resultCode != Activity.RESULT_OK || data == null) {
                nativeOnPickedMultiple("");
                return true;
            }
            List<Uri> uris = new ArrayList<>();
            ClipData clip = data.getClipData();
            if (clip != null) {
                for (int i = 0; i < clip.getItemCount(); ++i) {
                    Uri u = clip.getItemAt(i).getUri();
                    if (u != null) {
                        uris.add(u);
                    }
                }
            } else if (data.getData() != null) {
                uris.add(data.getData());
            }
            if (uris.isEmpty()) {
                nativeOnPickedMultiple("");
                return true;
            }
            new Thread(() -> {
                try {
                    File dir = new File(activity.getCacheDir(), "picked");
                    if (!dir.exists()) {
                        dir.mkdirs();
                    }
                    StringBuilder joined = new StringBuilder();
                    int idx = 0;
                    for (Uri uri : uris) {
                        String name = resolveName(activity, uri);
                        File outFile = new File(dir, name);
                        if (outFile.exists() && uris.size() > 1) {
                            outFile = new File(dir, (++idx) + "_" + name);
                        }
                        try (InputStream in = activity.getContentResolver().openInputStream(uri);
                             FileOutputStream out = new FileOutputStream(outFile)) {
                            if (in == null) {
                                continue;
                            }
                            byte[] buf = new byte[16384];
                            int n;
                            while ((n = in.read(buf)) > 0) {
                                out.write(buf, 0, n);
                            }
                        }
                        if (joined.length() > 0) {
                            joined.append('\n');
                        }
                        joined.append(outFile.getAbsolutePath());
                    }
                    nativeOnPickedMultiple(joined.toString());
                } catch (Exception e) {
                    nativeOnFailed(e.getMessage() != null ? e.getMessage() : "Couldn't read the chosen files.");
                }
            }).start();
            return true;
        }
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
    private static native void nativeOnPickedMultiple(String joinedPaths);
    private static native void nativeOnFailed(String error);
    private static native void nativeOnStickersPicked(String joinedPaths);
}
