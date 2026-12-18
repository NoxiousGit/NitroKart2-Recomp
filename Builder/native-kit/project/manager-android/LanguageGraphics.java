package org.nitrokart2.manager;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.Shader;
import android.graphics.Typeface;

import java.io.ByteArrayInputStream;
import java.io.DataInputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.InflaterInputStream;

final class LanguageGraphics {
    private static final String[] NAMES = {
        "help_gyro_controls.png", "help_touch_controls.png", "position_st.png",
        "position_nd.png", "position_rd.png", "position_th.png", "LegalSplash.png"
    };
    private static final int[] KEYS = {
        0x92b8bbfb, 0xd14e6082, 0xfcf2174a, 0x575c033b, 0x99411c07, 0x3f0195b1, 0x114f6a7a
    };
    private static final int[] WIDTHS = {331, 285, 30, 35, 32, 30, 419};
    private static final int[] HEIGHTS = {213, 178, 19, 20, 20, 22, 128};
    private static final int LEGAL_IMAGE = NAMES.length - 1;
    private static final int MAX_PNG_BYTES = 96 * 1024;

    // Steer, jump, pause, brake, item, in original texture coordinates.
    private static final int[][] GYRO_BOXES = {
        {1, 31, 51, 48}, {144, 75, 201, 95}, {262, 8, 311, 24},
        {154, 158, 217, 177}, {235, 159, 303, 176}
    };
    private static final int[][] TOUCH_BOXES = {
        {20, 154, 70, 171}, {114, 63, 170, 84}, {233, 1, 283, 18},
        {114, 142, 178, 162}, {194, 151, 262, 167}
    };
    // Half-open pixel spans of the embedded suffix and its outline, one per row.
    private static final int[][] GYRO_RANK = {
        {70, 71}, {69, 75}, {65, 75}, {62, 76}, {61, 76}, {62, 76},
        {61, 76}, {64, 75}, {64, 75}, {65, 74}, {69, 72}
    };
    private static final int[][] TOUCH_RANK = {
        {47, 48}, {46, 51}, {40, 52}, {38, 52}, {38, 52}, {39, 52},
        {40, 52}, {40, 52}, {41, 52}, {43, 52}, {45, 52}
    };

    private LanguageGraphics() {}

