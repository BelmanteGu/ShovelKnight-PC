package io.github.belmantegu.shovelknightpc;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

/**
 * The launcher only puts the player's game files in: one item, IMPORTAR ARQUIVOS, then the game folder or a .zip of
 * it (the system pickers), copied in with the shovel digging; then JOGAR. Once the files are in, the app opens
 * straight into the game: saves and the port's settings live in the game's own Options menu, not here.
 * Arrow keys / a gamepad's d-pad and A work as well as touch.
 */
public class LauncherActivity extends Activity implements LauncherView.Host {
    private static final int REQ_GAME_DIR = 1, REQ_GAME_ZIP = 2, REQ_SAVE_DIR = 3, REQ_SAVE_ZIP = 4, REQ_EXPORT = 5,
            REQ_CLOUD = 16;                                   /* the Station-Z cloud gate before the game */
    private static final String PLAY = "JOGAR", IMPORT = "IMPORTAR ARQUIVOS", FOLDER = "PASTA DO JOGO",
            ZIP = ".ZIP DO JOGO", BACK = "VOLTAR", SAVE_IN = "IMPORTAR SAVES", SAVE_OUT = "EXPORTAR SAVES",
            REIMPORT = "TROCAR ARQUIVOS", SAVE_FOLDER = "PASTA DE SAVES", SAVE_ZIP = ".ZIP DE SAVES";
    private LauncherView view;
    private boolean busy;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        view = new LauncherView(this, this);
        setContentView(view);
        immersive();
        if (Importer.installed(this) && !getIntent().getBooleanExtra("reimport", false)) { play(); return; }
        home("");
    }

    private void immersive() {
        getWindow().setDecorFitsSystemWindows(false);
        WindowInsetsController c = getWindow().getInsetsController();
        if (c != null) {
            c.hide(WindowInsets.Type.systemBars());
            c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        }
    }

    private void home(String status) {
        boolean have = Importer.installed(this);
        view.items = have ? new String[] {PLAY, REIMPORT} : new String[] {IMPORT};
        view.digging = !have;
        view.selected = 0;
        view.progress = -1;
        view.status = status;
        view.note = have ? "" : "A PASTA DO JOGO OU UM .ZIP DELA";
        view.loadLogo(this);
        view.invalidate();
    }

    private void menu(String[] items, String note) {
        view.items = items;
        view.selected = 0;
        view.note = note;
        view.invalidate();
    }

    @Override
    public void choose(String item) {
        if (busy) return;
        switch (item) {
            case PLAY: play(); break;
            case IMPORT: case REIMPORT:
                menu(new String[] {FOLDER, ZIP, BACK}, "SUA COPIA GOG 4.1A");
                break;
            case FOLDER:
                startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), REQ_GAME_DIR);
                break;
            case ZIP: pickZip(REQ_GAME_ZIP); break;
            case SAVE_IN:
                menu(new String[] {SAVE_FOLDER, SAVE_ZIP, BACK}, "OS SAVES ATUAIS FICAM NUM BACKUP");
                break;
            case SAVE_FOLDER:
                startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), REQ_SAVE_DIR);
                break;
            case SAVE_ZIP: pickZip(REQ_SAVE_ZIP); break;
            case SAVE_OUT: {
                Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT);
                i.addCategory(Intent.CATEGORY_OPENABLE);
                i.setType("application/zip");
                i.putExtra(Intent.EXTRA_TITLE, "ShovelKnight-saves.zip");
                startActivityForResult(i, REQ_EXPORT);
                break;
            }
            case BACK: home(""); break;
        }
    }

    /** Station-Z cloud saves first (library br.com.stationz.cloud): it answers at once when Station-Z is not
     *  installed, not logged in or without a plan, and asks the player when the cloud's save differs, before the game
     *  reads its save. Then the game. The feats need no merge: the runtime never locks one again (feats.c). */
    private void play() {
        if (busy) return;
        busy = true;
        try {
            startActivityForResult(br.com.stationz.cloud.StationCloudGate.intent(this), REQ_CLOUD);
        } catch (RuntimeException e) {
            launchGame();
        }
    }

    private void launchGame() {
        Intent i = new Intent(this, GameActivity.class);
        String t = getIntent().getStringExtra(GameActivity.EXTRA_FEAT_TEST);   /* adb test: am start ... --es feat_test 2 */
        if (t != null) i.putExtra(GameActivity.EXTRA_FEAT_TEST, t);
        startActivity(i);
        finish();
    }

    private void pickZip(int req) {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {"application/zip", "application/x-zip-compressed", "application/octet-stream"});
        startActivityForResult(i, req);
    }

    @Override
    protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (req == REQ_CLOUD) { launchGame(); return; }
        immersive();
        if (res != RESULT_OK || data == null || data.getData() == null) { home(""); return; }
        Uri u = data.getData();
        if (req == REQ_GAME_DIR || req == REQ_GAME_ZIP) {
            busy = true;
            view.items = new String[] {};
            view.digging = true;
            view.progress = 0;
            view.status = "";
            view.note = "";
            view.invalidate();
            new Thread(() -> {
                Importer.Progress p = (done, total, name) -> runOnUiThread(() -> {
                    view.progress = total > 0 ? Math.min(1f, (float) done / total) : 0f;
                    view.note = name.length() > 30 ? "..." + name.substring(name.length() - 27) : name;
                });
                String err = req == REQ_GAME_DIR ? Importer.fromFolder(this, u, p) : Importer.fromZip(this, u, p);
                runOnUiThread(() -> { busy = false; home(err == null ? "PRONTO! APERTE JOGAR" : err.toUpperCase()); });
            }).start();
        } else if (req == REQ_SAVE_DIR || req == REQ_SAVE_ZIP) {
            String err = req == REQ_SAVE_DIR ? Saves.importFolder(this, u) : Saves.importZip(this, u);
            home(err == null ? "SAVES IMPORTADOS" : err.toUpperCase());
        } else if (req == REQ_EXPORT) {
            String err = Saves.export(this, u);
            home(err == null ? "SAVES EXPORTADOS" : err.toUpperCase());
        }
    }

    @Override
    public boolean onKeyDown(int code, KeyEvent e) {
        if (busy) return true;
        int n = view.items.length;
        if (n == 0) return super.onKeyDown(code, e);
        if (code == KeyEvent.KEYCODE_DPAD_DOWN) { view.selected = (view.selected + 1) % n; view.invalidate(); return true; }
        if (code == KeyEvent.KEYCODE_DPAD_UP) { view.selected = (view.selected + n - 1) % n; view.invalidate(); return true; }
        if (code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_DPAD_CENTER || code == KeyEvent.KEYCODE_ENTER) {
            choose(view.items[view.selected]);
            return true;
        }
        return super.onKeyDown(code, e);
    }

    @Override
    public void onWindowFocusChanged(boolean f) { super.onWindowFocusChanged(f); if (f) immersive(); }
}
