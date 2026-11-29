package io.github.belmantegu.shovelknightpc;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.view.MotionEvent;
import android.view.View;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Iterator;

/**
 * The launcher's screen as the game's own title screen (docs/mockups/launcher.html): drawn at the game's pixel size
 * (240 lines high, as wide as the screen's shape) into a small bitmap, then scaled up without smoothing. The logo, the
 * shovel cursor beside the chosen item, Options-style windows (ornamented frame, blue [ ] cursor) and the menu font.
 * The art comes, in this order: from the player's copy, cut out by the runtime the first time the title screen shows
 * (files/launcher/logo.rgba); from a personal build's assets (assets/game/: tools/android/build_apk.sh packs them from
 * private/launcher, made from the player's copy); else our own stand-ins (the name in gold, a pixel shovel, a plain
 * frame, Press Start 2P), so a public build carries nothing of the game.
 * States: the menu (items), the pick window (items with PASTA DO JOGO), the copy window (progress >= 0).
 */
final class LauncherView extends View {
    interface Host { void choose(String item); }

    private static final int[] SHOVEL = {0x0000, 0x1c00, 0x3c00, 0x7600, 0x6c00, 0x7e00, 0x1700, 0x0390, 0x01f8, 0x00ec,
                                         0x00c6, 0x0183, 0x00c3, 0x0063, 0x003f, 0x001e};
    private static final int BLUE = 0xFF38C0FC, GREY = 0xFFBCC0C4, GOLD = 0xFFF8B800;

    private final Host host;
    private Bitmap logo, cursor, panel9, brackets, frame;
    private int[][] font;                                       /* per code point: w, h, xo, yo, adv, rows... */
    private final Typeface ttf;
    private final Paint p = new Paint(), blit = new Paint();
    String[] items = {};
    int selected;
    String status = "", note = "";
    float progress = -1;
    boolean digging;                                            /* kept for the activity; the look has no big shovel */
    private final Rect[] hits = new Rect[8];
    private final long t0 = System.currentTimeMillis();
    private int VW, VH = 240;

    LauncherView(Context c, Host host) {
        super(c);
        this.host = host;
        ttf = Typeface.createFromAsset(c.getAssets(), "PressStart2P.ttf");
        p.setAntiAlias(false);
        blit.setFilterBitmap(false);
        cursor = asset(c, "game/cursor.png");
        panel9 = asset(c, "game/panel9.png");
        brackets = asset(c, "game/brackets.png");
        logo = asset(c, "game/logo.png");
        loadFont(c);
        loadLogo(c);
    }

    private static Bitmap asset(Context c, String name) {
        try (InputStream in = c.getAssets().open(name)) { return BitmapFactory.decodeStream(in); } catch (Exception e) { return null; }
    }

    private void loadFont(Context c) {
        try (InputStream in = c.getAssets().open("game/font.json")) {
            byte[] b = new byte[in.available()];
            int n = 0;
            while (n < b.length) n += in.read(b, n, b.length - n);
            JSONObject o = new JSONObject(new String(b, "UTF-8"));
            font = new int[0x250][];
            for (Iterator<String> it = o.keys(); it.hasNext(); ) {
                String k = it.next();
                int code = Integer.parseInt(k);
                if (code >= font.length) continue;
                JSONArray a = o.getJSONArray(k), rows = a.getJSONArray(5);
                int[] g = new int[5 + rows.length()];
                for (int i = 0; i < 5; i++) g[i] = a.getInt(i);
                for (int i = 0; i < rows.length(); i++) g[5 + i] = rows.getInt(i);
                font[code] = g;
            }
        } catch (Exception e) { font = null; }
    }

    /** the logo cut from the player's own title screen, when the game has run once */
    void loadLogo(Context c) {
        File f = new File(c.getFilesDir(), "launcher/logo.rgba");
        if (!f.isFile()) return;
        try (DataInputStream in = new DataInputStream(new FileInputStream(f))) {
            byte[] head = new byte[12];
            in.readFully(head);
            ByteBuffer b = ByteBuffer.wrap(head).order(ByteOrder.LITTLE_ENDIAN);
            if (b.getInt() != 0x474C4B53) return;
            int w = b.getInt(), h = b.getInt();
            byte[] px = new byte[w * h * 4];
            in.readFully(px);
            int[] argb = new int[w * h];
            for (int i = 0; i < w * h; i++)
                argb[i] = (px[4 * i + 3] & 255) << 24 | (px[4 * i] & 255) << 16 | (px[4 * i + 1] & 255) << 8 | (px[4 * i + 2] & 255);
            logo = Bitmap.createBitmap(argb, w, h, Bitmap.Config.ARGB_8888);
        } catch (Exception ignored) {}
    }

