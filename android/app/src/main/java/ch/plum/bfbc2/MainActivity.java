package ch.plum.bfbc2;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.hardware.Sensor;
import android.hardware.SensorEvent;
import android.hardware.SensorEventListener;
import android.hardware.SensorManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.OpenableColumns;
import android.util.Log;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

/**
 * Host activity for Call of Duty: Modern Warfare 3 (PC DX9) on Android arm64-v8a.
 * Features:
 *   - D3D9 -> DXVK Native -> Vulkan (On-Demand DD-Turnip-Emu + Custom driver + boot crash-guard)
 *   - Orientation-aware Sensor.TYPE_GYROSCOPE aiming (Off / While Aiming L2/LT / Always On)
 *   - Physical/BT gamepad XInput slot 0 + auto-hidden TouchPad with smart menu tap-through
 *   - Folder/ZIP/SD import, accessible saves in Android/media/com.mw3.recomp/saves/
 *   - 1-Tap Copy Log + Export Log for GitHub via SAF
 */
public class MainActivity extends Activity implements SurfaceHolder.Callback, SensorEventListener {
    static final String TAG = "BFBC2Recomp";
    static { System.loadLibrary("bfbc2recomp"); }

    static native void nativeStart(String exePath, String gameDir, String userDir, String tempDir);
    static native String nativeStatus();
    static native String nativeLogTail();
    static native void nativeSetSurface(Surface surface);
    static native int nativePresentCount();
    static native void nativePad(int index, boolean connected, int buttons, int lt, int rt, int lx, int ly, int rx, int ry);
    static native void nativeKey(int vk, boolean down);
    static native void nativeMouse(float nx, float ny, int buttons, int wheel);
    static native void nativeMouseDelta(int dx, int dy);
    static native void nativeSetMaxFps(int fps);
    static native void nativeSetEnv(String key, String value);
    static native void nativePause(boolean paused);
    static native boolean nativeIsLazyJit();
    static native long[] nativeJitStats();
    static native int nativeClearJitCache(String dir);
    static native String nativeVulkanDriverSummary();

    private TextView status, log;
    private FrameLayout rootFrame;
    private SurfaceView gameView;
    Surface surfaceHolderSurface() { return gameView != null ? gameView.getHolder().getSurface() : null; }
    private View overlay;
    private Launcher launcher;
    private SharedPreferences prefs;
    private CustomDriverManager customDrivers;
    private volatile GameImporter importer;
    static final int REQ_TREE = 11, REQ_ZIP = 12, REQ_DRIVER = 15, REQ_EXPORT_LOG = 16;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private static boolean started;
    private boolean surfaceReady, startPending, overlayPinned, resumed;
    private int surfaceW = 1280, surfaceH = 720;
    private int containerW = 0, containerH = 0;
    private int activeRenderW = 0, activeRenderH = 0;

    private float touchX, touchY;
    private boolean touchDown, touchUpPending;
    private long touchDownAt;
    private final Runnable touchRelease = () -> { touchDown = false; touchUpPending = false; nativeMouse(touchX, touchY, 0, 0); };
    private final Runnable touchPress = () -> {
        touchDown = true; touchDownAt = SystemClock.uptimeMillis();
        nativeMouse(touchX, touchY, 1, 0);
        if (touchUpPending) ui.postDelayed(touchRelease, 110);
    };

    private final int[] touchState = new int[8];
    private final android.util.SparseArray<int[]> physPads = new android.util.SparseArray<>();
    private final android.util.SparseArray<int[]> physDigTrig = new android.util.SparseArray<>();
    private volatile int lastMergedLt;
    private boolean touchOverlayOverride, touchOverlayUserState;
    private TouchPad touchPad;
    private TextSink textSink;
    private TextView kbdButton, padToggleButton;
    private static MainActivity current;

    // Gyroscope aiming (orientation-aware Sensor.TYPE_GYROSCOPE with deadzone)
    private SensorManager sensorMgr;
    private Sensor gyroSensor;
    private boolean gyroRegistered;
    private long lastGyroNs;
    private float gyroAccumX, gyroAccumY;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = getSharedPreferences("launcher", MODE_PRIVATE);
        S.apply(this, Launcher.get(prefs, "lang"));
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        setVolumeControlStream(android.media.AudioManager.STREAM_MUSIC);

        sensorMgr = (SensorManager) getSystemService(SENSOR_SERVICE);
        if (sensorMgr != null) gyroSensor = sensorMgr.getDefaultSensor(Sensor.TYPE_GYROSCOPE);

        FrameLayout frame = new FrameLayout(this);
        frame.setBackgroundColor(Color.BLACK);
        rootFrame = frame;
        frame.addOnLayoutChangeListener((v, l, t, r, bot, ol, ot, or, ob) -> {
            int cw = r - l, ch = bot - t;
            if (cw > 0 && ch > 0 && (cw != containerW || ch != containerH)) {
                containerW = cw; containerH = ch;
                if (activeRenderW > 0 && activeRenderH > 0) applySurfaceLayout(activeRenderW, activeRenderH);
            }
        });
        SurfaceView sv = new SurfaceView(this);
        gameView = sv;
        sv.getHolder().addCallback(this);
        sv.setOnTouchListener((v, e) -> {
            if (!started || v.getWidth() <= 0 || v.getHeight() <= 0) return false;
            float nx = e.getX() / v.getWidth(), ny = e.getY() / v.getHeight();
            boolean mouse = (e.getSource() & InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE;
            int act = e.getActionMasked();
            if (mouse) {
                int bs = e.getButtonState();
                int buttons = ((bs & MotionEvent.BUTTON_PRIMARY) != 0 ? 1 : 0)
                        | ((bs & MotionEvent.BUTTON_SECONDARY) != 0 ? 2 : 0)
                        | ((bs & MotionEvent.BUTTON_TERTIARY) != 0 ? 4 : 0);
                nativeMouse(nx, ny, buttons, 0);
                return true;
            }
            touchX = nx; touchY = ny;
            if (act == MotionEvent.ACTION_DOWN) {
                ui.removeCallbacks(touchPress); ui.removeCallbacks(touchRelease);
                touchDown = false; touchUpPending = false;
                nativeMouse(nx, ny, 0, 0);
                ui.postDelayed(touchPress, 90);
            } else if (act == MotionEvent.ACTION_MOVE) {
                nativeMouse(nx, ny, touchDown ? 1 : 0, 0);
            } else if (act == MotionEvent.ACTION_UP || act == MotionEvent.ACTION_CANCEL) {
                if (touchDown && SystemClock.uptimeMillis() - touchDownAt >= 100) nativeMouse(nx, ny, 0, 0);
                else { touchUpPending = true; if (touchDown) ui.postDelayed(touchRelease, 110); }
            }
            return true;
        });
        sv.setOnGenericMotionListener((v, e) -> {
            if (!started || (e.getSource() & InputDevice.SOURCE_MOUSE) != InputDevice.SOURCE_MOUSE || v.getWidth() <= 0) return false;
            float nx = e.getX() / v.getWidth(), ny = e.getY() / v.getHeight();
            int act = e.getActionMasked();
            if (act == MotionEvent.ACTION_HOVER_MOVE || act == MotionEvent.ACTION_HOVER_ENTER) { nativeMouse(nx, ny, 0, 0); return true; }
            if (act == MotionEvent.ACTION_SCROLL) {
                int w = Math.round(e.getAxisValue(MotionEvent.AXIS_VSCROLL));
                if (w != 0) nativeMouse(nx, ny, 0, w);
                return true;
            }
            return false;
        });
        frame.addView(sv, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT, Gravity.CENTER));

