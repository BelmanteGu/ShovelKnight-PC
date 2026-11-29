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
    protected String[] getLibraries() { return new String[] {"SDL3", "main"}; }

    @Override
    protected String[] getArguments() {
        File game = Importer.gameDir(this), ext = getExternalFilesDir(null);
        if (!Importer.installed(this) && ext != null) game = new File(ext, "game");   /* development: push_game.sh */
        return new String[] {game.getPath(), getFilesDir().getPath()};
    }
}
