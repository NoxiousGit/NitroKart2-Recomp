package org.nitrokart2.manager;

import java.io.ByteArrayInputStream;
import java.io.DataInputStream;
import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.InflaterInputStream;

final class LanguageNames {
    private static final int DATABASE_KEY = 0x2b655e73;
    private static final int MAX_BYTES = 1 << 20;
    private static final Pattern NUMBERED_ENTRY = Pattern.compile(
            "(<(?:cup|mission)-definition id=\"(Cup|Mission)([0-9]{1,2})\" >\\r\\n +<name value=\")\\2 \\3(\" />)");

    private LanguageNames() {}

    static void write(File volume, File directory, String tag) throws IOException {
        String cup;
        String mission;
        switch (tag) {
            case "fr": cup = "Coupe"; mission = "Mission"; break;
            case "de": cup = "Pokal"; mission = "Mission"; break;
            case "es": cup = "Copa"; mission = "Misión"; break;
            case "it": cup = "Coppa"; mission = "Missione"; break;
            default: return;
        }

        byte[] resource = database(volume);
        ByteBuffer wrapper = ByteBuffer.wrap(resource).order(ByteOrder.LITTLE_ENDIAN);
        int signature = wrapper.getInt();
        int length = wrapper.getInt();
        int packed = wrapper.getInt();
        if (signature != 0x505a4c50 || length < 1 || length > MAX_BYTES || packed != resource.length - 12)
            throw new IOException("Database compression header");
        byte[] raw = new byte[length];
        try (DataInputStream inflater = new DataInputStream(new InflaterInputStream(new ByteArrayInputStream(resource, 12, packed)))) {
            inflater.readFully(raw);
            if (inflater.read() != -1) throw new IOException("Database size");
        }

        // Preserve all identifiers, resources, constraints, and original line endings.
        String source = new String(raw, StandardCharsets.UTF_8);
        Matcher entry = NUMBERED_ENTRY.matcher(source);
        StringBuffer result = new StringBuffer(source.length() + 24);
        int cups = 0, missions = 0;
        while (entry.find()) {
            boolean isCup = entry.group(2).equals("Cup");
            int number = Integer.parseInt(entry.group(3));
            if (number != (isCup ? ++cups : ++missions)) throw new IOException("Database definition order");
            String replacement = entry.group(1) + (isCup ? cup : mission) + " " + entry.group(3) + entry.group(4);
            entry.appendReplacement(result, Matcher.quoteReplacement(replacement));
        }
        if (cups != 4 || missions != 12) throw new IOException("Incomplete database definitions");
        Files.createDirectories(directory.toPath());
        // The filesystem override supplies XML directly to XmlParser::LoadFromFile.
        Files.write(new File(directory, "database.xml").toPath(), entry.appendTail(result).toString().getBytes(StandardCharsets.UTF_8));
    }

    private static byte[] database(File volume) throws IOException {
        // The app verifies the full volume before staging the locale resources.
        try (RandomAccessFile input = new RandomAccessFile(volume, "r")) {
            if (input.readInt() != 0x46554653) throw new IOException("FUFS header");
            input.skipBytes(4);
            int count = Integer.reverseBytes(input.readInt());
            if (count < 1 || count > (input.length() - 12) / 12) throw new IOException("FUFS index");
            for (int i = 0; i < count; ++i) {
                int offset = Integer.reverseBytes(input.readInt());
                int key = Integer.reverseBytes(input.readInt());
                int length = Integer.reverseBytes(input.readInt());
                if (key != DATABASE_KEY) continue;
                if (offset < 12 + 12L * count || length < 13 || length > MAX_BYTES || (long)offset + length > input.length())
                    throw new IOException("FUFS database entry");
                byte[] data = new byte[length];
                input.seek(offset);
                input.readFully(data);
                return data;
            }
        }
        throw new IOException("Missing database resource");
    }
}