    /* ---- drawing at the game's pixel size ---- */
    private void px(Canvas c, int x, int y, int color) { p.setColor(color); c.drawRect(x, y, x + 1, y + 1, p); }

    private int textWidth(String s) {
        int w = 0;
        for (int i = 0; i < s.length(); i++) {
            int code = s.charAt(i);
            w += font != null && code < font.length && font[code] != null ? font[code][4] : 8;
        }
        return w;
    }

    /** text in the game's menu look: white, the last row light grey, dark pixels above the strokes */
    private void text(Canvas c, String s, int x, int y, int color) {
        if (font == null) {                                     /* stand-in: Press Start 2P at 8 pixels, no smoothing */
            p.setTypeface(ttf);
            p.setTextSize(8);
            p.setColor(color);
            c.drawText(s, x, y + 8, p);
            return;
        }
        int dim = 0xFF000000 | ((int) (((color >> 16) & 255) * .87f)) << 16 | ((int) (((color >> 8) & 255) * .87f)) << 8 | (int) ((color & 255) * .87f);
        for (int i = 0; i < s.length(); i++) {
            int code = s.charAt(i);
            int[] g = code < font.length ? font[code] : null;
            if (g == null) { x += 8; continue; }
            int w = g[0], h = g[1];
            for (int r = -1; r < h; r++)
                for (int k = 0; k < w; k++) {
                    boolean lit = r >= 0 && (g[5 + r] >> k & 1) != 0, below = r + 1 < h && (g[5 + r + 1] >> k & 1) != 0;
                    if (lit) px(c, x + g[2] + k, y + g[3] + r, r == h - 1 ? dim : color);
                    else if (below) px(c, x + g[2] + k, y + g[3] + r, 0xFF202020);
                }
            x += g[4];
        }
    }

    private void drawCursor(Canvas c, int x, int y) {
        if (cursor != null) { c.drawBitmap(cursor, x, y, blit); return; }
        for (int r = 0; r < 16; r += 2)                         /* stand-in: the pixel shovel, half size, blue */
            for (int k = 0; k < 16; k += 2)
                if ((SHOVEL[r] >> k & 1) != 0) px(c, x + 24 - k / 2, y + r / 2 - 1, BLUE);
    }

    private void window(Canvas c, int x, int y, int w, int h) {
        p.setColor(0xFF000000);
        c.drawRect(x, y, x + w, y + h, p);
        if (panel9 == null) {                                   /* stand-in: a plain white frame */
            p.setColor(0xFFDCD9DC);
            c.drawRect(x, y, x + w, y + 1, p); c.drawRect(x, y + h - 1, x + w, y + h, p);
            c.drawRect(x, y, x + 1, y + h, p); c.drawRect(x + w - 1, y, x + w, y + h, p);
            return;
        }
        int S = 14, pw = panel9.getWidth(), ph = panel9.getHeight();
        int[][] parts = {{0, 0, S, S, x, y, S, S}, {pw - S, 0, S, S, x + w - S, y, S, S}, {0, ph - S, S, S, x, y + h - S, S, S},
                         {pw - S, ph - S, S, S, x + w - S, y + h - S, S, S}, {S, 0, pw - 2 * S, S, x + S, y, w - 2 * S, S},
                         {S, ph - S, pw - 2 * S, S, x + S, y + h - S, w - 2 * S, S}, {0, S, S, ph - 2 * S, x, y + S, S, h - 2 * S},
                         {pw - S, S, S, ph - 2 * S, x + w - S, y + S, S, h - 2 * S}};
        for (int[] q : parts)
            c.drawBitmap(panel9, new Rect(q[0], q[1], q[0] + q[2], q[1] + q[3]), new Rect(q[4], q[5], q[4] + q[6], q[5] + q[7]), blit);
    }

    private void bracketsAround(Canvas c, int x, int y, int w) {
        if (brackets != null) {
            int hw = 7, bh = brackets.getHeight(), bw = brackets.getWidth();
            c.drawBitmap(brackets, new Rect(0, 0, hw, bh), new Rect(x - 4, y - 5, x - 4 + hw, y - 5 + bh), blit);
            c.drawBitmap(brackets, new Rect(bw - hw, 0, bw, bh), new Rect(x + w - 3, y - 5, x + w - 3 + hw, y - 5 + bh), blit);
            return;
        }
        p.setColor(BLUE);                                       /* stand-in: plain blue corners */
        int l = x - 4, r = x + w + 3, t = y - 5, b = y + 11;
        c.drawRect(l, t, l + 5, t + 2, p); c.drawRect(l, t, l + 2, t + 5, p);
        c.drawRect(r - 5, t, r, t + 2, p); c.drawRect(r - 2, t, r, t + 5, p);
        c.drawRect(l, b - 2, l + 5, b, p); c.drawRect(l, b - 5, l + 2, b, p);
        c.drawRect(r - 5, b - 2, r, b, p); c.drawRect(r - 2, b - 5, r, b, p);
    }

