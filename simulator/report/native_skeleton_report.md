# ACBRE — Informe del esqueleto nativo (bypass exacto)

Fecha: 2026-12-18. Rama: `freebuff/d152b9b30a2577e234294df8`.
Alcance: infraestructura nativa ACBRE en bypass exacto. Sin algoritmos DSP, sin JNI, sin Kotlin, sin integración en la cadena de audio.

## 1. Auditoría de arquitectura

Ver `simulator/report/native_architecture_audit.md`. Resumen de hechos verificados en el repositorio:
- App Kotlin; motor C `libjamesdsp` (`-std=gnu11`); wrapper C++ JNI `libjamesdsp-wrapper`; utilidades `libjdspimptoolbox` y `libcrashlytics-connector`.
- Frontera Kotlin/JNI con buffers **intercalados** `FloatArray`; interior de `libjamesdsp` **deinterleaved** en `tmpBuffer[0]` (L) y `tmpBuffer[1]` (R).
- Servicio local: `AudioRecord` -> `processFloat` -> `AudioTrack`. Servicio root: `AudioEffectHidden` vía `JamesDspRemoteEngine`.
- Submódulo `app/src/main/cpp/libjamesdsp` vacío en el workspace (commit `1b9f89d` no inicializado). La referencia usada es `.refs/JamesDSPManager/Main/libjamesdsp`.
- Sin NDK/SDK/CMake/clang en el entorno: solo compilación host con g++ 13.3.0.

## 2. Diseño del contrato

Espacio de nombres `acbre`. Sin interfaces virtuales ni jerarquías.

- `AcbreStatus`: `OK`, `NOT_INITIALIZED`, `NOT_PREPARED`, `INVALID_ARGUMENT`, `UNSUPPORTED_FORMAT`, `UNSUPPORTED_CHANNELS`, `BUFFER_ERROR`, `INTERNAL_ERROR`.
- `AcbreConfig`: `amount`, `depth`, `punch`, `harmonics` en `[0.0, 1.0]`; defaults `0.0, 0.5, 0.5, 0.5`; rechazo de NaN/infinito/fuera de rango; actualización todo-o-nada.
- `AcbreProcessContext`: `sampleRate`, `frames`, `channels`, `sampleFormat` (`Float32`), `bufferLayout` (`Deinterleaved`), `flags` reservado (0).
- `AcbreEngine`: `initialize`, `prepare`, `setConfig`, `config`, `process`, `reset`, `release`, `state`, `diagnostics`.
- `AcbreDiagnostics`: contadores de llamadas, frames procesados, frames en bypass, errores de validación, actualizaciones de configuración, estado preparado y último estado.
- `acbre_future_modules.h`: enum de 8 módulos futuros y taxonomía `ReinforceWaveform` (DBE) vs `SinusoidalVoice` (HRE/SRE/FRE). Sin implementación.

## 3. Diagrama del motor (fase actual)

```
Entrada estéreo (float L/R, deinterleaved)
        |
        v
   AcbreEngine::process()
        |
        v
 Validación de estado / contexto / punteros / solapamientos
        |
        v
 Bypass exacto: y[n] = x[n]  (memcpy o no-op si in-place)
        |
        v
Salida estéreo (float L/R, deinterleaved)
```

Arquitectura futura (NO IMPLEMENTADO):

```
AcbreEngine
├── BassEventIntelligence          [NO IMPLEMENTADO]
├── DynamicBassEngine              [NO IMPLEMENTADO]
├── HarmonicReconstructionEngine   [NO IMPLEMENTADO]
├── SubharmonicReconstructionEngine[NO IMPLEMENTADO]
├── FundamentalRestorationEngine   [NO IMPLEMENTADO]
├── UnifiedSynthesisVoiceManager   [NO IMPLEMENTADO]
├── StereoIntegrityEngine          [NO IMPLEMENTADO]
└── OutputIntegrityManager         [NO IMPLEMENTADO]
```

## 4. Archivos creados

