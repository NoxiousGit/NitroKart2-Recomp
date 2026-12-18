package org.nitrokart2.manager;

// Integer edges shared by the touch mapper, layout log and GLES viewport.
final class DisplayTrial {
    final int left, top, width, height, logicalWidth;

    DisplayTrial(int surfaceWidth, int surfaceHeight) {
        this(surfaceWidth, surfaceHeight, 480);
    }

    DisplayTrial(int surfaceWidth, int surfaceHeight, int logicalWidth) {
        this.logicalWidth = logicalWidth;
        if (logicalWidth > 480) {
            int preferred = surfaceHeight * logicalWidth / 320;
            width = Math.min(surfaceWidth, preferred);
            height = preferred > surfaceWidth ? surfaceWidth * 320 / logicalWidth : surfaceHeight;
        } else {
            int scale = Math.min(surfaceWidth / 3, surfaceHeight / 2);
            width = 3 * scale;
            height = 2 * scale;
        }
        left = (surfaceWidth - width) / 2;
        top = (surfaceHeight - height) / 2;
    }

    boolean contains(float x, float y) {
        return x >= left && x < left + width && y >= top && y < top + height;
    }

    int x(float screenX) { return Math.max(0, Math.min(logicalWidth-1, (int)((screenX-left)*logicalWidth/width))); }
    int y(float screenY) { return Math.max(0, Math.min(319, (int)((screenY-top)*320/height))); }

    static int sensorAxis(int value,int axis,boolean reverse) { return reverse && axis<2 ? -value : value; }
}
