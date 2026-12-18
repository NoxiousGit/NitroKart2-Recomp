package org.nitrokart2.manager;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.HashSet;
import java.util.Set;
import java.util.stream.Stream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/** One-way, same-signature migration from the local 0.95 package. */
public final class SaveMigration extends ContentProvider {
    static final String LEGACY_AUTHORITY = "org.nitrokart2.manager.local-saves";
    static final String PERMISSION = "org.nitrokart2.manager.permission.MIGRATE_LOCAL_SAVES";
    private static final Uri BACKUP = Uri.parse("content://" + LEGACY_AUTHORITY + "/save.zip");
    private static final long LIMIT = 16L << 20;
    private static final int MAX_FILES = 128;

    @Override public boolean onCreate() { return true; }
    @Override public String getType(Uri uri) { return "application/zip"; }
    @Override public Cursor query(Uri uri, String[] projection, String selection, String[] args, String order) {
        return null;
    }
    @Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException(); }
    @Override public int update(Uri uri, ContentValues values, String selection, String[] args) {
        throw new UnsupportedOperationException();
    }
    @Override public int delete(Uri uri, String selection, String[] args) { throw new UnsupportedOperationException(); }

    @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!BACKUP.equals(uri) || !"r".equals(mode)) throw new FileNotFoundException();
        Context context = getContext();
        if (context == null) throw new FileNotFoundException();
        context.enforceCallingPermission(PERMISSION, "Local migration");
        try {
            ParcelFileDescriptor[] pipe = ParcelFileDescriptor.createReliablePipe();
            Path folder = new File(context.getApplicationInfo().dataDir, "app_fuse_saves").toPath();
            new Thread(() -> writeBackup(folder, pipe[1]), "NitroKart2-SaveBackup").start();
            return pipe[0];
        } catch (IOException error) {
            throw new FileNotFoundException("Local backup unavailable");
        }
    }

    private static void writeBackup(Path folder, ParcelFileDescriptor sink) {
        try {
            ZipOutputStream zip = new ZipOutputStream(new ParcelFileDescriptor.AutoCloseOutputStream(sink));
            if (Files.isDirectory(folder)) {
                try (Stream<Path> entries = Files.walk(folder, 5)) {
                    Path[] paths = entries.filter(path -> Files.isRegularFile(path)
                                    && !Files.isSymbolicLink(path)).limit(MAX_FILES + 1L).toArray(Path[]::new);
                    if (paths.length > MAX_FILES) throw new IOException("Save file limit");
                    long total = 0;
                    for (Path file : paths) {
                        zip.putNextEntry(new ZipEntry(folder.relativize(file).toString()));
                        try (InputStream in = Files.newInputStream(file)) { total = copy(in, zip, total); }
                        zip.closeEntry();
                    }
                }
            }
            zip.finish();
            zip.close();
        } catch (IOException error) {
            try { sink.closeWithError("Sauvegarde incomplète"); }
            catch (IOException ignored) {}
        }
    }

    static void importIfEmpty(Context context) throws IOException {
        if (!BuildFeatures.RELEASE_20 || context.getPackageManager().resolveContentProvider(LEGACY_AUTHORITY, 0) == null)
            return;
        File directory = context.getDir("fuse_saves", Context.MODE_PRIVATE);
        if (directory.list() == null || directory.list().length != 0) return;
        Path output = directory.toPath();
        Path temporary = Files.createTempDirectory(output.getParent(), "save-migration-");
        try (ParcelFileDescriptor descriptor = context.getContentResolver().openFileDescriptor(BACKUP, "r")) {
            if (descriptor == null) throw new IOException("Sauvegarde indisponible");
            Set<Path> paths = new HashSet<>();
            try (InputStream input = new ParcelFileDescriptor.AutoCloseInputStream(ParcelFileDescriptor.dup(descriptor.getFileDescriptor()));
                 ZipInputStream zip = new ZipInputStream(input)) {
                long total = 0;
                for (ZipEntry entry; (entry = zip.getNextEntry()) != null;) {
                    Path target = temporary.resolve(entry.getName()).normalize();
                    if (entry.isDirectory() || !target.startsWith(temporary) || target.equals(temporary)
                            || !paths.add(target) || paths.size() > MAX_FILES)
                        throw new IOException("Archive de sauvegarde invalide");
                    Files.createDirectories(target.getParent());
                    try (OutputStream out = Files.newOutputStream(target)) { total = copy(zip, out, total); }
                    zip.closeEntry();
                }
            }
            descriptor.checkError();
            if (!paths.isEmpty() && directory.list() != null && directory.list().length == 0) {
                try { Os.rename(temporary.toString(), output.toString()); }
                catch (ErrnoException error) { throw new IOException("Installation de la sauvegarde", error); }
            }
            Log.i("NK2Manager", "save_migration_files=" + paths.size());
        } finally {
            if (Files.exists(temporary)) {
                try (Stream<Path> paths = Files.walk(temporary)) {
                    for (Path path : paths.sorted(java.util.Comparator.reverseOrder()).toArray(Path[]::new))
                        Files.delete(path);
                }
            }
        }
    }

    private static long copy(InputStream source, OutputStream destination, long total) throws IOException {
        byte[] buffer = new byte[32768];
        for (int size; (size = source.read(buffer)) != -1;) {
            total += size;
            if (total > LIMIT) throw new IOException("Save size limit");
            destination.write(buffer, 0, size);
        }
        return total;
    }
}
