plugins { id("com.android.application") }

android {
    namespace = "ch.plum.bfbc2"
    compileSdk = 35
    ndkVersion = "27.3.13750724"
    buildToolsVersion = "35.0.0"
    defaultConfig {
        applicationId = "com.mw3.recomp"
        minSdk = 29
        targetSdk = 35
        versionCode = 2
        versionName = "0.1.1"
        ndk { abiFilters += "arm64-v8a" }
    }
    // 16-KiB uncompressed page-aligned native libs (DD-Turnip-Emu is downloaded on-demand to
    // files/drivers/, never bundled inside jniLibs/).
    packaging {
        jniLibs {
            useLegacyPackaging = false
        }
    }
    buildTypes {
        getByName("debug") { isDebuggable = true; signingConfig = signingConfigs.getByName("fixed") }
    }
    signingConfigs { create("fixed") { storeFile = file("../../debug.keystore"); storePassword = "android"; keyAlias = "androiddebugkey"; keyPassword = "android" } }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}
