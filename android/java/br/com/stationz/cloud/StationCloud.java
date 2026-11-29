// Cliente do jogo para a nuvem de saves do Station-Z: conversa com o ContentProvider do app
// (`com.stationz.cloudsaves`). Sem o app instalado, sem login ou sem plano, nada acontece e o jogo
// segue normal. Quem decide plano, limites e conflitos é o app e o servidor.
package br.com.stationz.cloud;

import android.content.ContentProviderClient;
import android.content.Context;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

/** Operações da nuvem chamadas pela entrada (StationCloudGate) e ao sair do jogo. Rode fora da thread da tela. */
public final class StationCloud {
    static final String TAG = "StationCloud";
    /** Autoridades do app: a versão da loja e a de teste. */
    static final String[] AUTHORITIES = {"com.stationz.cloudsaves", "com.stationz.testeoff.cloudsaves"};
    private static final String PREFS = "stationz_cloud";

    private StationCloud() {}

    /** Resposta do `check`: o que fazer e, em `ask`, os textos da pergunta no idioma do app. */
    public static final class Check {
        public final String decision;
        public final String title;
        public final String body;
        public final String useCloud;
        public final String useLocal;
        /** Links da arte do jogo no catálogo (fundo largo e logo sem fundo), ou null. */
        public final String artBackground;
        public final String artLogo;

        Check(Bundle b) {
            decision = b == null ? "none" : b.getString("decision", "none");
            title = b == null ? null : b.getString("title");
            body = b == null ? null : b.getString("body");
            useCloud = b == null ? null : b.getString("use_cloud");
            useLocal = b == null ? null : b.getString("use_local");
            artBackground = b == null ? null : b.getString("art_background");
            artLogo = b == null ? null : b.getString("art_logo");
        }
    }

    /** Conexão com o provider do app e a autoridade que respondeu (a da loja ou a de teste). */
    static final class Conn implements AutoCloseable {
        final ContentProviderClient client;
        final String authority;

        Conn(ContentProviderClient client, String authority) {
            this.client = client;
            this.authority = authority;
        }

        Bundle call(String method, Bundle args) throws Exception {
            return client.call(authority, method, null, args);
        }

        ParcelFileDescriptor open(String path, String mode) throws Exception {
            return client.openFile(Uri.parse("content://" + authority + "/" + path), mode);
        }

        @Override
        public void close() {
            client.close();
        }
    }

    /** Conecta ao app, ou null se ele não estiver instalado. */
    static Conn connect(Context context) {
        for (String a : AUTHORITIES) {
            ContentProviderClient c = context.getContentResolver().acquireUnstableContentProviderClient(a);
            if (c != null) return new Conn(c, a);
        }
        return null;
    }

    /**
     * Compara o save do celular com o da nuvem (o app busca na rede, até uns 16 s).
     *
     * @return a decisão; `none` em qualquer erro (o jogo abre normal).
     */
    public static Check check(Context context, SaveFolders folders) {
        try (Conn c = connect(context)) {
            if (c == null) return new Check(null);
            Bundle args = new Bundle();
            String hash = folders.contentHash();
            if (hash != null) {
                args.putString("local_hash", hash);
                args.putLong("local_modified", folders.lastModified());
            }
            return new Check(c.call("check", args));
        } catch (Exception e) {
            Log.w(TAG, "check", e);
            return new Check(null);
        }
    }

    /** Baixa o save da nuvem e troca as pastas por ele. Devolve false em erro (o save atual fica). */
    public static boolean restore(Context context, SaveFolders folders) {
        try (Conn c = connect(context)) {
            if (c == null) return false;
            ParcelFileDescriptor pfd = c.open("download", "r");
            if (pfd == null) return false;
            // Cópia do save atual antes de trocar (ficam 3): o jogo pode somar as conquistas dela.
            File backup = folders.backup(backupDir(context));
            try (InputStream in = new FileInputStream(pfd.getFileDescriptor())) {
                folders.restoreFrom(in, context.getCacheDir());
            } finally {
                pfd.close();
            }
            prefs(context).edit().putString("last_backup", backup == null ? null : backup.getPath()).apply();
            String hash = folders.contentHash();
            if (hash != null) {
                Bundle args = new Bundle();
                args.putString("hash", hash);
                c.call("restored", args);
                prefs(context).edit().putString("pushed", hash).apply();
            }
            return true;
        } catch (Exception e) {
            Log.w(TAG, "restore", e);
            return false;
        }
    }

