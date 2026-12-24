pluginManagement { repositories { google(); mavenCentral(); gradlePluginPortal() } }
dependencyResolutionManagement { repositories { google(); mavenCentral() } }
rootProject.name = "larpds-android"
include(":app")
// Todo lo compilado va a build/android, fuera del código (y fuera de git).
gradle.beforeProject { layout.buildDirectory.set(File(rootDir, "../build/android/gradle/${if (this == rootProject) "raiz" else name}")) }
