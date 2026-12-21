plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// Play Store signing details come from GitHub secrets (never stored in the repo)
val ksPath: String? = System.getenv("ANU_KEYSTORE_FILE")

android {
    namespace = "com.anu.notify"
    compileSdk = 36

    defaultConfig {
        applicationId = "com.anu.app"
        minSdk = 26
        targetSdk = 36
        versionCode = 3
        versionName = "2.1"
    }

    signingConfigs {
        // Fixed key so test (sideload) builds can be installed over each other
        getByName("debug") {
            storeFile = file("debug.keystore")
            storePassword = "android"
            keyAlias = "androiddebugkey"
            keyPassword = "android"
        }
        // Upload key for Google Play (only when the secrets exist)
        if (ksPath != null && file(ksPath).exists()) {
            create("release") {
                storeFile = file(ksPath)
                storePassword = System.getenv("ANU_KEYSTORE_PASSWORD")
                keyAlias = System.getenv("ANU_KEY_ALIAS")
                keyPassword = System.getenv("ANU_KEY_PASSWORD")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.findByName("release")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
}
