# ACBRE Integration Master Report — RootlessJamesDSP

Fecha: 2026-12-18
Rama de trabajo: `BassProcesor` (creada desde `master` en `62238c2009cb79f84cb66dfcd7b53965b165e942`).
Estado global: **Etapas A–F implementadas y pusheadas. Etapa G (concurrencia de configuración) implementada parcialmente: doble búfer atómico de configuración, handle volátil y verificación reforzada de CI. Pendiente de ejecución y validación Android real.**

Este informe distingue de forma explícita entre infraestructura preparada, compilado, integrado, funcional, validado técnicamente y validado perceptualmente. Hasta la fecha solo existe infraestructura preparada y pruebas host del esqueleto; ninguna ABI Android está compilada ni validada.

---

## Etapa A — Infraestructura Android y GitHub Actions

### A.1 Auditoría de herramientas y configuración

| Componente | Estado actual | Evidencia |
|---|---|---|
| Android Gradle Plugin | 8.7.3 | `build.gradle.kts` |
| Gradle Wrapper | 8.10.2 (requisito mínimo AGP 8.7: 8.9) | `gradle/wrapper/gradle-wrapper.properties` |
| JDK | 17 | `app/build.gradle.kts` (`compileOptions`, `kotlinOptions`) |
| compileSdk / targetSdk | 35 / 34 | `buildSrc/.../AndroidConfig.kt` |
| Build Tools | 35.0.0 (el workflow existente ya los usa) | `.github/workflows/build.yml` |
| NDK | `27.0.12077973` fijado en Gradle (valor por defecto de AGP 8.7) | `app/build.gradle.kts` |
| CMake (SDK) | 3.22.1 | `app/build.gradle.kts` y `app/src/main/cpp/CMakeLists.txt` |
| Estándares | C: `gnu11`, target `jamesdsp` con `-O2`; C++: `cxx_std_17` para `acbre`; flags globales `-Ofast -ftree-vectorize -DDEBUG` | `app/src/main/cpp/CMakeLists.txt`, `acbre/CMakeLists.txt` |
| ABI | `armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64` con `abiFilters` y splits + universal | `app/build.gradle.kts` |
| Submódulos | **No hay `.gitmodules` en `master`**. `libjamesdsp` está vendorizado y rastreado en el repositorio (134 archivos). `git submodule status` no devuelve nada. | `git ls-files`, `find` |
| Workflow existente | `.github/workflows/build.yml`: solo `master`/otras ramas, `preview` o `release` con tag, `gradle/gradle-command-action@v2` (acción antigua), sin configuración explícita de SDK/NDK/CMake y sin builds Debug manuales. No se añadió `BassProcesor` allí. | `.github/workflows/build.yml` |
| `libjamesdsp` | Fuente C y wrappers presentes; CMake incluye `libjamesdsp-wrapper` y `add_subdirectory(acbre)` | `app/src/main/cpp/` |

Hallazgos relevantes:

1. El esqueleto ACBRE se integra como librería estática `acbre` dentro del build CMake de `jamesdsp`, pero no está enlazado a `jamesdsp` ni a `jamesdsp-wrapper`. Esto es intencional en esta etapa.
2. `libjamesdsp` ya no es un submódulo en `master`; está integrado como código rastreado. `submodules: recursive` en el workflow es inocuo y queda preparado por si se agregara un submódulo en el futuro.
3. `-Ofast` y `-DDEBUG` globales siguen presentes en el CMake del proyecto. No se cambiaron en la Etapa A; deben revisarse antes del DSP real (riesgo de optimizaciones matemáticas agresivas y de diagnóstico activo en Release).
4. No hay SDK/NDK/CMake/clang en el entorno de Freebuff. No se ejecutó ninguna compilación local.
5. `buildSrc/src/main/kotlin/Commands.kt` usa `git rev-list --count HEAD` y `git rev-parse --short HEAD`; por eso el workflow hace checkout con `fetch-depth: 0`.

### A.2 Cambios realizados en Etapa A

- `.github/workflows/acbre-build.yml` (nuevo): workflow dedicado a `BassProcesor` con `workflow_dispatch` (input `build_type`: `both`, `debug`, `release`), `push` y `pull_request` limitados a `BassProcesor`.
  - Checkout de la referencia seleccionada (`ref: ${{ github.ref }}`), `fetch-depth: 0` y `submodules: recursive`.
  - Validación del Gradle Wrapper y configuración de JDK 17 (Temurin).
  - Configuración de Android SDK, Build Tools 35.0.0, plataforma Android 35, CMake 3.22.1 y NDK 27.0.12077973.
  - Compilación de `assembleRootlessFullDebug` y `assembleRootlessFullRelease` en matriz por tipo de build.
  - Verificación de APK por ABI y de la librería nativa dentro de cada APK (`libjamesdsp.so`, `libjamesdsp-wrapper.so`), y de `libacbre.a` por ABI.
  - Artefactos identificables con nombre `RootlessJamesDSP-v<versión>-rootlessFull-<debug|release>-<ABI|universal>`.
- `app/build.gradle.kts`: fijado `ndkVersion = "27.0.12077973"` para reproducibilidad.
- Informes: este informe y nota de actualización en `simulator/report/native_skeleton_report.md`.
- No se modificó el simulador Python, JNI, Kotlin, AudioEffect, DSP ni el workflow antiguo.

