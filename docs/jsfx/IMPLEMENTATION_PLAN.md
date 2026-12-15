# JSFX Host — Plan de implementación

Estado actual: **ETAPA 0 completada como documentación**. No se implementa parser,
scheduler, audio ni UI. No se declara compatibilidad JSFX.

## 1. Resumen de etapas

| Etapa | Contenido | Resultado | Riesgo |
| --- | --- | --- | --- |
| 0 | Auditoría, arquitectura, compatibilidad, seguridad, plan y CI en Actions. | Documentación y rama `feat/jsfx-host-foundation`. | Bajo: solo docs y disparador de CI. |
| 1 | Esqueleto compilable de `app/src/main/cpp/jsfx-host/` y target `jsfxhost` en CMake. | Biblioteca vacía enlazada a `jamesdsp`; sin cambios de audio. | Bajo/medio: CMake y enlace. |
| 2 | `JSFXParser`, `JSFXMetadata`, `JSFXSliderManager` en C puro con pruebas unitarias propias. | Parseo de secciones y sliders sin tocar audio. | Medio: gramática JSFX amplia. |
| 3 | `JSFXInstance`, `JSFXRuntime`, `JSFXCompatibility`. | Compilación de scripts simples con EEL2 en hilo de control. | Alto: VM de 64 MiB, funciones nativas ausentes. |
| 4 | `JSFXSectionScheduler`, `JSFXAudioProcessor` y llamada condicional en `jdspController.c`. | Procesamiento de audio opcional tras LiveProg. | Alto: concurrencia y latencia. |
| 5 | JNI aditivo y ajustes mínimos en `JamesDspWrapper.kt` / `JamesDspBaseEngine.kt`. | Carga y control desde Kotlin. | Medio: ciclo de vida del handle. |
| 6 | Interfaz de sliders y editor (fuera de esta rama). | UI de parámetros. | Medio. |

## 2. Archivos afectados por etapa

### ETAPA 0 (esta rama)

- `docs/jsfx/ARCHITECTURE.md`
- `docs/jsfx/EEL2_COMPATIBILITY.md`
- `docs/jsfx/AUDIO_INTEGRATION.md`
- `docs/jsfx/SECURITY.md`
- `docs/jsfx/IMPLEMENTATION_PLAN.md`
- `.github/workflows/build.yml`: añadir la rama `feat/jsfx-host-foundation` a los
  disparadores y ejecutar las pruebas unitarias existentes en Actions.

No se tocan archivos de LiveProg ni del motor EEL2.

### ETAPA 1

- `app/src/main/cpp/jsfx-host/jsfx_host.h`
- `app/src/main/cpp/jsfx-host/jsfx_*.c/.h` (esqueletos con funciones vacías o returns de
  no soportado)
- `app/src/main/cpp/CMakeLists.txt`: `add_library(jsfxhost STATIC ...)`,
  `target_include_directories`, `target_link_libraries(jamesdsp jsfxhost)`.
- Sin inclusión en `jdspController.c` todavía.

### ETAPA 2

- `jsfx_parser.c/.h`: separar cabecera y secciones, sin compilar.
- `jsfx_metadata.c/.h`: `desc:`, `tags:`, `sliderN:...` (compatible con la convención de
  `EelParser.kt`).
- `jsfx_slider_manager.c/.h`: valores, rangos, defaults, cambios pendientes.
- Pruebas C o Kotlin aisladas; no se ejecutan en el hilo de audio.

### ETAPA 3

- `jsfx_compatibility.c/.h`: secciones permitidas y validador de funciones.
- `jsfx_instance.c/.h`: estructura de instancia, VM, handles, punteros de variables.
- `jsfx_runtime.c/.h`: crear, compilar, publicar, reemplazar, destruir.
- Prueba de compilación con un script EEL mínimo (`@init`, `@sample`).
- Límite de instancias y memoria.

### ETAPA 4

- `jsfx_section_scheduler.c/.h`: `@init`, `@slider` (control), `@block`, `@sample`.
- `jsfx_audio_processor.c/.h`: punto de entrada de audio.
- `jdsp_header.h`: campos nuevos en `JamesDSPLib`.
- `jdspController.c`: init/free, sample rate, llamada condicional tras
  `LiveProgProcess()`.
