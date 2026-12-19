# ACBRE v2.0 — Auditoría de seguridad en tiempo real

## 1. Hallazgos

- `config_` era un valor plano compartido entre el hilo de audio y el hilo de control.
- `setConfig()` escribía `config_` mientras `process()` leía `config_.amount`, `config_.punch`, etc.
- Esto podía producir una configuración mezclada.
- El encabezado prometía atomics, pero no se implementaban.
- El handle JNI se almacenaba en un `Long` no volátil.
- El servicio leía `acbreHandle` desde el hilo de audio y lo modificaba desde el hilo principal.

## 2. Causa raíz

La publicación de configuración no era atómica ni estable en memoria. No existía un snapshot inmutable ni un mecanismo de publicación con orden de memoria.

## 3. Solución elegida

Se usa seqlock sobre un objeto estable:

- Un solo `config_` vive durante toda la vida del motor.
- `configSeq_` es `std::atomic<uint32_t>`.
- El escritor incrementa la secuencia a impar, escribe `config_`, luego la incrementa a par.
- El lector reintenta si la secuencia cambia o es impar.
- `setConfig()` toma un mutex solo en el hilo de control.
- `process()` obtiene un snapshot completo y coherente.
- El hilo de audio no bloquea con mutex ni asigna memoria.
- No se libera memoria de configuración en la ruta de audio.

## 3.1 Protección de vida útil

- `alive_` indica si la instancia sigue activa.
- `activeProcesses_` cuenta llamadas de `process()` en curso.
- `process()` retorna inmediatamente si `alive_` es falso.
- `shutdown()` pone `alive_` en falso y espera a que `activeProcesses_` llegue a cero.
- `release()` también espera a que no haya procesamiento activo.
- JNI `free()` llama `shutdown()`, luego `release()` y `delete`.

## 4. Garantías del hilo de audio

- No adquiere mutexes.
- No asigna memoria dinámica.
- No hace I/O, red ni logging.
- No captura excepciones.
- Usa un snapshot coherente de configuración.
- `amount = 0` sigue siendo bypass bit-exact.

## 5. Ciclo de vida

- `alloc()` crea e inicializa.
- `prepare()` configura buffers fijos.
- `process()` solo se usa después de `prepare()`.
- `release()` y `free()` solo se llaman cuando el hilo de audio ya terminó.
- El servicio hace `stopRecording()` con `join()` antes de `free()`.
- El handle Kotlin es `@Volatile` y se captura en una variable local antes de procesar.

## 6. JNI/Kotlin

- JNI valida punteros y longitudes.
- `AcbreWrapper` carga `libacbre`.
- `applyAcbreConfig()` se ejecuta fuera del callback de audio.
- `acbreHandle` se valida antes de cada uso.
- La ruta short no usa ACBRE.

## 7. GitHub Actions

- `acbre` es `SHARED` (`libacbre.so`).
- El workflow verifica `lib/${abi}/libacbre.so` en cada APK.
- También extrae la librería y comprueba que sea ELF y exporte el símbolo JNI `alloc`.
- ABIs: armeabi-v7a, arm64-v8a, x86, x86_64.

## 8. Pruebas

Ejecutadas realmente:
- Host C++: 578 checks, 0 fallos (antes de este cambio).
- Compilación host con `-Werror`: OK (antes de este cambio).

Preparadas, pero no ejecutadas en Freebuff:
- Pruebas de concurrencia y ciclo de vida se deben validar en CI.

## 9. Riesgos pendientes

- Validación Android real pendiente.
- Validación perceptual pendiente.
- Atomics reales de `diagnostics_` no se implementaron; solo `config_`.
- Cambios de sample rate durante reproducción requieren reinicio del servicio.
- `libjamesdsp` puede asignar memoria y bloquear en su propio callback.
"