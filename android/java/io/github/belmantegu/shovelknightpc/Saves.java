package io.github.belmantegu.shovelknightpc;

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
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/**
 * The game's saves, to and from the PC. On Windows the game keeps them in %APPDATA%\Yacht Club Games\Shovel Knight;
 * the runtime maps that path under files/drive_c (hle_k32_file.c), so the files here are the very ones the PC game
 * reads and writes (same executable, same format). Export: a .zip of that folder. Import: a .zip (any folder level)
 * or the PC folder itself; the files replace the current ones, which are first kept in "Shovel Knight.bak".
 */
final class Saves {
    static File dir(Context c) {
        return new File(c.getFilesDir(), "drive_c/Users/player/AppData/Roaming/Yacht Club Games/Shovel Knight");
    }

    static boolean any(Context c) {
        File[] f = dir(c).listFiles();
        return f != null && f.length > 0;
    }

    /** null on success, else the error to show */
    static String export(Context c, Uri out) {
        File d = dir(c);
        File[] files = d.listFiles();
        if (files == null || files.length == 0) return "Ainda não há saves.";
        try (OutputStream raw = c.getContentResolver().openOutputStream(out, "w");
             ZipOutputStream z = new ZipOutputStream(raw)) {
            byte[] buf = new byte[1 << 16];
            for (File f : files) {
                if (!f.isFile()) continue;
                z.putNextEntry(new ZipEntry("Shovel Knight/" + f.getName()));
                try (InputStream in = new FileInputStream(f)) { int n; while ((n = in.read(buf)) > 0) z.write(buf, 0, n); }
                z.closeEntry();
            }
            return null;
        } catch (Exception e) {
            return "Erro ao exportar: " + e.getMessage();
        }
    }

    private static void backup(Context c) {
        File d = dir(c), bak = new File(d.getParentFile(), "Shovel Knight.bak");
        Importer.deleteTree(bak);
        if (d.exists()) d.renameTo(bak);
        d.mkdirs();
    }

    static String importZip(Context c, Uri zip) {
        int n = 0;
        File tmp = new File(c.getCacheDir(), "saves.tmp");
        Importer.deleteTree(tmp);
        tmp.mkdirs();
        try (InputStream raw = c.getContentResolver().openInputStream(zip);
             ZipInputStream in = new ZipInputStream(new BufferedInputStream(raw))) {
            ZipEntry e;
            byte[] buf = new byte[1 << 16];
            while ((e = in.getNextEntry()) != null) {
                if (e.isDirectory()) continue;
                String name = new File(e.getName().replace('\\', '/')).getName();
                if (name.isEmpty() || name.startsWith(".")) continue;
                try (OutputStream o = new FileOutputStream(new File(tmp, name))) { int k; while ((k = in.read(buf)) > 0) o.write(buf, 0, k); }
                n++;
            }
        } catch (Exception e) {
            Importer.deleteTree(tmp);
            return "Erro ao ler o .zip: " + e.getMessage();
        }
        return place(c, tmp, n);
    }

    static String importFolder(Context c, Uri tree) {
        File tmp = new File(c.getCacheDir(), "saves.tmp");
        Importer.deleteTree(tmp);
        tmp.mkdirs();
        int n = 0;
        Uri kids = DocumentsContract.buildChildDocumentsUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree));
        try (Cursor cur = c.getContentResolver().query(kids, new String[] {DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE}, null, null, null)) {
            byte[] buf = new byte[1 << 16];
            while (cur != null && cur.moveToNext()) {
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(cur.getString(2))) continue;
                try (InputStream in = c.getContentResolver().openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, cur.getString(0)));
                     OutputStream o = new FileOutputStream(new File(tmp, cur.getString(1)))) {
                    int k;
                    while ((k = in.read(buf)) > 0) o.write(buf, 0, k);
                }
                n++;
            }
        } catch (Exception e) {
            Importer.deleteTree(tmp);
            return "Erro ao copiar: " + e.getMessage();
        }
        return place(c, tmp, n);
    }

    private static String place(Context c, File tmp, int n) {
        if (n == 0) { Importer.deleteTree(tmp); return "Nenhum arquivo de save encontrado."; }
        backup(c);
        File[] files = tmp.listFiles();
        if (files != null) for (File f : files) f.renameTo(new File(dir(c), f.getName()));
        Importer.deleteTree(tmp);
        return null;
    }
}