    static void write(File volume, File directory, String tag) throws IOException {
        String[] captions;
        String first;
        String other;
        String notice;
        switch (tag) {
            case "fr":
                captions = new String[] {"DIRIGER", "SAUTER", "PAUSE", "FREINER", "Objet"};
                first = "er";
                other = "e";
                notice = "© 2010 Activision Publishing, Inc. Activision, Crash, Crash Bandicoot et Crash Nitro Kart " +
                        "sont des marques déposées d’Activision Publishing, Inc. Tous droits réservés.\n" +
                        "Activision ne garantit pas la disponibilité du jeu ou des fonctionnalités en ligne et " +
                        "peut modifier ou interrompre le service en ligne à sa discrétion et sans préavis, par exemple " +
                        "pour des raisons économiques dues à un nombre limité de joueurs.";
                break;
            case "de":
                captions = new String[] {"LENKEN", "SPRINGEN", "PAUSE", "BREMSEN", "ITEM NUTZEN"};
                first = ".";
                other = ".";
                notice = "© 2010 Activision Publishing, Inc. Activision, Crash, Crash Bandicoot und Crash Nitro Kart " +
                        "sind eingetragene Marken von Activision Publishing, Inc. Alle Rechte vorbehalten.\n" +
                        "Activision übernimmt keine Gewähr für die Verfügbarkeit von Online-Spielen oder " +
                        "Online-Funktionen und kann den Online-Dienst nach eigenem Ermessen ohne Vorankündigung " +
                        "ändern oder einstellen, etwa aus wirtschaftlichen Gründen bei geringer Spielerzahl.";
                break;
            case "es":
                captions = new String[] {"GIRAR", "SALTAR", "PAUSA", "FRENAR", "USAR OBJETO"};
                first = "º";
                other = "º";
                notice = "© 2010 Activision Publishing, Inc. Activision, Crash, Crash Bandicoot y Crash Nitro Kart " +
                        "son marcas registradas de Activision Publishing, Inc. Todos los derechos reservados.\n" +
                        "Activision no garantiza la disponibilidad del juego o de las funciones en línea y puede " +
                        "modificar o interrumpir el servicio en línea a su discreción y sin previo aviso, por ejemplo, " +
                        "por motivos económicos debidos a un número limitado de jugadores.";
                break;
            case "it":
                captions = new String[] {"STERZA", "SALTA", "PAUSA", "FRENA", "USA OGGETTO"};
                first = "º";
                other = "º";
                notice = "© 2010 Activision Publishing, Inc. Activision, Crash, Crash Bandicoot e Crash Nitro Kart " +
                        "sono marchi registrati di Activision Publishing, Inc. Tutti i diritti riservati.\n" +
                        "Activision non garantisce la disponibilità del gioco o delle funzionalità online e può " +
                        "modificare o interrompere il servizio online a propria discrezione e senza preavviso, ad esempio " +
                        "per ragioni economiche dovute a un numero limitato di giocatori.";
                break;
            default:
                return;
        }

        // The Android import already verifies the volume SHA-256. The originals stay in it.
        byte[][] resources = readResources(volume, KEYS, MAX_PNG_BYTES);
        for (int i = 0; i < resources.length; ++i) {
            byte[] png = unpack(resources[i], MAX_PNG_BYTES);
            BitmapFactory.Options options = new BitmapFactory.Options();
            options.inMutable = true;
            options.inPremultiplied = false;
            options.inPreferredConfig = Bitmap.Config.ARGB_8888;
            Bitmap original = BitmapFactory.decodeByteArray(png, 0, png.length, options);
            if (original == null) throw new IOException("Unreadable locale PNG " + NAMES[i]);
            try {
                if (original.getWidth() != WIDTHS[i] || original.getHeight() != HEIGHTS[i])
                    throw new IOException("Unexpected dimensions for " + NAMES[i]);
                if (i < 2) {
                    overlayDiagramRank(original, other, i == 0 ? 39 : 10, i == 0 ? GYRO_RANK : TOUCH_RANK);
                    overlayCaptions(original, captions, i == 0);
                    save(original, directory, i);
                } else {
                    Bitmap localized = i == LEGAL_IMAGE ? drawNotice(original, notice) :
                            drawSuffix(original, i == 2 ? first : other);
                    try { save(localized, directory, i); }
                    finally { localized.recycle(); }
                }
            } finally {
                original.recycle();
            }
        }
    }

    static void discard(File directory) {
        for (String name : NAMES) new File(directory, name).delete();
    }

