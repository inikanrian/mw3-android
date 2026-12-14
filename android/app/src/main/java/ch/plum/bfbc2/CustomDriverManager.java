package ch.plum.bfbc2;

import android.content.ContentResolver;
import android.content.Context;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.provider.OpenableColumns;
import android.system.Os;
import android.system.OsConstants;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Manages two Vulkan driver slots in app-private storage (getFilesDir()/drivers/):
 *  1. On-demand Droid-Deck/Drivers DD-Turnip-Emu (files/drivers/dd-turnip-<ver>/), downloaded
 *     with SHA-256 verification and preserving meta.json, NOTICE, and LICENSES/.
 *  2. User-imported custom Adrenotools .zip or standalone arm64-v8a .so (files/drivers/custom/).
 * Performs pre-flight ELF64 AArch64, meta.json minApi, and PT_LOAD page-size alignment checks.
 */
final class CustomDriverManager {
    static final String PREF_DRIVER  = "driver";
    static final String PREF_NAME    = "vk_custom_name";
    static final String PREF_LIB     = "vk_custom_lib";
    static final String PREF_DIR     = "vk_custom_dir";

    static final String PREF_DD_VER  = "vk_dd_ver";
    static final String PREF_DD_NAME = "vk_dd_name";
    static final String PREF_DD_DESC = "vk_dd_desc";
    static final String PREF_DD_LIB  = "vk_dd_lib";
    static final String PREF_DD_DIR  = "vk_dd_dir";

    private static final long MAX_IMPORT_BYTES = 64L * 1024L * 1024L;
    private static final String DD_LATEST_API = "https://api.github.com/repos/Droid-Deck/Drivers/releases/latest";
    private static final String DD_FALLBACK_VER = "v1.5.0";
    private static final String DD_FALLBACK_ZIP =
            "https://github.com/Droid-Deck/Drivers/releases/download/DD-Turnip-v1.5.0/DD-Turnip-Emu-v1.5.0.zip";
    private static final String DD_FALLBACK_SHA =
            "https://github.com/Droid-Deck/Drivers/releases/download/DD-Turnip-v1.5.0/DD-Turnip-Emu-v1.5.0.zip.sha256";

    interface ProgressCallback {
        void onProgress(String message, int percent);
    }

    static final class Result {
        final boolean ok;
        final String name;
        final String path;
        final String message;
        Result(boolean ok, String name, String path, String message) {
            this.ok = ok; this.name = name; this.path = path; this.message = message;
        }
    }

    private final Context ctx;
    private final SharedPreferences prefs;

    CustomDriverManager(Context ctx, SharedPreferences prefs) {
        this.ctx = ctx; this.prefs = prefs;
    }

    File driversRootDir() { return new File(ctx.getFilesDir(), "drivers"); }
    File customDriversDir() { return new File(driversRootDir(), "custom"); }

    boolean hasDdTurnip() {
        String lib = prefs.getString(PREF_DD_LIB, "");
        String dir = prefs.getString(PREF_DD_DIR, "");
        return !lib.isEmpty() && !dir.isEmpty() && new File(dir, lib).isFile();
    }
    String getDdVersion()     { return hasDdTurnip() ? prefs.getString(PREF_DD_VER, "") : ""; }
    String getDdName()        { String n = hasDdTurnip() ? prefs.getString(PREF_DD_NAME, "") : ""; return !n.isEmpty() ? n : "DD-Turnip-Emu"; }
    String getDdDescription() { return hasDdTurnip() ? prefs.getString(PREF_DD_DESC, "") : ""; }
    String getDdDir()         { return hasDdTurnip() ? prefs.getString(PREF_DD_DIR, "") : ""; }
    String getDdLib()         { return hasDdTurnip() ? prefs.getString(PREF_DD_LIB, "") : ""; }

    boolean hasInstalled() {
        String lib = prefs.getString(PREF_LIB, "");
        String dir = prefs.getString(PREF_DIR, "");
        return !lib.isEmpty() && !dir.isEmpty() && new File(dir, lib).isFile();
    }
    String getName() {
        if (!hasInstalled()) return "";
        String n = prefs.getString(PREF_NAME, "");
        return !n.isEmpty() ? n : prefs.getString(PREF_LIB, "");
    }
    String getDir()  { return hasInstalled() ? prefs.getString(PREF_DIR, "") : ""; }
    String getLib()  { return hasInstalled() ? prefs.getString(PREF_LIB, "") : ""; }
    String getPath() { return hasInstalled() ? new File(getDir(), getLib()).getAbsolutePath() : ""; }