        touchPad = new TouchPad(this, new TouchPad.Listener() {
            @Override public void onPad(int buttons, int lt, int rt, int lx, int ly, int rx, int ry) {
                touchState[0] = buttons; touchState[1] = 0; touchState[2] = lt; touchState[3] = rt;
                touchState[4] = lx; touchState[5] = ly; touchState[6] = rx; touchState[7] = ry;
                sendMergedPad(); padToKeys(buttons,lt,rt,lx,ly,rx,ry);
            }
            @Override public void onTap(float nx, float ny) {
                if (!started) return;
                float gx = nx, gy = ny;
                if (gameView != null && touchPad.getWidth() > 0 && touchPad.getHeight() > 0
                        && gameView.getWidth() > 0 && gameView.getHeight() > 0) {
                    float px = nx * touchPad.getWidth(), py = ny * touchPad.getHeight();
                    gx = Math.max(0f, Math.min(1f, (px - gameView.getLeft()) / gameView.getWidth()));
                    gy = Math.max(0f, Math.min(1f, (py - gameView.getTop()) / gameView.getHeight()));
                }
                ui.removeCallbacks(touchPress); ui.removeCallbacks(touchRelease);
                touchX = gx; touchY = gy; touchDown = false; touchUpPending = true;
                nativeMouse(gx, gy, 0, 0);
                ui.postDelayed(touchPress, 90);
            }
            @Override public void onExit() { finishAndRemoveTask(); android.os.Process.killProcess(android.os.Process.myPid()); }
        });
        touchPad.setVisibility(View.GONE);
        frame.addView(touchPad, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        textSink = new TextSink(this, MainActivity::nativeKey);
        frame.addView(textSink, new FrameLayout.LayoutParams(1, 1));
        LinearLayout topTools = new LinearLayout(this);
        topTools.setOrientation(LinearLayout.HORIZONTAL);
        padToggleButton = new TextView(this);
        padToggleButton.setText("\uD83C\uDFAE");
        padToggleButton.setTextSize(20);
        padToggleButton.setTextColor(Color.argb(175, 255, 255, 255));
        padToggleButton.setPadding(22, 12, 16, 12);
        padToggleButton.setOnClickListener(v -> {
            touchOverlayOverride = true;
            touchOverlayUserState = touchPad.getVisibility() != View.VISIBLE;
            updateTouchPad();
        });
        padToggleButton.setVisibility(View.GONE);
        topTools.addView(padToggleButton);
        kbdButton = new TextView(this);
        kbdButton.setText("\u2328");
        kbdButton.setTextSize(22);
        kbdButton.setTextColor(Color.argb(170, 255, 255, 255));
        kbdButton.setPadding(16, 12, 26, 12);
        kbdButton.setOnClickListener(v -> textSink.toggle());
        kbdButton.setVisibility(View.GONE);
        topTools.addView(kbdButton);
        frame.addView(topTools, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.END));
        TextView fpsView = new TextView(this);
        fpsView.setText("FPS --"); fpsView.setTextSize(14);
        fpsView.setTextColor(Color.argb(220, 0, 255, 120));
        fpsView.setPadding(16, 16, 8, 12);
        topTools.addView(fpsView, 0);
        int[] lastP = {0}; long[] lastT = {SystemClock.uptimeMillis()};
        Runnable[] tick = new Runnable[1];
        tick[0] = () -> { int pc = nativePresentCount(); long now = SystemClock.uptimeMillis();
            if (now > lastT[0]) fpsView.setText("FPS " + Math.round((pc - lastP[0]) * 1000f / (now - lastT[0])));
            lastP[0] = pc; lastT[0] = now; ui.postDelayed(tick[0], 500);
        };
        ui.postDelayed(tick[0], 500);

