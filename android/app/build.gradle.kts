plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.plugin.compose")
}

// One version for all three apps. Read through `providers`, or the configuration cache does not see
// that it changed and builds the old one again.
val (name, build) =
    providers
        .environmentVariable("SHLORP_VERSION")
        .orElse(providers.fileContents(layout.projectDirectory.file("../../VERSION")).asText)
        .get()
        .trim()
        .split(" ")

// Our own key, only on the Mac that makes the releases. Anywhere else the debug key does, for
// trying things out.
val keys = File(System.getProperty("user.home"), ".shlorp-release")

android {
    namespace = "app.shlorp"
    compileSdk = 36
    defaultConfig {
        applicationId = "app.shlorp"
        minSdk = 29
        targetSdk = 36
        versionCode = build.toInt()
        versionName = name
        buildConfigField("boolean", "TRIAL", "false")
        buildConfigField("boolean", "PLAY", "false")
    }
    buildFeatures { buildConfig = true }
    signingConfigs {
        if (keys.resolve("android-play.jks").exists())
            create("own") {
                storeFile = keys.resolve("android-play.jks")
                keyAlias = "shlorp"
                storePassword = keys.resolve("password").readText()
                keyPassword = storePassword
            }
    }
    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "small.pro")
            signingConfig = signingConfigs.findByName("own") ?: signingConfigs.getByName("debug")
        }
        // For Google Play, which does the updates itself and forbids an app to do them: without the
        // permissions for that (src/play). `bundlePlay` makes the file to upload.
        create("play") {
            initWith(getByName("release"))
            buildConfigField("boolean", "PLAY", "true")
        }
        // The same code as release, next to the real app, driven by test/drive.ts. It never touches
        // the phone's clipboard.
        create("trial") {
            initWith(getByName("release"))
            applicationIdSuffix = ".trial"
            buildConfigField("boolean", "TRIAL", "true")
        }
    }
    // Lint looks once, in the tests, and not again for every kind of build: it took a third of the time.
    lint { checkReleaseBuilds = false }
    androidResources { localeFilters += "en" } // the app is in English, so the libraries can be too
    packaging {
        resources.excludes +=
            listOf(
                "META-INF/**",
                "kotlin/**",
                "**/*.kotlin_builtins",
                "DebugProbesKt.bin",
                "kotlin-tooling-metadata.json",
            )
    }
    dependenciesInfo { includeInApk = false }
}

dependencies {
    implementation(platform("androidx.compose:compose-bom:2026.02.00"))
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.activity:activity-compose:1.12.2")
    // tells that a text message with a login code came, without a permission to read them
    implementation("com.google.android.gms:play-services-auth-api-phone:18.3.1")
    // it brings one from 2019 that is too old for the rest
    constraints { implementation("androidx.fragment:fragment:1.8.9") }
    testImplementation("junit:junit:4.13.2")
}