- `app/src/main/cpp/acbre/acbre_status.h`
- `app/src/main/cpp/acbre/acbre_config.h`
- `app/src/main/cpp/acbre/acbre_config.cpp`
- `app/src/main/cpp/acbre/acbre_process_context.h`
- `app/src/main/cpp/acbre/acbre_process_context.cpp`
- `app/src/main/cpp/acbre/acbre_engine.h`
- `app/src/main/cpp/acbre/acbre_engine.cpp`
- `app/src/main/cpp/acbre/acbre_future_modules.h`
- `app/src/main/cpp/acbre/CMakeLists.txt`
- `app/src/main/cpp/acbre/tests/acbre_tests.cpp`
- `simulator/report/native_architecture_audit.md`
- `simulator/report/native_skeleton_report.md`

## 5. Archivos modificados

- `app/src/main/cpp/CMakeLists.txt`: añadidas 3 líneas para `add_subdirectory(acbre)` con comentario. No se enlazó `acbre` a `jamesdsp` ni a `jamesdsp-wrapper`.

No se modificó: Kotlin, JNI, Gradle, versiones de NDK/CMake, ABI, dependencias, `libjamesdsp`, efectos existentes, simulador Python ni sus resultados.

## 6. Interfaces públicas

```cpp
namespace acbre {
struct AcbreConfig { float amount, depth, punch, harmonics; };
AcbreConfig defaultConfig() noexcept;
AcbreStatus validateConfig(const AcbreConfig&) noexcept;

enum class AcbreSampleFormat : uint32_t { Float32 = 0 };
enum class AcbreBufferLayout : uint32_t { Deinterleaved = 0 };
struct AcbreProcessContext { uint32_t sampleRate, frames, channels;
    AcbreSampleFormat sampleFormat; AcbreBufferLayout bufferLayout; uint32_t flags; };

enum class AcbreState : uint32_t { Uninitialized, Initialized, Prepared, Error };
struct AcbrePrepareParams { uint32_t sampleRate, maxFrames, channels;
    AcbreSampleFormat sampleFormat; };
struct AcbreDiagnostics { /* contadores y estado */ };

class AcbreEngine {
    AcbreStatus initialize() noexcept;
    AcbreStatus prepare(const AcbrePrepareParams&) noexcept;
    AcbreStatus setConfig(const AcbreConfig&) noexcept;
    AcbreConfig config() const noexcept;
    AcbreStatus process(const AcbreProcessContext&, const float* inL, const float* inR,
                        float* outL, float* outR) noexcept;
    AcbreStatus reset() noexcept;
    AcbreStatus release() noexcept;
    AcbreState state() const noexcept;
    AcbreDiagnostics diagnostics() const noexcept;
};
}
```

## 7. Gestión de configuración

- `validateConfig` comprueba `std::isfinite` y rango `[0,1]` en los cuatro campos antes de escribir.
- `setConfig` valida todo, y solo entonces reemplaza la estructura completa; si falla, la configuración anterior queda intacta.
- Requiere estado `Initialized` o `Prepared`; antes devuelve `NOT_INITIALIZED`.
- `release()` restaura los defaults. `reset()` conserva la configuración.
- No hay procesamiento asociado a controles en esta fase.

## 8. Ciclo de vida

Estados: `Uninitialized`, `Initialized`, `Prepared`, `Error` (el estado `Error` existe en el contrato, no se alcanza en el bypass actual).

- `initialize`: desde `Uninitialized`/`Error` pasa a `Initialized` con defaults y limpia campos preparados. Repetido en `Initialized`/`Prepared` es idempotente.
- `prepare`: requiere `Initialized`/`Prepared`; valida canales=2, formato Float32, `sampleRate` en `[8000, 384000]`, `maxFrames` en `[1, 1048576]`; si falla conserva el estado anterior; si pasa, guarda parámetros y pasa a `Prepared`.
- `process`: requiere `Prepared`; valida que `ctx.sampleRate == sampleRate` preparada, contexto (2 canales, Float32, deinterleaved, flags=0) y `frames <= maxFrames`; `frames==0` es no-op `OK`.
- `reset`: requiere `Initialized`/`Prepared`; no hay estado DSP que reiniciar, conserva configuración y diagnóstico.
- `release`: libera estado lógico, vuelve a `Uninitialized`, restaura defaults, no libera memoria dinámica porque no existe. Repetido es `OK`; `process` posterior devuelve `NOT_INITIALIZED`.
- No hay punteros colgantes ni memoria liberada (no hay asignaciones).

