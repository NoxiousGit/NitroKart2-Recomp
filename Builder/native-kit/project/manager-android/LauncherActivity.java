package org.nitrokart2.manager;

import android.app.Activity;
import android.animation.ValueAnimator;
import android.content.ActivityNotFoundException;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.SystemClock;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.Toast;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Bundle;
import android.os.LocaleList;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.Switch;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;

public final class LauncherActivity extends Activity {
    private void syncPreview(GraphicsPackStore.Installed choice){
        if(living!=null)living.materials(choice==null?null:new java.io.File(choice.directory,"hd-textures/personal-models.bin"));
    }

    private Living living;

    private static final int BACKGROUND = 0xff110f12;
    private static final int PANEL = 0xff1e191e;
    private static final int BORDER = 0xff3d3036;
    private static final int TEXT = 0xfffff4eb;
    private static final int SUBTLE = 0xffc9b9b6;
    private static final int GOLD = 0xffffc575;
    private static final int ACCENT = 0xffffa342;
    private static final int INK = 0xff281207;
    private static final int OPEN_IPA = 1;
    private static final int OPEN_HD = 2;
    private static final String LANGUAGE = "launcher_language";

    private enum Language {
        EN("en", "English", "Language", "Import IPA", "Play", "120 FPS in races (experimental)",
                "Import the original IPA to play.", "IPA ready", "Verifying IPA…", "Unable to import this IPA.", ""),
        FR("fr", "Français", "Langue", "Importer l’IPA", "Jouer", "120 FPS en course (expérimental)",
                "Importez l’IPA d’origine pour jouer.", "IPA prêt", "Vérification de l’IPA…", "Impossible d’importer cet IPA.",
                ""),
        DE("de", "Deutsch", "Sprache", "IPA importieren", "Spielen", "120 FPS im Rennen (experimentell)",
                "Importiere zum Spielen die Original-IPA.", "IPA bereit", "IPA wird geprüft…", "Die IPA konnte nicht importiert werden.",
                "Spieltexte ohne Übersetzung bleiben auf Englisch."),
        ES("es", "Español", "Idioma", "Importar IPA", "Jugar", "120 FPS en carrera (experimental)",
                "Importa la IPA original para jugar.", "IPA lista", "Verificando la IPA…", "No se pudo importar esta IPA.",
                "Los textos del juego sin traducción se muestran en inglés."),
        IT("it", "Italiano", "Lingua", "Importa IPA", "Gioca", "120 FPS in gara (sperimentale)",
                "Importa l’IPA originale per giocare.", "IPA pronta", "Verifica dell’IPA…", "Impossibile importare questa IPA.",
                "I testi del gioco senza traduzione restano in inglese.");

        final String tag, name, label, importIpa, play, frameRate, missing, ready, verifying, error, note;

        Language(String tag, String name, String label, String importIpa, String play, String frameRate,
                 String missing, String ready, String verifying, String error, String note) {
            this.tag = tag;
            this.name = name;
            this.label = label;
            this.importIpa = importIpa;
            this.play = play;
            this.frameRate = frameRate;
            this.missing = missing;
            this.ready = ready;
            this.verifying = verifying;
            this.error = error;
            this.note = note;
        }

        static Language fromTag(String tag) {
            for (Language language : values()) if (language.tag.equals(tag)) return language;
            return EN;
        }
    }

