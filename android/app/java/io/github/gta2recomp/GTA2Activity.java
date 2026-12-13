package io.github.gta2recomp;

import android.os.Bundle;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

/**
 * GTA2 on Android (docs/android.md): SDL's activity around libmain.so, whose
 * SDL_main (src/android/gta2_android_main.c) runs the game and ends the
 * process when it returns, so every launch is a fresh process.
 */
public class GTA2Activity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        // The NDK's shared C++ runtime first: libSDL2.so needs it. Then ffmpeg (stage 1's Bink movies),
        // each library after the ones it needs, so libmain.so finds all four loaded.
        return new String[] { "c++_shared", "SDL2", "avutil", "swresample", "avcodec", "avformat", "main" };
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }
}
