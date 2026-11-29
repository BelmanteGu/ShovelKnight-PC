package io.github.belmantegu.shovelknightpc;

import android.content.ContentResolver;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * The player's own copy of the game, copied into the app (files/game): from the game folder (picked with the system's
 * folder picker) or from a .zip of it. Only what the game reads is kept: ShovelKnight.exe, fmodex.dll, fmod_event.dll
 * and data/. The folder may be the game folder itself or any folder above it; a .zip may hold it at its root or under
 * one top folder. The port is the GOG build 4.1a recompiled, so ShovelKnight.exe must be that exact file (its
 * SHA-256); another build would not match the recompiled code.
 */
final class Importer {
    interface Progress { void at(long done, long total, String name); }

    static final String EXE_SHA256 = "2d8b8ac492be0998f2a050f01c4007ed8feeede71fef24d69260799af020fac6";
    static final String[] TOP = {"ShovelKnight.exe", "fmodex.dll", "fmod_event.dll"};

    static File gameDir(Context c) { return new File(c.getFilesDir(), "game"); }

    static boolean installed(Context c) {
        File g = gameDir(c);
        for (String f : TOP) if (!new File(g, f).isFile()) return false;
        return new File(g, "data/sound.fev").isFile();
    }

    /** which files of a path to keep, relative to the game folder; null to skip */
    private static String keep(String rel) {
        for (String f : TOP) if (rel.equalsIgnoreCase(f)) return f;
        if (rel.regionMatches(true, 0, "data/", 0, 5) && rel.length() > 5) return "data/" + rel.substring(5);
        return null;
    }

    /* ---- a .zip ---- */
    static String fromZip(Context c, Uri zip, Progress p) {
        File tmp = new File(c.getFilesDir(), "game.tmp");
        deleteTree(tmp);
        long total = size(c, zip), done = 0;
        String prefix = null;                                   /* the folder inside the zip that holds the exe */
        byte[] buf = new byte[1 << 20];
        try (InputStream raw = c.getContentResolver().openInputStream(zip);
             ZipInputStream in = new ZipInputStream(new BufferedInputStream(raw, 1 << 20))) {
            /* a stream has no second pass: every entry is written out first, then the ones under the folder that
             * holds ShovelKnight.exe (wherever it came in the zip) are moved into place; the rest is dropped */
            List<String[]> pending = new ArrayList<>();
            ZipEntry e;
            while ((e = in.getNextEntry()) != null) {
                String name = e.getName().replace('\\', '/');
                if (name.contains("..")) continue;
                if (name.toLowerCase().endsWith("shovelknight.exe")) prefix = name.substring(0, name.length() - "ShovelKnight.exe".length());
                if (e.isDirectory()) continue;
                File out = new File(tmp, "raw/" + name);
                out.getParentFile().mkdirs();
                try (OutputStream o = new FileOutputStream(out)) {
                    int n;
                    while ((n = in.read(buf)) > 0) { o.write(buf, 0, n); done += n; if (p != null) p.at(done, total, name); }
                }
                pending.add(new String[] {name});
            }
            if (prefix == null) { deleteTree(tmp); return "O .zip não tem o ShovelKnight.exe."; }
            File game = new File(tmp, "game");
            for (String[] s : pending) {
                if (!s[0].startsWith(prefix)) continue;
                String k = keep(s[0].substring(prefix.length()));
                if (k == null) continue;
                File to = new File(game, k);
                to.getParentFile().mkdirs();
                new File(tmp, "raw/" + s[0]).renameTo(to);
            }
            return finish(c, game, tmp);
        } catch (Exception ex) {
            deleteTree(tmp);
            return "Erro ao ler o .zip: " + ex.getMessage();
        }
    }

    /* ---- a folder (a tree Uri from ACTION_OPEN_DOCUMENT_TREE) ---- */
    private static final class Doc { String id, name; boolean dir; long size; }

    private static List<Doc> children(ContentResolver r, Uri tree, String id) {
        List<Doc> out = new ArrayList<>();
        Uri u = DocumentsContract.buildChildDocumentsUriUsingTree(tree, id);
        try (Cursor cur = r.query(u, new String[] {DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_SIZE}, null, null, null)) {
            while (cur != null && cur.moveToNext()) {
                Doc d = new Doc();
                d.id = cur.getString(0);
                d.name = cur.getString(1);
                d.dir = DocumentsContract.Document.MIME_TYPE_DIR.equals(cur.getString(2));
                d.size = cur.isNull(3) ? 0 : cur.getLong(3);
                out.add(d);
            }
        }
        return out;
    }