    static void installHdOrdinals(File directory, File pack, String tag) {
        if (tag == null || !tag.matches("fr|de|es|it")) return;
        File sources = new File(pack, "hd-ordinals/" + tag);
        if (!sources.isDirectory()) return;
        for (int index = 2; index < LEGAL_IMAGE; ++index) {
            File source = new File(sources, NAMES[index]);
            Bitmap image = BitmapFactory.decodeFile(source.getAbsolutePath());
            if (image == null) continue;
            try {
                if (image.getWidth() != WIDTHS[index] || image.getHeight() != HEIGHTS[index]) continue;
                Path staged = Files.createTempFile(directory.toPath(), "ordinal-", ".png");
                try {
                    Files.copy(source.toPath(), staged, StandardCopyOption.REPLACE_EXISTING);
                    Files.move(staged, directory.toPath().resolve(NAMES[index]),
                            StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
                } finally {
                    Files.deleteIfExists(staged);
                }
            } catch (IOException failure) {
                android.util.Log.w("NK2Manager", "Using locale rank " + NAMES[index], failure);
            } finally {
                image.recycle();
            }
        }
    }

    static byte[][] readResources(File volume, int[] keys, int maxBytes) throws IOException {
        byte[][] resources = new byte[keys.length][];
        try (RandomAccessFile input = new RandomAccessFile(volume, "r")) {
            if (input.readInt() != 0x46554653) throw new IOException("FUFS header");
            input.skipBytes(4);
            int count = Integer.reverseBytes(input.readInt());
            if (count < 1 || count > (input.length() - 12) / 12) throw new IOException("FUFS index");
            long indexEnd = 12 + 12L * count;
            for (int i = 0; i < count; ++i) {
                int offset = Integer.reverseBytes(input.readInt());
                int key = Integer.reverseBytes(input.readInt());
                int size = Integer.reverseBytes(input.readInt());
                for (int j = 0; j < keys.length; ++j) {
                    if (key != keys[j]) continue;
                    if (resources[j] != null || offset < indexEnd || size < 24 || size > maxBytes ||
                            (long)offset + size > input.length()) throw new IOException("FUFS locale PNG entry");
                    long next = input.getFilePointer();
                    resources[j] = new byte[size];
                    input.seek(offset);
                    input.readFully(resources[j]);
                    input.seek(next);
                }
            }
        }
        for (byte[] resource : resources) if (resource == null) throw new IOException("Missing locale PNG");
        return resources;
    }

    static byte[] unpack(byte[] resource, int maxBytes) throws IOException {
        ByteBuffer header = ByteBuffer.wrap(resource).order(ByteOrder.LITTLE_ENDIAN);
        if (header.getInt() != 0x505a4c50) return resource;
        int length = header.getInt(), packed = header.getInt();
        if (length < 24 || length > maxBytes || packed != resource.length - 12)
            throw new IOException("Invalid PLZP locale PNG header");
        byte[] png = new byte[length];
        try (DataInputStream in = new DataInputStream(new InflaterInputStream(
                new ByteArrayInputStream(resource, 12, packed)))) {
            in.readFully(png);
            if (in.read() != -1) throw new IOException("Locale PNG exceeds declared length");
        }
        return png;
    }

    private static void overlayCaptions(Bitmap original, String[] captions, boolean gyro) {
        int[][] boxes = gyro ? GYRO_BOXES : TOUCH_BOXES;
        Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        paint.setTypeface(Typeface.create("serif", Typeface.BOLD));
        paint.setStrokeJoin(Paint.Join.ROUND);
        paint.setStrokeWidth(1.8f);
        for (int i = 0; i < boxes.length; ++i) {
            // PAUSE already matches the original lettering in French and German.
            if (i == 2 && captions[i].equals("PAUSE")) continue;
            int[] box = boxes[i];
            int width = box[2] - box[0], height = box[3] - box[1];
            int[] source = new int[width * height];
            original.getPixels(source, 0, width, box[0], box[1], width, height);
            Rect sourceInk = restoreCaptionBackground(original, box, source, width, height, gyro);
            Bitmap overlay = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            try {
                Canvas canvas = new Canvas(overlay);
                paint.setTextSize(sourceInk.height() * 1.34f);
                float measure = paint.measureText(captions[i]);
                if (measure > width - 4) paint.setTextSize(paint.getTextSize() * (width - 4) / measure);
                Rect ink = new Rect();
                paint.getTextBounds(captions[i], 0, captions[i].length(), ink);
                float x = Math.max(1 - ink.left,
                        Math.min(width - ink.right - 1, sourceInk.exactCenterX() - ink.exactCenterX()));
                float y = sourceInk.bottom - ink.bottom;
                paint.setStyle(Paint.Style.FILL_AND_STROKE);
                paint.setColor(Color.BLACK);
                canvas.drawText(captions[i], x, y, paint);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(Color.RED);
                canvas.drawText(captions[i], x, y, paint);
                int[] lettering = new int[source.length];
                overlay.getPixels(lettering, 0, width, 0, 0, width, height);
                for (int pixel = 0; pixel < source.length; ++pixel)
                    source[pixel] = compositeCaption(source[pixel], lettering[pixel]);
                original.setPixels(source, 0, width, box[0], box[1], width, height);
            } finally {
                overlay.recycle();
            }
        }
    }

    private static Rect restoreCaptionBackground(Bitmap original, int[] box, int[] pixels, int width, int height,
                                                 boolean gyro) {
        final int outline = 4;
        boolean[] ink = new boolean[pixels.length];
        Rect bounds = new Rect();
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
            int color = pixels[y * width + x];
            if ((color & 0xff00ffff) != 0xff000000 || Color.red(color) == 0) continue;
            ink[y * width + x] = true;
            bounds.union(x, y, x + 1, y + 1);
        }
        if (bounds.isEmpty()) return bounds;
        int above = Math.max(0, box[1] + bounds.top - outline - 1);
        int below = Math.min(original.getHeight() - 1, box[1] + bounds.bottom + outline);
        boolean[] underlay = new boolean[pixels.length];
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
            if (!nearCaptionInk(ink, width, height, x, y, outline)) continue;
            int px = box[0] + x, py = box[1] + y;
            int at = y * width + x;
            float edge = frameEdge(px, py, gyro);
            if (edge <= 0) {
                pixels[at] = Color.TRANSPARENT;
                continue;
            }
            if (edge < 1.25f) {
                pixels[at] = Color.BLACK;
                continue;
            }
            int before = original.getPixel(px, above), after = original.getPixel(px, below);
            if (Color.alpha(before) == 255 && Color.alpha(after) == 255 && py > above && py < below) {
                pixels[at] = mixRgb(before, after, py - above, below - above);
            } else {
                pixels[at] = Color.alpha(before) == 255 ? before : after;
            }
            underlay[at] = true;
        }
        // Blend the small holes from their four neighbours. The source pixels
        // outside the lettering and the edges of the two frames stay fixed.
        for (int pass = 0; pass < 40; ++pass) {
            for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
                int at = y * width + x;
                if (!underlay[at]) continue;
                int px = box[0] + x, py = box[1] + y;
                int left = x == 0 ? original.getPixel(px - 1, py) : pixels[at - 1];
                int right = x + 1 == width ? original.getPixel(px + 1, py) : pixels[at + 1];
                int up = y == 0 ? original.getPixel(px, py - 1) : pixels[at - width];
                int down = y + 1 == height ? original.getPixel(px, py + 1) : pixels[at + width];
                int old = pixels[at];
                pixels[at] = mixRgb(mixRgb(visible(left, old), visible(right, old), 1, 2),
                        mixRgb(visible(up, old), visible(down, old), 1, 2), 1, 2);
            }
        }
        return bounds;
    }

    private static int visible(int pixel, int fallback) {
        return Color.alpha(pixel) == 255 ? pixel : fallback;
    }

    private static float frameEdge(int x, int y, boolean gyro) {
        if (!gyro) return Math.min(Math.min(x - 15.5f, 264.5f - x), Math.min(y - 6.5f, 172.5f - y));
        // Edges of the original tilted screenshot measured outside the captions.
        return Math.min(Math.min(x - (34f + .114f * y), 283f + .102f * y - x),
                Math.min(y - (42.5f - .114f * x), 209.5f - .113f * x - y));
    }

    private static boolean nearCaptionInk(boolean[] ink, int width, int height, int x, int y, int radius) {
        for (int row = Math.max(0, y - radius); row < Math.min(height, y + radius + 1); ++row)
            for (int col = Math.max(0, x - radius); col < Math.min(width, x + radius + 1); ++col)
                if (ink[row * width + col]) return true;
        return false;
    }

    private static int compositeCaption(int backdrop, int glyph) {
        int coverage = Color.alpha(glyph);
        if (coverage == 0) return backdrop;
        if (coverage == 255 || Color.alpha(backdrop) == 0) return glyph;
        int front = coverage * 255, back = Color.alpha(backdrop) * (255 - coverage);
        int alpha = (front + back + 127) / 255;
        return (alpha << 24) | (mixRgb(backdrop, glyph, front, front + back) & 0xffffff);
    }

    private static void overlayDiagramRank(Bitmap original, String suffix, int top, int[][] spans) {
        int left = original.getWidth(), right = 0, highestGreen = 0;
        int inkColor = 0xffcda768;
        for (int row = 0; row < spans.length; ++row) {
            int start = spans[row][0], end = spans[row][1];
            left = Math.min(left, start);
            right = Math.max(right, end);
            for (int x = start; x < end; ++x) {
                int color = original.getPixel(x, top + row);
                int red = Color.red(color), green = Color.green(color), blue = Color.blue(color);
                if (red > green + 10 && red > blue + 35 && green > highestGreen) {
                    inkColor = color;
                    highestGreen = green;
                }
            }
        }
        int width = right - left, height = spans.length;
        Bitmap overlay = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        try {
            Canvas canvas = new Canvas(overlay);
            Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
            paint.setTypeface(Typeface.create("sans-serif-black", Typeface.BOLD));
            paint.setTextSize(10);
            Rect ink = new Rect();
            paint.getTextBounds(suffix, 0, suffix.length(), ink);
            float x = (width - ink.left - ink.right) / 2f;
            float baseline = (height - ink.top - ink.bottom) / 2f;
            paint.setStrokeJoin(Paint.Join.ROUND);
            paint.setStrokeWidth(1.25f);
            paint.setStyle(Paint.Style.FILL_AND_STROKE);
            paint.setColor(0xff241b15);
            canvas.drawText(suffix, x, baseline, paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(inkColor);
            canvas.drawText(suffix, x, baseline, paint);
            for (int row = 0; row < height; ++row) {
                int start = spans[row][0], end = spans[row][1], y = top + row;
                int before = original.getPixel(start - 1, y), after = original.getPixel(end, y);
                for (int column = start; column < end; ++column) {
                    int underlay = mixRgb(before, after, column - start + 1, end - start + 1);
                    int glyph = overlay.getPixel(column - left, row);
                    original.setPixel(column, y, mixRgb(underlay, glyph, Color.alpha(glyph), 255));
                }
            }
        } finally {
            overlay.recycle();
        }
    }

    private static int mixRgb(int start, int end, int amount, int scale) {
        int remaining = scale - amount, round = scale / 2;
        return Color.rgb(
                (Color.red(start) * remaining + Color.red(end) * amount + round) / scale,
                (Color.green(start) * remaining + Color.green(end) * amount + round) / scale,
                (Color.blue(start) * remaining + Color.blue(end) * amount + round) / scale);
    }

    private static Bitmap drawSuffix(Bitmap original, String text) {
        if (text.equals("e") || text.equals("er")) return drawFrenchSuffix(original, text.length() == 2);
        int width = original.getWidth(), height = original.getHeight();
        int[] colors = {0xffff9b00, 0xffffec69};
        // Sample the gold ink from each half of the original suffix, keeping its shader palette.
        int[] score = {0, 0};
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
            int color = original.getPixel(x, y);
            int half = 2 * y / height;
            int r = Color.red(color), g = Color.green(color), b = Color.blue(color);
            if (Color.alpha(color) >= 240 && r >= 200 && g >= 100 && b <= 170 && g > score[half]) {
                score[half] = g;
                colors[half] = Color.rgb(r, g, b);
            }
        }
        Bitmap suffix = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(suffix);
        Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        paint.setTypeface(Typeface.create("sans-serif-black", Typeface.BOLD));
        paint.setTextSize(height + 1);
        Rect ink = new Rect();
        paint.getTextBounds(text, 0, text.length(), ink);
        float baseline = text.equals(".") ? height - 3 - ink.bottom : (height - ink.top - ink.bottom) / 2f;
        float left = 3 - ink.left;
        paint.setStrokeWidth(3);
        paint.setStrokeJoin(Paint.Join.ROUND);
        paint.setStyle(Paint.Style.FILL_AND_STROKE);
        paint.setColor(Color.BLACK);
        canvas.drawText(text, left, baseline, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setShader(new LinearGradient(0, 2, 0, height - 2, colors[0], colors[1], Shader.TileMode.CLAMP));
        canvas.drawText(text, left, baseline, paint);
        return suffix;
    }

    private static Bitmap drawFrenchSuffix(Bitmap original, boolean first) {
        int width = original.getWidth(), height = original.getHeight();
        // At the original pixel size, the French bowls and stems share the
        // heavy silhouette, staggered tops and superscript baseline of ST/ND/RD/TH.
        String[] e = {
            "....#####...", "..#########.", ".###########", ".###....####",
            "############", "###########.", "###.........", ".####....###",
            "..##########", "....######.."
        };
        String[] r = {
            "...####..", "..#######", ".########", ".######..",
            "######...", "#####....", "#####....", "#####....",
            ".####....", "..###...."
        };
        int glyphTop = (height - e.length) / 2;
        boolean[][] ink = new boolean[height][width];
        placeSuffixGlyph(ink, e, 2, glyphTop);
        if (first) placeSuffixGlyph(ink, r, 15, glyphTop - 1);

        int[] gold = new int[height];
        for (int y = 0; y < height; ++y) {
            int red = 0, green = 0, blue = 0, count = 0;
            for (int x = 0; x < width; ++x) {
                int color = original.getPixel(x, y);
                if (Color.alpha(color) < 224 || Color.red(color) < 180 ||
                        Color.green(color) < 75 || Color.blue(color) > 190) continue;
                red += Color.red(color);
                green += Color.green(color);
                blue += Color.blue(color);
                ++count;
            }
            if (count > 0) gold[y] = Color.rgb(red / count, green / count, blue / count);
        }
        Bitmap result = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
        for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
            if (ink[y][x]) {
                int row = y;
                for (int d = 1; gold[row] == 0 && d < height; ++d) {
                    if (y - d >= 0 && gold[y - d] != 0) row = y - d;
                    else if (y + d < height && gold[y + d] != 0) row = y + d;
                }
                result.setPixel(x, y, gold[row]);
                continue;
            }
            int nearest = 17;
            for (int dy = -3; dy <= 3; ++dy) for (int dx = -3; dx <= 3; ++dx) {
                if (x + dx < 0 || x + dx >= width || y + dy < 0 || y + dy >= height ||
                        !ink[y + dy][x + dx]) continue;
                nearest = Math.min(nearest, dx * dx + dy * dy);
            }
            if (nearest <= 2) result.setPixel(x, y, 0xff160e07);
            else if (nearest <= 5) result.setPixel(x, y, 0xd2150e09);
            else if (nearest <= 9) result.setPixel(x, y, y > glyphTop ? 0x590b0705 : 0x330b0705);
        }
        return result;
    }

    private static void placeSuffixGlyph(boolean[][] ink, String[] glyph, int x, int y) {
        for (int row = 0; row < glyph.length; ++row) {
            int offset = row < 3 ? 1 : row >= 8 ? -1 : 0;
            for (int col = 0; col < glyph[row].length(); ++col)
                if (glyph[row].charAt(col) == '#') ink[y + row][x + col + offset] = true;
        }
    }

    private static Bitmap drawNotice(Bitmap original, String notice) throws IOException {
        int width = original.getWidth(), height = original.getHeight(), margin = 7;
        Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        paint.setTypeface(Typeface.MONOSPACE);
        paint.setColor(0xffeeeeee);
        for (float size = 13.5f; size >= 9; size -= 0.5f) {
            paint.setTextSize(size);
            List<String> lines = lines(notice, paint, width - margin * 2);
            Paint.FontMetrics metrics = paint.getFontMetrics();
            float advance = (float)Math.ceil(metrics.descent - metrics.ascent);
            if (lines.size() * advance > height - margin * 2) continue;
            // A translated caption in the same black-and-white startup placard.
            Bitmap localized = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            localized.eraseColor(original.getPixel(0, 0));
            localized.setHasAlpha(false);
            Canvas canvas = new Canvas(localized);
            float y = margin - metrics.ascent;
            for (String line : lines) {
                canvas.drawText(line, margin, y, paint);
                y += advance;
            }
            return localized;
        }
        throw new IOException("Localized legal notice does not fit the startup placard");
    }

    private static List<String> lines(String notice, Paint paint, int width) throws IOException {
        List<String> lines = new ArrayList<>();
        for (String paragraph : notice.split("\n")) {
            if (!lines.isEmpty()) lines.add("");
            String line = "";
            for (String word : paragraph.split(" ")) {
                if (paint.measureText(word) > width) throw new IOException("Unbreakable notice word");
                String next = line.isEmpty() ? word : line + " " + word;
                if (paint.measureText(next) > width) {
                    lines.add(line);
                    line = word;
                } else line = next;
            }
            lines.add(line);
        }
        return lines;
    }

    private static void save(Bitmap bitmap, File directory, int index) throws IOException {
        try (FileOutputStream output = new FileOutputStream(new File(directory, NAMES[index]))) {
            if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, output))
                throw new IOException("Unable to encode locale PNG " + NAMES[index]);
        }
    }
}
