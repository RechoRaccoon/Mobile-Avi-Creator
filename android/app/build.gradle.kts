import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// CI passes the build number so every build installs over the last one.
val buildNumber = (System.getenv("BUILD_NUMBER") ?: "1").toInt()

android {
    namespace = "com.rechoraccoon.avicreator"
    compileSdk = 35

    defaultConfig {
        applicationId = "RechoRaccoon.MobileAviCreatorAlpha"
        minSdk = 29
        targetSdk = 35
        versionCode = buildNumber
        versionName = "1.0.$buildNumber"
    }

    // The app itself is web/, packed as assets.
    sourceSets["main"].assets.srcDir("../../web")

    // The key lives in the repo, so every build is signed the same way and installs over the last one.
    val alpha = Properties().apply { rootProject.file("signing/alpha.properties").inputStream().use { load(it) } }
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
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("release")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
}
