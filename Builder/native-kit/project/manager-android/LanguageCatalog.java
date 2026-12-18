package org.nitrokart2.manager;

import android.content.res.AssetManager;
import android.util.Log;
import org.json.JSONException;
import org.json.JSONObject;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Iterator;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.DeflaterOutputStream;
import java.util.zip.InflaterInputStream;

final class LanguageCatalog {
    private static final int LANG_KEY = 0x1b509437;
    private static final int ENTRY_SIZE = 16;
    private static final int MAX_TEXT_BYTES = 65535;
    private static final List<String> LANGUAGES = Arrays.asList("en", "fr", "it", "de", "es");
    private static final Pattern FORMAT = Pattern.compile("%[0-9$+# .-]*[A-Za-z%]");

    private LanguageCatalog() {}

    static File prepare(File volume, File cache, File external, AssetManager assets, String tag, boolean wide)
            throws IOException {
        int slot = LANGUAGES.indexOf(tag);
        File overrides = slot<0 || external == null ? null : new File(external, "locales/" + tag + ".json");
        boolean localize=slot>0 || (overrides!=null && overrides.isFile());
        if (!wide && !localize) return null;

        File directory = Files.createTempDirectory(cache.toPath(), "language-").toFile();
        File catalog = new File(directory, "lang.bin");
        try {
            if (localize) writeLanguage(volume, directory, catalog, assets, tag, slot, overrides);
        } catch (IOException failed) {
            release(catalog);
            throw failed;
        }
        return catalog;
    }

    private static void writeLanguage(File volume, File directory, File catalog, AssetManager assets,
                                      String tag, int slot, File overrides) throws IOException {
        ByteBuffer original = ByteBuffer.wrap(readLanguageResource(volume)).order(ByteOrder.LITTLE_ENDIAN);
        if (original.getInt() != 0x474e414c || original.getInt() != LANGUAGES.size()) throw new IOException("LANG header");
        int strings = original.getInt();
        int encoding = original.getInt();
        int namesLength = original.getInt();
        if (strings != 193 || encoding != 1 || namesLength < 1 || namesLength > original.remaining() - LANGUAGES.size() * ENTRY_SIZE)
            throw new IOException("LANG layout");
        byte[] names = new byte[namesLength];
        original.get(names);
        int table = original.position();
        String[] english = block(original, table, strings);
        String[] donor = block(original, table + slot * ENTRY_SIZE, strings);
        String[] selected = english.clone();
        // The last entry is the legacy keyboard's character set, which needs its full alphabet.
        for (int i = 0; i < strings - 1; i++) {
            if (!donor[i].isEmpty() && !donor[i].equals("-") && !donor[i].equalsIgnoreCase(english[i]) &&
                    tokens(donor[i]).equals(tokens(english[i]))) selected[i] = donor[i];
        }
        if (slot != 0) {
            try (InputStream bundled = assets.open("locales/" + tag + ".json")) {
                selected = applyOverrides(selected, english, readBounded(bundled));
            } catch (FileNotFoundException missing) {
                Log.i("NK2Manager", "No bundled locale catalog for " + tag);
            } catch (IOException | JSONException invalid) {
                Log.w("NK2Manager", "Ignoring invalid bundled locale catalog " + tag, invalid);
            }
        }
        if (overrides != null && overrides.isFile()) {
            try (InputStream local = Files.newInputStream(overrides.toPath())) {
                selected = applyOverrides(selected, english, readBounded(local));
            } catch (IOException | JSONException invalid) {
                Log.w("NK2Manager", "Ignoring invalid locale catalog " + tag, invalid);
            }
        }

        byte[] text = encode(selected);
        ByteArrayOutputStream compressed = new ByteArrayOutputStream();
        try (DeflaterOutputStream encoder = new DeflaterOutputStream(compressed)) { encoder.write(text); }
        int dataOffset = table + LANGUAGES.size() * ENTRY_SIZE;
        ByteBuffer result = ByteBuffer.allocate(dataOffset + compressed.size()).order(ByteOrder.LITTLE_ENDIAN);
        result.putInt(0x474e414c).putInt(LANGUAGES.size()).putInt(strings).putInt(encoding).putInt(namesLength).put(names);
        // All legacy settings slots resolve to the launcher selection for this session.
        for (int i = 0; i < LANGUAGES.size(); i++)
            result.putInt(dataOffset).putInt(text.length).putInt(compressed.size()).putInt(original.getInt(table + i * ENTRY_SIZE + 12));
        result.put(compressed.toByteArray());
        Files.write(catalog.toPath(), result.array());
        if (slot != 0) {
            LanguageFonts.write(volume, directory);
            LanguageNames.write(volume, directory, tag);
            try {
                LanguageGraphics.write(volume, directory, tag);
            } catch (IOException | IllegalArgumentException failed) {
                LanguageGraphics.discard(directory);
                Log.w("NK2Manager", "Using original help and HUD graphics for " + tag, failed);
            }
        }
    }

