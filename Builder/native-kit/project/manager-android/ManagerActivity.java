package org.nitrokart2.manager;

import android.app.Activity;
import android.app.AlertDialog;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.hardware.display.DisplayManager;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.net.Uri;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.os.Bundle;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.util.Log;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.MotionEvent;
import android.view.KeyEvent;
import android.view.Display;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.FrameLayout;
import android.widget.TextView;
import java.io.*;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.ArrayDeque;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

public final class ManagerActivity extends Activity implements SensorEventListener {
    private static final long ARCHIVE_SIZE = 73014111;
    static final String ARCHIVE_SHA = "1cd15af34162a65b5f8635a02a11360e9cc5427a84424af36cbcc1539b20c47b";
    private static final int IMAGE_SIZE = 4037840;
    private static final String IMAGE_SHA = "5eac69d05057c199932bfab9080b021a986cdba81f7c0b280548c81f3bb147a4";
    private static native boolean runsCold();
    private native int runCold(int archive, Surface drawable, int image, String saves, String catalog, byte[] pixels);
    private static native int runManager(byte[] state, int checkpoint);
    private native int runApplication(byte[] state, byte[] arena, int archive, byte[] observed,
                                             Surface surface, byte[] cells, int image, String saves, byte[] pixels);
    // The linked ARM64 frame dispatcher spills over 1 MiB on its native stack.
    private final ExecutorService worker = Executors.newSingleThreadExecutor(
            task -> new Thread(null,task,"NitroKart2-Fuse",8L*1024*1024));
    private TextView status;
    private Button select;
    private SurfaceView drawing;
    private FrameLayout stage;
    private boolean restartForDisplay, wideDisplay, pendingWideDisplay;
    private boolean touchLatency;
    private File activeVolume, activeCatalog;
    private Surface surface;
    private File pendingFile;
    private boolean modernDisplay;
    private int requestedHz, selectedHz, activeTrialPointers, lastSensorRotation=-1;
    private int logicalDisplayWidth=480, hudCutoutLeft, hudCutoutRight;
    private DisplayTrial fit;
    private DisplayManager displayManager;
    private final DisplayManager.DisplayListener displayListener=new DisplayManager.DisplayListener() {
        @Override public void onDisplayAdded(int id) {}
        @Override public void onDisplayRemoved(int id) {}
        @Override public void onDisplayChanged(int id) {
            Display current=getWindowManager().getDefaultDisplay();
            if (current.getDisplayId()==id) logDisplayMode(current);
        }
    };

    private void logDisplayMode(Display display) {
        Display.Mode mode=display.getMode();
        Log.i("NK2Manager","android_display_mode="+mode.getModeId()+" mode_hz="+mode.getRefreshRate()
                +" app_hz="+display.getRefreshRate()+" rotation="+display.getRotation()
                +" resolution="+mode.getPhysicalWidth()+"x"+mode.getPhysicalHeight());
    }
    private boolean landscapeMenu() {
        int orientation=getRequestedOrientation();
        return modernDisplay || orientation==ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE ||
                orientation==ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE || orientation==ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE;
    }
    private boolean modernDisplay() { return modernDisplay; }
    private int presentationHz() { return selectedHz; }
    private boolean captureEvidenceImages() {
        return getIntent().getBooleanExtra("captureEvidenceImages",
                observeRace() || getIntent().getBooleanExtra("testNewCup",false));
    }
    private boolean comparePresentationImage() { return getIntent().getBooleanExtra("comparePresentationImage",false); }
    private boolean presentationProfile() { return getIntent().getBooleanExtra("presentationProfile",false); }
    private boolean racePhaseProfile() { return getIntent().getBooleanExtra("racePhaseProfile",false); }
    private boolean gpuFormatProbe() { return getIntent().getBooleanExtra("gpuFormatProbe",false); }
    private int wideExtent() {
        if (!wideDisplay || drawing==null) return 0;
        int width=drawing.getWidth(), height=drawing.getHeight();
        if (width<=0 || height<=0) return 0;
        return Math.min(1024, ((width*160 + height/2) / height)*2);
    }

    private void setLogicalDisplayWidth(int width) {
        synchronized (this) {
            logicalDisplayWidth=width;
            fit=new DisplayTrial(drawing.getWidth(),drawing.getHeight(),width);
        }
        runOnUiThread(() -> logSurfaceBounds(drawing));
        // GLES has accepted this extent. The first Android layout can still contain
        // the picker and loading label, so preparing from that layout gives a different width.
        if (width<=480 || activeCatalog==null) return;
        File directory=activeCatalog.getParentFile();
        try {
            WideMenuGraphics.write(activeVolume,directory,width);
            Log.i("NK2Manager","wide_panels_prepared="+width);
        } catch (IOException | IllegalArgumentException failed) {
            WideMenuGraphics.discard(directory);
            Log.w("NK2Manager","Using original menu panels",failed);
        }
    }

    private synchronized int hudCutoutInset() { return Math.max(hudCutoutLeft,hudCutoutRight); }
    private synchronized int hudCutoutSides() { return (hudCutoutLeft<<16)|hudCutoutRight; }

    private synchronized void logSurfaceBounds(View view) {
        int[] at=new int[2];
        view.getLocationOnScreen(at);
        if (modernDisplay) {
            fit=new DisplayTrial(view.getWidth(),view.getHeight(),logicalDisplayWidth);
            hudCutoutLeft=hudCutoutRight=0;
            Log.i("NK2Manager","modern_surface="+view.getWidth()+"x"+view.getHeight()
                    +" rotation="+getWindowManager().getDefaultDisplay().getRotation());
            Log.i("NK2Manager","surface_bounds="+(at[0]+fit.left)+","+(at[1]+fit.top)+","+fit.width+","+fit.height
                    +" logical_width="+logicalDisplayWidth);
            if (Build.VERSION.SDK_INT>=28 && view.getRootWindowInsets()!=null && logicalDisplayWidth>480 && fit.width>0) {
                android.view.DisplayCutout cutout=view.getRootWindowInsets().getDisplayCutout();
                if (cutout!=null) {
                    hudCutoutLeft=(cutout.getSafeInsetLeft()*logicalDisplayWidth + fit.width-1)/fit.width;
                    hudCutoutRight=(cutout.getSafeInsetRight()*logicalDisplayWidth + fit.width-1)/fit.width;
                    Log.i("NK2Manager","display_cutout="+cutout.getBoundingRects()
                            +" horizontal_insets="+cutout.getSafeInsetLeft()+","+cutout.getSafeInsetRight()
                            +" hud_logical_inset="+hudCutoutLeft+","+hudCutoutRight);
                }
            }
        } else Log.i("NK2Manager","surface_bounds="+at[0]+","+at[1]+","+view.getWidth()+","+view.getHeight());
    }

