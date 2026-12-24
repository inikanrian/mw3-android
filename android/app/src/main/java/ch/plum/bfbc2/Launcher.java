package ch.plum.bfbc2;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.net.Uri;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

/**
 * Start screen for Call of Duty: Modern Warfare 3 Android Port:
 *   - Official inikanrian banner logo (>= 180 dp height, clickable to github.com/inikanrian/mw3-android)
 *   - Folder / ZIP / SD import, Resolution / Preset / FPS / Gyro Aiming / Touch / Log settings
 *   - On-Demand Droid-Deck/Drivers (DD-Turnip-Emu) 1-tap downloader + Custom Vulkan driver import
 *   - Clear Cache + 1-Tap Copy Log + Export Log for GitHub (EN + DE localized)
 */
final class Launcher {
    interface Actions {
        void play();
        void importFolder();
        void importZip();
        void cancelImport();
        void onLanguageChanged(String lang);
        void clearJitCache();
        String jitCacheInfo();
        void downloadDdTurnip();
        String ddTurnipVersion();
        void importCustomDriver();
        void removeCustomDriver();
        String customDriverName();
        boolean hasGyroscope();
        void copyLog();
        void exportLog();
        void quit();
    }

    static final int ACCENT = Color.rgb(88, 196, 255), ACCENT2 = Color.rgb(38, 92, 180);
    static final int TEXT = Color.rgb(242, 244, 248), DIM = Color.rgb(164, 170, 182);

    final View root;
    private final Activity a;
    private final Actions act;
    private final SharedPreferences prefs;
    private final LinearLayout panel;
    private final TextView subView, verView, statusTitle, statusText;
    private final String versionName;
    private final ProgressBar bar;
    private boolean ready, importing;
    private String page = "main";

