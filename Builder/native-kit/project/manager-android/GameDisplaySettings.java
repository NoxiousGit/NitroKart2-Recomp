package org.nitrokart2.manager;

import android.content.Context;
import android.content.SharedPreferences;

final class GameDisplaySettings {
    static final String WIDE = "wide_display";
    static final String HIGH_REFRESH = "race_120_hz";

    final boolean wide, highRefresh;

    GameDisplaySettings(boolean wide, boolean highRefresh) {
        this.wide = wide;
        this.highRefresh = highRefresh;
    }

    static SharedPreferences preferences(Context context) {
        return context.getSharedPreferences("launcher", Context.MODE_PRIVATE);
    }

    static GameDisplaySettings read(Context context) {
        SharedPreferences prefs = preferences(context);
        return new GameDisplaySettings(prefs.getBoolean(WIDE, false),
                prefs.getBoolean(HIGH_REFRESH, false));
    }

    void save(Context context) {
        preferences(context).edit().putBoolean(WIDE, wide)
                .putBoolean(HIGH_REFRESH, highRefresh).apply();
    }

    enum Labels {
        EN("Display", "Display settings", "Widescreen", "120 FPS in races", "Apply and restart",
                "Save", "Cancel", "Changes apply at the next launch. You can resume this race.",
                "The game restarts with these settings."),
        FR("Affichage", "Réglages d’affichage", "Plein écran élargi", "120 FPS en course", "Appliquer et redémarrer",
                "Enregistrer", "Annuler", "Les réglages s’appliqueront au prochain lancement. Vous pouvez reprendre la course.",
                "Le jeu redémarre avec ces réglages."),
        DE("Anzeige", "Anzeigeeinstellungen", "Breitbild", "120 FPS im Rennen", "Anwenden und neu starten",
                "Speichern", "Abbrechen", "Die Einstellungen gelten beim nächsten Start. Du kannst das Rennen fortsetzen.",
                "Das Spiel startet mit diesen Einstellungen neu."),
        ES("Pantalla", "Ajustes de pantalla", "Pantalla ancha", "120 FPS en carrera", "Aplicar y reiniciar",
                "Guardar", "Cancelar", "Los cambios se aplicarán al volver a abrir el juego. Puedes continuar la carrera.",
                "El juego se reinicia con estos ajustes."),
        IT("Schermo", "Impostazioni schermo", "Schermo ampio", "120 FPS in gara", "Applica e riavvia",
                "Salva", "Annulla", "Le modifiche saranno attive al prossimo avvio. Puoi riprendere la gara.",
                "Il gioco si riavvia con queste impostazioni.");

        final String menu, title, wide, highRefresh, restart, save, cancel, deferred, immediate;

        Labels(String menu, String title, String wide, String highRefresh, String restart, String save,
                String cancel, String deferred, String immediate) {
            this.menu = menu;
            this.title = title;
            this.wide = wide;
            this.highRefresh = highRefresh;
            this.restart = restart;
            this.save = save;
            this.cancel = cancel;
            this.deferred = deferred;
            this.immediate = immediate;
        }

        static Labels forLanguage(String language) {
            if ("fr".equals(language)) return FR;
            if ("de".equals(language)) return DE;
            if ("es".equals(language)) return ES;
            if ("it".equals(language)) return IT;
            return EN;
        }
    }
}