    void removeCustom(File userDir) {
        deleteRecursive(customDriversDir());
        SharedPreferences.Editor ed = prefs.edit().remove(PREF_NAME).remove(PREF_LIB).remove(PREF_DIR);
        if ("custom".equals(prefs.getString(PREF_DRIVER, "auto"))) ed.putString(PREF_DRIVER, "auto");
        ed.apply();
        clearBootPendingMarker(userDir);
    }

    static void clearBootPendingMarker(File userDir) {
        try {
            if (userDir != null) {
                File m = new File(userDir, ".vk_boot_pending");
                if (m.exists()) m.delete();
            }
        } catch (Exception ignored) { }
    }

    Result downloadLatestDroidDeckTurnip(File userDir, ProgressCallback cb) {
        File tmpZip = new File(ctx.getCacheDir(), "dd_turnip_dl.zip");
        File stageDir = new File(ctx.getFilesDir(), "drivers_dd_staging");
        try {
            if (cb != null) cb.onProgress(S.t(R.string.drv_downloading), 0);
            String zipUrl = null, shaUrl = null, assetName = null, versionTag = null;
            try {
                String json = httpGetText(DD_LATEST_API, 15000);
                JSONObject rel = new JSONObject(json);
                String tagName = rel.optString("tag_name", "").trim();
                JSONArray assets = rel.optJSONArray("assets");
                if (assets != null) {
                    for (int i = 0; i < assets.length(); i++) {
                        JSONObject a = assets.getJSONObject(i);
                        String n = a.optString("name", "");
                        String u = a.optString("browser_download_url", "");
                        if (n.startsWith("DD-Turnip-Emu-") && n.endsWith(".zip")) { assetName = n; zipUrl = u; }
                        else if (n.startsWith("DD-Turnip-Emu-") && n.endsWith(".zip.sha256")) { shaUrl = u; }
                    }
                }
                if (zipUrl != null && !tagName.isEmpty()) {
                    versionTag = tagName.replace("DD-Turnip-", "");
                    if (!versionTag.startsWith("v")) versionTag = "v" + versionTag;
                }
            } catch (Exception ignored) { }

            if (zipUrl == null) {
                zipUrl = DD_FALLBACK_ZIP; shaUrl = DD_FALLBACK_SHA;
                assetName = "DD-Turnip-Emu-" + DD_FALLBACK_VER + ".zip";
                versionTag = DD_FALLBACK_VER;
            }
            if (versionTag == null || versionTag.isEmpty()) versionTag = extractVersionFromName(assetName);
            if (shaUrl == null) shaUrl = zipUrl + ".sha256";

            String expectedSha = null;
            try { expectedSha = parseSha256Token(httpGetText(shaUrl, 15000)); } catch (Exception ignored) { }

            String actualSha = httpDownloadFile(zipUrl, tmpZip, assetName, cb);
            if (expectedSha != null && !expectedSha.equalsIgnoreCase(actualSha)) {
                return new Result(false, "", "", S.t(R.string.drv_err_sha256));
            }
            if (cb != null) cb.onProgress(S.f(R.string.drv_verifying, assetName), 95);
            deleteRecursive(stageDir);
            if (!stageDir.mkdirs()) return new Result(false, "", "", S.f(R.string.drv_err_read, "mkdir staging"));

            ExtractedPackage pkg = extractDriverZip(tmpZip, stageDir, assetName);
            if (!pkg.ok) return new Result(false, "", "", pkg.error);

            String cleanVer = sanitizeDirToken(pkg.version != null && !pkg.version.isEmpty() ? pkg.version : versionTag);
            File root = driversRootDir(); root.mkdirs();
            File dstDir = new File(root, "dd-turnip-" + cleanVer);
            deleteRecursive(dstDir);
            if (!stageDir.renameTo(dstDir)) { copyDirRecursive(stageDir, dstDir); deleteRecursive(stageDir); }

            File[] siblings = root.listFiles();
            if (siblings != null) {
                for (File f : siblings) {
                    if (f.isDirectory() && f.getName().startsWith("dd-turnip-") && !f.equals(dstDir)) deleteRecursive(f);
                }
            }
            File finalTarget = new File(dstDir, pkg.targetRelPath);
            String finalDir = finalTarget.getParentFile() != null ? finalTarget.getParentFile().getAbsolutePath() : dstDir.getAbsolutePath();
            String finalLib = finalTarget.getName();
            String verShort = versionTag != null && !versionTag.isEmpty() ? versionTag : cleanVer;
            String desc = (pkg.description != null && !pkg.description.isEmpty()) ? pkg.description
                    : (pkg.driverVersion != null && !pkg.driverVersion.isEmpty() ? pkg.driverVersion : verShort);

            prefs.edit()
                    .putString(PREF_DD_VER, verShort)
                    .putString(PREF_DD_NAME, pkg.driverName)
                    .putString(PREF_DD_DESC, desc)
                    .putString(PREF_DD_DIR, finalDir)
                    .putString(PREF_DD_LIB, finalLib)
                    .apply();
            clearBootPendingMarker(userDir);
            return new Result(true, pkg.driverName, finalTarget.getAbsolutePath(),
                    S.f(R.string.drv_dd_installed, pkg.driverName, desc));
        } catch (Exception e) {
            return new Result(false, "", "", S.f(R.string.drv_err_network, String.valueOf(e.getMessage())));
        } finally {
            if (tmpZip.exists()) tmpZip.delete();
            if (stageDir.exists()) deleteRecursive(stageDir);
        }
    }

