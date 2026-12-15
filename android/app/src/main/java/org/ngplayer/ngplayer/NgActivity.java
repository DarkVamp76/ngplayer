package org.ngplayer.ngplayer;

import android.content.ClipData;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.provider.OpenableColumns;
import android.view.View;
import android.view.WindowInsets;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import org.libsdl.app.SDLActivity;

/** ngPlayer: SDL does the window, the audio and the input; the player itself is native (libmain.so).
 *  Here: the safe-area insets and the system file dialog (called from android_glue.c). */
public class NgActivity extends SDLActivity {
    private static final int REQ_PICK = 4711;

    @Override protected String[] getLibraries() { return new String[] { "SDL2", "main" }; }

    /** {left, top, right, bottom} in pixels: system bars and display cutout (the window runs edge to edge). */
    public int[] getInsets() {
        int[] r = new int[4];
        try {
            View v = getWindow().getDecorView();
            WindowInsets wi = v.getRootWindowInsets();
            if (wi == null) return r;
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets in = wi.getInsetsIgnoringVisibility(
                    WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                r[0] = in.left; r[1] = in.top; r[2] = in.right; r[3] = in.bottom;
            } else {
                r[0] = wi.getSystemWindowInsetLeft(); r[1] = wi.getSystemWindowInsetTop();
                r[2] = wi.getSystemWindowInsetRight(); r[3] = wi.getSystemWindowInsetBottom();
            }
        } catch (Throwable t) { }
        return r;
    }

    /** The system file dialog (several files); the picked files are copied into the music folder, then announced as drops. */
    public void pickFiles() {
        runOnUiThread(new Runnable() { public void run() {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            i.addCategory(Intent.CATEGORY_OPENABLE);
            i.setType("*/*");
            i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            try { startActivityForResult(i, REQ_PICK); } catch (Throwable t) { }
        } });
    }

    @Override protected void onActivityResult(int req, int res, Intent data) {
        if (req != REQ_PICK) { super.onActivityResult(req, res, data); return; }
        if (res != RESULT_OK || data == null) return;
        final ArrayList<Uri> uris = new ArrayList<Uri>();
        ClipData cd = data.getClipData();
        if (cd != null) { for (int k = 0; k < cd.getItemCount(); k++) uris.add(cd.getItemAt(k).getUri()); }
        else if (data.getData() != null) uris.add(data.getData());
        new Thread(new Runnable() { public void run() {
            File dir = new File(getExternalFilesDir(null) != null ? getExternalFilesDir(null) : getFilesDir(), "Music");
            dir.mkdirs();
            for (Uri u : uris) {
                String name = null;
                try (Cursor c = getContentResolver().query(u, null, null, null, null)) {
                    if (c != null && c.moveToFirst()) { int ix = c.getColumnIndex(OpenableColumns.DISPLAY_NAME); if (ix >= 0) name = c.getString(ix); }
                } catch (Throwable t) { }
                if (name == null || name.isEmpty()) name = u.getLastPathSegment();
                if (name == null) continue;
                name = name.replace('/', '_');
                File f = new File(dir, name);
                try (InputStream in = getContentResolver().openInputStream(u); FileOutputStream out = new FileOutputStream(f)) {
                    byte[] b = new byte[65536]; int n;
                    while ((n = in.read(b)) > 0) out.write(b, 0, n);
                } catch (Throwable t) { f.delete(); continue; }
                SDLActivity.onNativeDropFile(f.getAbsolutePath());
            }
        } }).start();
    }
}
