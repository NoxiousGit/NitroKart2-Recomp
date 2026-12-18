package org.nitrokart2.manager;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;

/** Fits the imported decorative panels in the wider layout, keeping both end caps at native size. */
final class WideMenuGraphics {
    private static final String[] NAMES = {
        "MainMenuTop.png", "MainMenuBottom.png", "TextContainer.png", "StatsAndCartFrame.png"
    };
    private static final int[] KEYS = {0xe04f8a7f, 0xaeb733ae, 0x56893c22, 0x0aba4e1f};
    private static final int[] WIDTHS = {480, 480, 427, 256};
    private static final int[] HEIGHTS = {67, 51, 280, 198};
    private static final int[] CAPS = {106, 109, 61, 38};
    private static final int MAX_PNG_BYTES = 512 * 1024;

    private WideMenuGraphics() {}

    static void write(File volume, File directory, int logicalWidth) throws IOException {
        byte[][] resources=LanguageGraphics.readResources(volume,KEYS,MAX_PNG_BYTES);
        for (int i=0;i<NAMES.length;++i) {
            int width=WIDTHS[i], height=HEIGHTS[i], cap=CAPS[i];
            byte[] png=LanguageGraphics.unpack(resources[i],MAX_PNG_BYTES);
            Bitmap original=BitmapFactory.decodeByteArray(png,0,png.length);
            if (original==null) throw new IOException("Unreadable menu panel "+NAMES[i]);
            try {
                if (original.getWidth()!=width || original.getHeight()!=height)
                    throw new IOException("Unexpected menu panel dimensions: "+NAMES[i]);
                int target=logicalWidth;
                if (i==2) target-=12;
                if (i==3) target=width+Math.min(128,(logicalWidth-480)/2);
                Bitmap fitted=Bitmap.createBitmap(target,height,Bitmap.Config.ARGB_8888);
                try {
                    Canvas canvas=new Canvas(fitted);
                    Paint filter=new Paint(Paint.FILTER_BITMAP_FLAG);
                    canvas.drawBitmap(original,new Rect(0,0,cap,height),new Rect(0,0,cap,height),null);
                    canvas.drawBitmap(original,new Rect(cap,0,width-cap,height),new Rect(cap,0,target-cap,height),filter);
                    canvas.drawBitmap(original,new Rect(width-cap,0,width,height),new Rect(target-cap,0,target,height),null);
                    try (FileOutputStream output=new FileOutputStream(new File(directory,NAMES[i]))) {
                        if (!fitted.compress(Bitmap.CompressFormat.PNG,100,output)) throw new IOException(NAMES[i]);
                    }
                } finally {
                    fitted.recycle();
                }
            } finally {
                original.recycle();
            }
        }
    }

    static void discard(File directory) {
        for (String name : NAMES) new File(directory,name).delete();
    }
}
