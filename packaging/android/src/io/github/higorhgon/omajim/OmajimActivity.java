package io.github.higorhgon.omajim;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.view.Window;
import android.view.WindowManager;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsControllerCompat;
import org.qtproject.qt.android.bindings.QtActivity;

public class OmajimActivity extends QtActivity {
    @Override
    public void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        OmajimQrScanner.handleIntent(getIntent());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        OmajimQrScanner.handleIntent(intent);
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
}
