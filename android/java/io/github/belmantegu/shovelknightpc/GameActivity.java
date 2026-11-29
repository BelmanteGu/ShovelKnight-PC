package io.github.belmantegu.shovelknightpc;

import org.libsdl.app.SDLActivity;

import java.io.File;

/**
 * The game: SDL3 runs libmain.so (the recompiled Shovel Knight + FMOD + the runtime) with two arguments, the game
 * folder and our data folder (saves, settings). The game folder is the app's external files folder + /game, where
 * tools/android/push_game.sh puts the player's own copy (adb); a launcher that imports it comes later.
 */
public class GameActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() { return new String[] {"SDL3", "main"}; }

    @Override
    protected String[] getArguments() {
        File ext = getExternalFilesDir(null);
        String game = new File(ext != null ? ext : getFilesDir(), "game").getPath();
        return new String[] {game, getFilesDir().getPath()};
    }
}