    Result importUri(Uri uri, File userDir) {
        File tmpFile = new File(ctx.getCacheDir(), "vk_driver_import.tmp");
        File stageDir = new File(ctx.getFilesDir(), "drivers_staging");
        try {
            String displayName = queryDisplayName(ctx.getContentResolver(), uri);
            if (displayName == null || displayName.trim().isEmpty()) displayName = "driver.so";
            displayName = sanitizeFileName(displayName);
            long copied = 0; byte[] head = new byte[4]; int headLen = 0;
            try (InputStream in = ctx.getContentResolver().openInputStream(uri);
                 FileOutputStream out = new FileOutputStream(tmpFile)) {
                if (in == null) return new Result(false, "", "", S.f(R.string.drv_err_read, "null stream"));
                byte[] buf = new byte[32768]; int n;
                while ((n = in.read(buf)) > 0) {
                    if (headLen < 4) { int take = Math.min(4 - headLen, n); System.arraycopy(buf, 0, head, headLen, take); headLen += take; }
                    copied += n;
                    if (copied > MAX_IMPORT_BYTES) return new Result(false, "", "", S.t(R.string.drv_err_too_large));
                    out.write(buf, 0, n);
                }
            }
            if (headLen < 4) return new Result(false, "", "", S.t(R.string.drv_err_invalid));
            deleteRecursive(stageDir);
            if (!stageDir.mkdirs()) return new Result(false, "", "", S.f(R.string.drv_err_read, "mkdir staging"));

            String driverName, targetRelPath;
            boolean isZip = (head[0] == 'P' && head[1] == 'K' && head[2] == 3 && head[3] == 4);
            boolean isElf = (head[0] == 0x7f && head[1] == 'E' && head[2] == 'L' && head[3] == 'F');
            if (isZip) {
                ExtractedPackage pkg = extractDriverZip(tmpFile, stageDir, displayName);
                if (!pkg.ok) return new Result(false, "", "", pkg.error);
                driverName = pkg.driverName; targetRelPath = pkg.targetRelPath;
            } else if (isElf) {
                String elfErr = validateElfFile(tmpFile);
                if (elfErr != null) return new Result(false, "", "", elfErr);
                String soName = displayName.toLowerCase(Locale.ROOT).endsWith(".so") ? displayName : (displayName + ".so");
                File outFile = new File(stageDir, soName);
                copyFile(tmpFile, outFile); outFile.setReadable(true, false);
                targetRelPath = soName; driverName = stripExt(soName);
            } else {
                return new Result(false, "", "", S.t(R.string.drv_err_invalid));
            }

            File root = driversRootDir(); root.mkdirs();
            File dstDir = customDriversDir();
            deleteRecursive(dstDir);
            if (!stageDir.renameTo(dstDir)) { copyDirRecursive(stageDir, dstDir); deleteRecursive(stageDir); }
            File finalTarget = new File(dstDir, targetRelPath);
            String finalDir = finalTarget.getParentFile() != null ? finalTarget.getParentFile().getAbsolutePath() : dstDir.getAbsolutePath();
            String finalLib = finalTarget.getName();

            prefs.edit()
                    .putString(PREF_NAME, driverName)
                    .putString(PREF_DIR, finalDir)
                    .putString(PREF_LIB, finalLib)
                    .putString(PREF_DRIVER, "custom")
                    .apply();
            clearBootPendingMarker(userDir);
            return new Result(true, driverName, finalTarget.getAbsolutePath(), S.f(R.string.drv_imported, driverName));
        } catch (Exception e) {
            return new Result(false, "", "", S.f(R.string.drv_err_read, String.valueOf(e.getMessage())));
        } finally {
            if (tmpFile.exists()) tmpFile.delete();
            if (stageDir.exists()) deleteRecursive(stageDir);
        }
    }

