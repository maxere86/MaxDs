plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.plugin.compose")
}

val repo = rootDir.parentFile
val melonds = File(repo, "build/android/melonds")
val rcheevos = File(repo, "build/android/rcheevos")

android {
    namespace = "io.github.maxere86.larpds"
    compileSdk { version = release(37) { minorApiLevel = 1 } }
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "io.github.maxere86.larpds"
        minSdk = 26 // Android 8
        targetSdk = 36
        versionCode = 9
        versionName = "0.7.0"
        // Solo para probar el aviso de versión nueva: -Pfingir=0.7.1
        project.findProperty("fingir")?.let { versionName = it.toString(); versionCode = 99 }
        ndk {
            // Los móviles son arm64. El x86_64 es solo para probar en el Android simulado del PC:
            //   gradlew assembleRelease -Ppruebas
            abiFilters += if (project.hasProperty("pruebas")) listOf("x86_64") else listOf("arm64-v8a")
        }
        // Solo en la versión de pruebas: un servidor de logros simulado en el PC.
        buildConfigField("String", "SERVIDOR_LOGROS", if (project.hasProperty("pruebas")) "\"http://10.0.2.2:8777\"" else "\"\"")
        // Lista de salas públicas de 3DS (de terceros). -Plista=http://10.0.2.2:puerto para probar con una del PC.
        buildConfigField("String", "LISTA_SALAS", "\"${project.findProperty("lista") ?: "http://88.198.47.46:5000"}\"")
        // Dónde mirar si hay una versión nueva. -Pnovedades=http://10.0.2.2:puerto para probar con una del PC.
        buildConfigField("String", "NOVEDADES", "\"${project.findProperty("novedades") ?: "https://api.github.com/repos/maxere86/MaxDs"}\"")
        externalNativeBuild { cmake { arguments += listOf("-DANDROID_STL=c++_static") } }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.31.6"
            buildStagingDirectory = File(repo, "build/android/cxx")
        }
    }

    // Los motores van comprimidos: el APK pasa de 46 a unos 15 MB, y así se puede enviar por chat.
    packaging { jniLibs { useLegacyPackaging = true } }

    // El motor de 3DS (Azahar) se compila aparte: scripts/build_azahar.ps1 -Android
    sourceSets["main"].jniLibs.srcDir(File(repo, "build/android/azahar"))

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
            signingConfig = signingConfigs.getByName("debug") // la firma de pruebas de este PC
        }
    }
    buildFeatures { compose = true; buildConfig = true }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

dependencies {
    implementation(platform("androidx.compose:compose-bom:2026.12.00"))
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.ui:ui")
    implementation("androidx.activity:activity-compose:1.13.1")
}

// melonDS 1.1, igual que en Windows, y rcheevos (logros): se descargan la primera vez.
val descargarMotores by tasks.registering {
    val parche = File(rootDir, "melonds-gles.patch")
    doLast {
        fun git(vararg a: String) {
            val p = ProcessBuilder("git", *a).redirectErrorStream(true).start()
            val salida = p.inputStream.bufferedReader().readText()
            if (p.waitFor() != 0) throw GradleException("git ${a.joinToString(" ")}: $salida")
        }
        if (!File(melonds, "src/NDS.cpp").exists())
            git("clone", "--quiet", "--depth", "1", "--branch", "1.1", "https://github.com/melonDS-emu/melonDS.git", melonds.path)
        // El parche pasa el renderizador OpenGL a OpenGL ES (hecho por melonDS Android, GPLv3).
        if ("glClearDepthf" !in File(melonds, "src/GPU3D_OpenGL.cpp").readText())
            git("-C", melonds.path, "apply", "--ignore-whitespace", parche.path)
        if (!File(rcheevos, "include/rc_client.h").exists())
            git("clone", "--quiet", "--depth", "1", "--branch", "v12.2.0", "https://github.com/RetroAchievements/rcheevos.git", rcheevos.path)
    }
}
tasks.configureEach { if (name.startsWith("configureCMake")) dependsOn(descargarMotores) }
