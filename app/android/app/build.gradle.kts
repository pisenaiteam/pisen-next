import java.util.Properties

plugins {
    id("com.android.application")
    // Flutter 的插件必须放在安卓和 Kotlin 的后面。
    id("dev.flutter.flutter-gradle-plugin")
}

// 正式签名写在 android/key.properties（storeFile、storePassword、keyAlias、keyPassword），不进仓库。
// 没有这个文件，release 出来的是未签名包，不拿调试签名冒充。
val signing = Properties().apply {
    rootProject.file("key.properties").takeIf { it.exists() }?.inputStream()?.use { load(it) }
}

android {
    namespace = "com.pisen.next"
    compileSdk = flutter.compileSdkVersion
    ndkVersion = flutter.ndkVersion

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    defaultConfig {
        applicationId = "com.pisen.next"
        minSdk = 29
        targetSdk = flutter.targetSdkVersion
        versionCode = flutter.versionCode
        versionName = flutter.versionName
        manifestPlaceholders["appName"] = "PISEN Next"
    }

    signingConfigs {
        if (!signing.isEmpty) {
            create("release") {
                storeFile = file(signing.getProperty("storeFile"))
                storePassword = signing.getProperty("storePassword")
                keyAlias = signing.getProperty("keyAlias")
                keyPassword = signing.getProperty("keyPassword")
            }
        }
    }

    buildTypes {
        // 开发版和正式版能同时装在一台手机上。
        for (name in listOf("debug", "profile")) getByName(name) {
            applicationIdSuffix = ".dev"
            manifestPlaceholders["appName"] = "PISEN 开发版"
        }
        getByName("release") { signingConfig = signingConfigs.findByName("release") }
    }
}

kotlin {
    compilerOptions {
        jvmTarget = org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17
    }
}

flutter {
    source = "../.."
}

dependencies {
    // 认二维码用，安卓系统自己不带。Apache-2.0，没有别的依赖。
    implementation("com.google.zxing:core:3.5.4")
}