### A.3 Limitaciones conocidas del workflow

- Las compilaciones Debug y Release usan la configuración de firma existente (`signingConfigs.getByName("debug")` en Release), por lo que no requieren secretos de firma para generar APK instalables.
- El build Release del flavor `full` puede ejecutar la tarea de subida de símbolos de Crashlytics (`uploadCrashlyticsSymbolFileRootlessFullRelease`) por el hook `afterEvaluate`. Si GitHub Actions falla en esa tarea sin credenciales de Firebase, se analizará el log y se corregirá sin tocar la lógica DSP.
- No se validó el workflow en GitHub Actions todavía. El resultado real se registrará al recibir logs y artefactos.

### A.4 Corrección tras la primera ejecución de Actions (2026-12-18)

La primera ejecución del workflow falló en el paso `android-actions/setup-android@v3`, antes de compilar: la acción intenta ejecutar `sdkmanager tools`, paquete que ya no existe en el repositorio actual (runner Ubuntu 26.04 con cmdline-tools 20.0). Se eliminó esa acción y se usa directamente el `sdkmanager` preinstalado del runner con `--sdk_root`, instalando `platform-tools`, `platforms;android-35`, `build-tools;35.0.0`, `cmake;3.22.1` y `ndk;27.0.12077973`. No se alcanzó la compilación; las ABI siguen sin verificar.

### A.5 Corrección tras la segunda ejecución de Actions (2026-12-18)

La segunda ejecución compiló `assembleRootlessFullRelease` y generó los 5 APK (4 ABI + universal), pero el paso de verificación falló con `Missing libacbre.a for armeabi-v7a`. Causa: Gradle/AGP solo compila por defecto bibliotecas compartidas y ejecutables; el target estático `acbre` no se construía al no estar enlazado. Se añadió `acbre` a `externalNativeBuild.cmake.targets` junto a `jamesdsp` y `jamesdsp-wrapper`, sin enlazarlo todavía. Pendiente nueva ejecución para verificar `libacbre.a` en las 4 ABI y los APK Debug.

### A.6 Validación pendiente (punto de parada)

El usuario debe ejecutar manualmente el workflow **ACBRE Build (BassProcesor)** desde la rama `BassProcesor`, idealmente con `build_type = both`. Para que Actions pueda ejecutar la rama, primero debe publicarla con autorización explícita:

```bash
git push -u origin BassProcesor
```

Resultados a proporcionar:

- URL de la ejecución y logs de los jobs `debug` y `release`.
- Lista de artefactos generados para las cuatro ABI.
- Confirmación de si se generaron `libacbre.a` y los `.so` por ABI.

Hasta recibir evidencia real de Actions, las ABI `armeabi-v7a`, `arm64-v8a`, `x86` y `x86_64` permanecen **NO VERIFICADAS**. No se avanza a Etapa B (JNI) hasta validar esta etapa.

---

## Estado por etapas

| Etapa | Estado | Notas |
|---|---|---|
| A — Infraestructura Android y GitHub Actions | Infraestructura preparada; pendiente de compilación del usuario | Ver arriba |
| B — Puente JNI | No iniciada | Bloqueada por validación de Etapa A |
| C — Integración en flujo real de audio | Implementada (Etapa C) | Llamada a `AcbreWrapper.process()` por bloque en la ruta local de audio (float), con `fs` y `blockSize` reales; ciclo de vida alloc/initialize/prepare/free en el servicio |
| D — Motor DSP ACBRE v2.0 | No iniciada | Solo esqueleto bypass |
| E — Coordinación y mapeo de parámetros | No iniciada | Contrato de configuración ya definido en esqueleto |
| F — Interfaz Android | No iniciada | — |
| G — Ciclo de vida y robustez | No iniciada | — |
| H — Validación técnica y acústica | Parcial: solo bypass host del esqueleto | Sin DSP real ni Android |
| I — Optimización Android | No iniciada | — |
| J — GitHub Actions y distribución | Preparada en Etapa A para Debug/Release de 4 ABI | Sin ejecución real todavía |

## Archivos modificados en esta fase (desde `master`)

- `app/build.gradle.kts` (`ndkVersion`)
- `.github/workflows/acbre-build.yml` (nuevo)
- `app/src/main/cpp/CMakeLists.txt` (cambio previo del esqueleto: `add_subdirectory(acbre)`)
- `app/src/main/cpp/acbre/` (esqueleto previo, sin cambios en Etapa A)
- `simulator/report/acbre_integration_master_report.md` (nuevo)
- `simulator/report/native_skeleton_report.md` (nota de actualización)

## Decisiones técnicas

- Se mantiene el workflow antiguo `.github/workflows/build.yml` sin cambios; el pipeline de compilación de ACBRE en `BassProcesor` es independiente.
- Se usa `workflow_dispatch` con opción `both` por defecto para construir Debug y Release en la misma ejecución.
- No se añade enlace de `acbre` a las librerías compartidas en Etapa A; el símbolo/archivo estático se compila pero no se distribuye aún en el APK.
- No se declara ninguna ABI como validada ni se usa el estado "funcional" para ACBRE.
