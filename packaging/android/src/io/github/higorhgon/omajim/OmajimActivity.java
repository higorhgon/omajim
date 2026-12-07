package io.github.higorhgon.omajim;

import android.content.Intent;
import org.qtproject.qt.android.bindings.QtActivity;

public class OmajimActivity extends QtActivity {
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
}