    /**
     * Entrega o save e as conquistas ao app, se mudaram desde a última entrega. Chamado sozinho
     * quando o jogo vai para segundo plano (StationCloudInit); o jogo também pode chamar depois de salvar.
     */
    public static void sync(Context context) {
        SaveFolders folders = SaveFolders.fromManifest(context);
        if (folders == null) return;
        try (Conn c = connect(context)) {
            if (c == null) return;
            SharedPreferences p = prefs(context);
            String ach = folders.achievementsJson();
            String achHash = ach == null ? null : SaveFolders.hex(SaveFolders.sha256().digest(ach.getBytes("UTF-8")));
            if (achHash != null && !achHash.equals(p.getString("ach", null))) {
                Bundle args = new Bundle();
                args.putString("json", ach);
                c.call("achievements", args);
                sendIcons(c, folders);
                p.edit().putString("ach", achHash).apply();
            }
            // Sem login ou sem plano o save fica só no celular: nem monta o zip.
            Bundle hello = c.call("hello", new Bundle());
            if (hello == null || !hello.getBoolean("logged") || !hello.getBoolean("can_sync")) return;
            String hash = folders.contentHash();
            if (hash == null || hash.equals(p.getString("pushed", null))) return;
            ParcelFileDescriptor pfd = c.open("upload", "w");
            if (pfd == null) return;
            try (OutputStream out = new FileOutputStream(pfd.getFileDescriptor())) {
                folders.zipTo(out);
            } finally {
                pfd.close();
            }
            Bundle args = new Bundle();
            args.putString("hash", hash);
            args.putLong("modified", folders.lastModified());
            Bundle res = c.call("commit", args);
            if (res != null && res.getBoolean("queued", false)) p.edit().putString("pushed", hash).apply();
        } catch (SecurityException e) {
            Log.i(TAG, "jogo não liberado no Station-Z (pacote ou assinatura)");
        } catch (Exception e) {
            Log.w(TAG, "sync", e);
        }
    }

    /**
     * Entrega ao app os ícones locais das conquistas (AchievementIcons), para a tela de conquistas do Station-Z.
     * Um app Station-Z antigo, sem esse recurso, recusa: o resto da entrega (save e conquistas) segue normal.
     */
    private static void sendIcons(Conn c, SaveFolders folders) {
        try {
            java.util.Map<String, java.io.File> icons = AchievementIcons.find(folders.achievementFiles());
            if (icons.isEmpty()) return;
            ParcelFileDescriptor pfd = c.open("icons", "w");
            if (pfd == null) return;
            try (OutputStream out = new FileOutputStream(pfd.getFileDescriptor())) {
                AchievementIcons.zipTo(icons, out);
            } finally {
                pfd.close();
            }
            c.call("icons", new Bundle());
        } catch (Exception e) {
            Log.i(TAG, "ícones das conquistas não entregues: " + e.getMessage());
        }
    }

    /** Rodapé do aviso de conquista: sem o app Station-Z (nenhum rodapé). */
    public static final int FOOTER_NONE = 0;
    /** Rodapé do aviso de conquista: "Só neste celular" (app instalado, sem login ou sem plano). */
    public static final int FOOTER_PHONE = 1;
    /** Rodapé do aviso de conquista: "Salva na nuvem do Station-Z" (logado e com plano). */
    public static final int FOOTER_CLOUD = 2;

    /**
     * Qual rodapé o aviso de conquista mostra (veja sdk/GUIA-VISUAL-CONQUISTAS.md). Pergunta ao app Station-Z,
     * sem rede (o app responde do que já sabe). Chame fora da thread da tela, uma vez ao abrir o jogo, e guarde.
     *
     * @return {@link #FOOTER_NONE}, {@link #FOOTER_PHONE} ou {@link #FOOTER_CLOUD}.
     */
    public static int footerMode(Context context) {
        try (Conn c = connect(context)) {
            if (c == null) return FOOTER_NONE;
            Bundle hello = c.call("hello", new Bundle());
            if (hello == null) return FOOTER_NONE;
            return hello.getBoolean("logged") && hello.getBoolean("can_sync") ? FOOTER_CLOUD : FOOTER_PHONE;
        } catch (SecurityException e) {
            return FOOTER_NONE; // jogo não liberado no catálogo: a nuvem não vale para ele
        } catch (Exception e) {
            return FOOTER_NONE;
        }
    }

    /** Pasta das cópias de segurança feitas antes de restaurar (`files/stationz_cloud/backups`). */
    public static File backupDir(Context context) {
        return new File(context.getFilesDir(), "stationz_cloud/backups");
    }

    /**
     * Cópia de segurança da última restauração (zip com `save/...`), ou null. O jogo usa para não perder conquista
     * ganha: lê o arquivo de conquistas dela e soma com o restaurado (fica a data mais antiga de cada uma).
     */
    public static File lastBackup(Context context) {
        String path = prefs(context).getString("last_backup", null);
        return path == null ? null : new File(path);
    }

    private static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }
}
