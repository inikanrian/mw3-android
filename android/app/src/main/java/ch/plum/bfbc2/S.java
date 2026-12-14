package ch.plum.bfbc2;

import android.content.Context;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.os.LocaleList;

import java.util.Locale;

/**
 * UI texts in the chosen language (English default, German in values-de).
 * Automatically follows the Android system language on first launch.
 */
final class S {
    private static Resources res;
    private static Locale locale = Locale.getDefault();

    private S() { }

    static String defaultLang() {
        String lang = Resources.getSystem().getConfiguration().getLocales().get(0).getLanguage();
        return "de".equals(lang) ? "German" : "English";
    }

    private static Locale localeFor(String lang) {
        if ("German".equals(lang)) return Locale.GERMAN;
        return Locale.ENGLISH;
    }

    static void apply(Context c, String lang) {
        Locale l = localeFor(lang != null && !lang.isEmpty() ? lang : defaultLang());
        Configuration conf = new Configuration(c.getResources().getConfiguration());
        conf.setLocales(new LocaleList(l));
        res = c.createConfigurationContext(conf).getResources();
        locale = l;
    }

    static String t(int id) { return res.getString(id); }

    static String f(int id, Object... args) { return String.format(locale, res.getString(id), args); }

    static String[] list(int id) { return res.getString(id).split("\\|"); }
}