- Sin cambios en `liveprogWrapper.c` ni en la firma de `LiveProgProcess()`.

### ETAPA 5

- `app/src/main/cpp/libjamesdsp-wrapper/JsfxJni.cpp` (nuevo, o funciones nuevas en un
  archivo existente).
- `JamesDspWrapper.kt` y `JamesDspLocalEngine.kt`: métodos nuevos.
- No cambian las firmas JNI existentes.

## 3. Dependencias y orden

```
ETAPA 0 (docs + CI)
   └── ETAPA 1 (esqueleto CMake)
          └── ETAPA 2 (parser/metadatos/sliders)
                 └── ETAPA 3 (instancia/runtime/compatibilidad)
                        └── ETAPA 4 (scheduler/audio/controller)
                               └── ETAPA 5 (JNI/Kotlin)
                                      └── ETAPA 6 (UI)
```

Cada etapa debe compilar el APK Rootless en Actions y mantener LiveProg intacto.

## 4. Estrategia de validación en Actions

El flujo actual `.github/workflows/build.yml`:

- Se dispara en `push`/`pull_request` a `master` y `Unificación`, tags `v*` y
  `workflow_dispatch`.
- Compila `assembleRootlessFullPreview` (o `Release` en tags).
- Firma si hay secretos y sube APKs.
- No ejecuta pruebas unitarias.

En ETAPA 0 se añade:

1. La rama `feat/jsfx-host-foundation` a los disparadores de `push` y `pull_request`.
2. Un paso que ejecute `testRootlessFullPreviewUnitTest` antes de compilar el APK.

La compilación APK valida CMake, NDK, C/C++ y Kotlin. Las pruebas unitarias existentes
son:

- `ConvolverSampleRateFilesTest`
- `AudioSampleRateDetectorTest`
- `ExampleUnitTest`

La verificación funcional de LiveProg (carga de script y procesamiento de audio) no se
puede hacer en Actions sin dispositivo/emulador. Queda como comprobación manual y se
mantiene el criterio de que ninguna etapa toca `liveprogWrapper.c` ni el orden de audio.

## 5. Riesgos del plan

| Riesgo | Mitigación propuesta |
| --- | --- |
| 64 MiB por VM | Límite de instancias; medir memoria; evaluar reducción futura fuera de ETAPA 0. |
| Sin API pública para funciones nativas | Emular con variables/código generado o dejar funciones no soportadas; no tocar EEL2. |
| Bucles sin límite | Análisis estático y límites de script; no hay interrupción en el motor. |
| Concurrencia UI/audio | Mutex por host o swap atómico; nunca liberar con audio activo. |
| Salida global de EEL | No usar `EELStdOutExtension` para JSFX en audio. |
| Parser JSFX incompleto | Empezar con gramática acotada y declarar secciones no soportadas sin afirmar compatibilidad. |
| CI sin dispositivo | Aceptar compilación y tests unitarios; documentar que la prueba de audio real es manual. |

## 6. Decisiones pendientes

1. Número máximo de instancias y presupuesto de memoria por instancia.
2. Lock propio de JSFX frente a reutilizar `jdsp_lock`.
3. Intercambio atómico de instancia frente a compilación bajo lock.
4. Política de funciones permitidas con `NSEEL_VM_SetFunctionValidator()`.
5. Tratamiento de `@gfx`, `@serialize` y `@slider` en la primera versión.
6. Estrategia para funciones nativas JSFX sin modificar EEL2.
7. Formato de persistencia de sliders y compatibilidad con la UI actual de `.eel`.
8. Ubicación concreta de los archivos JNI nuevos y del registro de callbacks.

## 7. Criterios de cierre de ETAPA 0

- Documentación creada en `docs/jsfx/`.
- Rama `feat/jsfx-host-foundation` publicada desde `35cc716`.
- Árbol de trabajo limpio tras el commit.
- Actions compila el proyecto y ejecuta las pruebas unitarias existentes.
- LiveProg y EEL2 sin cambios de código.
- No se declara compatibilidad JSFX.
