import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// CI passes the build number so every release installs over the last one.
val buildNumber = (System.getenv("BUILD_NUMBER") ?: "1").toInt()

android {
    namespace = "com.rechoraccoon.avicreator"
    compileSdk = 35

    defaultConfig {
        applicationId = "RechoRaccoon.MobileAviCreatorAlpha"
        minSdk = 24
        targetSdk = 35
        versionCode = buildNumber
        versionName = "0.1.$buildNumber"
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a") }
    }

    // The alpha key lives in the repo, so every build is signed the same way and installs over the last one.
    val alpha = Properties().apply {
        rootProject.file("signing/alpha.properties").inputStream().use { load(it) }
    }
    signingConfigs {
        create("release") {
            storeFile = rootProject.file("signing/" + alpha.getProperty("storeFile"))
            storePassword = alpha.getProperty("storePassword")
            keyAlias = alpha.getProperty("keyAlias")
            keyPassword = alpha.getProperty("keyPassword")
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            signingConfig = signingConfigs.getByName("release")
        }
    }

    externalNativeBuild {
        cmake { path = file("src/main/cpp/CMakeLists.txt") }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }

    packaging { jniLibs { useLegacyPackaging = false } }
}