## 9. Organización de buffers

- Contrato deinterleaved estéreo `float` (L y R separados), alineado con `tmpBuffer[0]`/`tmpBuffer[1]` de `libjamesdsp`.
- Soporta in-place (`inL==outL` y/o `inR==outR`) sin copia; out-of-place con `std::memcpy`.
- Soporta in-place parcial por canal.
- Rechaza con `BUFFER_ERROR`: punteros nulos con `frames>0`, salidas solapadas entre sí, solapamiento parcial entrada/salida no idéntico.
- Permite `inL == inR` (misma señal como entrada de ambos canales).
- `frames==0` devuelve `OK` sin tocar punteros.
- No hay normalización, filtros, DC, limitación ni DSP.

## 10. Gestión de memoria

- Sin memoria dinámica en el objeto: todos los campos son valores fijos.
- `initialize`/`prepare` no asignan memoria en esta fase.
- `process` no asigna, no libera, no usa contenedores.
- `diagnostics()` devuelve una copia por valor.

## 11. Bypass exacto

- `process` ejecuta `memcpy` entre buffers (o nada en in-place). `memcpy` preserva bits: NaN con payload, ±infinito, subnormales y signo de cero.
- Verificación binaria (`uint32_t` por muestra) en todas las pruebas, no solo comparación numérica.
- No se aplica ninguna operación aritmética a las muestras.

## 12. Seguridad de tiempo real

- Inspección estática del cuerpo de `AcbreEngine::process`: sin `malloc`, `free`, `new`, `delete`, mutex, locks, I/O, logging, contenedores, `throw`, hilos. Única llamada externa: `std::memcpy` (y funciones de validación sin asignación).
- Símbolos indefinidos de `acbre_engine.o` (`nm -u`): `validateConfig`, `validateProcessContext`, `memcpy`. Nada más.
- Prueba dinámica de asignaciones (build con `-DACBRE_ALLOC_PROBE`, `--wrap=malloc/free/calloc/realloc` y override de `operator new/delete`): 2000 iteraciones x 2 llamadas a `process`, 0 asignaciones y 0 liberaciones.
- Compilado con `-fno-exceptions -fno-rtti`.
- No se afirma lock-free/wait-free global del sistema; solo el callback de este motor no usa locks ni asignaciones en la evidencia anterior.

## 13. Pruebas ejecutadas

Ejecutable independiente `app/src/main/cpp/acbre/tests/acbre_tests.cpp`.

Cobertura:
- Bypass: in-place, out-of-place, in-place parcial, 4 tasas (44100/48000/88200/96000), tamaños 1, 7, 32, 33, 64, 128, 256, 480, 512, 1024; ceros, ±1, cercanos a ±1, subnormales, ±infinito, NaN con payload y NaN de señalización; comparación binaria.
- Ciclo de vida: init repetido, prepare repetido, reconfiguración de fs/maxFrames, prepare inválido conserva estado, reset, release repetido, process tras release, re-init.
- Validación: punteros nulos, frames 0, frames > máximo, canales 0/1/3, formato/layout no soportados, fs inválida/desalineada, flags, solapamientos, configuración NaN/inf/fuera de rango/atómica.
- Diagnósticos: contadores, estado, parámetros preparados.
- Taxonomía futura (enums).

Resultados:
- Build host normal con sonda de asignación: `ACBRE skeleton tests: 582 checks, 0 failures` (exit 0).
- Build host ASan+UBSan (`-fsanitize=address,undefined`, `ASAN_OPTIONS=detect_leaks=0`): `ACBRE skeleton tests: 578 checks, 0 failures` (exit 0). La sonda de asignación no se incluye en este build.

## 14. Sanitizadores utilizados

- AddressSanitizer y UndefinedBehaviorSanitizer: ejecutados realmente con g++ 13.3.0 en host x86_64; sin informes.
- LeakSanitizer: desactivado en la ejecución (`detect_leaks=0`); no hay asignaciones propias que fugarse.
- No se ejecutaron sanitizadores en Android/ARM.

## 15. Resultados de compilación

