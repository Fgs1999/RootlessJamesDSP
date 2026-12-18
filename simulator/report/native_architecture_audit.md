# Auditoría de arquitectura nativa — RootlessJamesDSP

Fecha: 2026-12-18. Alcance: repositorio local, rama `freebuff/d152b9b30a2577e234294df8`.
No se modificó código durante la auditoría. La referencia de `libjamesdsp` está en `.refs/JamesDSPManager/Main/libjamesdsp` porque el submódulo `app/src/main/cpp/libjamesdsp` está vacío (commit esperado `1b9f89d`, no inicializado en este workspace).

## 1. Arquitectura real

- App Android Kotlin (`app/src/main/java/...`).
- `app/src/main/cpp/CMakeLists.txt`: proyecto raíz con dos `project()` (`jamesdsp` LANGUAGES C y `jamesdsp-wrapper` LANGUAGES CXX).
- `libjamesdsp` (C, `-std=gnu11`, `-O2` de target; flags globales `-Ofast -ftree-vectorize -DDEBUG`): motor DSP puro, compilado como `.so` a partir de `libjamesdsp/Main/libjamesdsp/jni/jamesdsp/jdsp/*.c` y `jamesdsp.c`.
- `libjamesdsp-wrapper` (C++, sin estándar fijado en CMake; NDK usa su valor por defecto): wrapper JNI, enlaza `jamesdsp`, `jdspimprestoolbox`, `crashlytics-connector`, `log`.
- `libjdspimptoolbox` (C): lectura de IRS/DDC.
- `libcrashlytics-connector`: logging/crashlytics.
- `EELStdOutExtension.c/.h`: extensión de salida de LiveProg.
- Servicio local: `RootlessAudioProcessorService` captura audio con `AudioRecord`, procesa en un hilo Kotlin con `engine.processFloat(FloatArray, FloatArray)` y reproduce con `AudioTrack`.
- Servicio root: `RootAudioProcessorService` usa `JamesDspRemoteEngine` con `AudioEffectHidden` (effect UUID `EFFECT_JAMESDSP`, tipo `EFFECT_TYPE_CUSTOM`), es decir, ejecución remota a través del framework de audio.
- Motores: `JamesDspLocalEngine` (handle JNI) y `JamesDspRemoteEngine` (AudioEffectHidden).

## 2. Flujo de audio

Ruta local (float):
`AudioRecord` (estéreo, PCM float/int16) -> `FloatArray`/`ShortArray` intercalado -> `JamesDspLocalEngine.processFloat` -> JNI `JamesDspWrapper_processFloat` -> `GetFloatArrayElements` -> `processFloatMultiplexd(dsp, input+offset, output, inputLength/2)` -> copia a `tmpBuffer[0]` (L) y `tmpBuffer[1]` (R) -> `JamesDSPProcess` -> copia a salida intercalada -> `AudioTrack`.

Cadena interna `JamesDSPProcess` (`jdspController.c`), en orden:
1. VacuumTube (si habilitado)
2. Compressor
3. BassBoost
4. MultimodalEQ
5. ArbitraryResponseEQ
6. Convolver, DDC, LiveProg (bajo `jdsp_lock`/mutex)
7. Crossfeed
8. StereoEnhancement
9. Reverb
10. Salida: `postGain` y limitador `JLimiter` (siempre presentes, ganancia por muestra).

Ruta remota: el framework Android llama al efecto del módulo/engine remoto; no pasa por el wrapper JNI local.

## 3. Disposición de buffers

- Frontera JNI/Kotlin: buffers **intercalados** (`FloatArray` con `[L0,R0,L1,R1,...]`). El wrapper llama a `processFloatMultiplexd` y divide `inputLength/2` para obtener frames.
- Interior de `libjamesdsp`: **deinterleaved** en `tmpBuffer[0]` (izquierda) y `tmpBuffer[1]` (derecha), `float`, máximo `blockSizeMax`.
- `JamesDSPInit(dsp, 128, 48000)` en el wrapper: el wrapper prepara 128 frames, y `libjamesdsp` puede reasignar buffers dentro del callback si `n > blockSizeMax` (`JamesDSPReallocateBlock` hace `malloc`/`free`).
- El contrato ACBRE se diseña sobre buffers deinterleaved `float*` L/R, que es el formato real del punto de integración interno. La conversión desde el buffer intercalado JNI corresponde a un adaptador futuro, no al motor.

## 4. Ciclo de vida de los efectos

Convención de `libjamesdsp`:
- `XxxConstructor(JamesDSPLib*)`: reserva e inicializa estado.
- `XxxEnable/Disable`: activa/desactiva flag booleano.
- `XxxSetParam`/`XxxSetCoefficients`: configura parámetros.
- `XxxProcess(JamesDSPLib*, size_t n)`: procesa `tmpBuffer` in-place.
- `XxxDestructor(JamesDSPLib*)`: libera.

Inicialización global: `JamesDSPGlobalMemoryAllocation()`, luego `JamesDSPInit()` (hace `memset`, crea mutex, asigna `tmpBuffer`, inicializa efectos deshabilitados) y comprueba `JamesDSPGetMutexStatus()`. Liberación: `JamesDSPFree()` y `JamesDSPGlobalMemoryDeallocation()`.
`JamesDSPSetSampleRate` reconfigura y reasigna buffers; no es seguro llamarlo concurrentemente con `process()` sin coordinación (usa `jdsp_lock` internamente, pero el callback también puede reasignar buffers).