    private static final class ExtractedPackage {
        boolean ok; String error, driverName, driverVersion, description, version, targetRelPath;
    }

    private ExtractedPackage extractDriverZip(File zipFile, File stageDir, String fallbackName) throws Exception {
        ExtractedPackage out = new ExtractedPackage();
        String metaName = null, metaLib = null, metaVer = null, metaDesc = null;
        int metaMinApi = 0;
        List<String> extractedSos = new ArrayList<>();
        String stageCanon = stageDir.getCanonicalPath() + File.separator;

        try (ZipInputStream zis = new ZipInputStream(new FileInputStream(zipFile))) {
            ZipEntry e; byte[] buf = new byte[32768];
            while ((e = zis.getNextEntry()) != null) {
                if (e.isDirectory()) continue;
                String rawName = e.getName().replace('\\', '/');
                while (rawName.startsWith("/")) rawName = rawName.substring(1);
                if (rawName.isEmpty() || rawName.contains("..")) continue;
                String base = rawName.contains("/") ? rawName.substring(rawName.lastIndexOf('/') + 1) : rawName;
                String low = rawName.toLowerCase(Locale.ROOT), lowBase = base.toLowerCase(Locale.ROOT);
                boolean isMeta = lowBase.equals("meta.json");
                boolean isSo = lowBase.endsWith(".so");
                boolean isNotice = lowBase.equals("notice") || lowBase.startsWith("license")
                        || low.startsWith("licenses/") || low.contains("/licenses/");
                if (!isMeta && !isSo && !isNotice) continue;

                File outFile = new File(stageDir, rawName);
                if (!outFile.getCanonicalPath().startsWith(stageCanon)) continue;
                if (outFile.getParentFile() != null) outFile.getParentFile().mkdirs();

                ByteArrayOutputStream metaBuf = isMeta ? new ByteArrayOutputStream() : null;
                try (FileOutputStream fos = new FileOutputStream(outFile)) {
                    int n; long entryBytes = 0;
                    while ((n = zis.read(buf)) > 0) {
                        entryBytes += n;
                        if (entryBytes > MAX_IMPORT_BYTES) { out.error = S.t(R.string.drv_err_too_large); return out; }
                        fos.write(buf, 0, n);
                        if (metaBuf != null && metaBuf.size() < 65536) metaBuf.write(buf, 0, n);
                    }
                }
                outFile.setReadable(true, false);
                if (isMeta && metaBuf != null) {
                    try {
                        JSONObject j = new JSONObject(new String(metaBuf.toByteArray(), StandardCharsets.UTF_8));
                        if (j.has("name")) metaName = j.optString("name", "").trim();
                        if (j.has("libraryName")) metaLib = j.optString("libraryName", "").trim();
                        if (j.has("driverVersion")) metaVer = j.optString("driverVersion", "").trim();
                        if (j.has("description")) metaDesc = j.optString("description", "").trim();
                        if (j.has("minApi")) metaMinApi = j.optInt("minApi", 0);
                    } catch (Exception ignored) { }
                } else if (isSo) {
                    extractedSos.add(rawName);
                }
            }
        }
        if (metaMinApi > 0 && Build.VERSION.SDK_INT < metaMinApi) {
            out.error = S.f(R.string.drv_err_min_api, metaMinApi, Build.VERSION.SDK_INT); return out;
        }
        if (extractedSos.isEmpty()) { out.error = S.t(R.string.drv_err_no_so); return out; }
        String targetRel = pickTargetSo(extractedSos, metaLib);
        if (targetRel == null) { out.error = S.f(R.string.drv_err_missing_lib, metaLib != null ? metaLib : "*.so"); return out; }
        String elfErr = validateElfFile(new File(stageDir, targetRel));
        if (elfErr != null) { out.error = elfErr; return out; }

        out.ok = true; out.targetRelPath = targetRel;
        out.driverName = (metaName != null && !metaName.isEmpty()) ? metaName : stripExt(fallbackName);
        out.driverVersion = metaVer;
        out.description = (metaDesc != null && !metaDesc.isEmpty()) ? metaDesc : metaVer;
        out.version = extractVersionFromName(out.driverName);
        return out;
    }