- Host x86_64, g++ 13.3.0:
  - `-std=c++17 -O2 -Wall -Wextra -Werror -fno-exceptions -fno-rtti` + sonda de asignación: **correcta**, 582/582 checks.
  - `-std=c++17 -O1 -g -fsanitize=address,undefined -fno-exceptions -fno-rtti`: **correcta**, 578/578 checks.
- Android/NDK: **no compilada**. El entorno no tiene Android SDK, NDK, CMake ni `clang++`; además `app/src/main/cpp/libjamesdsp` está vacío. La integración CMake (`add_subdirectory(acbre)`) está añadida pero no ejecutada en un build Android.
- No se generó ningún `.so` Android.

## 16. ABI verificadas

Ninguna. Las ABI declaradas por el proyecto son `armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64`, pero no hubo compilación Android en este entorno. No se afirma validación de ABI.

## 17. Problemas encontrados

1. Submódulo `libjamesdsp` no inicializado en el workspace: impide compilar la librería Android; la auditoría usó `.refs/JamesDSPManager/Main/libjamesdsp`.
2. Sin SDK/NDK/CMake/clang en el entorno: no se pudo verificar el build Android ni las 4 ABI.
3. La documentación previa describe buffers deinterleaved; en la frontera JNI actual son intercalados (`processFloatMultiplexd`). El contrato ACBRE se alineó con el formato interno deinterleaved.
4. `libjamesdsp` no es estrictamente RT en su callback actual: puede reasignar memoria si el bloque supera `blockSizeMax` y usa mutex en algunos efectos. ACBRE evita ese patrón (rechaza bloques mayores que el máximo preparado).
5. No hay `ndkVersion` fijado en Gradle; reproducibilidad dependiente del entorno.
6. `-Ofast` global en CMake existente; no afecta al bypass, pero debe revisarse antes de DSP real.

## 18. Limitaciones

- Fase exclusivamente bypass; no hay BEI, DBE, HRE, SRE, FRE, USVM, SIE ni OIM.
- Sin conexión a JNI, Kotlin, AudioEffect ni cadena de audio.
- Sin compilación Android/ABI; solo host x86_64 Linux.
- `AcbreState::Error` reservado, sin transición alcanzable en esta fase.
- La configuración no tiene todavía sincronización concurrente con el callback; las llamadas de control (`initialize/prepare/setConfig/reset/release`) no deben ejecutarse concurrentemente con `process`. Queda para la fase de conexión JNI.
- No se midió CPU/latencia en dispositivo.

## 19. Próximos pasos

1. En un entorno con Android SDK/NDK y el submódulo inicializado, ejecutar el build CMake para `armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64` y registrar evidencia (esta es la verificación pendiente para cerrar la fase).
2. Añadir un adaptador de integración local que llame a `AcbreEngine` desde `JamesDSPProcess` con `tmpBuffer[0]/[1]`, manteniendo ACBRE desactivado por defecto.
3. Diseñar la sincronización de control (configuración por snapshot) antes de exponer JNI.
4. Iniciar BEI solo tras aprobación explícita de esta fase.

## 20. Actualización Etapa A (2026-12-18, rama `BassProcesor`)

- `libjamesdsp` ya está vendorizado en `master` (no existe `.gitmodules`); `git submodule status` no reporta submódulos.
- Se fijó `ndkVersion = "27.0.12077973"` en `app/build.gradle.kts` (valor por defecto de AGP 8.7).
- Se añadió `.github/workflows/acbre-build.yml` para compilar `RootlessFull` Debug y Release en `armeabi-v7a`, `arm64-v8a`, `x86` y `x86_64` mediante `workflow_dispatch` en la rama `BassProcesor`.
- No se ejecutaron compilaciones locales. La compilación Android y la verificación de ABI siguen **pendientes de los resultados reales de GitHub Actions**. Ver `simulator/report/acbre_integration_master_report.md`.

## Dictamen final

**APTO CON CORRECCIONES.** El contrato, ciclo de vida, bypass exacto, gestión de memoria y pruebas host son correctos (582/582 con sonda de asignaciones; 578/578 con ASan+UBSan). La corrección pendiente es verificar la compilación Android/CMake en las cuatro ABI con el submódulo inicializado; no se validó ninguna ABI en este entorno. No autoriza implementar DSP ni integrar ACBRE en el flujo de audio.
