package com.buyukcaglar.armourgeddon;

import org.libsdl.app.SDLActivity;

/* SDL's activity, loading the game (libmain.so, made by the top-level CMakeLists.txt)
 * after SDL and the Roland emulation it links. */
public class ArmourGeddonActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL3", "mt32emu", "main" };
    }
}