    static void release(File catalog) {
        if (catalog == null) return;
        File directory = catalog.getParentFile();
        File[] files = directory.listFiles();
        if (files != null) for (File file : files) file.delete();
        directory.delete();
    }

    private static byte[] readLanguageResource(File volume) throws IOException {
        // The imported volume has passed the separate whole-file SHA-256 check.
        try (RandomAccessFile input = new RandomAccessFile(volume, "r")) {
            if (input.readInt() != 0x46554653) throw new IOException("FUFS header");
            input.skipBytes(4);
            int count = Integer.reverseBytes(input.readInt());
            if (count < 1 || count > (input.length() - 12) / 12) throw new IOException("FUFS index");
            for (int i = 0; i < count; i++) {
                int offset = Integer.reverseBytes(input.readInt());
                int key = Integer.reverseBytes(input.readInt());
                int length = Integer.reverseBytes(input.readInt());
                if (key != LANG_KEY) continue;
                if (offset < 0 || length < 20 || length > MAX_TEXT_BYTES || (long)offset + length > input.length())
                    throw new IOException("LANG entry bounds");
                byte[] resource = new byte[length];
                input.seek(offset);
                input.readFully(resource);
                return resource;
            }
        }
        throw new IOException("LANG resource missing");
    }

    private static String[] block(ByteBuffer source, int entry, int strings) throws IOException {
        int offset = source.getInt(entry);
        int length = source.getInt(entry + 4);
        int packed = source.getInt(entry + 8);
        if (offset < 0 || length < strings || length > MAX_TEXT_BYTES || packed < 1 || (long)offset + packed > source.limit())
            throw new IOException("LANG compressed block bounds");
        byte[] decoded = new byte[length];
        try (InflaterInputStream stream = new InflaterInputStream(new ByteArrayInputStream(source.array(), offset, packed))) {
            int used = 0;
            while (used < length) {
                int read = stream.read(decoded, used, length - used);
                if (read < 0) throw new IOException("LANG truncated block");
                used += read;
            }
            if (stream.read() != -1) throw new IOException("LANG block exceeds declared length");
        }
        String[] split = new String(decoded, StandardCharsets.UTF_8).split("\u0000", -1);
        if (split.length != strings + 1 || !split[strings].isEmpty()) throw new IOException("LANG string count");
        return Arrays.copyOf(split, strings);
    }

    private static List<String> tokens(String text) {
        List<String> tokens = new ArrayList<>();
        Matcher matcher = FORMAT.matcher(text);
        while (matcher.find()) tokens.add(matcher.group());
        return tokens;
    }

    private static byte[] readBounded(InputStream input) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buffer = new byte[4096];
        for (int read; (read = input.read(buffer)) != -1;) {
            if (out.size() + read > 4 * MAX_TEXT_BYTES) throw new IOException("Locale file too large");
            out.write(buffer, 0, read);
        }
        return out.toByteArray();
    }

    private static String[] applyOverrides(String[] base, String[] english, byte[] file) throws IOException, JSONException {
        JSONObject dictionary = new JSONObject(new String(file, StandardCharsets.UTF_8));
        String[] patched = base.clone();
        for (Iterator<String> keys = dictionary.keys(); keys.hasNext();) {
            String key = keys.next();
            if (!key.matches("0|[1-9][0-9]{0,2}")) throw new IOException("Invalid locale key " + key);
            int id = Integer.parseInt(key);
            Object value = dictionary.get(key);
            if (id >= base.length - 1 || !(value instanceof String)) throw new IOException("Invalid locale entry " + key);
            String text = (String)value;
            if (text.isEmpty() || text.indexOf(0) >= 0 || !tokens(text).equals(tokens(english[id])))
                throw new IOException("Invalid locale text for " + key);
            patched[id] = text;
        }
        encode(patched);
        return patched;
    }

    private static byte[] encode(String[] values) throws IOException {
        byte[] data = (String.join("\u0000", values) + "\u0000").getBytes(StandardCharsets.UTF_8);
        if (data.length > MAX_TEXT_BYTES) throw new IOException("Locale exceeds 16-bit string offsets");
        return data;
    }
}