    private String validateElfFile(File f) {
        long pageSize = 4096L;
        try { long ps = Os.sysconf(OsConstants._SC_PAGESIZE); if (ps > 0) pageSize = ps; } catch (Throwable ignored) { }
        try (RandomAccessFile raf = new RandomAccessFile(f, "r")) {
            byte[] eh = new byte[64];
            if (raf.read(eh) < 64) return S.t(R.string.drv_err_not_arm64);
            if (eh[0] != 0x7f || eh[1] != 'E' || eh[2] != 'L' || eh[3] != 'F') return S.t(R.string.drv_err_not_arm64);
            if (eh[4] != 2 || eh[5] != 1 || u16(eh, 18) != 183) return S.t(R.string.drv_err_not_arm64);
            long phoff = u64(eh, 32); int phentsize = u16(eh, 54); int phnum = u16(eh, 56);
            if (phentsize < 56 || phnum <= 0 || phnum > 1024) return S.t(R.string.drv_err_not_arm64);
            byte[] ph = new byte[56]; long minAlign = Long.MAX_VALUE; boolean hasLoad = false;
            for (int i = 0; i < phnum; i++) {
                raf.seek(phoff + (long) i * phentsize);
                if (raf.read(ph) < 56) break;
                if ((int) u32(ph, 0) == 1) { hasLoad = true; long pa = u64(ph, 48); if (pa < minAlign) minAlign = pa; }
            }
            if (!hasLoad) return S.t(R.string.drv_err_not_arm64);
            if (minAlign < pageSize) {
                return S.f(R.string.drv_err_page_size, (int) Math.max(1L, minAlign / 1024L), (int) (pageSize / 1024L));
            }
            return null;
        } catch (Exception e) { return S.t(R.string.drv_err_not_arm64); }
    }

    private static int u16(byte[] b, int o) { return (b[o] & 0xff) | ((b[o + 1] & 0xff) << 8); }
    private static long u32(byte[] b, int o) {
        return (b[o] & 0xffL) | ((b[o + 1] & 0xffL) << 8) | ((b[o + 2] & 0xffL) << 16) | ((b[o + 3] & 0xffL) << 24);
    }
    private static long u64(byte[] b, int o) { return u32(b, o) | (u32(b, o + 4) << 32); }

