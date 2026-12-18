package org.nitrokart2.manager;

import java.io.ByteArrayInputStream;
import java.io.DataInputStream;
import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.text.Normalizer;
import java.util.Map;
import java.util.TreeMap;
import java.util.zip.InflaterInputStream;

final class LanguageFonts {
    private static final int HEADER = 18;
    private static final int POL_HEADER = 12;
    private static final int BYTES_PER_PIXEL = 4;
    private static final int MAX_FONT_BYTES = 1 << 20;
    private static final int[] KEYS = {0xa182e339, 0xadeb8a93, 0xbb35fbee};
    private static final String[] NAMES = {"font_menu.fnt", "font_plain.fnt", "font_tiny.fnt"};
    private static final String EXTRA = "¡©¿ÀÁÂÄÇÈÉÊÌÍÎÑÒÓÔÖÙÚÛÜßàáâäçèéêëìíîïñòóôöùúûü";

    private LanguageFonts() {}

    // Compose at the imported font's pixel size. APK assets contain no bitmap glyphs.
    static void write(File volume, File directory) throws IOException {
        byte[][] patched = new byte[KEYS.length][];
        try (RandomAccessFile input = new RandomAccessFile(volume, "r")) {
            if (input.readInt() != 0x46554653) throw new IOException("FUFS header");
            input.skipBytes(4);
            int count = Integer.reverseBytes(input.readInt());
            if (count < 1 || count > (input.length() - 12) / 12) throw new IOException("FUFS index");
            for (int i = 0; i < count; ++i) {
                int offset = Integer.reverseBytes(input.readInt());
                int key = Integer.reverseBytes(input.readInt());
                int length = Integer.reverseBytes(input.readInt());
                for (int face = 0; face < KEYS.length; ++face) {
                    if (key != KEYS[face]) continue;
                    if (patched[face] != null || length < 13 || length > MAX_FONT_BYTES ||
                            offset < 12 + 12L * count || (long)offset + length > input.length())
                        throw new IOException("FUFS font entry");
                    long next = input.getFilePointer();
                    byte[] packed = new byte[length];
                    input.seek(offset);
                    input.readFully(packed);
                    input.seek(next);
                    // Only the VFS path unfolds PLZP. The direct bundle override reads PFNT.
                    patched[face] = extend(unpack(packed));
                }
            }
        }
        for (byte[] font : patched) if (font == null) throw new IOException("Missing PFNT resource");
        Files.createDirectories(directory.toPath());
        for (int face = 0; face < KEYS.length; ++face)
            Files.write(new File(directory, NAMES[face]).toPath(), patched[face]);
    }

