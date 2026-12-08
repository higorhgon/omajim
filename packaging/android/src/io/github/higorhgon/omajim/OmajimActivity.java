package io.github.higorhgon.omajim;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import androidx.core.app.ActivityCompat;
import androidx.core.content.ContextCompat;
import androidx.core.content.FileProvider;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;
import java.io.File;
import org.qtproject.qt.android.bindings.QtActivity;

public class OmajimActivity extends QtActivity {
    @Override
    public void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        OmajimQrScanner.handleIntent(getIntent());
        handleNotificationIntent(getIntent());
        if (Build.VERSION.SDK_INT >= 33
                && ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS)
                        != PackageManager.PERMISSION_GRANTED) {
            ActivityCompat.requestPermissions(this, new String[]{Manifest.permission.POST_NOTIFICATIONS}, 1001);
        }
        View content = findViewById(android.R.id.content);
        if (content != null) {
            ViewCompat.setOnApplyWindowInsetsListener(content, (v, insets) -> {
                int imeBottom = insets.getInsets(WindowInsetsCompat.Type.ime()).bottom;
                int navBottom = insets.getInsets(WindowInsetsCompat.Type.navigationBars()).bottom;
                try {
                    nativeOnImeInsetChanged(Math.max(0, imeBottom - navBottom));
                } catch (UnsatisfiedLinkError ignored) {
                }
                return ViewCompat.onApplyWindowInsets(v, insets);
            });
            ViewCompat.requestApplyInsets(content);
        }
    }

    private void handleNotificationIntent(Intent intent) {
        if (intent == null) {
            return;
        }
        String key = intent.getStringExtra("open_chat");
        if (key != null && !key.isEmpty()) {
            intent.removeExtra("open_chat");
            try {
                nativeOnNotificationClicked(key);
            } catch (UnsatisfiedLinkError ignored) {
            }
        }
    }

    private static native void nativeOnImeInsetChanged(int px);
    private static native void nativeOnNotificationClicked(String key);

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        OmajimQrScanner.handleIntent(intent);
        handleNotificationIntent(intent);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (OmajimQrScanner.handleActivityResult(requestCode, resultCode, data)) {
            return;
        }
        if (OmajimFilePicker.handleActivityResult(this, requestCode, resultCode, data)) {
            return;
        }
        super.onActivityResult(requestCode, resultCode, data);
    }

    @SuppressWarnings("deprecation")
    public static void applySystemBars(Activity activity, int argbColor, boolean lightIcons) {
        if (activity == null) {
            return;
        }
        activity.runOnUiThread(() -> {
            Window window = activity.getWindow();
            if (window == null) {
                return;
            }
            window.addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS);
            window.setStatusBarColor(argbColor);
            window.setNavigationBarColor(argbColor);
            window.getDecorView().setBackgroundColor(argbColor);
            WindowInsetsControllerCompat controller =
                    WindowCompat.getInsetsController(window, window.getDecorView());
            if (controller != null) {
                controller.setAppearanceLightStatusBars(lightIcons);
                controller.setAppearanceLightNavigationBars(lightIcons);
            }
        });
    }

    public static boolean installApk(Activity activity, String filePath) {
        if (activity == null || filePath == null || filePath.isEmpty()) {
            return false;
        }
        try {
            File apkFile = new File(filePath);
            if (!apkFile.exists()) {
                return false;
            }
            Uri uri = FileProvider.getUriForFile(
                    activity,
                    activity.getPackageName() + ".qtprovider",
                    apkFile);
            Intent intent = new Intent(Intent.ACTION_VIEW);
            intent.setDataAndType(uri, "application/vnd.android.package-archive");
            intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);
            activity.startActivity(intent);
            return true;
        } catch (Exception e) {
            return false;
        }
    }
}
