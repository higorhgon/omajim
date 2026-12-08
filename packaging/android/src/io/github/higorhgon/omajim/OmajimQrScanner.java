package io.github.higorhgon.omajim;

import android.app.Activity;
import android.content.Intent;
import com.google.zxing.integration.android.IntentIntegrator;
import com.google.zxing.integration.android.IntentResult;

public final class OmajimQrScanner {
    public static final int REQUEST_CODE = IntentIntegrator.REQUEST_CODE;

    private OmajimQrScanner() {}

    public static boolean startScan(Activity activity) {
        if (activity == null) {
            return false;
        }
        activity.runOnUiThread(() -> {
            try {
                IntentIntegrator integrator = new IntentIntegrator(activity);
                integrator.setDesiredBarcodeFormats(IntentIntegrator.QR_CODE);
                integrator.setPrompt("Scan the QR code from Omajim desktop");
                integrator.setBeepEnabled(false);
                integrator.setOrientationLocked(false);
                integrator.initiateScan();
            } catch (Exception e) {
                nativeOnError(e.getMessage() != null ? e.getMessage() : "Camera scanner failed.");
            }
        });
        return true;
    }

    public static void handleIntent(Intent intent) {
        if (intent == null || !Intent.ACTION_VIEW.equals(intent.getAction()) || intent.getData() == null) {
            return;
        }
        String uri = intent.getDataString();
        if (uri != null && (uri.startsWith("omajim://login?")
                || (uri.startsWith("https://github.com/higorhgon/omajim/releases/") && uri.contains("#")))) {
            nativeOnResult(uri);
        }
    }

    public static boolean handleActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode != REQUEST_CODE) {
            return false;
        }
        IntentResult result = IntentIntegrator.parseActivityResult(requestCode, resultCode, data);
        if (result != null && result.getContents() != null && !result.getContents().isEmpty()) {
            nativeOnResult(result.getContents());
        }
        return true;
    }

    private static native void nativeOnResult(String value);
    private static native void nativeOnError(String error);
}