`process()` no es estrictamente libre de asignaciones en `libjamesdsp` actual: si `n > blockSizeMax`, llama a `malloc/free`; además usa mutex en convolver/DDC/LiveProg. Es una restricción existente que ACBRE no debe heredar.

## 5. Sistema de compilación

- Gradle Kotlin DSL, AGP 8.7.3, Kotlin 2.1.0, compileSdk 35, targetSdk 34, minSdk 29 (rootless) / 26 (root/plugin).
- `externalNativeBuild.cmake.path = app/src/main/cpp/CMakeLists.txt`, versión CMake `3.22.1`.
- Argumento `-DANDROID_ARM_NEON=ON`; cFlags globales `-std=gnu11 -Wno-incompatible-pointer-types -Wno-implicit-int -Wno-implicit-function-declaration`.
- `APP_ABI` de ndk-build antiguo: `armeabi-v7a arm64-v8a x86`; Gradle actual: `armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64`.
- No hay `ndkVersion` fijado en Gradle; se usa el NDK por defecto del entorno/AGP.
- Integración nueva: `add_subdirectory(acbre)` en `app/src/main/cpp/CMakeLists.txt`. `acbre` es una librería estática no enlazada a `jamesdsp` ni a `jamesdsp-wrapper`.

## 6. ABI

Soportadas según `app/build.gradle.kts`: `armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64`.
Evidencia de compilación de esta fase: **ninguna ABI Android**. El entorno no tiene Android SDK/NDK, ni `cmake`, ni `clang++`; y el submódulo `libjamesdsp` está vacío. Solo se compiló y ejecutó en host Linux x86_64 con g++ 13.3.0.

## 7. Restricciones de tiempo real

- Callback local: hilo Kotlin sin prioridad de audio dedicada; el wrapper JNI hace `GetFloatArrayElements`/`Release...` (puede copiar o fijar el array). Ya existen asignaciones/operaciones no RT en el wrapper y en `libjamesdsp` (`malloc` en realloc de bloque, mutex, log).
- Regla para ACBRE: `process()` sin heap, sin locks, sin I/O, sin excepciones, sin inicialización perezosa; buffers y estado fijos en el objeto; bloques mayores que el máximo preparado se rechazan (`BUFFER_ERROR`).
- No se afirma que el sistema completo sea lock-free ni wait-free; solo el callback de ACBRE es libre de asignaciones y locks según inspección y prueba de asignación.

## 8. Puntos potenciales de integración futura

1. **Local (recomendado para etapa posterior):** insertar `AcbreEngine::process` dentro de `JamesDSPProcess` (o en el wrapper antes/después de la cadena) usando `tmpBuffer[0]`/`tmpBuffer[1]` deinterleaved, con un adaptador que:
   - llame `prepare` con `fs = dsp->fs` y `blockSizeMax` suficiente;
   - convierta `flags`/contexto desde `n` y estado de captura;
   - no llame a `initialize/prepare/release` dentro del callback de audio.
2. **JNI:** añadir funciones de control (init/prepare/setConfig/diagnostics) en un módulo separado o en el wrapper; no hecho en esta fase.
3. **Remoto:** el efecto HAL/remoto requeriría su propio envoltorio; no es el punto de entrada de esta fase.
4. **Configuración:** cuatro controles normalizados [0,1]; la traducción a parámetros DSP futuros queda fuera de esta fase.

## 9. Riesgos técnicos

- Submódulo `libjamesdsp` vacío en el workspace: la compilación Android actual no es reproducible sin inicializarlo; la auditoría se basó en `.refs`.
- NDK no fijado: reproducibilidad dependiente del entorno.
- `-Ofast` global: matemática no estricta; aceptable para bypass, a revisar antes de DSP real.
- `libjamesdsp` puede asignar memoria y bloquear dentro de su callback; ACBRE debe mantenerse aislado hasta que se integre con contrato claro.
- Frontera JNI intercalada vs. contrato interno deinterleaved: riesgo de confusión; documentado explícitamente.
- Sin compilación Android/ABI verificada en esta fase.
- `AudioRecord`/`AudioTrack` en hilo Kotlin: la ruta local ya tiene latencia y planificación no deterministas.

## 10. Diseño recomendado para ACBRE

- Motor propio `acbre::AcbreEngine`, C++17, sin excepciones/RTTI, sin STL dinámica, sin dependencias de `libjamesdsp`.
- Buffers deinterleaved estéreo `float`, in-place y out-of-place, validación estricta de punteros/solapamientos.
- Ciclo `initialize -> prepare -> process -> reset -> release` con estados explícitos y errores tipados.
- Configuración inmutable por snapshot validado atómicamente; controles normalizados.
- Módulos futuros con estado propio y taxonomía separada de contribuciones: `ReinforceWaveform` (DBE) vs `SinusoidalVoice` (HRE/SRE/FRE).
- Integración posterior: adaptador delgado en el punto interno deinterleaved; sin tocar los efectos existentes ni JNI/Kotlin en esta fase.