        current = this;
        ((android.hardware.input.InputManager) getSystemService(INPUT_SERVICE)).registerInputDeviceListener(
                new android.hardware.input.InputManager.InputDeviceListener() {
                    @Override public void onInputDeviceAdded(int id) {
                        if (isGamepad(InputDevice.getDevice(id))) { updateTouchPad(); if (started) sendMergedPad(); }
                    }
                    @Override public void onInputDeviceRemoved(int id) {
                        physPads.remove(id); physDigTrig.remove(id); updateTouchPad(); if (started) sendMergedPad();
                    }
                    @Override public void onInputDeviceChanged(int id) { }
                }, ui);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.rgb(8, 8, 12));
        root.setPadding(48, 36, 48, 24);
        TextView title = new TextView(this);
        title.setText("CALL OF DUTY: MODERN WARFARE 3 · RECOMP");
        title.setTypeface(Typeface.create(Typeface.DEFAULT_BOLD, Typeface.BOLD));
        title.setTextColor(Launcher.ACCENT);
        title.setTextSize(22);
        root.addView(title);
        status = new TextView(this);
        status.setTextColor(Color.rgb(212, 216, 224));
        status.setTextSize(15);
        status.setPadding(0, 12, 0, 12);
        root.addView(status);
        ScrollView scroll = new ScrollView(this);
        log = new TextView(this);
        log.setTextColor(Color.rgb(175, 224, 175));
        log.setTypeface(Typeface.MONOSPACE);
        log.setTextSize(11);
        scroll.addView(log);
        root.addView(scroll, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        overlay = root;
        overlay.setVisibility(started ? View.VISIBLE : View.GONE);
        frame.addView(root, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        android.os.PowerManager pm = (android.os.PowerManager) getSystemService(POWER_SERVICE);
        if (pm != null) {
            pm.addThermalStatusListener(getMainExecutor(), this::onThermal);
            onThermal(pm.getCurrentThermalStatus());
        }
        customDrivers = new CustomDriverManager(this, prefs);
        launcher = new Launcher(this, prefs, new Launcher.Actions() {
            @Override public void play() { startGame(); }
            @Override public void importFolder() { pickFolder(); }
            @Override public void importZip() { pickZip(); }
            @Override public void cancelImport() { GameImporter im = importer; if (im != null) im.cancel(); }
            @Override public void onLanguageChanged(String lang) {
                S.apply(MainActivity.this, lang);
                touchPad.refreshLabels();
                launcher.refreshTexts();
                refreshLauncher();
            }
            @Override public void clearJitCache() {
                File dir = new File(userDir(), "jit-cache");
                int n = nativeClearJitCache(dir.getAbsolutePath());
                File dxvkCache = new File(userDir(), "dxvk_cache");
                n += deleteFilesInDir(dxvkCache);
                launcher.setStatusNotice(S.f(R.string.jit_cleared, n));
            }
            @Override public String jitCacheInfo() {
                long bytes = 0;
                File jdir = new File(userDir(), "jit-cache"); if (jdir.isDirectory()) bytes += dirSize(jdir);
                File ddir = new File(userDir(), "dxvk_cache"); if (ddir.isDirectory()) bytes += dirSize(ddir);
                return bytes > 0 ? String.format(Locale.US, "%.1f MB", bytes / 1e6) : "";
            }
            @Override public void downloadDdTurnip() {
                final File udir = userDir();
                new Thread(() -> {
                    CustomDriverManager.Result r = customDrivers.downloadLatestDroidDeckTurnip(udir,
                            (msg, pct) -> ui.post(() -> launcher.setDriverProgress(msg, pct)));
                    ui.post(() -> {
                        launcher.setDriverProgress(r.message, 100);
                        launcher.refreshPage();
                    });
                }, "dd-turnip-dl").start();
            }
            @Override public String ddTurnipVersion() { return customDrivers.getDdVersion(); }
            @Override public void importCustomDriver() { pickCustomDriver(); }
            @Override public void removeCustomDriver() {
                customDrivers.removeCustom(userDir());
                launcher.setStatusNotice(S.t(R.string.drv_removed));
            }
            @Override public String customDriverName() { return customDrivers.getName(); }
            @Override public boolean hasGyroscope() { return gyroSensor != null; }
            @Override public void copyLog() {
                String tail = buildDiagnosticHeader() + LogExporter.readFilteredTail(new File(userDir(), "bfbc2recomp.log"), 100);
                android.content.ClipboardManager cm = (android.content.ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
                if (cm != null) cm.setPrimaryClip(android.content.ClipData.newPlainText("BFBC2Recomp log", tail));
                launcher.setStatusNotice(S.t(R.string.log_copied));
            }
            @Override public void exportLog() { pickExportLog(); }
            @Override public void quit() { finishAndRemoveTask(); android.os.Process.killProcess(android.os.Process.myPid()); }
        });
        frame.addView(launcher.root, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        launcher.root.setVisibility(started ? View.GONE : View.VISIBLE);
        setContentView(frame);
        immersive();
        refreshLauncher();
        checkCrashGuardNotice();

        if (getIntent().getBooleanExtra("unlock", false)) {
            setShowWhenLocked(true); setTurnScreenOn(true);
            android.app.KeyguardManager km = (android.app.KeyguardManager) getSystemService(KEYGUARD_SERVICE);
            if (km != null) km.requestDismissKeyguard(this, null);
        }
        String envs = getIntent().getStringExtra("env");
        if (envs != null) for (String kv : envs.split(";")) {
            int eq = kv.indexOf('=');
            if (eq > 0) nativeSetEnv(kv.substring(0, eq).trim(), kv.substring(eq + 1).trim());
        }
        String dxvkConf = getIntent().getStringExtra("dxvk_conf");
        if (dxvkConf != null) {
            try {
                File user = userDir(); user.mkdirs();
                File conf = new File(user, "dxvk.conf");
                try (FileOutputStream fo = new FileOutputStream(conf)) { fo.write(dxvkConf.replace(';', '\n').getBytes(StandardCharsets.UTF_8)); }
                nativeSetEnv("DXVK_CONFIG_FILE", conf.getAbsolutePath());
            } catch (Exception e) { Log.e(TAG, "dxvk_conf", e); }
        }
        boolean autostart = getIntent().getBooleanExtra("autostart", false);
        overlayPinned = getIntent().getBooleanExtra("show_log", false) || "1".equals(Launcher.get(prefs, "log"));
        String zipPath = getIntent().getStringExtra("import_zip");
        if (zipPath != null) {
            File zf = new File(zipPath);
            launcher.importStarted();
            GameImporter im = new GameImporter(getContentResolver(), gameDir(),
                    (file, done, total, bps) -> ui.post(() -> launcher.importProgress(file, done, total, bps)));
            importer = im;
            new Thread(() -> {
                GameImporter.Result r = im.importZip(Uri.fromFile(zf), zf.length());
                importer = null;
                ui.post(() -> { launcher.importFinished(r.ok, r.message); if (r.ok) refreshLauncher(); });
            }, "import").start();
        } else if (autostart && gameReady()) startGame();
        poll();
    }

    private void checkCrashGuardNotice() {
        File fb = new File(userDir(), ".vk_fallback_notice");
        if (fb.isFile()) {
            try (FileInputStream fi = new FileInputStream(fb)) {
                byte[] b = new byte[(int) Math.min(256, fb.length())];
                int n = fi.read(b);
                String drv = n > 0 ? new String(b, 0, n, StandardCharsets.UTF_8).trim() : "Custom";
                launcher.setStatusNotice(S.f(R.string.drv_crash_fallback, drv));
            } catch (Exception ignored) { }
            fb.delete();
        }
    }

    private static int deleteFilesInDir(File d) {
        if (d == null || !d.isDirectory()) return 0;
        int n = 0; File[] ch = d.listFiles();
        if (ch != null) for (File f : ch) if (f.isFile() && f.delete()) n++;
        return n;
    }

    // ---- Gyro Aiming (orientation-aware Sensor.TYPE_GYROSCOPE with deadzone) ----
    private void syncGyroListener(boolean enable) {
        if (sensorMgr == null || gyroSensor == null) return;
        String mode = Launcher.get(prefs, "gyro");
        boolean want = enable && started && !"off".equals(mode);
        if (want && !gyroRegistered) {
            lastGyroNs = 0; gyroAccumX = 0f; gyroAccumY = 0f;
            sensorMgr.registerListener(this, gyroSensor, SensorManager.SENSOR_DELAY_GAME);
            gyroRegistered = true;
        } else if (!want && gyroRegistered) {
            sensorMgr.unregisterListener(this);
            gyroRegistered = false;
        }
    }

    @Override public void onAccuracyChanged(Sensor sensor, int accuracy) { }

    @Override public void onSensorChanged(SensorEvent event) {
        if (!started || event.sensor.getType() != Sensor.TYPE_GYROSCOPE) return;
        String mode = Launcher.get(prefs, "gyro");
        if ("off".equals(mode)) return;
        if (lastGyroNs == 0) { lastGyroNs = event.timestamp; return; }
        float dt = (event.timestamp - lastGyroNs) * 1e-9f;
        lastGyroNs = event.timestamp;
        if (dt <= 0f || dt > 0.1f) return;
        if ("aim".equals(mode) && lastMergedLt < 64) { gyroAccumX = 0f; gyroAccumY = 0f; return; }

        float gx = event.values[0], gy = event.values[1], gz = event.values[2];
        int rot = Surface.ROTATION_90;
        try { rot = getWindowManager().getDefaultDisplay().getRotation(); } catch (Exception ignored) { }
        float yawRate, pitchRate;
        switch (rot) {
            case Surface.ROTATION_270: yawRate = -gx; pitchRate =  gy; break;
            case Surface.ROTATION_0:   yawRate = -gy; pitchRate = -gx; break;
            case Surface.ROTATION_180: yawRate =  gy; pitchRate =  gx; break;
            case Surface.ROTATION_90:
            default:                   yawRate =  gx; pitchRate = -gy; break;
        }
        // Small roll-to-yaw blend feels natural on handhelds held upright
        yawRate += -gz * 0.25f;
        final float deadzone = 0.03f;
        if (Math.abs(yawRate) < deadzone) yawRate = 0f;
        if (Math.abs(pitchRate) < deadzone) pitchRate = 0f;
        if (yawRate == 0f && pitchRate == 0f) return;

        float sens = 1.0f;
        try { sens = Float.parseFloat(Launcher.get(prefs, "gyro_sens")); } catch (Exception ignored) { }
        boolean invY = "1".equals(Launcher.get(prefs, "gyro_invert"));
        float scale = 420f * sens;
        gyroAccumX += yawRate * dt * scale;
        gyroAccumY += (invY ? -pitchRate : pitchRate) * dt * scale;
        int dx = (int) gyroAccumX, dy = (int) gyroAccumY;
        if (dx != 0 || dy != 0) {
            gyroAccumX -= dx; gyroAccumY -= dy;
            nativeMouseDelta(dx, dy);
        }
    }

    void immersive() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }
    @Override public void onWindowFocusChanged(boolean f) { super.onWindowFocusChanged(f); if (f) immersive(); }

    @Override public void surfaceCreated(SurfaceHolder h) { }
    int targetFps() {
        String envs = getIntent().getStringExtra("env");
        if (envs != null) for (String kv : envs.split(";")) if (kv.trim().startsWith("TM_MAX_FPS=")) {
            try { return Integer.parseInt(kv.trim().substring(11).trim()); } catch (Exception ignored) { }
        }
        try { return Integer.parseInt(Launcher.get(prefs, "fps")); } catch (Exception e) { return 60; }
    }

    private int thermalCapFps;
    void onThermal(int status) {
        int cap = status >= android.os.PowerManager.THERMAL_STATUS_MODERATE && targetFps() > 60 ? 60 : 0;
        if (cap == thermalCapFps) return;
        thermalCapFps = cap;
        if (started) { nativeSetMaxFps(cap); requestRefreshRate(surfaceHolderSurface()); }
    }

    void requestRefreshRate(Surface surface) {
        int fps = targetFps();
        if (fps <= 0) fps = 60;
        if (thermalCapFps > 0) fps = Math.min(fps, thermalCapFps);
        try {
            android.view.Display d = getWindowManager().getDefaultDisplay();
            android.view.Display.Mode cur = d.getMode(), best = null;
            for (android.view.Display.Mode m : d.getSupportedModes()) {
                if (m.getPhysicalWidth() != cur.getPhysicalWidth() || m.getPhysicalHeight() != cur.getPhysicalHeight()) continue;
                float r = m.getRefreshRate();
                if (r + 1f < fps) continue;
                if (best == null || r < best.getRefreshRate()) best = m;
            }
            if (best != null) {
                WindowManager.LayoutParams lp = getWindow().getAttributes();
                if (lp.preferredDisplayModeId != best.getModeId()) {
                    lp.preferredDisplayModeId = best.getModeId();
                    getWindow().setAttributes(lp);
                }
            }
            if (surface != null && android.os.Build.VERSION.SDK_INT >= 30)
                surface.setFrameRate((float) fps, Surface.FRAME_RATE_COMPATIBILITY_FIXED_SOURCE);
        } catch (Exception e) { Log.w(TAG, "refresh rate", e); }
    }

    @Override public void surfaceChanged(SurfaceHolder h, int fmt, int w, int ht) {
        if (w > 0 && ht > 0) { surfaceW = w; surfaceH = ht; }
        if (started) requestRefreshRate(h.getSurface());
        Log.i(TAG, "surfaceChanged " + w + "x" + ht);
        nativeSetSurface(h.getSurface());
        surfaceReady = true;
        if (startPending) { startPending = false; startGame(); }
        if (started && resumed) nativePause(false);
    }
    @Override public void surfaceDestroyed(SurfaceHolder h) {
        surfaceReady = false;
        if (started && getIntent().getBooleanExtra("exit_on_background", false)) {
            android.os.Process.killProcess(android.os.Process.myPid());
        }
        if (started) nativePause(true);
        nativeSetSurface(null);
    }
    @Override protected void onPause() {
        resumed = false;
        syncGyroListener(false);
        if (started) nativePause(true);
        super.onPause();
    }
    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        immersive();
        if (started && surfaceReady) nativePause(false);
        syncGyroListener(true);
    }

    File gameDir() {
        String name = getIntent().getStringExtra("game_dir");
        String folder = (name != null && name.matches("[A-Za-z0-9_-]+")) ? name : "BattlefieldBC2";
        File[] dirs = getExternalFilesDirs(null);
        if (dirs != null) {
            for (File root : dirs) {
                if (root == null) continue;
                File cand = new File(root, folder);
                if (GameImporter.installed(cand)) return cand;
            }
            File best = null; long bestFree = -1;
            for (File root : dirs) {
                if (root == null) continue;
                try {
                    long f = GameImporter.freeBytes(root);
                    if (f > bestFree) { bestFree = f; best = new File(root, folder); }
                } catch (Exception ignored) { }
            }
            if (best != null) return best;
        }
        return new File(getExternalFilesDir(null), folder);
    }
    File savesDir() {
        File[] media = getExternalMediaDirs();
        if (media != null && media.length > 0 && media[0] != null) {
            File sd = new File(media[0], "saves");
            sd.mkdirs();
            try { new File(media[0], ".nomedia").createNewFile(); } catch (Exception ignored) { }
            return sd;
        }
        File sd = new File(userDir(), "saves"); sd.mkdirs();
        return sd;
    }
    File userDir() {
        String name = getIntent().getStringExtra("user");
        return new File(getExternalFilesDir(null), name != null && name.matches("[A-Za-z0-9_-]+") ? name : "user");
    }
    boolean gameReady() { return GameImporter.installed(gameDir()); }

    void refreshLauncher() {
        File g = gameDir();
        if (!gameReady()) { launcher.setReady(false, S.t(R.string.need_game)); return; }
        launcher.setReady(true, S.t(R.string.checking));
        new Thread(() -> {
            try {
                String fd = S.f(R.string.ready_detail, dirSize(g) / 1e9);
                ui.post(() -> launcher.setReady(true, fd));
            } catch (Exception e) {
                ui.post(() -> launcher.setReady(true, S.t(R.string.data_present)));
            }
        }).start();
    }

    static long dirSize(File f) {
        if (f.isFile()) return f.length();
        long n = 0; File[] l = f.listFiles();
        if (l != null) for (File c : l) n += dirSize(c);
        return n;
    }

    void pickFolder() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        try { startActivityForResult(i, REQ_TREE); } catch (Exception e) { launcher.importFinished(false, S.f(R.string.no_picker, e.getMessage())); }
    }
    void pickZip() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        i.putExtra(Intent.EXTRA_MIME_TYPES, new String[] { "application/zip", "application/x-zip-compressed", "application/octet-stream" });
        try { startActivityForResult(i, REQ_ZIP); } catch (Exception e) { launcher.importFinished(false, S.f(R.string.no_picker, e.getMessage())); }
    }
    void pickCustomDriver() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        try { startActivityForResult(i, REQ_DRIVER); } catch (Exception e) { launcher.setStatusNotice(S.f(R.string.no_picker, e.getMessage())); }
    }
    void pickExportLog() {
        Intent i = LogExporter.createExportIntent("battlefield-bc2");
        try { startActivityForResult(i, REQ_EXPORT_LOG); } catch (Exception e) { launcher.setStatusNotice(S.f(R.string.no_picker, e.getMessage())); }
    }

    @Override protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (req == REQ_EXPORT_LOG) {
            if (res != RESULT_OK || data == null || data.getData() == null) return;
            final Uri dst = data.getData();
            final String hdr = buildDiagnosticHeader();
            final File udir = userDir();
            launcher.setStatusNotice(S.t(R.string.log_exporting));
            new Thread(() -> {
                try {
                    String content = LogExporter.buildFullExport(hdr, udir, "bfbc2recomp.log");
                    long n = LogExporter.writeToUri(getContentResolver(), dst, content);
                    ui.post(() -> launcher.setStatusNotice(S.f(R.string.log_exported, Math.max(1L, (n + 1023L) / 1024L))));
                } catch (Exception e) {
                    ui.post(() -> launcher.setStatusNotice(S.f(R.string.log_export_failed, String.valueOf(e.getMessage()))));
                }
            }, "log-export").start();
            return;
        }
        if (req == REQ_DRIVER) {
            if (res != RESULT_OK || data == null || data.getData() == null) return;
            final Uri drvUri = data.getData();
            final File udir = userDir();
            launcher.setStatusNotice(S.t(R.string.drv_importing));
            new Thread(() -> {
                CustomDriverManager.Result r = customDrivers.importUri(drvUri, udir);
                ui.post(() -> { launcher.setStatusNotice(r.message); launcher.refreshPage(); });
            }, "drv-import").start();
            return;
        }
        if (res != RESULT_OK || data == null || data.getData() == null) { launcher.showImport(); return; }
        Uri uri = data.getData();
        long zipSize = -1;
        if (req == REQ_ZIP) {
            try (Cursor c = getContentResolver().query(uri, new String[] { OpenableColumns.SIZE }, null, null, null)) {
                if (c != null && c.moveToFirst() && !c.isNull(0)) zipSize = c.getLong(0);
            } catch (Exception ignored) { }
        }
        final long zs = zipSize;
        launcher.importStarted();
        GameImporter im = new GameImporter(getContentResolver(), gameDir(),
                (file, done, total, bps) -> ui.post(() -> launcher.importProgress(file, done, total, bps)));
        importer = im;
        new Thread(() -> {
            GameImporter.Result r = req == REQ_TREE ? im.importTree(uri) : im.importZip(uri, zs);
            importer = null;
            ui.post(() -> { launcher.importFinished(r.ok, r.message); if (r.ok) refreshLauncher(); });
        }, "import").start();
    }

    private int[] targetResolution() {
        String r = Launcher.get(prefs, "res");
        String asp = Launcher.get(prefs, "aspect");
        int baseW = containerW > 0 ? containerW : surfaceW;
        int baseH = containerH > 0 ? containerH : surfaceH;
        int dispW = Math.max(baseW, baseH), dispH = Math.min(baseW, baseH);
        if (dispW <= 0 || dispH <= 0) { dispW = 1280; dispH = 720; }
        double targetAspect;
        if ("4:3".equals(asp)) targetAspect = 4.0 / 3.0;
        else if ("16:10".equals(asp)) targetAspect = 16.0 / 10.0;
        else if ("16:9".equals(asp)) targetAspect = 16.0 / 9.0;
        else targetAspect = (double) dispW / (double) dispH;
        int th;
        if ("native".equals(r)) th = dispH;
        else if ("1080p".equals(r)) th = 1080;
        else if ("900p".equals(r)) th = 900;
        else if ("540p".equals(r)) th = 540;
        else if ("360p".equals(r)) th = 360;
        else th = 720;
        int tw = Math.max(320, ((int) Math.round(th * targetAspect)) & ~1);
        th = Math.max(240, th & ~1);
        return new int[] { tw, th };
    }

    private void applySurfaceLayout(int rw, int rh) {
        if (gameView == null || rw <= 0 || rh <= 0) return;
        activeRenderW = rw; activeRenderH = rh;
        String asp = Launcher.get(prefs, "aspect");
        int cw = containerW > 0 ? containerW : (rootFrame != null ? rootFrame.getWidth() : 0);
        int ch = containerH > 0 ? containerH : (rootFrame != null ? rootFrame.getHeight() : 0);
        FrameLayout.LayoutParams lp;
        if ("stretch".equals(asp) || cw <= 0 || ch <= 0) {
            lp = new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT, Gravity.CENTER);
        } else {
            double target = (double) rw / (double) rh;
            double screen = (double) cw / (double) ch;
            int vw, vh;
            if (Math.abs(target - screen) < 0.008) {
                vw = cw; vh = ch;
            } else if (screen > target) {
                vh = ch; vw = Math.max(1, (int) Math.round(ch * target));
            } else {
                vw = cw; vh = Math.max(1, (int) Math.round(cw / target));
            }
            lp = new FrameLayout.LayoutParams(vw, vh, Gravity.CENTER);
        }
        gameView.setLayoutParams(lp);
        gameView.getHolder().setFixedSize(rw, rh);
        Log.i(TAG, "surfaceLayout render=" + rw + "x" + rh + " aspect=" + asp + " container=" + cw + "x" + ch + " view=" + lp.width + "x" + lp.height);
    }

    void startGame() {
        if (started || !gameReady() || importer != null) return;
        if (!surfaceReady) { startPending = true; return; }
        started = true;
        launcher.root.setVisibility(View.GONE);
        kbdButton.setVisibility(View.VISIBLE);
        padToggleButton.setVisibility(View.VISIBLE);
        ((View) padToggleButton.getParent()).bringToFront();
        updateTouchPad();
        overlay.setVisibility(View.VISIBLE);
        touchPad.bringToFront();
        ((View) padToggleButton.getParent()).bringToFront();
        overlayPinned = overlayPinned || "1".equals(Launcher.get(prefs, "log"));

        String envs = getIntent().getStringExtra("env");
        envs = envs == null ? "" : ";" + envs + ";";
        if (!envs.contains(";TM_MAX_FPS=")) nativeSetEnv("TM_MAX_FPS", Launcher.get(prefs, "fps"));
        requestRefreshRate(surfaceHolderSurface());
        if (thermalCapFps > 0) nativeSetMaxFps(thermalCapFps);

        String uiLang = Launcher.get(prefs, "lang");
        if (!envs.contains(";BFBC2_LANG=")) nativeSetEnv("BFBC2_LANG", "German".equals(uiLang) ? "german" : "english");
        if (!envs.contains(";BFBC2_PRESET=")) nativeSetEnv("BFBC2_PRESET", Launcher.get(prefs, "preset"));

        int[] res = targetResolution();
        if (!envs.contains(";TM_RENDER_SIZE=")) {
            nativeSetEnv("TM_RENDER_SIZE", res[0] + "x" + res[1]);
        } else {
            String spec = envs.substring(envs.indexOf(";TM_RENDER_SIZE=") + 16);
            int semi = spec.indexOf(';'); if (semi >= 0) spec = spec.substring(0, semi);
            String[] p = spec.split("x");
            if (p.length == 2) try { res = new int[] { Integer.parseInt(p[0]), Integer.parseInt(p[1]) }; } catch (Exception ignored) { }
        }
        applySurfaceLayout(res[0], res[1]);

        File user = userDir();
        File temp = new File(getCacheDir(), "temp");
        File saves = savesDir();
        user.mkdirs(); temp.mkdirs(); saves.mkdirs();

        String drvMode = Launcher.get(prefs, "driver");
        if (!envs.contains(";AC_VK_DRIVER=")) nativeSetEnv("AC_VK_DRIVER", drvMode);
        if (customDrivers.hasDdTurnip()) {
            if (!envs.contains(";AC_VK_DD_DIR="))  nativeSetEnv("AC_VK_DD_DIR",  customDrivers.getDdDir());
            if (!envs.contains(";AC_VK_DD_LIB="))  nativeSetEnv("AC_VK_DD_LIB",  customDrivers.getDdLib());
            if (!envs.contains(";AC_VK_DD_NAME=")) nativeSetEnv("AC_VK_DD_NAME", customDrivers.getDdName());
            if (!envs.contains(";AC_VK_DD_DESC=")) nativeSetEnv("AC_VK_DD_DESC", customDrivers.getDdDescription());
        }
        if ("custom".equals(drvMode) && customDrivers.hasInstalled()) {
            if (!envs.contains(";AC_VK_DRIVER_DIR="))  nativeSetEnv("AC_VK_DRIVER_DIR",  customDrivers.getDir());
            if (!envs.contains(";AC_VK_DRIVER_LIB="))  nativeSetEnv("AC_VK_DRIVER_LIB",  customDrivers.getLib());
            if (!envs.contains(";AC_VK_DRIVER_NAME=")) nativeSetEnv("AC_VK_DRIVER_NAME", customDrivers.getName());
        }
        nativeSetEnv("AC_VK_BOOT_MARKER", new File(user, ".vk_boot_pending").getAbsolutePath());
        nativeSetEnv("AC_VK_FALLBACK_MARKER", new File(user, ".vk_fallback_notice").getAbsolutePath());
        if (!envs.contains(";BFBC2_SAVES_DIR=")) nativeSetEnv("BFBC2_SAVES_DIR", saves.getAbsolutePath());

        status.setText(S.t(R.string.starting_game));
        assignPads();
        syncGyroListener(true);
        File gdir = gameDir();
        sendMergedPad();
        try { File cfg = new File(user, "players2/config.cfg");
            if (cfg.isFile() && !new String(java.nio.file.Files.readAllBytes(cfg.toPath())).contains("g_player_maxhealth")) {
                FileOutputStream fo = new FileOutputStream(cfg, true);
                fo.write("\nseta logfile \"2\"\nseta developer \"1\"\nseta g_debugDamage \"1\"\nseta mis_cheat \"1\"\nseta g_player_maxhealth \"10000\"\nseta player_damageMultiplier \"0\"\nseta player_radiusDamageMultiplier \"0\"\n".getBytes());
                fo.close();
            } } catch (Exception ignored) { }
        if (!envs.contains("TM_CMDLINE")) nativeSetEnv("TM_CMDLINE", "+set mis_cheat 1 +set developer 1 +set g_player_maxhealth 10000 +set player_damageMultiplier 0 +set sm_enable 0 +set ragdoll_max_simulating 0 +set r_lodScaleRigid 5 +set r_distortion 0 +set r_picmip 3 +set fx_marks 0 +set r_glow 0 +set r_specularMap 0 +set r_texFilterAnisoMax 1 +set sm_sunEnable 0 +set com_maxfps 20 +set sensitivity 1.2 +set cg_fov "+Launcher.get(prefs,"fov"));
        try { java.io.RandomAccessFile raf=new java.io.RandomAccessFile(GameImporter.exeFile(gdir),"rw");
long[][] ps={{0x7cb9f,0xee},{0x1c1739,0xee},{0x1c176d,0xee},{0x1c17a1,0xee}};
for(long[] q:ps){raf.seek(q[0]); if(raf.read()==0xe8){raf.seek(q[0]); raf.write((int)q[1]);}}
raf.seek(0x5ecca); if(raf.read()==0x74){raf.seek(0x5ecca); raf.write(0x90); raf.write(0x90);}
raf.seek(0x5ed9d); if(raf.read()==0xbd){raf.seek(0x5ed9d); raf.write(new byte[]{0x31,(byte)0xed,(byte)0x90,(byte)0x90,(byte)0x90});}
raf.close(); } catch(Exception ignored) {}
        nativeStart(GameImporter.exeFile(gdir).getAbsolutePath(), gdir.getAbsolutePath(),
                user.getAbsolutePath(), temp.getAbsolutePath());
    }

    @Override protected void onDestroy() {
        syncGyroListener(false);
        super.onDestroy();
        if (started && !isChangingConfigurations()) {
            android.os.Process.killProcess(android.os.Process.myPid());
        }
    }

    void poll() {
        ui.postDelayed(() -> {
            if (started) {
                String s = nativeStatus();
                if (nativeIsLazyJit() && nativePresentCount() == 0) {
                    long[] st = nativeJitStats();
                    if (st != null && st.length == 2 && (st[0] > 0 || st[1] > 0)) {
                        String jitLine = String.format(Locale.US, "Lazy JIT: %,d compiled · %,d cached", st[0], st[1]);
                        s = (s != null && !s.isEmpty()) ? (s + "\n" + jitLine) : jitLine;
                    }
                }
                if (s != null && !s.isEmpty()) status.setText(s);
                boolean stopped = s != null && (s.startsWith("Stopped") || s.startsWith("signal") || s.startsWith("Guest entry returned"));
                boolean show = overlayPinned || stopped || nativePresentCount() == 0;
                overlay.setVisibility(show ? View.VISIBLE : View.GONE);
                if (show) { String t = nativeLogTail(); if (t != null) log.setText(t); }
            }
            poll();
        }, 300);
    }

    private String buildDiagnosticHeader() {
        String ver = "?"; long code = 0;
        try {
            android.content.pm.PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
            ver = pi.versionName; code = pi.getLongVersionCode();
        } catch (Exception ignored) { }
        String drvMode = Launcher.get(prefs, "driver");
        String ddInfo = customDrivers.hasDdTurnip() ? (customDrivers.getDdName() + " " + customDrivers.getDdVersion()) : "not downloaded";
        String customInfo = customDrivers.hasInstalled() ? customDrivers.getName() : "none";
        String nativeDrv = "";
        try { nativeDrv = nativeVulkanDriverSummary(); } catch (Throwable ignored) { }
        String abi = android.os.Build.SUPPORTED_ABIS.length > 0 ? android.os.Build.SUPPORTED_ABIS[0] : "?";
        return "=== BFBC2Recomp Diagnostics ===\n"
                + "App: " + ver + " (versionCode=" + code + ", mode=" + (nativeIsLazyJit() ? "Lazy JIT" : "AOT + Lazy JIT") + ")\n"
                + "Device: " + android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL
                + " (Android " + android.os.Build.VERSION.RELEASE + ", SDK " + android.os.Build.VERSION.SDK_INT + ", ABI " + abi + ")\n"
                + "Settings: res=" + Launcher.get(prefs, "res") + " | aspect=" + Launcher.get(prefs, "aspect") + " | preset=" + Launcher.get(prefs, "preset")
                + " | fps=" + Launcher.get(prefs, "fps") + " | gyro=" + Launcher.get(prefs, "gyro") + " | lang=" + Launcher.get(prefs, "lang") + "\n"
                + "Vulkan Config: mode=" + drvMode + " | DD-Turnip=" + ddInfo + " | Custom=" + customInfo + "\n"
                + "Vulkan Active: " + (nativeDrv != null && !nativeDrv.isEmpty() ? nativeDrv : "(not started)") + "\n"
                + "=============================\n";
    }

    static int xinputBit(int keyCode) {
        switch (keyCode) {
            case KeyEvent.KEYCODE_DPAD_UP: return 0x0001;
            case KeyEvent.KEYCODE_DPAD_DOWN: return 0x0002;
            case KeyEvent.KEYCODE_DPAD_LEFT: return 0x0004;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return 0x0008;
            case KeyEvent.KEYCODE_BUTTON_START: return 0x0010;
            case KeyEvent.KEYCODE_BUTTON_SELECT: return 0x0020;
            case KeyEvent.KEYCODE_BUTTON_THUMBL: return 0x0040;
            case KeyEvent.KEYCODE_BUTTON_THUMBR: return 0x0080;
            case KeyEvent.KEYCODE_BUTTON_L1: return 0x0100;
            case KeyEvent.KEYCODE_BUTTON_R1: return 0x0200;
            case KeyEvent.KEYCODE_BUTTON_A: return 0x1000;
            case KeyEvent.KEYCODE_BUTTON_B: return 0x2000;
            case KeyEvent.KEYCODE_BUTTON_X: return 0x4000;
            case KeyEvent.KEYCODE_BUTTON_Y: return 0x8000;
        }
        return 0;
    }
    static int windowsKey(int keyCode) {
        if (keyCode >= KeyEvent.KEYCODE_A && keyCode <= KeyEvent.KEYCODE_Z) return 'A' + (keyCode - KeyEvent.KEYCODE_A);
        if (keyCode >= KeyEvent.KEYCODE_0 && keyCode <= KeyEvent.KEYCODE_9) return '0' + (keyCode - KeyEvent.KEYCODE_0);
        if (keyCode >= KeyEvent.KEYCODE_F1 && keyCode <= KeyEvent.KEYCODE_F12) return 0x70 + (keyCode - KeyEvent.KEYCODE_F1);
        switch (keyCode) {
            case KeyEvent.KEYCODE_ENTER: return 0x0D;
            case KeyEvent.KEYCODE_ESCAPE: return 0x1B;
            case KeyEvent.KEYCODE_SPACE: return 0x20;
            case KeyEvent.KEYCODE_DEL: return 0x08;
            case KeyEvent.KEYCODE_FORWARD_DEL: return 0x2E;
            case KeyEvent.KEYCODE_TAB: return 0x09;
            case KeyEvent.KEYCODE_DPAD_LEFT: return 0x25;
            case KeyEvent.KEYCODE_DPAD_UP: return 0x26;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return 0x27;
            case KeyEvent.KEYCODE_DPAD_DOWN: return 0x28;
        }
        return 0;
    }
    private int[] physPadFor(int devId) {
        int[] st = physPads.get(devId);
        if (st == null) { st = new int[8]; physPads.put(devId, st); }
        return st;
    }
    private int[] physTrigFor(int devId) {
        int[] t = physDigTrig.get(devId);
        if (t == null) { t = new int[2]; physDigTrig.put(devId, t); }
        return t;
    }
    void sendMergedPad() {
        int buttons = touchState[0] | touchState[1];
        int lt = touchState[2], rt = touchState[3];
        int lx = touchState[4], ly = touchState[5], rx = touchState[6], ry = touchState[7];
        long lMag = (long) lx * lx + (long) ly * ly;
        long rMag = (long) rx * rx + (long) ry * ry;
        for (int i = 0; i < physPads.size(); i++) {
            int[] st = physPads.valueAt(i);
            buttons |= st[0] | st[1];
            if (st[2] > lt) lt = st[2];
            if (st[3] > rt) rt = st[3];
            long lm = (long) st[4] * st[4] + (long) st[5] * st[5];
            if (lm > lMag) { lMag = lm; lx = st[4]; ly = st[5]; }
            long rm = (long) st[6] * st[6] + (long) st[7] * st[7];
            if (rm > rMag) { rMag = rm; rx = st[6]; ry = st[7]; }
        }
        lastMergedLt = lt;
        nativePad(0, true, buttons, lt, rt, lx, ly, rx, ry);
    }

    static boolean isGamepad(InputDevice d) {
        if (d == null || d.isVirtual()) return false;
        String name = d.getName();
        if (name != null) {
            String low = name.toLowerCase(Locale.ROOT);
            if (low.contains("fingerprint") || low.contains("fpc") || low.contains("goodix")
                    || low.contains("uinput") || low.contains("touchscreen") || low.contains("gpio")
                    || low.contains("pwrkey") || low.contains("hall") || low.contains("headset")
                    || low.contains("virtual") || low.contains("sensor") || low.contains("accelerometer")
                    || low.contains("gyro")) {
                return false;
            }
        }
        int src = d.getSources();
        boolean isGp = (src & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD;
        boolean isJoy = (src & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
        if (!isGp && !isJoy) return false;
        boolean[] has = d.hasKeys(KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B,
                KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_START);
        int keyCount = 0;
        for (boolean b : has) if (b) keyCount++;
        if (keyCount < 2) return false;
        return d.getMotionRange(MotionEvent.AXIS_X) != null || d.getMotionRange(MotionEvent.AXIS_Y) != null || isGp;
    }
    boolean anyGamepad() {
        for (int id : InputDevice.getDeviceIds()) if (isGamepad(InputDevice.getDevice(id))) return true;
        return false;
    }
    void assignPads() { touchOverlayOverride = false; updateTouchPad(); sendMergedPad(); }
    void updateTouchPad() {
        String mode = Launcher.get(prefs, "touch");
        /* auto/on both show the overlay; only an explicit "off" or the pad toggle hides it.
         * (A stray/phantom gamepad device must never make the touch overlay disappear.) */
        boolean show = started && (touchOverlayOverride ? touchOverlayUserState : !"off".equals(mode));
        if (show && touchPad.getVisibility() != View.VISIBLE) {
            touchPad.setVisibility(View.VISIBLE);
            touchPad.bringToFront();
            if (padToggleButton != null) ((View) padToggleButton.getParent()).bringToFront();
        } else if (!show && touchPad.getVisibility() == View.VISIBLE) {
            touchPad.reset(); touchPad.setVisibility(View.GONE);
            java.util.Arrays.fill(touchState, 0);
            if (started) sendMergedPad();
        }
        if (padToggleButton != null) padToggleButton.setAlpha(show ? 1.0f : 0.45f);
        Log.i(TAG, "updateTouchPad mode=" + mode + " started=" + started + " override=" + touchOverlayOverride + "/" + touchOverlayUserState + " show=" + show);
    }

    @SuppressWarnings("deprecation")
    static void onRumble(int slot, int low, int high) {
        MainActivity a = current;
        if (a == null || slot != 0) return;
        int amp = Math.min(255, Math.max(low, high) * 255 / 65535);
        android.os.Vibrator v = null;
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice d = InputDevice.getDevice(id);
            if (isGamepad(d) && d.getVibrator().hasVibrator()) { v = d.getVibrator(); break; }
        }
        if (v == null) v = (android.os.Vibrator) a.getSystemService(VIBRATOR_SERVICE);
        if (v == null || !v.hasVibrator()) return;
        if (amp <= 0) { v.cancel(); return; }
        try { v.vibrate(android.os.VibrationEffect.createOneShot(1500, Math.max(1, amp))); }
        catch (Exception e) { Log.w(TAG, "vibrate", e); }
    }

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        int code = e.getKeyCode();
        if (code == KeyEvent.KEYCODE_VOLUME_UP || code == KeyEvent.KEYCODE_VOLUME_DOWN) return super.dispatchKeyEvent(e);
        if (!started) {
            boolean down0 = e.getAction() == KeyEvent.ACTION_DOWN;
            if (code == KeyEvent.KEYCODE_BUTTON_A || code == KeyEvent.KEYCODE_BUTTON_START) {
                if (down0 && e.getRepeatCount() == 0) { View f = getCurrentFocus(); if (f != null) f.performClick(); }
                return true;
            }
            if (code == KeyEvent.KEYCODE_BUTTON_B || code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_ESCAPE) {
                if (down0 && e.getRepeatCount() == 0 && !launcher.back() && code == KeyEvent.KEYCODE_BACK) moveTaskToBack(true);
                return true;
            }
            return super.dispatchKeyEvent(e);
        }
        boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
        if (code == KeyEvent.KEYCODE_BACK) {
            if (e.getRepeatCount() == 0 || !down) nativeKey(0x1B, down);
            return true;
        }
        InputDevice dev = e.getDevice();
        int devSrc = (dev != null ? dev.getSources() : 0) | e.getSource();
        boolean fromPad = KeyEvent.isGamepadButton(code)
                || (devSrc & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                || (devSrc & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                || (devSrc & InputDevice.SOURCE_DPAD) == InputDevice.SOURCE_DPAD;
        if (fromPad) {
            int devId = e.getDeviceId();
            int[] st = physPadFor(devId);
            int[] dt = physTrigFor(devId);
            if (code == KeyEvent.KEYCODE_BUTTON_L2) { dt[0] = down ? 255 : 0; st[2] = dt[0]; sendMergedPad(); return true; }
            if (code == KeyEvent.KEYCODE_BUTTON_R2) { dt[1] = down ? 255 : 0; st[3] = dt[1]; sendMergedPad(); return true; }
            int bit = xinputBit(code);
            if (code == KeyEvent.KEYCODE_DPAD_CENTER) bit = 0x1000;
            if (bit != 0) {
                if (down) st[0] |= bit; else st[0] &= ~bit;
                sendMergedPad();
                return true;
            }
        }
        int vk = windowsKey(code);
        if (vk != 0) {
            if (e.getRepeatCount() == 0 || !down) nativeKey(vk, down);
            return true;
        }
        return super.dispatchKeyEvent(e);
    }

    static int axis(float v) {
        if (Math.abs(v) < 0.12f) return 0;
        return Math.max(-32767, Math.min(32767, Math.round(v * 32767f)));
    }
    static float normTrigger(InputDevice d, MotionEvent e, int axisId) {
        InputDevice.MotionRange r = d != null ? d.getMotionRange(axisId) : null;
        if (r == null) return 0f;
        float v = e.getAxisValue(axisId);
        if (r.getMin() < -0.5f) return Math.max(0f, Math.min(1f, (v + 1f) * 0.5f));
        return Math.max(0f, Math.min(1f, v));
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (!started) return super.dispatchGenericMotionEvent(e);
        int src = e.getSource();
        boolean isJoy = (src & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
                || (src & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
                || (src & InputDevice.SOURCE_DPAD) == InputDevice.SOURCE_DPAD;
        if (isJoy && e.getAction() == MotionEvent.ACTION_MOVE) {
            InputDevice dev = e.getDevice();
            int devId = e.getDeviceId();
            int[] st = physPadFor(devId);
            int[] dt = physTrigFor(devId);
            st[4] = axis(e.getAxisValue(MotionEvent.AXIS_X));
            st[5] = axis(-e.getAxisValue(MotionEvent.AXIS_Y));

            boolean hasZ = dev != null && dev.getMotionRange(MotionEvent.AXIS_Z) != null;
            boolean hasRZ = dev != null && dev.getMotionRange(MotionEvent.AXIS_RZ) != null;
            boolean hasRX = dev != null && dev.getMotionRange(MotionEvent.AXIS_RX) != null;
            boolean hasRY = dev != null && dev.getMotionRange(MotionEvent.AXIS_RY) != null;
            boolean hasStdTrig = dev != null && (dev.getMotionRange(MotionEvent.AXIS_LTRIGGER) != null
                    || dev.getMotionRange(MotionEvent.AXIS_RTRIGGER) != null
                    || dev.getMotionRange(MotionEvent.AXIS_BRAKE) != null
                    || dev.getMotionRange(MotionEvent.AXIS_GAS) != null);

            float rxVal, ryVal, ltVal, rtVal;
            if ((hasRX || hasRY) && (!(hasZ && hasRZ) || !hasStdTrig)) {
                rxVal = e.getAxisValue(MotionEvent.AXIS_RX);
                ryVal = e.getAxisValue(MotionEvent.AXIS_RY);
                ltVal = hasStdTrig ? Math.max(normTrigger(dev, e, MotionEvent.AXIS_LTRIGGER), normTrigger(dev, e, MotionEvent.AXIS_BRAKE))
                        : normTrigger(dev, e, MotionEvent.AXIS_Z);
                rtVal = hasStdTrig ? Math.max(normTrigger(dev, e, MotionEvent.AXIS_RTRIGGER), normTrigger(dev, e, MotionEvent.AXIS_GAS))
                        : normTrigger(dev, e, MotionEvent.AXIS_RZ);
            } else {
                rxVal = e.getAxisValue(MotionEvent.AXIS_Z);
                ryVal = e.getAxisValue(MotionEvent.AXIS_RZ);
                ltVal = Math.max(normTrigger(dev, e, MotionEvent.AXIS_LTRIGGER), normTrigger(dev, e, MotionEvent.AXIS_BRAKE));
                rtVal = Math.max(normTrigger(dev, e, MotionEvent.AXIS_RTRIGGER), normTrigger(dev, e, MotionEvent.AXIS_GAS));
            }
            st[6] = axis(rxVal);
            st[7] = axis(-ryVal);
            st[2] = Math.max(dt[0], Math.round(ltVal * 255f));
            st[3] = Math.max(dt[1], Math.round(rtVal * 255f));

            float hx = e.getAxisValue(MotionEvent.AXIS_HAT_X), hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
            st[1] = (hy < -0.5f ? 0x0001 : 0) | (hy > 0.5f ? 0x0002 : 0) | (hx < -0.5f ? 0x0004 : 0) | (hx > 0.5f ? 0x0008 : 0);
            sendMergedPad();
            return true;
        }
        return super.dispatchGenericMotionEvent(e);
    }

    private int padKeys, padMouse; private float lookSens=-1f;
    float lookSens(){ try{return Float.parseFloat(Launcher.get(prefs,"look_sens"));}catch(Exception e){return 0.8f;} }
    void padToKeys(int b,int lt,int rt,int lx,int ly,int rx,int ry){
        int[][] map={{0x1000,0x20},{0x2000,0x11},{0x4000,'R'},{0x8000,'2'},
        {0x0100,'G'},{0x0200,'F'},{0x0010,0x1B},{0x0020,0x09},{0x0040,0x10},{0x0080,'V'},
        {0x0001,0x26},{0x0002,0x28},{0x0004,0x25},{0x0008,0x27}};
        int want=0; for(int i=0;i<map.length;i++) if((b&map[i][0])!=0) want|=1<<i;
        /* Hysteresis on the stick: engage at ~24% deflection, release at ~12%, so a finger held
         * near the threshold cannot chatter key down/up every touch sample and overflow the
         * game's client command buffer. */
        final int on=4500, off=2500;
        if (ly>on || ((padKeys&(1<<14))!=0 && ly>off))  want|=1<<14;
        if (ly<-on || ((padKeys&(1<<15))!=0 && ly<-off)) want|=1<<15;
        if ((lx<-on || ((padKeys&(1<<16))!=0 && lx<-off)) && (ly>on||ly<-on||(System.currentTimeMillis()%100)<60)) want|=1<<16;
        if ((lx>on || ((padKeys&(1<<17))!=0 && lx>off)) && (ly>on||ly<-on||(System.currentTimeMillis()%100)<60)) want|=1<<17;
        int[] stick={'W','S','A','D'};
        for(int i=0;i<18;i++){ boolean w=(want>>i&1)!=0, o=(padKeys>>i&1)!=0;
            if(w!=o){ nativeKey(i<14?map[i][1]:stick[i-14],w); if(i==0) nativeKey(0x0D,w); } }
        padKeys=want; if(rx!=0||ry!=0) nativeMouseDelta((int)(rx*lookSens()/1800),(int)(-ry*lookSens()/1800));
        int mb=(rt>0?1:0)|(lt>0?2:0);
        if(mb!=padMouse){ padMouse=mb; nativeMouse(0.5f,0.5f,mb,0); }
        
    }
}
