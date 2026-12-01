plugins {
    id("com.android.application") version "8.2.2"
}

android {
    namespace = "com.gameport"
    compileSdk = 34
    ndkVersion = "26.3.11579264"

    defaultConfig {
        applicationId = "com.gameport"
        minSdk = 21
        targetSdk = 34
        versionCode = 1
        versionName = "0.1.0"

        ndk {
            abiFilters += listOf("arm64-v8a")
        }
        externalNativeBuild {
            cmake {
                arguments += listOf("-DANDROID_STL=c++_static")
                cppFlags += listOf("-std=c++17", "-O2", "-fexceptions", "-frtti")
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
        }
        debug {
            isDebuggable = true
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    packaging {
        jniLibs {
            useLegacyPackaging = false
        }
    }

    androidResources {
        noCompress += listOf("bin", "gao", "gaop", "gaot", "gaol", "gaox", "gaod", "gaoh", "gaos", "pmf", "spk", "lpk", "lspk", "pk", "bao")
    }
}

dependencies {
    implementation("androidx.core:core-ktx:1.12.0")
    implementation("androidx.appcompat:appcompat:1.6.1")

    // androidx.core:core-ktx:1.12.0 still pulls the pre-1.8 kotlin-stdlib-jdk7
    // and kotlin-stdlib-jdk8 artifacts, whose classes were folded into
    // kotlin-stdlib itself in Kotlin 1.8. Leaving them in place makes the
    // runtime classpath contain the same classes twice and the build fails
    // with "Duplicate class kotlin.collections.jdk8.CollectionsJDK8Kt".
    // Bumping the stdlib to 1.8.22 (which is what core-ktx itself resolves
    // to) and constraining the jdk7/jdk8 artifacts to 1.8.22 keeps a single
    // copy of every class.
    implementation("org.jetbrains.kotlin:kotlin-stdlib:1.8.22")
    constraints {
        implementation("org.jetbrains.kotlin:kotlin-stdlib-jdk7:1.8.22")
        implementation("org.jetbrains.kotlin:kotlin-stdlib-jdk8:1.8.22")
    }
}