    private static ByteBuffer little(byte[] bytes) { return ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN); }

    private static byte[] unpack(byte[] data) throws IOException {
        ByteBuffer wrapper = little(data);
        int signature = wrapper.getInt();
        int length = wrapper.getInt();
        int packed = wrapper.getInt();
        if (signature != 0x505a4c50 || length < HEADER || length > MAX_FONT_BYTES || packed != data.length - 12)
            throw new IOException("PFNT compressed block");
        try (DataInputStream stream = new DataInputStream(new InflaterInputStream(new ByteArrayInputStream(data, 12, packed)))) {
            byte[] raw = new byte[length];
            stream.readFully(raw);
            if (stream.read() != -1) throw new IOException("PFNT compressed size");
            return raw;
        }
    }

    private static final class Glyph {
        final int x, width;
        final byte bearings;

        Glyph(int x, int width, byte bearings) {
            this.x = x;
            this.width = width;
            this.bearings = bearings;
        }
    }

    private static byte[] extend(byte[] raw) throws IOException {
        ByteBuffer font = little(raw);
        if (font.getInt(0) != 0x544e4650 || font.getShort(4) != 12) throw new IOException("PFNT header");
        int count = Short.toUnsignedInt(font.getShort(16));
        int pol = HEADER + count * 6;
        if (count < 62 || count > 256 || raw.length < pol + POL_HEADER) throw new IOException("PFNT glyph table");
        int format = Short.toUnsignedInt(font.getShort(pol));
        int width = Short.toUnsignedInt(font.getShort(pol + 4));
        int height = Short.toUnsignedInt(font.getShort(pol + 6));
        boolean filtered = format == 0x8208;
        int pixelOffset = pol + POL_HEADER + (filtered ? 5 : 0);
        if ((!filtered && format != 8) || width < 1 || width > 2048 || height < 10 || height > 48 ||
                height != Byte.toUnsignedInt(raw[9]) || raw.length != pixelOffset + width * height * BYTES_PER_PIXEL ||
                (filtered && (font.getInt(pol + POL_HEADER) != 1 || raw[pixelOffset - 1] != 0)))
            throw new IOException("PFNT bitmap layout");

        TreeMap<Character, Glyph> originals = new TreeMap<>();
        char previous = 0;
        for (int i = 0; i < count; ++i) {
            char code = font.getChar(HEADER + i * 2);
            int record = HEADER + count * 2 + i * 4;
            Glyph glyph = new Glyph(Short.toUnsignedInt(font.getShort(record)), Byte.toUnsignedInt(raw[record + 3]), raw[record + 2]);
            if (code <= previous || glyph.width == 0 || glyph.x + glyph.width > width)
                throw new IOException("PFNT glyph record");
            previous = code;
            originals.put(code, glyph);
        }
        TreeMap<Character, Glyph> all = new TreeMap<>(originals);
        int expanded = width;
        for (char code : EXTRA.toCharArray()) {
            if (all.containsKey(code)) continue;
            Glyph source = originals.get(donor(code));
            if (source == null) throw new IOException("Missing PFNT base glyph " + code);
            all.put(code, new Glyph(expanded, source.width, source.bearings));
            expanded += source.width;
        }
        if (expanded > 2048) throw new IOException("Expanded PFNT atlas width");

        int sourceStride = width * BYTES_PER_PIXEL;
        int targetStride = expanded * BYTES_PER_PIXEL;
        byte[] pixels = new byte[targetStride * height];
        for (int y = 0; y < height; ++y) {
            int row = y * targetStride;
            for (int x = 0; x < sourceStride; ++x) {
                int encoded = raw[pixelOffset + y * sourceStride + x];
                pixels[row + x] = (byte)(encoded + (filtered ? prediction(pixels, targetStride, row, x) : 0));
            }
        }
        for (Map.Entry<Character, Glyph> entry : all.entrySet()) {
            char code = entry.getKey();
            if (!originals.containsKey(code))
                drawGlyph(code, originals, entry.getValue(), pixels, targetStride, height);
        }

        int newPol = HEADER + all.size() * 6;
        int newPixels = newPol + pixelOffset - pol;
        ByteBuffer out = little(new byte[newPixels + pixels.length]);
        out.put(raw, 0, 12).putChar(all.firstKey()).putChar(all.lastKey()).putShort((short)all.size());
        for (char code : all.keySet()) out.putChar(code);
        for (Glyph glyph : all.values())
            out.putShort((short)glyph.x).put(glyph.bearings).put((byte)glyph.width);
        out.put(raw, pol, pixelOffset - pol).putShort(newPol + 4, (short)expanded);
        for (int y = 0; y < height; ++y) {
            int row = y * targetStride;
            for (int x = 0; x < targetStride; ++x) {
                int value = pixels[row + x];
                out.put((byte)(value - (filtered ? prediction(pixels, targetStride, row, x) : 0)));
            }
        }
        return out.array();
    }

    // PSurface::LoadPOL calls the original Paeth filter for flag 0x02.
    private static int prediction(byte[] pixels, int stride, int row, int x) {
        int at = row + x;
        int left = x >= BYTES_PER_PIXEL ? Byte.toUnsignedInt(pixels[at - BYTES_PER_PIXEL]) : 0;
        int up = row != 0 ? Byte.toUnsignedInt(pixels[at - stride]) : 0;
        int diagonal = row != 0 && x >= BYTES_PER_PIXEL
                ? Byte.toUnsignedInt(pixels[at - stride - BYTES_PER_PIXEL]) : 0;
        int dl = Math.abs(up - diagonal), du = Math.abs(left - diagonal), dd = Math.abs(left + up - 2 * diagonal);
        if (dl <= du && dl <= dd) return left;
        return du <= dd ? up : diagonal;
    }

    private static char donor(char code) {
        switch (code) {
            case '¡': return '!';
            case '¿': return '?';
            case '©': return 'O';
            case 'ß': return 'B';
            default: return Normalizer.normalize(String.valueOf(code), Normalizer.Form.NFD).charAt(0);
        }
    }

    private static int pixel(int stride, int x, int y) { return y * stride + x * BYTES_PER_PIXEL; }

    private static void drawGlyph(char code, Map<Character, Glyph> originals, Glyph glyph, byte[] pixels, int stride, int height) {
        Glyph base = originals.get(donor(code));
        int top = height, bottom = 0, ink = -1, brightest = -1;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < base.width; ++x) {
                int at = pixel(stride, base.x + x, y);
                int opacity = Byte.toUnsignedInt(pixels[at + 3]);
                if (opacity < 32) continue;
                top = Math.min(top, y);
                bottom = y;
                int brightness = opacity * (Byte.toUnsignedInt(pixels[at]) +
                        Byte.toUnsignedInt(pixels[at + 1]) + Byte.toUnsignedInt(pixels[at + 2]));
                if (brightness > brightest) {
                    ink = at;
                    brightest = brightness;
                }
            }
        }
        if (top >= bottom) return;
        if (code == '¡' || code == '¿') {
            for (int y = top; y <= bottom; ++y)
                for (int x = 0; x < base.width; ++x)
                    System.arraycopy(pixels, pixel(stride, base.x + base.width - 1 - x, bottom + top - y),
                            pixels, pixel(stride, glyph.x + x, y), BYTES_PER_PIXEL);
            return;
        }
        if (code == '©' || code == 'ß') {
            String[] pattern = code == '©'
                    ? new String[] {".#####.", "#.....#", "#.###.#", "#.#...#", "#.###.#", "#.....#", ".#####."}
                    : new String[] {"..###..", ".#...#.", ".#..#..", ".#.#...", ".#..##.", ".#....#", ".#....#", ".#.###.", ".#....."};
            for (int y = top; y <= bottom; ++y)
                for (int x = 1; x < glyph.width - 1; ++x)
                    if (pattern[(y - top) * pattern.length / (bottom - top + 1)]
                            .charAt((x - 1) * pattern[0].length() / (glyph.width - 2)) == '#')
                        mark(pixels, stride, glyph, x, y, ink);
            return;
        }

        char accent = Normalizer.normalize(String.valueOf(code), Normalizer.Form.NFD).charAt(1);
        boolean small = height < 20;
        String[] shape = accentShape(accent, small);
        boolean cedilla = accent == '\u0327';
        int bodyTop = donor(code) == 'i' ? dotSeparator(base, pixels, stride, top, bottom) : top;
        int shiftedTop = cedilla ? bodyTop : Math.max(bodyTop, shape.length + 1);
        int mergeRow = Math.min(bottom, Math.max(bodyTop + 5, shiftedTop + 1));
        for (int y = shiftedTop; y < height; ++y) {
            int from = y;
            if (shiftedTop > bodyTop && y < mergeRow)
                from = bodyTop + (y - shiftedTop) * (mergeRow - bodyTop) / (mergeRow - shiftedTop);
            System.arraycopy(pixels, pixel(stride, base.x, from), pixels, pixel(stride, glyph.x, y),
                    glyph.width * BYTES_PER_PIXEL);
        }
        Glyph punctuation = originals.get(cedilla ? ',' : accent == '\u0308' ? '.' : '\'');
        int markTop = cedilla ? Math.min(bottom + 1, height - shape.length) : shiftedTop - shape.length - 1;
        paintAccent(shape, punctuation, glyph, pixels, stride, height, markTop);
    }

    private static String[] accentShape(char accent, boolean small) {
        // Ink silhouettes at native size. Keep both dots and both sides of the
        // circumflex distinct at 15 px, where scaling an apostrophe loses them.
        switch (accent) {
            case '\u0300': return small ? new String[]{"##.", ".##"} : new String[]{"##..", ".##.", "..##"};
            case '\u0301': return small ? new String[]{".##", "##."} : new String[]{"..##", ".##.", "##.."};
            case '\u0302': return small ? new String[]{".#.", "#.#"} : new String[]{"..##..", ".####.", "##..##"};
            case '\u0303': return small ? new String[]{".#..#", "#..#."} : new String[]{".##..#", "##.###", "...##."};
            case '\u0308': return small ? new String[]{"#.#", "#.#"} : new String[]{"##..##", "##..##"};
            case '\u0327': return small ? new String[]{".##", "##."} : new String[]{".###", "..##", "###."};
            default: throw new IllegalStateException("Unsupported accent U+" + Integer.toHexString(accent));
        }
    }

    private static int dotSeparator(Glyph base, byte[] pixels, int stride, int top, int bottom) {
        int split = top + 2, minimum = Integer.MAX_VALUE;
        for (int y = split; y <= top + (bottom - top) / 2; ++y) {
            int opacity = 0;
            for (int x = 0; x < base.width; ++x)
                opacity += Byte.toUnsignedInt(pixels[pixel(stride, base.x + x, y) + 3]);
            if (opacity < minimum) { minimum = opacity; split = y; }
        }
        return split + 1;
    }

    // Use the face's own punctuation as the source of the highlight,
    // outline and opacity. Sample the strongest ink for each row of the mark.
    private static void paintAccent(String[] shape, Glyph source, Glyph target,
                                    byte[] pixels, int stride, int height, int top) {
        int first = height, last = -1;
        int[] highlights = new int[height];
        int[] shadows = new int[height];
        for (int y = 0; y < height; ++y) {
            int highlight = -1, shadow = Integer.MAX_VALUE;
            for (int x = 0; x < source.width; ++x) {
                int at = pixel(stride, source.x + x, y);
                int alpha = Byte.toUnsignedInt(pixels[at + 3]);
                if (alpha < 96) continue;
                int rgb = Byte.toUnsignedInt(pixels[at]) + Byte.toUnsignedInt(pixels[at + 1]) +
                        Byte.toUnsignedInt(pixels[at + 2]);
                if (rgb * alpha > highlight) {
                    highlight = rgb * alpha;
                    highlights[y] = at;
                }
                if (rgb < shadow) { shadow = rgb; shadows[y] = at; }
            }
            if (highlight >= 0) { first = Math.min(first, y); last = y; }
        }
        if (first > last) return;
        int left = (target.width - shape[0].length()) / 2;
        for (int y = 0; y < shape.length; ++y) {
            int row = first + (last - first) * (y + 1) / (shape.length + 1);
            if (highlights[row] == 0) row = first;
            for (int x = 0; x < shape[y].length(); ++x) {
                if (shape[y].charAt(x) != '#') continue;
                if (height >= 20 && top + y + 1 < height)
                    stampAccent(pixels, stride, target, left + x + 1, top + y + 1, shadows[row]);
                stampAccent(pixels, stride, target, left + x, top + y, highlights[row]);
            }
        }
    }

    private static void stampAccent(byte[] pixels, int stride, Glyph glyph, int x, int y, int from) {
        if (x < 0 || x >= glyph.width) return;
        int to = pixel(stride, glyph.x + x, y);
        if (Byte.toUnsignedInt(pixels[to + 3]) > 32) {
            int old = Byte.toUnsignedInt(pixels[to]) + Byte.toUnsignedInt(pixels[to + 1]) +
                    Byte.toUnsignedInt(pixels[to + 2]);
            int next = Byte.toUnsignedInt(pixels[from]) + Byte.toUnsignedInt(pixels[from + 1]) +
                    Byte.toUnsignedInt(pixels[from + 2]);
            if (old >= next) return;
        }
        System.arraycopy(pixels, from, pixels, to, BYTES_PER_PIXEL);
    }

    private static void mark(byte[] pixels, int stride, Glyph glyph, int x, int y, int ink) {
        if (x >= 0 && x < glyph.width)
            System.arraycopy(pixels, ink, pixels, pixel(stride, glyph.x + x, y), BYTES_PER_PIXEL);
    }
}