    private static HttpURLConnection openFollowingRedirects(String urlStr, int timeoutMs) throws Exception {
        String cur = urlStr;
        for (int hops = 0; hops < 6; hops++) {
            HttpURLConnection c = (HttpURLConnection) new URL(cur).openConnection();
            c.setConnectTimeout(timeoutMs); c.setReadTimeout(timeoutMs); c.setInstanceFollowRedirects(false);
            c.setRequestProperty("User-Agent", "BFBC2RecompAndroid/0.1");
            c.setRequestProperty("Accept", "application/vnd.github+json, application/octet-stream, */*");
            int code = c.getResponseCode();
            if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                String loc = c.getHeaderField("Location"); c.disconnect();
                if (loc == null || loc.isEmpty()) throw new java.io.IOException("empty redirect");
                cur = new URL(new URL(cur), loc).toString(); continue;
            }
            if (code < 200 || code >= 300) { c.disconnect(); throw new java.io.IOException("HTTP " + code); }
            return c;
        }
        throw new java.io.IOException("too many redirects");
    }

    private static String httpGetText(String urlStr, int timeoutMs) throws Exception {
        HttpURLConnection c = openFollowingRedirects(urlStr, timeoutMs);
        try (InputStream in = c.getInputStream()) {
            ByteArrayOutputStream baos = new ByteArrayOutputStream();
            byte[] buf = new byte[8192]; int n;
            while ((n = in.read(buf)) > 0 && baos.size() < 512 * 1024) baos.write(buf, 0, n);
            return new String(baos.toByteArray(), StandardCharsets.UTF_8);
        } finally { c.disconnect(); }
    }

    private String httpDownloadFile(String urlStr, File dst, String displayName, ProgressCallback cb) throws Exception {
        HttpURLConnection c = openFollowingRedirects(urlStr, 25000);
        try (InputStream in = c.getInputStream(); FileOutputStream out = new FileOutputStream(dst)) {
            long total = c.getContentLengthLong(), done = 0; int lastPct = -1;
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            byte[] buf = new byte[32768]; int n;
            while ((n = in.read(buf)) > 0) {
                done += n;
                if (done > MAX_IMPORT_BYTES) throw new java.io.IOException(S.t(R.string.drv_err_too_large));
                md.update(buf, 0, n); out.write(buf, 0, n);
                if (cb != null && total > 0) {
                    int pct = (int) Math.min(94L, (done * 94L) / total);
                    if (pct != lastPct) { lastPct = pct; cb.onProgress(S.f(R.string.drv_downloading_progress, displayName, pct), pct); }
                }
            }
            StringBuilder hex = new StringBuilder(64);
            for (byte b : md.digest()) hex.append(String.format(Locale.ROOT, "%02x", b & 0xff));
            return hex.toString();
        } finally { c.disconnect(); }
    }

    private static String parseSha256Token(String text) {
        if (text == null) return null;
        for (String t : text.trim().split("\\s+")) {
            if (t.length() == 64 && t.matches("[0-9a-fA-F]{64}")) return t.toLowerCase(Locale.ROOT);
        }
        return null;
    }
    private static String extractVersionFromName(String s) {
        if (s == null) return "";
        java.util.regex.Matcher m = java.util.regex.Pattern.compile("v\\d+(?:\\.\\d+)+").matcher(s);
        return m.find() ? m.group() : "";
    }
    private static String sanitizeDirToken(String s) {
        if (s == null) return "latest";
        String clean = s.replaceAll("[^A-Za-z0-9._\\-]", "").trim();
        return clean.isEmpty() ? "latest" : clean;
    }
    private static String pickTargetSo(List<String> extractedSos, String metaLib) {
        if (metaLib != null && !metaLib.isEmpty()) {
            String wanted = metaLib.replace('\\', '/');
            for (String s : extractedSos) if (s.equals(wanted)) return s;
            String wb = wanted.contains("/") ? wanted.substring(wanted.lastIndexOf('/') + 1) : wanted;
            for (String s : extractedSos) {
                String base = s.contains("/") ? s.substring(s.lastIndexOf('/') + 1) : s;
                if (base.equals(wb)) return s;
            }
            return null;
        }
        for (String s : extractedSos) {
            String base = (s.contains("/") ? s.substring(s.lastIndexOf('/') + 1) : s).toLowerCase(Locale.ROOT);
            if (base.startsWith("vulkan.") || base.startsWith("libvulkan")) return s;
        }
        return extractedSos.get(0);
    }
    private static String queryDisplayName(ContentResolver cr, Uri uri) {
        try (Cursor c = cr.query(uri, new String[] { OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) return c.getString(0);
        } catch (Exception ignored) { }
        String seg = uri.getLastPathSegment();
        return (seg != null && seg.contains("/")) ? seg.substring(seg.lastIndexOf('/') + 1) : seg;
    }
    private static String sanitizeFileName(String s) {
        String clean = s.replace('\\', '/');
        if (clean.contains("/")) clean = clean.substring(clean.lastIndexOf('/') + 1);
        clean = clean.replaceAll("[^A-Za-z0-9._\\- ]", "_").trim();
        return clean.isEmpty() ? "custom_vulkan.so" : clean;
    }
    private static String stripExt(String s) { int dot = s.lastIndexOf('.'); return dot > 0 ? s.substring(0, dot) : s; }
    private static void copyFile(File src, File dst) throws Exception {
        try (FileInputStream in = new FileInputStream(src); FileOutputStream out = new FileOutputStream(dst)) {
            byte[] buf = new byte[32768]; int n; while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        }
    }
    private static void copyDirRecursive(File src, File dst) throws Exception {
        if (src.isDirectory()) {
            dst.mkdirs(); File[] ch = src.listFiles();
            if (ch != null) for (File c : ch) copyDirRecursive(c, new File(dst, c.getName()));
        } else copyFile(src, dst);
    }
    private static void deleteRecursive(File f) {
        if (f == null || !f.exists()) return;
        if (f.isDirectory()) { File[] ch = f.listFiles(); if (ch != null) for (File c : ch) deleteRecursive(c); }
        f.delete();
    }
}
