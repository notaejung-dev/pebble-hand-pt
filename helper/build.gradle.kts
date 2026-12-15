// 폰 도우미 앱(Hand PT 도우미) 빌드 설정 — TV 리모컨 도우미와 같은 버전 구성
plugins {
    id("com.android.application")
}

android {
    namespace = "dev.notaejung.handpt"
    compileSdk = 37

    defaultConfig {
        applicationId = "dev.notaejung.handpt"
        minSdk = 28          // 안드로이드 9 이상 (폰을 블루투스 키보드로 쓰는 기능이 9부터 있음)
        targetSdk = 35
        versionCode = 1
        versionName = "0.1"
    }

    // 서명: 길안내 앱과 같은 열쇠(GitHub Secrets)가 있으면 그 열쇠로 → 새 버전을 덮어 설치할 수 있음
    // 열쇠 파일이 없으면 안드로이드 기본 시험용 열쇠로 서명 (빌드마다 달라서 업데이트 때 지우고 다시 설치해야 함)
    val fixedKeystore = file("signing.keystore")
    signingConfigs {
        if (fixedKeystore.exists()) {
            create("fixed") {
                storeFile = fixedKeystore
                storePassword = System.getenv("SIGNING_PASSWORD")
                keyAlias = "navihelper"          // 길안내 앱 열쇠를 그대로 씀
                keyPassword = System.getenv("SIGNING_PASSWORD")
            }
        }
    }
    buildTypes {
        getByName("debug") {
            signingConfigs.findByName("fixed")?.let { signingConfig = it }
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

dependencies {
    // 시계 앱과 주고받기 (Pebble 앱 ↔ 이 앱): PebbleKit Android 2
    implementation("io.rebble.pebblekit2:client:1.3.2")
    // 기록 CSV 파일 공유(FileProvider) — PebbleKit2가 쓰는 것과 같은 버전
    implementation("androidx.core:core:1.17.0")
    // 키 표·기록 변환 자동 검사용
    testImplementation("junit:junit:4.13.2")
}

// 코틀린 컴파일 대상: 자바 17
kotlin {
    compilerOptions {
        jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17)
    }
}