    /** the folder holding ShovelKnight.exe: the picked one or one below it (3 levels) */
    private static String findGame(ContentResolver r, Uri tree, String id, int depth) {
        List<Doc> kids = children(r, tree, id);
        for (Doc d : kids) if (!d.dir && d.name.equalsIgnoreCase("ShovelKnight.exe")) return id;
        if (depth == 0) return null;
        for (Doc d : kids) if (d.dir) { String f = findGame(r, tree, d.id, depth - 1); if (f != null) return f; }
        return null;
    }

    private static void list(ContentResolver r, Uri tree, String id, String rel, List<Object[]> out) {
        for (Doc d : children(r, tree, id)) {
            String p = rel.isEmpty() ? d.name : rel + "/" + d.name;
            if (d.dir) { if (rel.isEmpty() && !d.name.equalsIgnoreCase("data") && !p.startsWith("data")) continue; list(r, tree, d.id, p, out); }
            else if (keep(p) != null) out.add(new Object[] {d.id, keep(p), d.size});
        }
    }

    static String fromFolder(Context c, Uri tree, Progress p) {
        ContentResolver r = c.getContentResolver();
        File tmp = new File(c.getFilesDir(), "game.tmp");
        deleteTree(tmp);
        try {
            String root = findGame(r, tree, DocumentsContract.getTreeDocumentId(tree), 3);
            if (root == null) return "Essa pasta não tem o ShovelKnight.exe.";
            List<Object[]> files = new ArrayList<>();
            list(r, tree, root, "", files);
            long total = 0, done = 0;
            for (Object[] f : files) total += (Long) f[2];
            byte[] buf = new byte[1 << 20];
            File game = new File(tmp, "game");
            for (Object[] f : files) {
                File out = new File(game, (String) f[1]);
                out.getParentFile().mkdirs();
                try (InputStream in = r.openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, (String) f[0]));
                     OutputStream o = new FileOutputStream(out)) {
                    int n;
                    while ((n = in.read(buf)) > 0) { o.write(buf, 0, n); done += n; if (p != null) p.at(done, total, (String) f[1]); }
                }
            }
            return finish(c, game, tmp);
        } catch (Exception ex) {
            deleteTree(tmp);
            return "Erro ao copiar: " + ex.getMessage();
        }
    }

    /** checks the copy and puts it in place */
    private static String finish(Context c, File game, File tmp) throws Exception {
        for (String f : TOP)
            if (!new File(game, f).isFile()) { deleteTree(tmp); return "Falta o arquivo " + f + "."; }
        if (!new File(game, "data/sound.fev").isFile()) { deleteTree(tmp); return "Falta a pasta data do jogo."; }
        if (!EXE_SHA256.equals(sha256(new File(game, "ShovelKnight.exe")))) {
            deleteTree(tmp);
            return "Esse ShovelKnight.exe não é o da versão GOG 4.1a (a única que este port roda).";
        }
        File dest = gameDir(c);
        deleteTree(dest);
        if (!game.renameTo(dest)) { deleteTree(tmp); return "Não foi possível guardar os arquivos."; }
        deleteTree(tmp);
        return null;
    }

    static String sha256(File f) throws Exception {
        MessageDigest md = MessageDigest.getInstance("SHA-256");
        byte[] buf = new byte[1 << 20];
        try (InputStream in = new FileInputStream(f)) { int n; while ((n = in.read(buf)) > 0) md.update(buf, 0, n); }
        StringBuilder sb = new StringBuilder();
        for (byte b : md.digest()) sb.append(String.format("%02x", b));
        return sb.toString();
    }

    static long size(Context c, Uri u) {
        try (Cursor cur = c.getContentResolver().query(u, new String[] {android.provider.OpenableColumns.SIZE}, null, null, null)) {
            if (cur != null && cur.moveToFirst() && !cur.isNull(0)) return cur.getLong(0);
        } catch (Exception ignored) {}
        return 0;
    }

    static void deleteTree(File f) {
        if (f == null || !f.exists()) return;
        File[] k = f.listFiles();
        if (k != null) for (File x : k) deleteTree(x);
        f.delete();
    }
}