    Launcher(Activity a, SharedPreferences prefs, Actions act) {
        this.a = a; this.prefs = prefs; this.act = act;
        FrameLayout fl = new FrameLayout(a);
        fl.addView(new Backdrop(a), new FrameLayout.LayoutParams(-1, -1));

        LinearLayout row = new LinearLayout(a);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setPadding(dp(40), dp(20), dp(40), dp(20));

        // Left column: Title + official inikanrian banner logo (>= 180 dp height for crisp URL readability)
        LinearLayout left = new LinearLayout(a);
        left.setOrientation(LinearLayout.VERTICAL);
        left.setGravity(Gravity.CENTER_VERTICAL);
        TextView t1 = text("CALL OF DUTY", 36, TEXT, true);
        t1.setTypeface(Typeface.create(Typeface.DEFAULT_BOLD, Typeface.BOLD));
        t1.setLetterSpacing(0.05f);
        TextView t2 = text("MODERN WARFARE 3", 34, ACCENT, true);
        t2.setTypeface(Typeface.create(Typeface.DEFAULT_BOLD, Typeface.BOLD_ITALIC));
        t2.setPadding(0, dp(-8), 0, 0);
        subView = text(S.t(MainActivity.nativeIsLazyJit() ? R.string.app_subtitle_lazy : R.string.app_subtitle), 13, DIM, false);
        subView.setPadding(dp(2), dp(6), 0, 0);
        String ver = "";
        try { ver = a.getPackageManager().getPackageInfo(a.getPackageName(), 0).versionName; } catch (Exception ignored) { }
        versionName = MainActivity.nativeIsLazyJit() ? ver + " · Lazy JIT" : ver + " · AOT + Lazy JIT";
        verView = text(S.f(R.string.version, versionName), 12, Color.argb(180, 170, 176, 188), false);
        verView.setPadding(dp(2), dp(2), 0, dp(10));

        // Official trimmed transparent inikanrian logo rendered at 180 dp height so github.com/inikanrian/mw3-android is crisp
        ImageView plumLogo = new ImageView(a);
        plumLogo.setVisibility(android.view.View.GONE);
        plumLogo.setAdjustViewBounds(true);
        plumLogo.setScaleType(ImageView.ScaleType.FIT_CENTER);
        plumLogo.setContentDescription(S.t(R.string.plum_credit_desc));
        plumLogo.setFocusable(true);
        plumLogo.setClickable(true);
        plumLogo.setPadding(dp(8), dp(6), dp(8), dp(6));
        plumLogo.setBackground(round(Color.argb(90, 255, 255, 255), dp(12), Color.argb(85, 88, 196, 255)));
        plumLogo.setOnClickListener(v -> {
            try {
                a.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("https://github.com/inikanrian/mw3-android")));
            } catch (Exception ignored) { }
        });
        LinearLayout.LayoutParams logoLp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, dp(180));
        logoLp.topMargin = dp(6);

        TextView credit = text("Port by inikanrian", 12, ACCENT, true);
        credit.setPadding(dp(2), dp(2), 0, 0); credit.setLetterSpacing(0.08f);
        left.addView(t1); left.addView(t2); left.addView(subView); left.addView(verView); left.addView(credit);
        left.addView(plumLogo, logoLp);
        left.setPadding(0, 0, dp(24), 0);
        t1.setMaxLines(1); t2.setMaxLines(1);
        t1.addOnLayoutChangeListener((view, l, t, r, b, ol, ot, or, ob) -> {
            int avail = (r - l) - t1.getPaddingLeft() - t1.getPaddingRight();
            if (avail <= 0 || r - l == or - ol) return;
            Paint pt = new Paint(t1.getPaint());
            float full = 54 * a.getResources().getDisplayMetrics().scaledDensity;
            pt.setTextSize(full);
            float w = pt.measureText("MODERN WARFARE 3") * 1.12f;
            float size = w > avail ? full * avail / w : full;
            int gap = -Math.round(dp(6) * size / full);
            t1.post(() -> {
                t1.setTextSize(TypedValue.COMPLEX_UNIT_PX, size * 1.04f);
                t2.setTextSize(TypedValue.COMPLEX_UNIT_PX, size * 0.92f);
                t2.setPadding(0, gap, 0, 0);
            });
        });

        ScrollView leftScroll = new ScrollView(a);
        leftScroll.setVerticalScrollBarEnabled(false);
        leftScroll.setFillViewport(true);
        leftScroll.addView(left, new FrameLayout.LayoutParams(-1, -2));
        row.addView(leftScroll, new LinearLayout.LayoutParams(0, -1, 1f));

        // Right column: status card + menu
        LinearLayout right = new LinearLayout(a);
        right.setOrientation(LinearLayout.VERTICAL);
        right.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout card = new LinearLayout(a);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(18), dp(14), dp(18), dp(14));
        card.setBackground(round(Color.argb(205, 7, 17, 27), dp(10), Color.argb(75, 88, 196, 255)));
        statusTitle = text("", 15, TEXT, true);
        statusText = text("", 13, DIM, false);
        statusText.setPadding(0, dp(4), 0, 0);
        bar = new ProgressBar(a, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        bar.setVisibility(View.GONE);
        bar.setProgressTintList(android.content.res.ColorStateList.valueOf(ACCENT));
        card.addView(statusTitle); card.addView(statusText);
        card.addView(bar, new LinearLayout.LayoutParams(-1, dp(10)));
        right.addView(card, new LinearLayout.LayoutParams(-1, -2));

        panel = new LinearLayout(a);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(0, dp(12), 0, dp(4));
        ScrollView sv = new ScrollView(a);
        sv.setVerticalScrollBarEnabled(false);
        sv.setFillViewport(false);
        sv.addView(panel, new FrameLayout.LayoutParams(-1, -2));
        right.addView(sv, new LinearLayout.LayoutParams(-1, 0, 1f));
        row.addView(right, new LinearLayout.LayoutParams(dp(390), -1));

        fl.addView(row, new FrameLayout.LayoutParams(-1, -1));
        root = fl;
    }

    void refreshTexts() {
        subView.setText(S.t(MainActivity.nativeIsLazyJit() ? R.string.app_subtitle_lazy : R.string.app_subtitle));
        verView.setText(S.f(R.string.version, versionName));
        if (!importing) statusTitle.setText(S.t(ready ? R.string.status_ready : R.string.status_none));
        refreshPage();
    }

    void setReady(boolean ready, String detail) {
        this.ready = ready;
        if (importing) return;
        statusTitle.setText(S.t(ready ? R.string.status_ready : R.string.status_none));
        statusTitle.setTextColor(ready ? Color.rgb(120, 232, 140) : ACCENT);
        statusText.setText(detail);
        bar.setVisibility(View.GONE);
        if (page.equals("main")) showMain();
    }

    void importStarted() {
        importing = true;
        statusTitle.setText(S.t(R.string.status_importing));
        statusTitle.setTextColor(ACCENT);
        statusText.setText(S.t(R.string.status_counting));
        bar.setVisibility(View.VISIBLE); bar.setProgress(0);
        page = "import-run";
        panel.removeAllViews();
        View c = button(S.t(R.string.btn_cancel), false, x -> act.cancelImport());
        panel.addView(c); c.requestFocus();
    }

    void importProgress(String file, long done, long total, long bps) {
        if (total > 0) bar.setProgress((int) (1000.0 * done / total));
        String eta = "";
        if (bps > 0 && total > done) {
            long s = (total - done) / bps;
            eta = S.f(R.string.import_eta, s / 60, s % 60);
        }
        statusText.setText(S.f(R.string.import_progress, done / 1e9, total / 1e9, bps / 1e6, eta, file));
    }

    void importFinished(boolean ok, String msg) {
        importing = false;
        bar.setVisibility(View.GONE);
        statusTitle.setText(S.t(ok ? R.string.status_ready : R.string.status_import_failed));
        statusTitle.setTextColor(ok ? Color.rgb(120, 232, 140) : Color.rgb(255, 110, 90));
        statusText.setText(msg);
        ready = ok || ready;
        showMain();
    }

    void setDriverProgress(String msg, int pct) {
        statusText.setText(msg);
        if (pct >= 0 && pct < 100) {
            bar.setVisibility(View.VISIBLE);
            bar.setProgress(pct * 10);
        } else {
            bar.setVisibility(View.GONE);
        }
    }

    boolean back() {
        if (importing) return true;
        if (!page.equals("main")) { showMain(); return true; }
        return false;
    }

    void showMain() {
        page = "main";
        panel.removeAllViews();
        View play = button(S.t(R.string.btn_play), true, x -> { if (ready) act.play(); });
        play.setEnabled(ready); play.setAlpha(ready ? 1f : 0.35f);
        panel.addView(play);
        panel.addView(button(S.t(ready ? R.string.btn_reimport : R.string.btn_import), !ready, x -> showImport()));
        panel.addView(button(S.t(R.string.btn_settings), false, x -> showSettings()));
        panel.addView(button("EXPORT LOG", false, x -> act.exportLog()));
        panel.addView(button(S.t(R.string.btn_quit), false, x -> act.quit()));
        panel.getChildAt(ready ? 0 : 1).requestFocus();
    }

    void showImport() {
        page = "import";
        panel.removeAllViews();
        TextView info = text(S.t(R.string.import_info), 13, DIM, false);
        info.setPadding(dp(4), 0, dp(4), dp(10));
        panel.addView(info);
        View f = button(S.t(R.string.btn_pick_folder), true, x -> act.importFolder());
        panel.addView(f);
        panel.addView(button(S.t(R.string.btn_pick_zip), false, x -> act.importZip()));
        panel.addView(button(S.t(R.string.btn_back), false, x -> showMain()));
        f.requestFocus();
    }

    static final String[] SETTING_KEYS = {
            "lang", "res", "aspect", "preset", "fps", "driver", "gyro", "gyro_sens", "gyro_invert", "touch", "look_sens", "invert_look", "aim_fire", "btn_size", "btn_alpha", "deadzone", "vibrate", "fov", "edit_layout", "log"
    };
    static final int[] SETTING_LABELS = {
            R.string.set_lang, R.string.set_res, R.string.set_aspect, R.string.set_preset, R.string.set_fps, R.string.set_driver,
            R.string.set_gyro, R.string.set_gyro_sens, R.string.set_gyro_invert, R.string.set_touch, R.string.set_look_sens, R.string.set_invert_look, R.string.set_aim_fire, R.string.set_btn_size, R.string.set_btn_alpha, R.string.set_deadzone, R.string.set_vibrate, R.string.set_fov, R.string.set_edit_layout, R.string.set_log
    };
    static final String[] SETTING_VALS = {
            "English|German",
            "720p|900p|1080p|native|540p|360p",
            "auto|4:3|16:10|16:9|stretch",
            "medium|high|low",
            "60|30",
            "auto|turnip|system|custom",
            "off|aim|always",
            "0.5|1.0|1.5|2.0",
            "0|1",
            "auto|on|off",
            "0.3|0.5|0.8|1.0|1.5|2.0",
            "0|1", "0|1", "0.8|1.0|1.2|1.4", "0.4|0.7|1.0", "0.05|0.12|0.2|0.3", "0|1", "65|75|80|90|100", "0|1",
            "0|1",
    };
    static final int[] SETTING_VAL_LABELS = {
            R.string.set_lang_vals, R.string.set_res_vals, R.string.set_aspect_vals, R.string.set_preset_vals, R.string.set_fps_vals,
            R.string.set_driver_vals, R.string.set_gyro_vals, R.string.set_gyro_sens_vals,
            R.string.set_gyro_invert_vals, R.string.set_touch_vals, R.string.set_look_sens_vals, R.string.set_gyro_invert_vals, R.string.set_gyro_invert_vals, R.string.set_btn_size_vals, R.string.set_btn_alpha_vals, R.string.set_deadzone_vals, R.string.set_gyro_invert_vals, R.string.set_fov_vals, R.string.set_gyro_invert_vals, R.string.set_log_vals
    };

    static String get(SharedPreferences p, String key) {
        if (key.equals("lang") && !p.contains("lang")) return S.defaultLang();
        for(String[] d:new String[][]{{"btn_size","1.0"},{"btn_alpha","1.0"},{"deadzone","0.12"},{"fov","75"}}) if(key.equals(d[0])&&!p.contains(d[0])) return d[1];
        if (key.equals("look_sens") && !p.contains("look_sens")) return "0.8";
        if (key.equals("gyro_sens") && !p.contains("gyro_sens")) return "1.0";
        for (int i = 0; i < SETTING_KEYS.length; i++)
            if (SETTING_KEYS[i].equals(key)) return p.getString(key, SETTING_VALS[i].split("\\|")[0]);
        return "";
    }

    void refreshPage() {
        switch (page) {
            case "settings": showSettings(); break;
            case "import": showImport(); break;
            default: showMain();
        }
    }

    void showSettings() {
        page = "settings";
        panel.removeAllViews();
        View first = null;
        boolean hasGyro = act.hasGyroscope();
        for (int idx = 0; idx < SETTING_KEYS.length; idx++) {
            final String key = SETTING_KEYS[idx];
            if (!hasGyro && (key.equals("gyro") || key.equals("gyro_sens") || key.equals("gyro_invert"))) continue;
            final int labelRes = SETTING_LABELS[idx];
            final String[] vals = SETTING_VALS[idx].split("\\|");
            final String[] labels = S.list(SETTING_VAL_LABELS[idx]);
            TextView b = (TextView) button("", false, null);
            Runnable refresh = () -> {
                String cur = get(prefs, key);
                int i = 0; for (int k = 0; k < vals.length; k++) if (vals[k].equals(cur)) i = k;
                String valLabel = labels[Math.min(i, labels.length - 1)];
                if (key.equals("driver")) {
                    if ("turnip".equals(vals[i])) {
                        String dv = act.ddTurnipVersion();
                        valLabel = (dv != null && !dv.isEmpty()) ? S.f(R.string.drv_dd_label, dv) : S.t(R.string.drv_dd_none);
                    } else if ("custom".equals(vals[i])) {
                        String cname = act.customDriverName();
                        valLabel = (cname != null && !cname.isEmpty()) ? S.f(R.string.drv_custom_label, cname) : S.t(R.string.drv_custom_none);
                    }
                }
                b.setText(S.f(R.string.setting_line, S.t(labelRes), valLabel));
            };
            refresh.run();
            b.setOnClickListener(x -> {
                String cur = get(prefs, key);
                int i = 0; for (int k = 0; k < vals.length; k++) if (vals[k].equals(cur)) i = k;
                String next = vals[(i + 1) % vals.length];
                prefs.edit().putString(key, next).apply();
                if (key.equals("lang")) act.onLanguageChanged(next);
                else refresh.run();
            });
            panel.addView(b);
            if (first == null) first = b;
            if (key.equals("driver")) {
                String ddVer = act.ddTurnipVersion();
                String ddBtn = (ddVer != null && !ddVer.isEmpty())
                        ? S.f(R.string.btn_update_turnip, ddVer)
                        : S.t(R.string.btn_download_turnip);
                panel.addView(button(ddBtn, false, x -> act.downloadDdTurnip()));
                panel.addView(button(S.t(R.string.btn_import_driver), false, x -> act.importCustomDriver()));
                String cname = act.customDriverName();
                if (cname != null && !cname.isEmpty()) {
                    panel.addView(button(S.f(R.string.btn_remove_driver, cname), false, x -> {
                        act.removeCustomDriver();
                        showSettings();
                    }));
                }
            }
        }
        String info = act.jitCacheInfo();
        String label = info != null && !info.isEmpty() ? S.f(R.string.btn_clear_jit_size, info) : S.t(R.string.btn_clear_jit);
        panel.addView(button(label, false, x -> { act.clearJitCache(); showSettings(); }));
        panel.addView(button(S.t(R.string.btn_copy_log), false, x -> act.copyLog()));
        
        TextView note = text(S.t(R.string.settings_note), 12, DIM, false);
        note.setPadding(dp(4), dp(6), dp(4), dp(6));
        panel.addView(note);
        panel.addView(button(S.t(R.string.btn_back), false, x -> showMain()));
        if (first != null) first.requestFocus();
    }

    void setStatusNotice(String msg) { statusText.setText(msg); }

    private View button(String label, boolean primary, View.OnClickListener l) {
        TextView b = text(label, primary ? 18 : 14, TEXT, true);
        b.setTypeface(Typeface.create(Typeface.DEFAULT_BOLD, primary ? Typeface.BOLD_ITALIC : Typeface.BOLD));
        b.setLetterSpacing(0.04f);
        b.setPadding(dp(18), dp(primary ? 14 : 11), dp(18), dp(primary ? 14 : 11));
        b.setFocusable(true); b.setClickable(true);
        StateListDrawable sl = new StateListDrawable();
        GradientDrawable on = round(ACCENT, dp(10), 0);
        sl.addState(new int[] { android.R.attr.state_focused }, on);
        sl.addState(new int[] { android.R.attr.state_pressed }, on);
        sl.addState(new int[] {}, round(primary ? Color.argb(110, 0, 145, 210) : Color.argb(150, 9, 19, 29), dp(8), primary ? ACCENT : Color.argb(55, 88, 196, 255)));
        b.setBackground(sl);
        b.setOnFocusChangeListener((v, f) -> {
            ((TextView) v).setTextColor(f ? Color.rgb(14, 16, 20) : TEXT);
            v.animate().scaleX(f ? 1.02f : 1f).scaleY(f ? 1.02f : 1f).setDuration(120).start();
        });
        if (l != null) b.setOnClickListener(l);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.topMargin = dp(7);
        b.setLayoutParams(lp);
        return b;
    }

    private TextView text(String s, float sp, int color, boolean bold) {
        TextView t = new TextView(a);
        t.setText(s); t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp); t.setTextColor(color);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }

    private GradientDrawable round(int fill, int radius, int stroke) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(fill); g.setCornerRadius(radius);
        if (stroke != 0) g.setStroke(dp(1), stroke);
        return g;
    }

    private int dp(float v) { return Math.round(v * a.getResources().getDisplayMetrics().density); }

    private static final class Backdrop extends View {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        Backdrop(Activity a) { super(a); }
        @Override protected void onDraw(Canvas c) {
            int w = getWidth(), h = getHeight();
            p.setStyle(Paint.Style.FILL);
            p.setShader(new LinearGradient(0, 0, 0, h, Color.rgb(4, 13, 24), Color.rgb(2, 6, 12), Shader.TileMode.CLAMP));
            c.drawRect(0, 0, w, h, p); p.setShader(null);
            p.setColor(Color.argb(20, 88, 196, 255));
            float step = Math.max(34f, w / 22f);
            for (float x = step; x < w; x += step)
                for (float y = step; y < h; y += step) c.drawCircle(x, y, 1.6f, p);
            p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(Math.max(2f, h * 0.006f));
            p.setColor(Color.argb(95, 70, 180, 255));
            c.drawCircle(w * 0.79f, h * 0.52f, h * 0.58f, p); c.drawCircle(w * 0.79f, h * 0.52f, h * 0.50f, p);
            p.setColor(Color.argb(45, 70, 180, 255));
            c.drawCircle(w * 0.79f, h * 0.52f, h * 0.72f, p); c.drawCircle(w * 0.79f, h * 0.52f, h * 0.86f, p);
            p.setStyle(Paint.Style.FILL); p.setColor(Color.argb(200, 88, 196, 255));
            c.drawRect(0, h - Math.max(3f, h * 0.008f), w * 0.16f, h, p);
        }
    }
}
