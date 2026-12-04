package io.github.belmantegu.shovelknightpc;

import org.libsdl.app.SDLActivity;

import java.io.File;

/**
 * The game: SDL3 runs libmain.so (the recompiled Shovel Knight + FMOD + the runtime) with two arguments, the game
 * folder and our data folder (saves, settings). The game folder is files/game, where the launcher imports the
 * player's own copy (Importer); without it, the external files folder + /game (tools/android/push_game.sh, adb).
 */
public class GameActivity extends SDLActivity {
    @Override
    protected void onCreate(android.os.Bundle b) {
        try { android.system.Os.unsetenv("SK_FEAT_TEST"); } catch (android.system.ErrnoException ignored) {}   /* never on a phone */
        super.onCreate(b);
    }

    /** landscape only: SDL picks the orientation from the window (a resizable one may turn portrait); this game is
     *  always played lying down, either way up */
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override
    protected String[] getLibraries() { return new String[] {"SDL3", "main"}; }

    @Override
    protected String[] getArguments() {
        File game = Importer.gameDir(this), ext = getExternalFilesDir(null);
        if (!Importer.installed(this) && ext != null) game = new File(ext, "game");   /* development: push_game.sh */
        return new String[] {game.getPath(), getFilesDir().getPath()};
    }
}