    private int graphicsSettings() {
        GameDisplaySettings saved=GameDisplaySettings.read(this);
        return (saved.wide ? 1 : 0)|(saved.highRefresh ? 2 : 0);
    }

    private int graphicsLanguage() {
        String language=getIntent().getStringExtra("launcherLanguage");
        if (language==null) return 0;
        switch (language) {
            case "fr": return 1;
            case "it": return 2;
            case "de": return 3;
            case "es": return 4;
            default: return 0;
        }
    }

    // Called only when the original menu asks to enter Multiplayer.
    private void showMultiplayerStatus() {
        ConnectivityManager connectivity=getSystemService(ConnectivityManager.class);
        Network network=connectivity==null ? null : connectivity.getActiveNetwork();
        LinkProperties link=network==null ? null : connectivity.getLinkProperties(network);
        NetworkCapabilities capabilities=network==null ? null : connectivity.getNetworkCapabilities(network);
        boolean internet=capabilities!=null && capabilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED);
        boolean local=link!=null && link.getLinkAddresses().stream().anyMatch(address ->
                !address.getAddress().isAnyLocalAddress() && !address.getAddress().isLoopbackAddress() &&
                !address.getAddress().isLinkLocalAddress());
        int status=internet ? 2 : local ? 1 : 0;
        String[] title={"Multiplayer","Multijoueur","Multigiocatore","Mehrspieler","Multijugador"};
        String[][] message={
            {"No active network.", "Local network detected.", "Internet is available."},
            {"Aucun réseau actif.", "Réseau local détecté.", "Internet est disponible."},
            {"Nessuna rete attiva.", "Rete locale rilevata.", "Internet è disponibile."},
            {"Kein aktives Netzwerk.", "Lokales Netzwerk erkannt.", "Internet ist verfügbar."},
            {"No hay ninguna red activa.", "Red local detectada.", "Internet está disponible."}
        };
        String[] unsupported={
            "The original matchmaking service is not connected in this port.",
            "Le service de matchmaking d’origine est déconnecté dans ce port.",
            "Il servizio di matchmaking originale è disconnesso in questo porting.",
            "Die Verbindung zur ursprünglichen Spielersuche fehlt in dieser Portierung.",
            "El servicio de emparejamiento original está desconectado en esta adaptación."
        };
        int language=graphicsLanguage();
        Log.i("NK2Manager","multiplayer_network="+status+" validated="+internet+" local="+local+" transport=unimplemented");
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            new AlertDialog.Builder(this).setTitle(title[language])
                    .setMessage(message[language][status]+"\n\n"+unsupported[language])
                    .setPositiveButton(android.R.string.ok,null).show();
        });
    }

    // Called by the guest switch after the original touch and sound handlers.
    private synchronized int changeGraphicsSetting(boolean rate, boolean fromRace) {
        GameDisplaySettings saved=GameDisplaySettings.read(this);
        GameDisplaySettings next=new GameDisplaySettings(saved.wide ^ !rate,saved.highRefresh ^ rate);
        next.save(this);
        if (rate) {
            int hz=next.highRefresh ? 120 : 60;
            getIntent().putExtra("presentationHz",hz);
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                requestedHz=hz;
                Display display=getWindowManager().getDefaultDisplay();
                WindowManager.LayoutParams params=getWindow().getAttributes();
                selectRefreshRate(display,params);
                getWindow().setAttributes(params);
                Surface window=drawing.getHolder().getSurface();
                if (window!=null && window.isValid() && selectedHz!=0 && Build.VERSION.SDK_INT>=30)
                    window.setFrameRate(selectedHz,Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
            });
        } else {
            pendingWideDisplay=next.wide!=wideDisplay;
        }
        Log.i("NK2Manager","display_settings_saved wide="+next.wide+" high_refresh="+next.highRefresh
                +" from_pause="+fromRace+" pending_extent="+pendingWideDisplay);
        return (next.wide ? 1 : 0)|(next.highRefresh ? 2 : 0);
    }

    private synchronized void applyGraphicsExtent() {
        if (!pendingWideDisplay || shuttingDown) return;
        pendingWideDisplay=false;
        restartWithDisplay(GameDisplaySettings.read(this));
    }

    private synchronized void restartWithDisplay(GameDisplaySettings next) {
        getIntent().putExtra("wideDisplay",next.wide).putExtra("presentationHz",next.highRefresh ? 120 : 60);
        accepting=false;
        shuttingDown=true;
        restartForDisplay=true;
        touches.clear();
        notifyAll();
    }
    private GraphicsPackStore.Installed launchHdPack;

    private String hdTexturePath(boolean personal) {
        if (launchHdPack == null) return null;
        File texture = new File(launchHdPack.directory,
                personal ? "hd-textures/personal.bin" : "hd-textures/standard.bin");
        return texture.isFile() ? texture.getAbsolutePath() : null;
    }

    private String hdSpritePath() {
        if (launchHdPack==null) return null;
        File texture=new File(launchHdPack.directory,"hd-textures/personal-ui.bin");
        return texture.isFile() ? texture.getAbsolutePath() : null;
    }

    private String hdTerrainPath() {
        if (launchHdPack==null) return null;
        File texture=new File(launchHdPack.directory,"hd-textures/personal-terrain.bin");
        return texture.isFile() ? texture.getAbsolutePath() : null;
    }

    private String hdModelTexturePath() {
        if (launchHdPack==null) return null;
        File texture=new File(launchHdPack.directory,"hd-textures/personal-models.bin");
        return texture.isFile() ? texture.getAbsolutePath() : null;
    }

    private String hdHudPath() {
        if (launchHdPack==null) return null;
        File texture=new File(launchHdPack.directory,"hd-textures/personal-hud.bin");
        return texture.isFile() ? texture.getAbsolutePath() : null;
    }

    private String hdResultsPath() {
        if (launchHdPack == null) return null;
        File texture = new File(launchHdPack.directory, "hd-textures/personal-results.bin");
        return texture.isFile() ? texture.getAbsolutePath() : null;
    }

    private String textureCachePath() {
        if (!getIntent().getBooleanExtra("textureCache",true)) return "";
        try {
            String[] bundled=getAssets().list("texture-cache");
            if (bundled!=null && bundled.length==1 && bundled[0].matches("[a-f0-9]{64}\\.bin")) {
                File directory=getDir("texture-cache",MODE_PRIVATE);
                File cache=new File(directory,bundled[0]);
                if (!cache.isFile()) {
                    File staged=File.createTempFile("cache-",".tmp",directory);
                    try (InputStream input=getAssets().open("texture-cache/"+bundled[0])) {
                        Files.copy(input,staged.toPath(),StandardCopyOption.REPLACE_EXISTING);
                        Files.move(staged.toPath(),cache.toPath(),StandardCopyOption.ATOMIC_MOVE,
                                StandardCopyOption.REPLACE_EXISTING);
                    } finally {
                        Files.deleteIfExists(staged.toPath());
                    }
                }
                Log.i("NK2Manager","bundled_texture_cache="+bundled[0]);
                return cache.getAbsolutePath();
            }
        } catch (IOException e) {
            Log.w("NK2Manager","Cache de textures intégré indisponible",e);
            return "";
        }
        File external=getExternalFilesDir(null);
        if (external==null) return "";
        File cache=new File(external,"pvrtc-atc-v2-extended.bin");
        if (!cache.isFile()) cache=new File(external,"pvrtc-atc-v2.bin");
        if (!cache.isFile()) cache=new File(external,"pvrtc-atc.bin");
        return cache.isFile() ? cache.getAbsolutePath() : "";
    }
    private boolean periodicFrameEvidence() { return !getIntent().getBooleanExtra("launcherPlay",false) || observeRace(); }
    private int[] presentationRect(int width,int height) {
        DisplayTrial rect=new DisplayTrial(width,height);
        return new int[]{rect.left,rect.top,rect.width,rect.height};
    }
    private Uri pendingSource;
    private static final class Touch {
        final long event, eventTime, enqueued;
        Touch(long event,long eventTime,long enqueued) {
            this.event=event;
            this.eventTime=eventTime;
            this.enqueued=enqueued;
        }
    }
    private final ArrayDeque<Touch> touches = new ArrayDeque<>();
    // OnEvent receives all changed pointers from one UIKit callback before the next timer.
    private static final long MORE_TOUCHES_IN_EVENT = 1L << 28;
    private static final long CANCELLED_TOUCH = 1L << 29;
    private final float[] lastTouchX = new float[32], lastTouchY = new float[32];
    private int trackedPointers;
    private boolean foreground, accepting;
    private boolean lifecycleEnabled, suspendPending, presenting, shuttingDown;
    private int surfaceGeneration, surfaceWidth, surfaceHeight;
    private SensorManager sensors;
    private final int[] acceleration=new int[3];
    private boolean freshAcceleration;

    @Override public synchronized void onSensorChanged(SensorEvent sample) {
        if (sample.sensor.getType()!=Sensor.TYPE_ACCELEROMETER || sample.values.length<3) return;
        // UIKit reports acceleration in g, with the opposite gravity sign to Android.
        // EAGLView scales each portrait-device axis by 32768 and truncates to a signed word.
        for (int i=0;i<3;i++) acceleration[i]=(int)(-sample.values[i]*32768.0/SensorManager.GRAVITY_EARTH);
        if (modernDisplay) {
            int rotation=getWindowManager().getDefaultDisplay().getRotation();
            boolean reverse=rotation==Surface.ROTATION_270;
            for (int i=0;i<3;i++) acceleration[i]=DisplayTrial.sensorAxis(acceleration[i],i,reverse);
            if (rotation!=lastSensorRotation) {
                Log.i("NK2Manager","sensor_rotation="+rotation+" invert_xy="+reverse+" guest_axes="+Arrays.toString(acceleration));
                lastSensorRotation=rotation;
            }
        }
        freshAcceleration=true;
    }

    @Override public void onAccuracyChanged(Sensor sensor,int accuracy) {}

    private synchronized int[] readAcceleration() {
        if (!freshAcceleration) return null;
        freshAcceleration=false;
        return acceleration.clone();
    }

    // Called by the native rendering thread at the original timer boundary.
    private boolean frameDiagnostics() {
        return getIntent().getBooleanExtra("frameDiagnostics", false);
    }

    private boolean fastPresentation() {
        return getIntent().getBooleanExtra("fastPresentation", getIntent().getBooleanExtra("launcherPlay", false));
    }

    private boolean audioLoadingTrial() { return getIntent().getBooleanExtra("audioLoadingTrial", true); }

    private int drawTraceFrame() { return getIntent().getIntExtra("drawTraceFrame", 0); }
    private int drawTraceSkip() { return getIntent().getIntExtra("drawTraceSkip", 0); }
    private int drawTraceTexture() { return getIntent().getIntExtra("drawTraceTexture", 0); }
    private int itemReview() {
        String slot = getIntent().getStringExtra("testCupSlot");
        return getIntent().getBooleanExtra("testNewCup", false)
                && ("itemreviewhd".equals(slot) || "itemrevieworiginal".equals(slot))
                ? getIntent().getIntExtra("itemReview", 0) : 0;
    }
    private int drawTraceBlue() { return getIntent().getIntExtra("drawTraceBlue", 0); }
    private int drawTracePurple() { return getIntent().getIntExtra("drawTracePurple", 0); }
    private int drawTraceDistance() { return getIntent().getIntExtra("drawTraceDistance", 0); }
    private int carouselOpacityProbe() { return getIntent().getIntExtra("carouselOpacityProbe", 0); }
    private int tunnelScan() { return getIntent().getIntExtra("tunnelScan", 0); }
    private volatile boolean tunnelCaptureArmed;
    private static native void requestTunnelCapture();

    private int tunnelWitness() {
        int id=getIntent().getIntExtra("tunnelWitness", 0);
        tunnelCaptureArmed=id>=1 && id<=99;
        return tunnelCaptureArmed ? id : 0;
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        if (tunnelCaptureArmed && event.getKeyCode()==KeyEvent.KEYCODE_VOLUME_UP) {
            if (event.getAction()==KeyEvent.ACTION_DOWN && event.getRepeatCount()==0)
                requestTunnelCapture();
            return true;
        }
        return super.dispatchKeyEvent(event);
    }
    private int crateScan() { return getIntent().getIntExtra("crateScan", 0); }
    private int crateSamplerTrial() { return getIntent().getIntExtra("crateSamplerTrial", 0); }
    private int graphicsBurst() { return getIntent().getIntExtra("graphicsBurst", 0); }
    private int graphicsBurstCount() { return getIntent().getIntExtra("graphicsBurstCount", 0); }
    private int graphicsPilotOffset() { return getIntent().getIntExtra("graphicsPilotOffset", 0); }
    private int legacyGroundFilter() { return getIntent().getIntExtra("legacyGroundFilter", 0); }
    private int legacyClockMask() { return getIntent().getIntExtra("legacyClockMask", 0); }
    private int audioTrace() { return getIntent().getBooleanExtra("audioTrace", false) ? 1 : 0; }

    private boolean observeRace() {
        return frameDiagnostics() || racePilot() || getIntent().getBooleanExtra("observeRace", false);
    }

    private boolean racePilot() { return getIntent().getBooleanExtra("racePilot", false); }

    private int indexBufferTrial() {
        return getIntent().getIntExtra("indexBufferTrial", -1);
    }

    // Only called by the optional native lifecycle package.
    private synchronized boolean beginActivityLifecycle(boolean pauseMenuLinked) {
        lifecycleEnabled = getIntent().getBooleanExtra("activityLifecycle", pauseMenuLinked);
        suspendPending = lifecycleEnabled && !foreground;
        return lifecycleEnabled;
    }

    private synchronized Surface acquirePresentationSurface() {
        if (!foreground || suspendPending || shuttingDown || surface == null || !surface.isValid()) return null;
        presenting = true;
        return surface;
    }

    private synchronized int presentationGeneration() { return surfaceGeneration; }

    private synchronized void finishPresentation() {
        presenting = false;
        notifyAll();
    }

    private synchronized boolean waitForActiveSurface() {
        while (!shuttingDown && (!foreground || surface == null || !surface.isValid())) {
            try { wait(); }
            catch (InterruptedException e) { Thread.currentThread().interrupt(); return false; }
        }
        suspendPending = false;
        return !shuttingDown;
    }

    private synchronized boolean closingActivity() { return shuttingDown; }

    private synchronized long pollTouch() {
        if (shuttingDown) return -1;
        if (lifecycleEnabled && (suspendPending || !foreground || surface == null)) return -2;
        if (!foreground) return -1;
        accepting = true;
        Touch next=touches.pollFirst();
        if (next==null) return 0;
        if (touchLatency) {
            long now=SystemClock.uptimeMillis();
            Log.i("NK2Manager","touch_poll="+((next.event>>24)&3)+" event_ms="+next.eventTime
                    +" receive_ms="+(next.enqueued-next.eventTime)+" queue_ms="+(now-next.enqueued)
                    +" android_to_poll_ms="+(now-next.eventTime)+" remaining="+touches.size());
        }
        return next.event;
    }

    private synchronized boolean touch(SurfaceView view, MotionEvent e) {
        if (!accepting || !foreground) return true;
        int action = e.getActionMasked();
        int kind;
        switch (action) {
            case MotionEvent.ACTION_DOWN: case MotionEvent.ACTION_POINTER_DOWN: kind=1; break;
            case MotionEvent.ACTION_UP: case MotionEvent.ACTION_POINTER_UP: case MotionEvent.ACTION_CANCEL: kind=0; break;
            case MotionEvent.ACTION_MOVE: kind=2; break;
            default: return false;
        }
        if (action==MotionEvent.ACTION_DOWN) view.requestUnbufferedDispatch(e);
        if (touchLatency && kind==2) {
            Log.i("NK2Manager","touch_android_move event_ms="+e.getEventTime()
                    +" receive_ms="+(SystemClock.uptimeMillis()-e.getEventTime())
                    +" history="+e.getHistorySize()+" pointers="+e.getPointerCount());
        }
        boolean all = kind==2 || action==MotionEvent.ACTION_CANCEL;
        int first = all ? 0 : e.getActionIndex();
        long pending = 0;
        for (int i=first; i<(all ? e.getPointerCount() : first+1); ++i) {
            float localX=e.getX(i),localY=e.getY(i);
            int pointer=e.getPointerId(i);
            int bit=1<<pointer;
            int x,y;
            if (modernDisplay) {
                if (fit==null || fit.width==0) continue;
                if (kind==1 && fit.contains(localX,localY)) activeTrialPointers|=bit;
                if ((activeTrialPointers&bit)==0) continue;
                if (kind==0) activeTrialPointers&=~bit;
                x=fit.x(localX); y=fit.y(localY);
            } else {
                x=Math.max(0,Math.min(479,(int)(localX*480/view.getWidth())));
                y=Math.max(0,Math.min(319,(int)(localY*320/view.getHeight())));
            }
            // Android includes the stationary contacts in a multi-pointer MOVE.
            if (kind==2 && e.getPointerCount()>1 && (trackedPointers&bit)!=0 &&
                    localX==lastTouchX[pointer] && localY==lastTouchY[pointer]) continue;
            if (kind==2 && e.getPointerCount()>1 && touches.size()>=32) continue;
            if (kind==0) trackedPointers&=~bit;
            else {
                trackedPointers|=bit;
                lastTouchX[pointer]=localX;
                lastTouchY[pointer]=localY;
            }
            long id=pointer+1L;
            long event=(id<<32) | ((long)kind<<24) | (y<<10) | x;
            if (action==MotionEvent.ACTION_CANCEL) event|=CANCELLED_TOUCH;
            if (pending!=0) enqueueTouch(pending | MORE_TOUCHES_IN_EVENT,e.getEventTime(),false);
            pending=event;
        }
        if (pending!=0) enqueueTouch(pending,e.getEventTime(),kind==2 && e.getPointerCount()==1);
        return true;
    }

    private void enqueueTouch(long event,long eventTime,boolean replaceMove) {
        Touch previous=touches.peekLast();
        if (replaceMove && previous!=null && ((previous.event>>24)&3)==2 &&
                (previous.event & MORE_TOUCHES_IN_EVENT)==0 && (previous.event>>>32)==(event>>>32)) {
            // Positions are absolute. Keep touch edges in order and advance a
            // pending single contact to its freshest position before drawing.
            touches.removeLast();
        }
        touches.addLast(new Touch(event,eventTime,touchLatency ? SystemClock.uptimeMillis() : 0));
    }

    private boolean touchLatency() { return touchLatency; }

    @Override protected synchronized void onResume() {
        super.onResume(); foreground=true;
        if (modernDisplay || selectedHz!=0) {
            displayManager=(DisplayManager)getSystemService(DISPLAY_SERVICE);
            if (displayManager!=null) displayManager.registerDisplayListener(displayListener,null);
            logDisplayMode(getWindowManager().getDefaultDisplay());
        }
        notifyAll();
        if (landscapeMenu() && sensors!=null) {
            Sensor sensor=sensors.getDefaultSensor(Sensor.TYPE_ACCELEROMETER);
            if (sensor!=null) sensors.registerListener(this,sensor,SensorManager.SENSOR_DELAY_GAME);
        }
    }
    @Override protected synchronized void onPause() {
        foreground=false;
        if (displayManager!=null) {
            displayManager.unregisterDisplayListener(displayListener);
            displayManager=null;
        }
        if (isFinishing()) {
            shuttingDown=true;
            notifyAll();
        } else if (lifecycleEnabled) suspendPending=true;
        accepting=false;
        touches.clear();
        activeTrialPointers=0;
        trackedPointers=0;
        if (sensors!=null) sensors.unregisterListener(this);
        freshAcceleration=false;
        super.onPause();
    }

    private byte[] asset(String name) throws IOException {
        try (InputStream in = getAssets().open(name)) {
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            for (int n; (n = in.read(buf)) != -1;) bytes.write(buf, 0, n);
            return bytes.toByteArray();
        }
    }

    private void hideSystemBars() {
        if (Build.VERSION.SDK_INT>=30) {
            android.view.WindowInsetsController ctl=getWindow().getDecorView().getWindowInsetsController();
            if (ctl!=null) {
                ctl.setSystemBarsBehavior(android.view.WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                ctl.hide(android.view.WindowInsets.Type.systemBars());
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                |View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION|View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                |View.SYSTEM_UI_FLAG_HIDE_NAVIGATION|View.SYSTEM_UI_FLAG_FULLSCREEN|View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
        }
    }

    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus && modernDisplay) hideSystemBars();
    }

    private void configureDisplayTrial() {
        if (!landscapeMenu()) return;
        String orientation=getIntent().getStringExtra("modernDisplay");
        modernDisplay="normal".equals(orientation)||"reverse".equals(orientation)||"sensor".equals(orientation);
        GameDisplaySettings saved=GameDisplaySettings.read(this);
        boolean fromLauncher=getIntent().getBooleanExtra("launcherPlay",false);
        wideDisplay=fromLauncher ? saved.wide : getIntent().getBooleanExtra("wideDisplay",false);
        requestedHz=fromLauncher ? (saved.highRefresh ? 120 : 60) : getIntent().getIntExtra("presentationHz",0);
        if (!modernDisplay && requestedHz!=60 && requestedHz!=120) return;
        Display display=getWindowManager().getDefaultDisplay();
        WindowManager.LayoutParams params=getWindow().getAttributes();
        if (modernDisplay) {
            setRequestedOrientation("reverse".equals(orientation) ? ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE :
                    "sensor".equals(orientation) ? ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE : ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
            if (Build.VERSION.SDK_INT>=30) getWindow().setDecorFitsSystemWindows(false);
            if (Build.VERSION.SDK_INT>=28) params.layoutInDisplayCutoutMode=Build.VERSION.SDK_INT>=30
                    ? WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                    : WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        }
        selectRefreshRate(display,params);
        getWindow().setAttributes(params);
        Log.i("NK2Manager","display_trial="+orientation+" requested_hz="+requestedHz+" supported_hz="+selectedHz
                +" active_hz="+display.getRefreshRate()+" rotation="+display.getRotation());
    }

    private void selectRefreshRate(Display display, WindowManager.LayoutParams params) {
        selectedHz=0;
        params.preferredDisplayModeId=0;
        if (requestedHz==60 || requestedHz==120) {
            Display.Mode active=display.getMode();
            for (Display.Mode mode:display.getSupportedModes()) {
                if (mode.getPhysicalWidth()==active.getPhysicalWidth() && mode.getPhysicalHeight()==active.getPhysicalHeight()
                        && Math.abs(mode.getRefreshRate()-requestedHz)<1f) {
                    params.preferredDisplayModeId=mode.getModeId();
                    selectedHz=requestedHz;
                    break;
                }
            }
        }
    }

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        if (BuildFeatures.HD && GameDisplaySettings.preferences(this).getBoolean(GraphicsPackStore.HD_ENABLED, false)) {
            launchHdPack = new GraphicsPackStore(getFilesDir(), ARCHIVE_SHA).active();
        }
        touchLatency=getIntent().getBooleanExtra("touchLatency",false);
        configureDisplayTrial();
        if (getIntent().getBooleanExtra("dimTestDisplay", false)) {
            android.view.WindowManager.LayoutParams window = getWindow().getAttributes();
            window.screenBrightness = 0.12f;
            getWindow().setAttributes(window);
        }
        sensors=(SensorManager)getSystemService(SENSOR_SERVICE);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(android.view.Gravity.CENTER);
        status = new TextView(this);
        status.setTextSize(19);
        status.setGravity(android.view.Gravity.CENTER);
        box.addView(status);
        select = new Button(this);
        select.setText("Sélectionner l’IPA local 1.0.5");
        boolean selectIpa = getIntent().getBooleanExtra("selectIpa", false);
        select.setOnClickListener(v -> {
            Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("*/*").addCategory(Intent.CATEGORY_OPENABLE);
            if (selectIpa) {
                picker.putExtra(android.provider.DocumentsContract.EXTRA_INITIAL_URI,
                        android.provider.DocumentsContract.buildDocumentUri(
                                "com.android.externalstorage.documents", "primary:Download"));
            }
            startActivityForResult(picker, 1);
        });
        box.addView(select);
        drawing = new SurfaceView(this);
        drawing.setOnTouchListener((v,event) -> touch(drawing,event));
        drawing.setKeepScreenOn(true);
        stage=new FrameLayout(this);
        stage.setBackgroundColor(android.graphics.Color.BLACK);
        box.addView(stage,new LinearLayout.LayoutParams(-1,0,1));
        stage.addView(drawing,new FrameLayout.LayoutParams(-1,-1,android.view.Gravity.CENTER));
        if (landscapeMenu() && !modernDisplay) stage.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> {
            int w=Math.min(r-l,(b-t)*3/2), h=w*2/3;
            FrameLayout.LayoutParams lp=(FrameLayout.LayoutParams)drawing.getLayoutParams();
            if (w>0 && h>0 && (lp.width!=w || lp.height!=h)) {
                lp.width=w; lp.height=h; drawing.setLayoutParams(lp);
            }
        });
        drawing.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> logSurfaceBounds(v));
        if (modernDisplay) drawing.getHolder().setSizeFromLayout();
        else drawing.getHolder().setFixedSize(landscapeMenu()?480:320, landscapeMenu()?320:480);
        drawing.getHolder().addCallback(new SurfaceHolder.Callback() {
            public void surfaceCreated(SurfaceHolder holder) {}
            public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
                if (selectedHz!=0 && Build.VERSION.SDK_INT>=30) {
                    holder.getSurface().setFrameRate(selectedHz,Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
                    Log.i("NK2Manager","surface_rate_request="+selectedHz+" active_hz="+getWindowManager().getDefaultDisplay().getRefreshRate());
                }
                synchronized (ManagerActivity.this) {
                    if (surface==null || surfaceWidth!=width || surfaceHeight!=height) ++surfaceGeneration;
                    surfaceWidth=width;
                    surfaceHeight=height;
                    surface = holder.getSurface();
                    ManagerActivity.this.notifyAll();
                }
                startWhenReady();
            }
            public void surfaceDestroyed(SurfaceHolder holder) {
                synchronized (ManagerActivity.this) {
                    surface = null;
                    if (lifecycleEnabled) suspendPending=true;
                    boolean interrupted=false;
                    while (presenting) {
                        try { ManagerActivity.this.wait(); }
                        catch (InterruptedException e) { interrupted=true; }
                    }
                    if (interrupted) Thread.currentThread().interrupt();
                }
            }
        });
        setContentView(box);
        if (modernDisplay) hideSystemBars();
        File archive = installedArchive(this);
        if (!selectIpa && archive != null) execute(archive, null);
        else status.setText("Nitro Kart 2 · Fuse ARM64\nChoisissez l’IPA pour charger les ressources du jeu.");
    }

    static File installedArchive(Activity activity) {
        File archive = new File(activity.getFilesDir(), "data.vfs");
        if (hasGameFiles(archive)) return archive;
        File external = activity.getExternalFilesDir(null);
        if (external == null) return null;
        archive = new File(external, "data.vfs");
        return hasGameFiles(archive) ? archive : null;
    }

    private static boolean hasGameFiles(File archive) {
        return archive.isFile() && new File(archive.getParentFile(), "CBNK2").isFile();
    }

    @Override protected void onActivityResult(int code, int result, Intent data) {
        super.onActivityResult(code, result, data);
        if (code == 1 && result == RESULT_OK && data != null && data.getData() != null) {
            execute(new File(getFilesDir(), "data.vfs"), data.getData());
        }
    }

    private static String hex(byte[] bytes) {
        StringBuilder text = new StringBuilder();
        for (byte b : bytes) text.append(String.format(java.util.Locale.ROOT, "%02x", b & 255));
        return text.toString();
    }

    private static String verifyAndCopy(InputStream in, OutputStream out, boolean image) throws Exception {
        final long limit = image ? IMAGE_SIZE : ARCHIVE_SIZE;
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        byte[] buf = new byte[64 * 1024];
        long size = 0;
        for (int n; (n = in.read(buf)) != -1;) {
            size += n;
            if (size > limit) throw new IOException("Taille du membre de l’IPA inattendue");
            digest.update(buf, 0, n);
            if (out != null) out.write(buf, 0, n);
        }
        String hash = hex(digest.digest());
        if (size != limit || !hash.equals(image ? IMAGE_SHA : ARCHIVE_SHA)) {
            throw new IOException("Empreinte différente de la version 1.0.5 pour " + (image ? "CBNK2" : "data.vfs"));
        }
        return hash;
    }

    static void importArchive(Activity activity, Uri uri, File target) throws Exception {
        File directory = target.getParentFile();
        File tmp = File.createTempFile("fuse-", ".tmp", directory);
        File imageTmp = File.createTempFile("fuse-", ".tmp", directory);
        String archiveHash = null, imageHash = null;
        try (InputStream raw = activity.getContentResolver().openInputStream(uri)) {
            if (raw == null) throw new IOException("Ouverture de l’IPA impossible");
            try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(raw))) {
                for (ZipEntry entry; (entry = zip.getNextEntry()) != null;) {
                    boolean image = entry.getName().equals("Payload/CBNK2.app/CBNK2");
                    if (!image && !entry.getName().equals("Payload/CBNK2.app/data.vfs")) continue;
                    try (FileOutputStream out = new FileOutputStream(image ? imageTmp : tmp)) {
                        String hash = verifyAndCopy(zip,out,image);
                        if (image) imageHash = hash; else archiveHash = hash;
                    }
                    if (archiveHash != null && imageHash != null) {
                        Files.move(imageTmp.toPath(), new File(target.getParentFile(),"CBNK2").toPath(),
                                   StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
                        Files.move(tmp.toPath(),target.toPath(),StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
                        Log.i("NK2Manager", "ipa_import=committed provider=" + uri.getAuthority()
                                + " image_sha256=" + imageHash + " volume_sha256=" + archiveHash);
                        return;
                    }
                }
            }
            throw new IOException("CBNK2 ou data.vfs absent de l’IPA");
        } finally { tmp.delete(); imageTmp.delete(); }
    }

    private void execute(File file, Uri source) {
        pendingFile = file;
        pendingSource = source;
        startWhenReady();
    }

    private void startWhenReady() {
        if (pendingFile == null || surface == null || !surface.isValid()) return;
        final File file = pendingFile;
        final Uri source = pendingSource;
        final Surface drawable = surface;
        pendingFile = null;
        pendingSource = null;
        select.setEnabled(false);
        status.setText("Chargement de data.vfs…");
        if (landscapeMenu()) {
            status.setVisibility(android.view.View.GONE);
            select.setVisibility(android.view.View.GONE);
        }
        worker.execute(() -> {
            String report;
            try {
                if (source != null) importArchive(this, source, file);
                System.loadLibrary("nk2manager_jni");
                int result;
                byte[] pixels = new byte[320*480*4];
                File original = new File(file.getParentFile(),"CBNK2");
                try (ParcelFileDescriptor fd = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY);
                     ParcelFileDescriptor image = ParcelFileDescriptor.open(original,ParcelFileDescriptor.MODE_READ_ONLY)) {
                    if (source == null) {
                        try (InputStream in = new ParcelFileDescriptor.AutoCloseInputStream(
                                ParcelFileDescriptor.dup(fd.getFileDescriptor()))) { verifyAndCopy(in,null,false); }
                        try (InputStream in = new ParcelFileDescriptor.AutoCloseInputStream(
                                ParcelFileDescriptor.dup(image.getFileDescriptor()))) { verifyAndCopy(in,null,true); }
                    }
                    String saveDirectory = "fuse_saves";
                    if (getIntent().getBooleanExtra("testNewCup", false)) {
                        saveDirectory = "course_validation";
                        String slot = getIntent().getStringExtra("testCupSlot");
                        if (slot != null && slot.matches("[a-z0-9]{1,20}")) saveDirectory += "_" + slot;
                    } else if (BuildFeatures.RELEASE_20) SaveMigration.importIfEmpty(this);
                    String saves = getDir(saveDirectory, MODE_PRIVATE).getAbsolutePath();
                    if (runsCold()) {
                        File catalog = null;
                        String tag = getIntent().getStringExtra("launcherLanguage");
                        try {
                            catalog = LanguageCatalog.prepare(file,getCacheDir(),getExternalFilesDir(null),getAssets(),tag,wideDisplay);
                            if (BuildFeatures.HUD_26 && catalog != null && launchHdPack != null)
                                LanguageGraphics.installHdOrdinals(catalog.getParentFile(), launchHdPack.directory, tag);
                        } catch (IOException invalid) {
                            Log.w("NK2Manager", "Original language resource selected", invalid);
                        }
                        try {
                            String path = catalog == null ? "" : catalog.getAbsolutePath();
                            activeVolume=file;
                            activeCatalog=catalog;
                            result = runCold(fd.getFd(), drawable, image.getFd(), saves, path, pixels);
                        } finally {
                            activeVolume=null;
                            activeCatalog=null;
                            LanguageCatalog.release(catalog);
                        }
                    } else result = runCaptured(fd.getFd(), drawable, image.getFd(), saves, pixels);
                }
                if (result == 2) {
                    // runFrame received the game's exit result and called exit(0).
                    runOnUiThread(this::finish);
                    return;
                }
                if (result == -266 && closingActivity()) {
                    runOnUiThread(() -> { if (restartForDisplay && !isFinishing() && !isDestroyed()) recreate(); });
                    return;
                }
                if (result != 0) throw new IOException("Arrêt de la tranche AOT · code " + result);
                if (!runsCold() || captureEvidenceImages()) savePresentedFrame(pixels);
                report = landscapeMenu() ? "Nitro Kart 2 · Menu" : "Nitro Kart 2 · Fuse ARM64\nPremière image du moteur";
            } catch (Exception | LinkageError e) {
                Log.e("NK2Manager", "Échec du rejeu", e);
                report = e.getMessage();
            }
            final String message = report;
            runOnUiThread(() -> { if (!isDestroyed()) {
                status.setVisibility(android.view.View.VISIBLE);
                select.setVisibility(android.view.View.VISIBLE);
                status.setText(message); select.setEnabled(true);
            } });
        });
    }

    private int runCaptured(int archive, Surface drawable, int image, String saves, byte[] pixels) throws Exception {
        byte[] manager = asset("state-12f720.bin");
        int result = runManager(manager, 0x4a30);
        if (result != 0 || !Arrays.equals(manager, asset("state-4a30.bin"))) {
            throw new IOException("État du gestionnaire divergent");
        }
        byte[] expected = asset("application-expected.bin");
        byte[] observed = new byte[84 + 787 * 12];
        result = runApplication(manager, asset("application-arena.bin"), archive, observed,
                                drawable, asset("display-cells.bin"), image, saves, pixels);
        if (result != 0) return result;
        byte[] digest = MessageDigest.getInstance("SHA-256").digest(Arrays.copyOfRange(observed, 84, observed.length));
        byte[] actual = Arrays.copyOf(observed, 116);
        System.arraycopy(digest, 0, actual, 84, 32);
        if (!Arrays.equals(expected, actual)) {
            int i = 0;
            while (i < actual.length && i < expected.length && actual[i] == expected[i]) ++i;
            throw new IOException("Premier écart du résultat PVFS à l’octet " + i);
        }
        Log.i("NK2Manager", "pc=44b8 entries=787 index_sha256=" + hex(digest));
        return 0;
    }

    private boolean verifyColdIndex(byte[] index) throws Exception {
        String hash = hex(MessageDigest.getInstance("SHA-256").digest(index));
        Log.i("NK2Manager", "cold_entry=3078 pc=44b8 entries=787 index_sha256=" + hash);
        return index.length == 9444 && hash.equals("c3c85f79c3ce7f24995cc02e9bed6379752d2e258437d5f9877a0b2c89cf1c14");
    }

    private void savePresentedFrame(byte[] rgba) throws IOException {
        writeFrame(rgba,landscapeMenu()?"fuse-menu-35.png":"fuse-first-frame.png",false);
    }

    private void captureMenu(byte[] rgba, int id) throws IOException {
        writeFrame(rgba,evidenceFrameName(id),true);
    }

    private static String evidenceFrameName(int id) {
        if (id==-3) return "fuse-loading-exit.png";
        if (id==-4) return "fuse-before-start.png";
        return id<0?"fuse-race-"+(-id)+".png":"fuse-page-"+id+".png";
    }

    private int hdRasterNative() { return getIntent().getIntExtra("hdRasterNative",0); }
    private int hdRasterDouble() { return getIntent().getIntExtra("hdRasterDouble",0); }
    private int spriteUploadEvidence() { return getIntent().getIntExtra("spriteUploadEvidence",0); }

    private void captureHdMenu(byte[] rgba, int width, int height, int id) throws IOException {
        int[] argb=new int[width*height];
        for (int y=0;y<width;y++) for (int x=0;x<height;x++) {
            int p=4*((height-1-x)*width+width-1-y);
            argb[y*height+x]=0xff000000 | ((rgba[p]&255)<<16) | ((rgba[p+1]&255)<<8) | (rgba[p+2]&255);
        }
        saveFrameBitmap(argb,height,width,evidenceFrameName(id));
    }

    private void captureFaultFrame(byte[] rgba, int width, int frame, int skip) throws IOException {
        int[] argb = new int[320*width];
        for (int y=0;y<320;y++) for (int x=0;x<width;x++) {
            int p=4*((width-1-x)*320+319-y);
            argb[y*width+x]=0xff000000 | ((rgba[p]&255)<<16) | ((rgba[p+1]&255)<<8) | (rgba[p+2]&255);
        }
        saveFrameBitmap(argb,width,320,"fuse-strip-"+frame+"-"+skip+".png");
    }

    private void captureFaultDraw(byte[] data, int frame, int ordinal) throws IOException {
        File dir=getExternalFilesDir(null);
        if (dir==null) throw new IOException("Dossier de capture indisponible");
        Files.write(new File(dir,"fuse-strip-"+frame+"-draw-"+ordinal+".bin").toPath(),data);
    }

    private AudioFocusRequest mediaFocus;

    private synchronized boolean setMediaFocus(boolean active) {
        AudioManager audio=(AudioManager)getSystemService(AUDIO_SERVICE);
        if (!active) {
            if (mediaFocus!=null && audio!=null) audio.abandonAudioFocusRequest(mediaFocus);
            mediaFocus=null;
            return true;
        }
        if (mediaFocus!=null) return true;
        if (audio==null) return false;
        AudioAttributes attributes=new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build();
        AudioFocusRequest request=new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(attributes)
                .setOnAudioFocusChangeListener(change->Log.i("NK2Manager","audio_focus_change="+change)).build();
        boolean granted=audio.requestAudioFocus(request)==AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
        if (granted) mediaFocus=request;
        Log.i("NK2Manager","audio_media_focus="+granted);
        return granted;
    }

    private boolean captureAudio(byte[] wave, boolean race) {
        File dir=getExternalFilesDir(null);
        if (dir==null) return false;
        File target=new File(dir,race?"fuse-race-audio.wav":"fuse-menu-audio.wav");
        try {
            Files.write(target.toPath(),wave);
            return true;
        } catch (IOException e) {
            Log.w("NK2Manager","Capture PCM indisponible",e);
            return false;
        }
    }

    private void writeFrame(byte[] rgba,String name,boolean landscape) throws IOException {
        int[] argb = new int[320*480];
        for (int y=0;y<480;y++) for (int x=0;x<320;x++) {
            int p=4*((479-y)*320+x);
            int dest=landscape?(319-x)*480+y:y*320+x;
            argb[dest]=0xff000000 | ((rgba[p]&255)<<16) | ((rgba[p+1]&255)<<8) | (rgba[p+2]&255);
        }
        saveFrameBitmap(argb,landscape?480:320,landscape?320:480,name);
    }

    private void saveFrameBitmap(int[] argb,int width,int height,String name) throws IOException {
        android.graphics.Bitmap frame = android.graphics.Bitmap.createBitmap(argb,width,height,android.graphics.Bitmap.Config.ARGB_8888);
        File dir=getExternalFilesDir(null);
        if (dir==null) throw new IOException("Dossier de capture indisponible");
        try (OutputStream out=new FileOutputStream(new File(dir,name))) {
            if (!frame.compress(android.graphics.Bitmap.CompressFormat.PNG,100,out)) throw new IOException("Capture PNG incomplète");
        } finally { frame.recycle(); }
    }

    @Override protected synchronized void onDestroy() {
        shuttingDown=true;
        notifyAll();
        worker.shutdown();
        super.onDestroy();
    }
}