    private SharedPreferences preferences;
    private TextView status, languageLabel, languageNote, settingsHeading, packHeading;
    private Button repository, credits;
    private Button importIpa, play;
    private Switch frameRate, wideDisplay;
    private boolean importing, importFailed;
    private GraphicsPackStore packs;
    private TextView packStatus;
    private Button importPack, removePack;
    private Switch hd;
    private boolean changingPack, packFailed;
    private static native boolean validateHdTextureTable(String path);

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        preferences = GameDisplaySettings.preferences(this);
        packs = new GraphicsPackStore(getFilesDir(), ManagerActivity.ARCHIVE_SHA);
        if (BuildFeatures.RELEASE_20) {
            getWindow().setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN,
                    WindowManager.LayoutParams.FLAG_FULLSCREEN);
            getWindow().setNavigationBarColor(BACKGROUND);
        }
        RacingFlag flag=new RacingFlag();
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);scroll.setVerticalScrollBarEnabled(true);scroll.setFadingEdgeLength(dp(7));scroll.setVerticalFadingEdgeEnabled(true);
        Living.Menu controls = new Living.Menu(this);
        scroll.addView(controls, new ScrollView.LayoutParams(-1, -2));
        LinearLayout layout = panel();
        controls.above.addView(layout);
        
        status = label("", 14, TEXT);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);


        LinearLayout actions = new LinearLayout(this);
        importIpa = action("", false);
        importIpa.setOnClickListener(view -> openPicker());
        play = action("", true);
        play.setOnClickListener(view -> {living.stop();startActivity(new Intent(this, ManagerActivity.class)
                .putExtra("launcherPlay", true)
                .putExtra("launcherLanguage", chosenLanguage().tag)
                .putExtra("modernDisplay", "sensor"));});
        controls.action(play, dp(11));
        LinearLayout details=column();
        status.setGravity(Gravity.CENTER);
        details.addView(status,new LinearLayout.LayoutParams(-1,-2));
        
        actions.setGravity(Gravity.CENTER_VERTICAL);
        actions.addView(importIpa);
        actions.addView(details);
        layoutColumns(actions,getResources().getConfiguration().screenWidthDp>=620);
        append(layout, actions, 5);

        languageLabel = label("", 14, TEXT);
        Spinner spinner = new Spinner(this);
        spinner.setId(View.generateViewId());
        languageLabel.setLabelFor(spinner.getId());
        LinearLayout options = panel();
        append(controls.above, options, 6);
        settingsHeading = heading(options);settingsHeading.setVisibility(View.GONE);
        LinearLayout languageRow=new LinearLayout(this);
        boolean beside=sideBySide();
        languageRow.setOrientation(beside?LinearLayout.HORIZONTAL:LinearLayout.VERTICAL);
        languageRow.setGravity(Gravity.CENTER_VERTICAL);
        languageRow.addView(languageLabel,new LinearLayout.LayoutParams(beside?0:-1,-2,beside?1:0));
        append(options,languageRow,0);
        Language[] languages = Language.values();
        String[] choices = new String[languages.length + 1];
        choices[0] = "Android";
        int selection = 0;
        for (int i = 0; i < languages.length; i++) {
            choices[i + 1] = languages[i].name;
            if (languages[i].tag.equals(preferences.getString(LANGUAGE, ""))) selection = i + 1;
        }
        ArrayAdapter<String> adapter = new ArrayAdapter<>(this, android.R.layout.simple_spinner_item, choices);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        spinner.setAdapter(adapter);
        spinner.setSelection(selection);
        spinner.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(AdapterView<?> parent, View view, int position, long id) {
                preferences.edit().putString(LANGUAGE, position == 0 ? "" : languages[position - 1].tag).apply();
                updateLabels();
            }

            @Override public void onNothingSelected(AdapterView<?> parent) {}
        });
        spinner.setMinimumHeight(dp(48));
        languageRow.addView(spinner,new LinearLayout.LayoutParams(beside?0:-1,-2,beside?1.4f:0));
        languageNote = label("", 12, SUBTLE);
        options.addView(languageNote);

        frameRate = setting();
        frameRate.setOnCheckedChangeListener((button, checked) -> {
            preferences.edit().putBoolean(GameDisplaySettings.HIGH_REFRESH, checked).apply();
            updateSettingLabel(frameRate);
        });

        wideDisplay = setting();
        wideDisplay.setOnCheckedChangeListener((button, checked) -> {
            preferences.edit().putBoolean(GameDisplaySettings.WIDE, checked).apply();
            updateSettingLabel(wideDisplay);
        });
        LinearLayout toggles = new LinearLayout(this);
        toggles.addView(settingTile(wideDisplay));
        toggles.addView(settingTile(frameRate));
        if (BuildFeatures.HD) {
            hd = setting();
            hd.setOnCheckedChangeListener((button, enabled) -> {
                preferences.edit().putBoolean(GraphicsPackStore.HD_ENABLED, enabled).apply();syncPreview(enabled?packs.active():null);
                updateSettingLabel(hd);
            });
            toggles.addView(settingTile(hd));
            LinearLayout pack = panel();
            append(controls.below, pack, 6);
            packHeading = heading(pack);packHeading.setVisibility(View.GONE);
            packStatus = label("", 14, TEXT);
            packStatus.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
            append(pack, packStatus, 3);
            LinearLayout packActions = new LinearLayout(this);
            importPack = action("", false);
            importPack.setOnClickListener(view -> startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                    .setType("application/zip").addCategory(Intent.CATEGORY_OPENABLE), OPEN_HD));
            packActions.addView(importPack);
            removePack = action("", false);
            removePack.setOnClickListener(view -> changePack(null));
            packActions.addView(removePack);
            layoutColumns(packActions, sideBySide());
            append(pack, packActions, 5);
        }
        layoutColumns(toggles, getResources().getConfiguration().screenWidthDp >= 750 && sideBySide());
        controls.below.addView(toggles, 0, new LinearLayout.LayoutParams(-1, -2));
        toggles.setPadding(dp(11), 0, dp(11), 0);
        FrameLayout root = new FrameLayout(this);
        root.addView(flag, new FrameLayout.LayoutParams(-1, -1));
        LinearLayout main = new LinearLayout(this);
        main.setGravity(Gravity.CENTER_VERTICAL);
        main.setPadding(dp(10),dp(4),dp(10),dp(4));
        main.addView(brandHeader(flag),new LinearLayout.LayoutParams(0,-1,46));
        LinearLayout.LayoutParams scrollParams = new LinearLayout.LayoutParams(0, -1, 54);
        scrollParams.setMarginStart(dp(12));
        main.addView(scroll, scrollParams);
        root.addView(main, new FrameLayout.LayoutParams(-1, -1));
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            if (android.os.Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets safe = insets.getInsets(android.view.WindowInsets.Type.systemBars()
                        | android.view.WindowInsets.Type.displayCutout());
                main.setPadding(safe.left+dp(10),safe.top+dp(4),safe.right+dp(10),safe.bottom+dp(4));
            } else main.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                    insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            return insets;
        });
        setContentView(root);
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private LinearLayout column() {
        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        return column;
    }

    private void append(LinearLayout column, View view, int gap) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, -2);
        params.topMargin = dp(Math.max(1,gap-2));
        column.addView(view, params);
    }

    private void layoutColumns(LinearLayout row, boolean landscape) {
        row.setOrientation(landscape ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        row.setBaselineAligned(false);
        for (int i = 0; i < row.getChildCount(); i++) {
            LinearLayout.LayoutParams params = landscape
                    ? new LinearLayout.LayoutParams(0, -2, 1)
                    : new LinearLayout.LayoutParams(-1, -2);
            if (i > 0) {
                if (landscape) params.setMarginStart(dp(12));
                else params.topMargin = dp(8);
            }
            row.getChildAt(i).setLayoutParams(params);
        }
    }

    private GradientDrawable shape(int fill, int stroke, int radius) {
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(fill);
        shape.setCornerRadius(dp(radius));

        return shape;
    }

    private LinearLayout panel() {
        LinearLayout card = column();
        card.setPadding(dp(11),dp(4),dp(11),dp(4));

        return card;
    }

    private View brandHeader(RacingFlag flag) {
        LinearLayout hero = column();
        hero.setGravity(Gravity.CENTER_HORIZONTAL);
        hero.setPadding(dp(14), dp(8), dp(14), dp(5));
        FrameLayout panel = new FrameLayout(this);
        living=new Living(this);living.backdrop=flag;
        FrameLayout.LayoutParams area=new FrameLayout.LayoutParams(-1,-1);
        area.topMargin=dp(27);area.bottomMargin=dp(64);
        // Keep the transparent title layer above the track. It has no touch listener.
        panel.addView(living,area);
        panel.addView(hero, new FrameLayout.LayoutParams(-1, -1));
        int logo = getResources().getIdentifier("launcher_logo", "drawable", getPackageName());
        LinearLayout lockup = column();
        lockup.setGravity(Gravity.CENTER);lockup.setPadding(dp(36),dp(20),dp(36),dp(25));
        hero.addView(lockup, new LinearLayout.LayoutParams(-1, 0, 1));
        if (logo != 0) {
            ImageView original = new ImageView(this);
            original.setImageResource(logo);
            original.setScaleType(ImageView.ScaleType.FIT_CENTER);
            // Fit the opaque mark to the projected infield, not to the full card.
            // Re-evaluate after the subtitle changes the actual viewport height.
            final Living viewport=living;
            View.OnLayoutChangeListener fit=(view,l,t,r,b,ol,ot,or,ob)->{
                int w=viewport.getWidth(),h=viewport.getHeight();
                android.graphics.drawable.Drawable mark=original.getDrawable();
                if(w==0||h==0||original.getWidth()==0||mark==null)return;
                float aspect=(float)mark.getIntrinsicWidth()/Math.max(1,mark.getIntrinsicHeight());
                float natural=Math.min(original.getWidth(),original.getHeight()*aspect);
                if(natural<=0)return;
                float scale=Math.min(1f,Math.min(w*.595f,h*.738f)/natural);
                original.setScaleX(scale);
                original.setScaleY(scale);
                original.setTranslationX(w*.470f-original.getLeft()-lockup.getLeft()-original.getWidth()*.5f);
                original.setTranslationY(viewport.getTop()+h*.460f-original.getTop()-lockup.getTop()-original.getHeight()*.5f);
            };
            original.addOnLayoutChangeListener(fit);
            viewport.addOnLayoutChangeListener(fit);
            original.setContentDescription("Crash Bandicoot Nitro Kart 2");
            lockup.addView(original, new LinearLayout.LayoutParams(-1, 0, 1));
        } else {
            TextView title = label("Nitro Kart 2", 24, TEXT);
            title.setGravity(Gravity.CENTER);
            title.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD_ITALIC));
            lockup.addView(title);
        }
        TextView subtitle=label("RECOMP    /    "+(BuildFeatures.RELEASE_20 ? "2.0 · ARM64" : "ARM64"),13,GOLD);
        subtitle.setLetterSpacing(.10f);
        subtitle.setGravity(Gravity.START|Gravity.CENTER_VERTICAL);
        subtitle.setTypeface(Typeface.create("sans-serif-medium",Typeface.NORMAL));
        subtitle.setShadowLayer(dp(3),0,dp(1),0xff140d10);
        hero.addView(subtitle,0,new LinearLayout.LayoutParams(-1,-2));
        View links=information();
        hero.addView(links);
        final View reserve=links;
        reserve.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob)->{
            int margin=panel.getHeight()-t+dp(4);
            if(t>0 && margin!=area.bottomMargin && margin+area.topMargin<panel.getHeight())
                living.post(()->{if(area.bottomMargin!=margin){area.bottomMargin=margin;living.setLayoutParams(area);}});
        });
        return panel;
    }

    private final class CarbonBackground extends View {
        private final Paint paint = new Paint();

        CarbonBackground() {
            super(LauncherActivity.this);
            setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        @Override protected void onDraw(Canvas canvas) {
            int pitch = dp(5);
            int rows = (getHeight() + pitch - 1) / pitch;
            int columns = (getWidth() + pitch - 1) / pitch;
            canvas.drawColor(0xff181719);
            for (int y = 0; y < rows; y++) {
                for (int x = y % 2; x < columns; x += 2) {
                    paint.setColor((x + y) % 3 == 0 ? 0xff202022 : 0xff1b1a1d);
                    canvas.drawRect(x * pitch, y * pitch, (x + 1) * pitch, (y + 1) * pitch, paint);
                }
            }
        }
    }

    private final class RacingFlag extends View {
        private static final int CELLS = 24;
        private static final int TILE = 40;
        private static final int MESH_COLUMNS = 48;
        private static final int MESH_ROWS = 48;
        private static final int WAVE_MS = 52000;
        private static final long FRAME_DELAY_MS = 33;

        private final Paint fabric = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private final Paint veil = new Paint();
        private final Paint shadeControls=new Paint();
        private Bitmap checkers;
        @Override public void onVisibilityAggregated(boolean visible){
            super.onVisibilityAggregated(visible);
            if(!visible)checkers=null;
            else invalidate();
        }
        private final float[] vertices = new float[(MESH_COLUMNS + 1) * (MESH_ROWS + 1) * 2];
        private final int[] lighting = new int[vertices.length / 2];
        private final double[] wave = new double[(MESH_COLUMNS+1)*4];
        private void cacheColumns(){
            for(int column=0;column<=MESH_COLUMNS;column++){
                double u=(float)column/MESH_COLUMNS;
                wave[4*column]=Math.sin(u*6.28);
                wave[4*column+1]=Math.cos(u*6.28);
                wave[4*column+2]=Math.sin(-u*1.6);
                wave[4*column+3]=Math.cos(-u*1.6);
            }
        }
        private float meshWidth;
        private float meshHeight;

        RacingFlag() {
            super(LauncherActivity.this);
            setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        private Bitmap createCheckers() {
            int side = CELLS * TILE;
            Bitmap bitmap = Bitmap.createBitmap(side, side, Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(bitmap);
            Paint tile = new Paint();
            canvas.drawColor(0xff302423);
            tile.setColor(0xffad8870);
            for (int y = 0; y < CELLS; y++) {
                for (int x = y % 2; x < CELLS; x += 2) {
                    canvas.drawRect(x * TILE, y * TILE, (x + 1) * TILE, (y + 1) * TILE, tile);
                }
            }
            return bitmap;
        }

        @Override protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
            if (width == 0 || height == 0) return;
            // Extend the mesh beyond the panel so tilting and rippling leave no uncovered edges.
            float side = (float) Math.hypot(width, height) * 1.20f;
            meshWidth = side;
            meshHeight = side;
            cacheColumns();
            shadeControls.setShader(new LinearGradient(0,0,width,0,
                new int[]{0x12130d11,0x23130d11,0xc0110d11,0xd2110d11},
                new float[]{0f,.29f,.54f,1f},Shader.TileMode.CLAMP));
            veil.setShader(new LinearGradient(0, 0, 0, height,
                    new int[]{0x34140d0e, 0x811b1113, 0x751b1214, 0xca160f12},
                    new float[]{0f, .31f, .60f, 1f}, Shader.TileMode.CLAMP));
            // Android 9+ can natively compose two linear gradients in one pass.
            if(android.os.Build.VERSION.SDK_INT>=28){
                veil.setShader(new android.graphics.ComposeShader(veil.getShader(),shadeControls.getShader(),
                        android.graphics.PorterDuff.Mode.SRC_OVER));
            }
        }

        @Override public void onWindowFocusChanged(boolean focused) {
            super.onWindowFocusChanged(focused);
            if (focused) invalidate();
        }

        @Override protected void onDraw(Canvas canvas) {
            int width = getWidth();
            int height = getHeight();
            if (width == 0 || height == 0) return;
            boolean moving = canvas.isHardwareAccelerated() && ValueAnimator.areAnimatorsEnabled()
                    && hasWindowFocus() && getWindowVisibility() == View.VISIBLE && isShown();
            double phase = moving
                    ? Math.PI * 2 * (SystemClock.uptimeMillis() % WAVE_MS) / WAVE_MS
                    : 1.1;

            float left = (width - meshWidth) * .5f;
            float top = (height - meshHeight) * .5f;
            // Angle addition leaves mesh resolution, lighting and the 52 s loop intact.
            int index = 0;
            float tileSize = meshWidth / CELLS;
            for (int row = 0; row <= MESH_ROWS; row++) {
                float v = (float) row / MESH_ROWS;
                double fold = 10*phase + v*2.6, cross = 7*phase + v*6.28;
                double sf=Math.sin(fold), cf=Math.cos(fold), sc=Math.sin(cross), cc=Math.cos(cross);
                for (int column = 0; column <= MESH_COLUMNS; column++) {
                    float u = (float) column / MESH_COLUMNS;
                    int k=column*4;
                    double f=sf*wave[k+1]+cf*wave[k], g=sc*wave[k+3]+cc*wave[k+2];
                    double a=cf*wave[k+1]-sf*wave[k], b=cc*wave[k+3]-sc*wave[k+2];
                    vertices[index*2] = left + u*meshWidth + tileSize*(float)(.10*f);
                    vertices[index*2+1] = top + v*meshHeight + tileSize*(float)(.22*f+.06*g);
                    int shade=(int)(220+20*a+5*b);
                    lighting[index++] = Color.rgb(shade,shade-7,shade-12);
                }
            }
            canvas.drawColor(0xff2b201f);
            int save = canvas.save();
            canvas.rotate(-15f, width * .5f, height * .5f);
            if(checkers==null)checkers=createCheckers(); canvas.drawBitmapMesh(checkers, MESH_COLUMNS, MESH_ROWS, vertices, 0, lighting, 0, fabric);
            canvas.restoreToCount(save);
            canvas.drawRect(0, 0, width, height, veil);
            if(android.os.Build.VERSION.SDK_INT<28)canvas.drawRect(0,0,width,height,shadeControls);
            if (moving && (living==null || !living.running)) postInvalidateDelayed(FRAME_DELAY_MS);
        }
    }

    private Button action(String title, boolean primary) {
        Button button = new Button(this);
        button.setText(title);
        button.setAllCaps(false);
        button.setMinHeight(dp(48));
        button.setMinimumHeight(dp(48));
        button.setMinWidth(dp(48));
        button.setPadding(dp(12), dp(7), dp(12), dp(7));
        button.setTextSize(primary ? 17 : 14);
        button.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        int[][] states = {{-android.R.attr.state_enabled}, {}};
        button.setTextColor(new ColorStateList(states, new int[]{0xffc2aaa4, primary ? INK : GOLD}));
        android.graphics.drawable.StateListDrawable surface = new android.graphics.drawable.StateListDrawable();
        surface.addState(states[0], shape(0xff30262a, BORDER, 12));
        surface.addState(states[1], shape(primary ? ACCENT : 0xff2a2025, primary ? 0 : BORDER, 12));
        button.setBackgroundTintList(null);
        button.setBackground(new RippleDrawable(ColorStateList.valueOf(0x35000000), surface, null));
        button.setStateListAnimator(null);
        return button;
    }

    private boolean sideBySide() {
        return getResources().getConfiguration().screenWidthDp >= 520
                && getResources().getConfiguration().fontScale < 1.35f;
    }

    private TextView heading(LinearLayout card) {
        TextView heading = label("", 16, TEXT);
        heading.setTypeface(Typeface.DEFAULT_BOLD);
        heading.setAccessibilityHeading(true);
        card.addView(heading);
        return heading;
    }

    private TextView label(String text, int size, int color) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(color);
        return view;
    }

    private Switch setting() {
        Switch view = new Switch(this);
        view.setTextColor(TEXT);
        view.setTextSize(14);
        view.setMinHeight(dp(48));
        view.setThumbTintList(new ColorStateList(
                new int[][]{{-android.R.attr.state_enabled}, {android.R.attr.state_checked}, {}},
                new int[]{0xff806d74, ACCENT, 0xffb59da5}));
        view.setTrackTintList(new ColorStateList(
                new int[][]{{-android.R.attr.state_enabled}, {android.R.attr.state_checked}, {}},
                new int[]{0xff4b3c44, 0xff6e422b, 0xff54434a}));
        return view;
    }

    private View settingTile(Switch toggle) {
        // Same separate title and switch arrangement as the Nitro Kart 3D launcher.
        LinearLayout tile = new LinearLayout(this);
        tile.setGravity(Gravity.CENTER_VERTICAL);
        tile.setPadding(dp(6), 0, dp(3), 0);
        tile.setBackground(new RippleDrawable(ColorStateList.valueOf(0x26ffc575),
                null, null));
        tile.setOnClickListener(view -> {
            if (toggle.isEnabled()) toggle.performClick();
        });
        tile.setFocusable(false);
        tile.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        TextView title = label("", 13, TEXT);
          title.setTypeface(Typeface.create("sans-serif-condensed", Typeface.NORMAL));
          title.setIncludeFontPadding(true);
          if(android.os.Build.VERSION.SDK_INT>=26)title.setAutoSizeTextTypeUniformWithConfiguration(11,13,1,android.util.TypedValue.COMPLEX_UNIT_SP);
        title.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        title.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        tile.addView(title, new LinearLayout.LayoutParams(0, -2, 1));
        toggle.setPadding(0, 0, 0, 0);
        toggle.setMinWidth(dp(48));
        tile.addView(toggle, new LinearLayout.LayoutParams(-2, dp(48)));
        toggle.setTag(title);
        return tile;
    }

    private void updateSettingLabel(Switch toggle) {
        if (!(toggle.getTag() instanceof TextView) || toggle.getContentDescription() == null) return;
        Language language = chosenLanguage();
        boolean enabled = toggle.isEnabled();
        boolean on = enabled && toggle.isChecked();
        String state = !enabled
                ? copy(language, "Indisponible", "Unavailable", "Nicht verfügbar", "No disponible", "Non disponibile")
                : on ? copy(language, "Activé", "On", "An", "Activado", "Attivo")
                     : copy(language, "Désactivé", "Off", "Aus", "Desactivado", "Disattivo");
        String title = toggle.getContentDescription().toString();
        android.text.SpannableString caption = new android.text.SpannableString(title + "\n" + state);
        caption.setSpan(new android.text.style.ForegroundColorSpan(on ? GOLD : SUBTLE),
                title.length() + 1, caption.length(), 0);
        ((TextView) toggle.getTag()).setText(caption);
        if (android.os.Build.VERSION.SDK_INT >= 30) toggle.setStateDescription(state);
    }

    private View information() {
        LinearLayout links = new LinearLayout(this);
        repository = action("", false);
        credits = action("", false);
        repository.setTextSize(12);
        credits.setTextSize(12);
        repository.setOnClickListener(view -> {
            if (BuildFeatures.REPOSITORY.isEmpty()) {
                Language language = chosenLanguage();
                Toast.makeText(this, copy(language, "Le dépôt du projet est en préparation.",
                        "The project repository is being prepared.", "Das Projekt-Repository wird vorbereitet.",
                        "El repositorio del proyecto está en preparación.", "Il repository è in preparazione."),
                        Toast.LENGTH_SHORT).show();
            } else openProject(BuildFeatures.REPOSITORY);
        });
        credits.setOnClickListener(view -> showCredits());
        links.addView(repository);
        links.addView(credits);
        layoutColumns(links, getResources().getConfiguration().screenWidthDp >= 680 && sideBySide());
        return links;
    }

    private void showCredits() {
        Language language = chosenLanguage();
        String notice = copy(language,
                "Projet indépendant. Le jeu et ses marques appartiennent à leurs titulaires. La couche de compatibilité utilise des adaptations de touchHLE (MPL 2.0). Les crédits HD accompagnent chaque pack.",
                "Independent project. The game and its trademarks belong to their owners. Compatibility uses adaptations of touchHLE (MPL 2.0). HD credits accompany each pack.",
                "Unabhängiges Projekt. Spiel und Marken gehören ihren Rechteinhabern. Die Kompatibilität nutzt Anpassungen von touchHLE (MPL 2.0). HD-Nachweise liegen den Paketen bei.",
                "Proyecto independiente. El juego y sus marcas pertenecen a sus titulares. La compatibilidad usa adaptaciones de touchHLE (MPL 2.0). Los créditos HD acompañan a cada paquete.",
                "Progetto indipendente. Il gioco e i suoi marchi appartengono ai titolari. La compatibilità usa adattamenti di touchHLE (MPL 2.0). I crediti HD accompagnano ogni pacchetto.");
        new android.app.AlertDialog.Builder(this).setTitle(credits.getText()).setMessage(notice)
                .setNeutralButton("touchHLE", (dialog, which) -> openProject("https://github.com/touchHLE/touchHLE#license"))
                .setPositiveButton(android.R.string.ok, null).show();
    }

    private void openProject(String url) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (ActivityNotFoundException failure) {
            Language language = chosenLanguage();
            Toast.makeText(this, copy(language, "Aucun navigateur disponible.", "No browser available.",
                    "Kein Browser verfügbar.", "No hay ningún navegador disponible.",
                    "Nessun browser disponibile."), Toast.LENGTH_SHORT).show();
        }
    }

    private static String copy(Language language, String fr, String en, String de, String es, String it) {
        switch (language) {
            case FR: return fr;
            case DE: return de;
            case ES: return es;
            case IT: return it;
            default: return en;
        }
    }

    @Override protected void onResume() {
        super.onResume();
        updateLabels();
    }

    private Language chosenLanguage() {
        String tag = preferences.getString(LANGUAGE, "");
        if (tag.isEmpty()) tag = LocaleList.getDefault().get(0).getLanguage();
        return Language.fromTag(tag);
    }

    private void updateLabels() {
        Language language = chosenLanguage();
        boolean ready = ManagerActivity.installedArchive(this) != null;
        
        settingsHeading.setText(copy(language, "Options graphiques", "Graphics options", "Grafikoptionen", "Opciones gráficas", "Opzioni grafiche"));
        repository.setText(copy(language, "Dépôt GitHub", "GitHub repository", "GitHub-\u200bRepository", "Repositorio GitHub", "Repository GitHub"));
        credits.setText(copy(language, "Crédits et licences", "Credits and licenses", "Mitwirkende und Lizenzen", "Créditos y licencias", "Crediti e licenze"));
        languageLabel.setText(language.label);
        languageNote.setText(language.note);
        languageNote.setVisibility(language.note.isEmpty() ? View.GONE : View.VISIBLE);
        importIpa.setText(language.importIpa);
        play.setText(language.play);
        frameRate.setContentDescription("120 FPS");
        frameRate.setTooltipText(language.frameRate);
        wideDisplay.setContentDescription(GameDisplaySettings.Labels.forLanguage(language.tag).wide);
        GameDisplaySettings display = GameDisplaySettings.read(this);
        frameRate.setChecked(display.highRefresh);
        wideDisplay.setChecked(display.wide);
        updateSettingLabel(frameRate);
        updateSettingLabel(wideDisplay);
        status.setText(importing ? language.verifying : importFailed ? language.error : ready ? language.ready : language.missing);
        importIpa.setEnabled(!importing && !changingPack);
        if(living!=null)living.enable(ready);play.setEnabled(ready && !importing && !changingPack);
        if (BuildFeatures.HD) {
            packHeading.setText(copy(language, "Gestion du pack HD", "HD pack", "HD-Paket", "Paquete HD", "Pacchetto HD"));
            GraphicsPackStore.Installed pack = packs.active();
            hd.setContentDescription("HD");
            hd.setChecked(preferences.getBoolean(GraphicsPackStore.HD_ENABLED, false));
            hd.setEnabled(pack != null && !changingPack);syncPreview(hd.isChecked()?pack:null);
            updateSettingLabel(hd);
            importPack.setText(copy(language, "Importer le ZIP HD", "Import HD ZIP", "HD-ZIP importieren", "Importar ZIP HD", "Importa ZIP HD"));
            removePack.setText(copy(language, "Supprimer le pack", "Remove pack", "Paket entfernen", "Eliminar paquete", "Rimuovi pacchetto"));
            importPack.setEnabled(!importing && !changingPack);
            removePack.setEnabled(!importing && !changingPack && pack != null);
            String installed = pack == null ? copy(language, "Aucun pack HD", "No HD pack", "Kein HD-Paket", "Sin paquete HD", "Nessun pacchetto HD") :
                    pack.name + " · " + pack.version;
            if (changingPack) installed = copy(language, "Mise à jour du pack…", "Updating pack…", "Paket wird aktualisiert…", "Actualizando paquete…", "Aggiornamento pacchetto…");
            else if (packFailed) installed += copy(language, "\nÉchec de la mise à jour du pack", "\nPack update failed", "\nPaket konnte nicht aktualisiert werden", "\nError al actualizar el paquete", "\nAggiornamento del pacchetto non riuscito");
            packStatus.setText(installed);
        }
    }

    private void openPicker() {
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("*/*").addCategory(Intent.CATEGORY_OPENABLE);
        startActivityForResult(picker, OPEN_IPA);
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null || importing || changingPack) return;
        if (BuildFeatures.HD && request == OPEN_HD) {
            changePack(data.getData());
            return;
        }
        if (request != OPEN_IPA) return;
        Uri source = data.getData();
        importing = true;
        importFailed = false;
        updateLabels();
        new Thread(() -> {
            boolean failed = false;
            try {
                ManagerActivity.importArchive(this, source, new File(getFilesDir(), "data.vfs"));
            } catch (Exception error) {
                Log.e("NK2Manager", "IPA import failed", error);
                failed = true;
            }
            boolean resultFailed = failed;
            runOnUiThread(() -> {
                importing = false;
                importFailed = resultFailed;
                if (!isDestroyed()) updateLabels();
            });
        }, "NitroKart2-Import").start();
    }

    private void changePack(Uri source) {
        changingPack = true;
        packFailed = false;
        updateLabels();
        new Thread(() -> {
            boolean failed = false;
            try {
                if (source == null) GraphicsPackStore.removePack(packs);
                else stagePack(source);
            } catch (Exception error) {
                Log.e("NK2Manager", "HD pack update failed", error);
                failed = true;
            }
            boolean resultFailed = failed;
            runOnUiThread(() -> {
                changingPack = false;
                packFailed = resultFailed;
                if (!isDestroyed()) updateLabels();
            });
        }, "NitroKart2-HD").start();
    }

    private void stagePack(Uri source) throws IOException {
        File staging = File.createTempFile("nk2-hd-", ".zip", getCacheDir());
        try {
            try (InputStream input = getContentResolver().openInputStream(source);
                 FileOutputStream output = new FileOutputStream(staging)) {
                if (input == null) throw new IOException("Pack stream unavailable");
                byte[] buffer = new byte[64 * 1024];
                long total = 0;
                for (int read; (read = input.read(buffer)) != -1; ) {
                    total += read;
                    if (total > GraphicsPackStore.MAX_ARCHIVE) throw new IOException("Pack too large");
                    output.write(buffer, 0, read);
                }
            }
            System.loadLibrary("nk2manager_jni");
            GraphicsPackStore.install(packs, staging, LauncherActivity::validateHdTextureTable);
        } finally {
            if (!staging.delete()) Log.w("NK2Manager", "Unable to remove HD download staging");
        }
    }
}
