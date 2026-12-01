pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

// Single-module Gradle build.
//
// The Android application module *is* the root project of this build: its build script is
// ./build.gradle.kts and its sources live in ./src/main/... (see README.md next to it).
// That is why no ":app" subproject is included here.
rootProject.name = "gameport"
