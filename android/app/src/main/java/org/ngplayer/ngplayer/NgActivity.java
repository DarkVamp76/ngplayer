package org.ngplayer.ngplayer;

import org.libsdl.app.SDLActivity;

/** ngPlayer: SDL does the window, the audio and the input; the player itself is native (libmain.so). */
public class NgActivity extends SDLActivity {
    @Override protected String[] getLibraries() { return new String[] { "SDL2", "main" }; }
}
