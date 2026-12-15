# JSFX Host — Integración con audio

Estado: **diseño únicamente**. No se modificó `jdspController.c`, `liveprogWrapper.c`
ni la API JNI.

## 1. Cadena de audio actual

`JamesDSPProcess()` (`jdspController.c:310`) y `JamesDSPProcessCheckBenchmarkReady()`
(`jdspController.c:369`) aplican los efectos en este orden:

```
Entrada PCM
  └─ pfloat32 / pint16 / pint32 / pint24 / pint8_24 ...
       └─ tmpBuffer[0] = L, tmpBuffer[1] = R  (float, deinterleaved)
       └─ (opcional) ASRC: DoASRC_fwd / processInternal / DoASRC_bwd
            └─ processInternal = JamesDSPProcessCheckBenchmarkReady
                 ├─ VacuumTubeProcess
                 ├─ CompressorProcess
                 ├─ BassBoostProcess
                 ├─ MultimodalEqualizerProcess
                 ├─ ArbitraryResponseEqualizerProcess
                 ├─ jdsp_lock(jdsp)
                 │    ├─ Convolver (si activo)
                 │    ├─ DDC / VDC (si activo)
                 │    └─ LiveProgProcess (si liveprogEnabled)   ← no se toca
                 ├─ jdsp_unlock(jdsp)
                 ├─ CrossfeedProcess
                 ├─ StereoEnhancementProcess
                 ├─ ReverbProcess
                 └─ Limitador + postGain → salida
```

Cuando el benchmark termina, `JamesDSPProcessCheckBenchmarkReady()` cambia
`processInternal` a `JamesDSPProcess`. El bloque de proceso usa `jdsp_lock()` para
proteger convolver, DDC y LiveProg frente a cambios de la UI.

## 2. Punto de integración del segundo procesador

El segundo procesador se añade como **paso adicional opcional**, sin mover ni modificar
los existentes:

```
... dentro de jdsp_lock(jdsp):
    ├─ Convolver
    ├─ DDC
    ├─ LiveProgProcess(jdsp, n)
    └─ JSFXAudioProcessor(jdsp, n)    ← nuevo, condicional a jsfxEnabled
```

Cambios mínimos futuros:

1. `jdsp_header.h`: añadir a `JamesDSPLib` campos como:
   - `int jsfxEnabled;`
   - puntero opaco al host/instancia (`struct JSFXHost *jsfx;`)
   - sin cambiar los campos ni el orden de los existentes.
2. `jdspController.c`:
   - `JamesDSPInit()`: inicializar el host JSFX en estado deshabilitado y sin instancia
     (sin compilar nada).
   - `JamesDSPProcess()` y `JamesDSPProcessCheckBenchmarkReady()`: añadir la llamada
     condicional después de `LiveProgProcess()`.
   - `JamesDSPSetSampleRate()`: notificar la nueva frecuencia (`srate`) al host.
   - `JamesDSPFree()`: liberar el host antes o después de los demás destructores, con
     la instancia ya desactivada.
   - `JamesDSPReallocateBlock()`: si el host guarda buffers propios, enterarse del
     tamaño de bloque. Preferir no guardar buffers y usar `jdsp->tmpBuffer[0/1]`.
3. `jsfx-host`: implementar `JSFXAudioProcessorProcess(JamesDSPLib *jdsp, size_t n)` con
   la misma firma de estilo que los demás procesos.
4. `JamesDspWrapper.cpp` / Kotlin: solo funciones nuevas y aditivas.

No se debe cambiar:

- El orden de los efectos existentes.
- La firma ni el comportamiento de `LiveProgProcess()`.
- Los buffers `tmpBuffer[0]` y `tmpBuffer[1]` que usan los otros efectos.
- La API JNI existente (`setLiveprog`, `process*`, `enumerateEelVariables`, etc.).

## 3. Flujo de una muestra y de un bloque

El audio llega en bloques de `n` muestras estéreo deinterleaved en
`tmpBuffer[0]` (L) y `tmpBuffer[1]` (R). `LiveProgProcess` ejecuta el script muestra a
muestra. El host JSFX puede hacer lo mismo para `@sample`, añadiendo `@block` una vez por
bloque:

```
JSFXAudioProcessor(jdsp, n):
    instancia = leer puntero activo (atómico)
    si instancia == NULL o !habilitado: return
    si queda cambio pendiente de @slider: no ejecutar en audio; esperar
    por cada bloque:
        ejecutar @block (si existe)
        por cada muestra i en [0, n):
            escribir spl0 = tmpBuffer[0][i]
            escribir spl1 = tmpBuffer[1][i]
            ejecutar @sample
            tmpBuffer[0][i] = sanear(spl0)
            tmpBuffer[1][i] = sanear(spl1)
```

Diferencias con LiveProg que el scheduler debe cubrir:

| Sección | Cuándo | Hilo |
| --- | --- | --- |
| `@init` | Una vez tras compilar | Control |
| `@slider` | Cuando cambia un slider | Control (no audio) |
| `@block` | Al inicio de cada bloque de audio | Audio |
| `@sample` | Por cada muestra | Audio |
| `@gfx` | No implementar en esta etapa | UI |
| `@serialize` | No implementar en esta etapa | Control |

