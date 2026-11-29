package io.github.belmantegu.shovelknightpc;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.view.MotionEvent;
import android.view.View;

import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/**
 * The launcher's screen, in the game's title-screen look: black, the logo, a menu of items in the game's font (Press
 * Start 2P, the face of the game's own menu font) with a pixel shovel as the cursor beside the chosen one, a strip of
 * grass and dirt at the bottom. Everything is drawn on a grid of "pixels" (u = screen height / 180) without smoothing.
 * Before the game files are in, a big shovel digs above the single item; while they are copied, a bar fills with dirt.
 * The logo is the game's own, read from the player's copy by the runtime the first time the title screen shows
 * (files/launcher/logo.rgba, hle_gl.c); until then the name is written in gold.
 * What it does not do: any file work (LauncherActivity, Importer, Saves).
 */
final class LauncherView extends View {
    interface Host { void choose(String item); }

    /* the shovel (Lucide "shovel", tools/touch_icons.py), 16 rows, bit x = column x */
    private static final int[] SHOVEL = {0x0000, 0x1c00, 0x3c00, 0x7600, 0x6c00, 0x7e00, 0x1700, 0x0390, 0x01f8, 0x00ec,
                                         0x00c6, 0x0183, 0x00c3, 0x0063, 0x003f, 0x001e};

    private final Host host;
    private final Paint text = new Paint(), fill = new Paint();
    private final Typeface font;
    private Bitmap logo;
    String[] items = {};
    int selected;
    String status = "", note = "";
    float progress = -1;                                       /* 0..1 while copying, -1 otherwise */
    boolean digging;
    private final Rect[] hits = new Rect[8];
    private long t0 = System.currentTimeMillis();

    LauncherView(Context c, Host host) {
        super(c);
        this.host = host;
        font = Typeface.createFromAsset(c.getAssets(), "PressStart2P.ttf");
        text.setTypeface(font);
        text.setAntiAlias(false);
        fill.setAntiAlias(false);
        loadLogo(c);
    }

    void loadLogo(Context c) {
        File f = new File(c.getFilesDir(), "launcher/logo.rgba");
        if (!f.isFile()) return;
        try (DataInputStream in = new DataInputStream(new FileInputStream(f))) {
            byte[] head = new byte[12];
            in.readFully(head);
            ByteBuffer b = ByteBuffer.wrap(head).order(ByteOrder.LITTLE_ENDIAN);
            if (b.getInt() != 0x474C4B53) return;              /* "SKLG" */
            int w = b.getInt(), h = b.getInt();
            byte[] px = new byte[w * h * 4];
            in.readFully(px);
            int[] argb = new int[w * h];
            for (int i = 0; i < w * h; i++)
                argb[i] = (px[4 * i + 3] & 255) << 24 | (px[4 * i] & 255) << 16 | (px[4 * i + 1] & 255) << 8 | (px[4 * i + 2] & 255);
            logo = Bitmap.createBitmap(argb, w, h, Bitmap.Config.ARGB_8888);
        } catch (Exception ignored) {}
    }

    private float u() { return getHeight() / 180f; }

    private void px(Canvas c, float x, float y, float s, int color) {
        fill.setColor(color);
        c.drawRect(x, y, x + s, y + s, fill);
    }

    private void shovel(Canvas c, float x, float y, float s, int color) {
        for (int r = 0; r < 16; r++)
            for (int k = 0; k < 16; k++)
                if ((SHOVEL[r] >> k & 1) != 0) px(c, x + k * s, y + r * s, s, color);
    }

    private void textAt(Canvas c, String s, float x, float y, float size, int color, boolean center) {
        text.setTextSize(size);
        text.setColor(color);
        float w = text.measureText(s);
        c.drawText(s, center ? x - w / 2 : x, y, text);
    }