    private void center(Canvas c, String s, int y, int color) { text(c, s, (VW - textWidth(s)) / 2, y, color); }

    private void scene(Canvas c, long t) {
        c.drawColor(0xFF000000);
        for (int i = 0; i < hits.length; i++) hits[i] = null;
        if (logo != null) c.drawBitmap(logo, (VW - logo.getWidth()) / 2, 10, blit);
        else { center(c, "SHOVEL KNIGHT", 60, GOLD); }
        center(c, "PROJETO BELMANTE 2026", 224, 0xFFFFFFFF);
        boolean pick = false;
        for (String s : items) if (s.startsWith("PASTA")) pick = true;
        if (progress >= 0) {                                    /* copying */
            int x = VW / 2 - 148, y = 56, w = 296, h = 96;
            window(c, x, y, w, h);
            center(c, "-COPIANDO-", y + 8, BLUE);
            int bx = x + 20, by = y + 34, bw = w - 40, fill = (int) (bw * progress);
            p.setColor(0xFFFFFFFF); c.drawRect(bx - 1, by - 1, bx + bw + 1, by + 11, p);
            p.setColor(0xFF000000); c.drawRect(bx, by, bx + bw, by + 10, p);
            for (int i = 0; i < fill; i++)
                for (int r = 0; r < 10; r++) px(c, bx + i, by + r, ((i * 31 + r * 17) % 7 == 0) ? 0xFF503000 : (r < 2 ? 0xFF00A800 : 0xFF7C4800));
            center(c, Math.round(progress * 100) + "%", by + 16, 0xFFFFFFFF);
            if (!note.isEmpty()) center(c, note.toUpperCase(), by + 30, GREY);
            drawCursor(c, bx + fill - 24 - (int) (t / 120 % 2), by - 10);
        } else if (pick) {                                      /* an Options-style window */
            int x = VW / 2 - 128, y = 48, w = 256, h = 112;
            window(c, x, y, w, h);
            center(c, "-IMPORTAR-", y + 8, BLUE);
            for (int i = 0; i < items.length && i < hits.length; i++) {
                int yy = y + 30 + i * 16;
                text(c, items[i], x + 16, yy, 0xFFFFFFFF);
                if (i == selected) bracketsAround(c, x + 16, yy, textWidth(items[i]));
                hits[i] = new Rect(x, yy - 5, x + w, yy + 11);
            }
            if (!note.isEmpty()) center(c, note, y + h - 18, GREY);
        } else {                                                /* the title screen's menu */
            int x = VW / 2 - 38;
            for (int i = 0; i < items.length && i < hits.length; i++) {
                int y = 134 + i * 13;
                text(c, items[i], x, y, 0xFFFFFFFF);
                hits[i] = new Rect(0, y - 3, VW, y + 10);
            }
            if (items.length > 0) drawCursor(c, x - 36 - (int) (t / 350 % 2), 135 + selected * 13);
            if (!note.isEmpty()) center(c, note, 196, GREY);
        }
        if (!status.isEmpty()) center(c, status, 206, BLUE);
    }

    @Override
    protected void onDraw(Canvas c) {
        int W = getWidth(), H = getHeight();
        if (W == 0 || H == 0) return;
        VW = Math.max(400, Math.round(240f * W / H));
        if (frame == null || frame.getWidth() != VW) frame = Bitmap.createBitmap(VW, VH, Bitmap.Config.ARGB_8888);
        scene(new Canvas(frame), System.currentTimeMillis() - t0);
        float s = (float) H / VH;
        int dw = Math.round(VW * s);
        c.drawColor(0xFF000000);
        c.drawBitmap(frame, null, new Rect((W - dw) / 2, 0, (W - dw) / 2 + dw, H), blit);
        postInvalidateOnAnimation();
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (progress >= 0 || getHeight() == 0) return true;
        float s = (float) getHeight() / VH;
        int dw = Math.round(VW * s);
        int x = (int) ((e.getX() - (getWidth() - dw) / 2f) / s), y = (int) (e.getY() / s);
        for (int i = 0; i < items.length && i < hits.length; i++)
            if (hits[i] != null && hits[i].contains(x, y)) {
                if (e.getAction() == MotionEvent.ACTION_DOWN) { selected = i; invalidate(); }
                else if (e.getAction() == MotionEvent.ACTION_UP) host.choose(items[i]);
                return true;
            }
        return true;
    }
}