Notas de audio:

- `srate` debe ser la frecuencia real de proceso (`jdsp->fs`), igual que LiveProg.
- Si ASRC está activo, `n` es el tamaño decimado; el host recibe el bloque que llega a
  `processInternal`, coherente con LiveProg.
- `@sample` puede ser costoso. El host debe medir o limitar el coste; el motor no tiene
  watchdog.
- Después de `@sample`, validar `isnan`/`isinf` como hace LiveProg para evitar pérdida
  permanente de audio.
- `@gfx` y los buffers de visualización no deben existir en el hilo de audio.

## 4. Concurrencia y sincronización

### Situación actual

- La UI (Kotlin, `Dispatchers.IO`) llama por JNI a `setLiveprog()`, que toma
  `jdsp_lock()` dentro de `LiveProgStringParser()`.
- El hilo de audio toma `jdsp_lock()` en cada bloque alrededor de convolver, DDC y
  LiveProg.
- `JamesDspLocalEngine.close()` libera el handle nativo después de un retraso de 100 ms
  (`Timer().schedule(100) { JamesDspWrapper.free(oldHandle) }`).
- `JamesDspRemoteEngine` usa AudioEffect y no expone la VM EEL.

### Propuesta para JSFX

Opción A (recomendada a corto plazo, coherente con el estilo actual):

```
Control:                    Audio:
lock(jsfx_mtx)              lock(jsfx_mtx)
  compilar instancia nueva    ejecutar bloque/muestras
  swap puntero                unlock(jsfx_mtx)
  unlock(jsfx_mtx)
```

Usar un mutex propio por host, no el bus global de `jdsp_lock`, para no alargar el
bloque que ya protege convolver/DDC/LiveProg. Los cambios de instancia son poco
frecuentes (carga de script, cambio de preset).

Opción B (mejor para latencia, más compleja):

- Publicar la instancia compilada con `_Atomic(JSFXInstance *)`.
- El audio solo hace una carga atómica y ejecuta; nunca espera.
- La instancia retirada se libera en el hilo de control tras confirmar que el audio ya
  no la referencia (contador de bloques activos o espera de dos bloques).
- Requiere cuidado con el estado de sliders y con `setSampleRate`.

Elección pendiente. En cualquier caso, en el hilo de audio nunca se llama a
`malloc`/`free`, `NSEEL_code_compile*`, `NSEEL_code_free`, `NSEEL_VM_free`, JNI ni
logging.

### Secuencia de carga de script

```
UI/IO thread                 jdsp/JSFX control              Audio thread
    │                              │                             │
    │ setJsfx(enable, path)        │                             │
    ├─────────────────────────────►│                             │
    │                              │ leer archivo (IO)           │
    │                              │ parsear secciones           │
    │                              │ validar compatibilidad      │
    │                              │ crear VM + compilar @init   │
    │                              │ ejecutar @init              │
    │                              │ publicar instancia          │
    │◄─────────────────────────────┤                             │
    │                              │        (siguiente bloque)   │
    │                              │◄────────────────────────────┤
    │                              │ ejecutar @block/@sample     │
    │                              ├────────────────────────────►│
```

### Secuencia de liberación

```
UI/IO thread                 control                        Audio thread
    │ disable/free                │                              │
    ├────────────────────────────►│ marcar inactivo / swap NULL  │
    │                             │ esperar fin de bloque        │
    │                             │ NSEEL_code_free × N          │
    │                             │ NSEEL_VM_free                │
    │◄────────────────────────────┤                              │
```

## 5. API JNI futura (solo aditiva)

No cambiar ninguna firma existente de `JamesDspWrapper.kt` ni de `JamesDspWrapper.cpp`.
Las funciones nuevas podrían ser, en una etapa posterior:

- `setJsfx(self, enable, id, script)`
- `enumerateJsfxSliders(self)`
- `setJsfxSlider(self, name, value)`
- `freeJsfx(self)` o liberación implícita en `free()`

Puntos a respetar:

- Validar `self` y punteros nulos antes de usar `dsp`.
- No usar `JNIEnv *` guardado en la estructura desde un hilo distinto al que lo creó.
- No llamar callbacks Java desde el hilo de audio.
- Si se reutiliza `EELStdOutExtension`, tener en cuenta que su handler es global y
  afecta también a LiveProg. Es preferible una salida propia para JSFX o no exponer
  `printf` en audio.

## 6. Verificación de no regresión

Cada etapa debe comprobar:

1. Compilación Android completa en Actions (APK Rootless preview).
2. Pruebas unitarias Kotlin existentes.
3. LiveProg sigue cargando scripts `.eel` (`@init`/`@sample`) y procesando audio.
4. El orden de efectos existentes no cambia.
5. Con JSFX deshabilitado, la ruta de audio no añade trabajo ni asignaciones.

La compilación y las pruebas unitarias se pueden ejecutar en Actions. La comprobación
de audio real con LiveProg y JSFX requiere un dispositivo o emulador y queda fuera de
esta etapa documental.