    @Override
    protected void onDraw(Canvas c) {
        float u = u(), W = getWidth(), H = getHeight();
        long t = System.currentTimeMillis() - t0;
        c.drawColor(0xFF000000);
        /* grass and dirt along the bottom (our own pattern) */
        float g = H - 14 * u;
        for (float x = 0; x < W; x += u) {
            int k = (int) (x / u);
            px(c, x, g + ((k * 7) % 5 == 0 ? -u : 0), u, 0xFF58D854);
            px(c, x, g + u, u, 0xFF00A800);
            for (int r = 2; r < 14; r++) px(c, x, g + r * u, u, ((k * 31 + r * 17) % 7 == 0) ? 0xFF503000 : 0xFF7C4800);
        }
        /* the logo, or the name */
        float top = 14 * u;
        if (logo != null) {
            float s = Math.min(W * 0.62f / logo.getWidth(), 70 * u / logo.getHeight());
            Paint p = new Paint();
            p.setFilterBitmap(false);
            Rect dst = new Rect((int) (W / 2 - logo.getWidth() * s / 2), (int) top, (int) (W / 2 + logo.getWidth() * s / 2), (int) (top + logo.getHeight() * s));
            c.drawBitmap(logo, null, dst, p);
        } else {
            textAt(c, "SHOVEL", W / 2 + u, top + 25 * u, 24 * u, 0xFF7C2800, true);
            textAt(c, "SHOVEL", W / 2, top + 24 * u, 24 * u, 0xFFF8B800, true);
            textAt(c, "KNIGHT", W / 2 + u, top + 51 * u, 24 * u, 0xFF7C2800, true);
            textAt(c, "KNIGHT", W / 2, top + 50 * u, 24 * u, 0xFFF8B800, true);
        }
        /* the digging shovel (before the files are in, and while they are copied) */
        float y0 = 96 * u;
        if (digging) {
            float s = 2 * u, bob = (float) Math.sin(t / 160.0) * 3 * u;
            shovel(c, W / 2 - 8 * s, y0 - 30 * u + bob, s, 0xFFFFFFFF);
            for (int i = 0; i < 6; i++) {                      /* dirt flying off the blade */
                double a = (t / 90.0 + i * 1.7) % 6.0;
                px(c, W / 2 - 18 * u - (float) a * 3 * u, y0 - 2 * u - (float) (Math.sin(a) * 8) * u, u, 0xFF7C4800);
            }
            y0 += 6 * u;
        }
        /* the menu */
        for (int i = 0; i < hits.length; i++) hits[i] = null;
        for (int i = 0; i < items.length; i++) {
            float y = y0 + i * 14 * u;
            textAt(c, items[i], W / 2 - 40 * u, y, 8 * u, 0xFFFFFFFF, false);
            if (i == selected && progress < 0) shovel(c, W / 2 - 60 * u, y - 10 * u, u * 0.75f, 0xFF3CBCFC);
            hits[i] = new Rect(0, (int) (y - 11 * u), (int) W, (int) (y + 3 * u));
        }
        /* copying */
        if (progress >= 0) {
            float bx = W / 2 - 80 * u, by = y0 + 4 * u, bw = 160 * u;
            fill.setColor(0xFFFFFFFF);
            c.drawRect(bx - u, by - u, bx + bw + u, by + 7 * u, fill);
            fill.setColor(0xFF000000);
            c.drawRect(bx, by, bx + bw, by + 6 * u, fill);
            for (float x = bx; x < bx + bw * progress; x += u)
                for (int r = 0; r < 6; r++) px(c, x, by + r * u, u, (((int) (x / u)) * 31 + r * 17) % 7 == 0 ? 0xFF503000 : 0xFF7C4800);
            textAt(c, Math.round(progress * 100) + "%", W / 2, by + 20 * u, 8 * u, 0xFFFFFFFF, true);
        }
        if (!status.isEmpty()) textAt(c, status, W / 2, H - 20 * u, 6 * u, 0xFFF8B800, true);
        if (!note.isEmpty()) textAt(c, note, W / 2, H - 4 * u, 5 * u, 0xFFFFFFFF, true);
        if (digging || progress >= 0) postInvalidateOnAnimation();
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (progress >= 0) return true;
        for (int i = 0; i < items.length; i++)
            if (hits[i] != null && hits[i].contains((int) e.getX(), (int) e.getY())) {
                if (e.getAction() == MotionEvent.ACTION_DOWN) { selected = i; invalidate(); }
                else if (e.getAction() == MotionEvent.ACTION_UP) host.choose(items[i]);
                return true;
            }
        return true;
    }
}
