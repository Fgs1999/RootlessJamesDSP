# JSFX Host — Arquitectura (ETAPA 0: preparación)

Estado: **solo propuesta documentada**. No hay parser, scheduler, interfaz gráfica ni código
JSFX implementado. No se declara compatibilidad con JSFX.

Commit de referencia: `35cc716`
Rama base: `master`
Rama de trabajo: `feat/jsfx-host-foundation`

## 1. Objetivo y límites

El objetivo es definir un host de plugins JSFX independiente de LiveProg dentro de
RootlessJamesDSP. El host reutiliza el motor EEL2 existente (`Effects/eel2`) como
intérprete de expresiones, sin modificar ese motor.

Reglas que no se pueden romper:

- LiveProg sigue existiendo y su comportamiento no cambia.
- `liveprogWrapper.c` no se elimina ni se reemplaza.
- La semántica de los scripts `.eel` no cambia.
- No se quitan funciones nativas del motor EEL2.
- El orden de procesamiento de audio actual no cambia.
- `LiveProgProcess()` no se modifica.
- La API JNI existente no cambia de forma incompatible.
- No se añaden bibliotecas externas.

## 2. Auditoría complementaria

### 2.1 Archivos inspeccionados

| Archivo | Qué se revisó |
| --- | --- |
| `app/src/main/cpp/libjamesdsp/Main/libjamesdsp/jni/jamesdsp/jdsp/Effects/liveprogWrapper.c` | Ciclo de vida de la VM de LiveProg, carga, compilación, procesamiento por muestra, parser de secciones `@init`/`@sample`. |
| `app/src/main/cpp/libjamesdsp/Main/libjamesdsp/jni/jamesdsp/jdsp/Effects/eel2/ns-eel.h` | API pública de VM, compilación, ejecución, variables, validador de funciones, salida de texto. |
| `.../Effects/eel2/ns-eel-int.h` | `compileContext`, `codeHandleType`, `_codeHandleFunctionRec`, `functionType`, `NSEEL_VARS_PER_BLOCK`, estado interno de la VM. |
| `.../Effects/eel2/nseel-compiler.c` | `NSEEL_start`, `NSEEL_quit`, `NSEEL_VM_alloc`, `NSEEL_VM_free`, `NSEEL_code_compile_ex`, `NSEEL_code_execute`, `NSEEL_code_free`, `NSEEL_VM_freevars`, `NSEEL_init_memRegion`, `NSEEL_VM_regvar`, `NSEEL_VM_enumallvars`, `NSEEL_VM_SetFunctionValidator`, tabla `fnTable1`, estado global. |
| `.../Effects/eel2/nseel-ram.c` | Acceso a memoria lineal `ram_state` (`__NSEEL_RAM_MemCpy`, `__NSEEL_RAM_MemSet`). |
| `.../Effects/eel2/glue_port.h` | Intérprete portable por bytecode, pila local por llamada, `GLUE_CALL_CODE`. |
| `.../libjamesdsp/jni/jamesdsp/jdsp/jdspController.c` | `JamesDSPGlobalMemoryAllocation/Deallocation`, `jdsp_lock/unlock`, `JamesDSPProcess`, `JamesDSPProcessCheckBenchmarkReady`, `JamesDSPInit`, `JamesDSPSetSampleRate`, `JamesDSPFree`, `JamesDSPReallocateBlock`. |
| `.../jdsp/jdsp_header.h` | `LiveProg`, `JamesDSPLib`, `tmpBuffer[6]`, mutex `m_in_processing`, declaraciones del controlador. |
| `app/src/main/cpp/libjamesdsp-wrapper/JamesDspWrapper.cpp` | JNI `alloc`, `free`, `process*`, `setLiveprog`, `enumerateEelVariables`, `manipulateEelVariable`, `freezeLiveprogExecution`, `receiveLiveprogStdOut`. |
| `app/src/main/cpp/libjamesdsp-wrapper/JamesDspWrapper.h` | Estructura `JamesDspWrapper`, callbacks JNI. |
| `app/src/main/cpp/libjamesdsp-wrapper/EelVmVariable.*` | Conversión de variables EEL a objetos Java. |
| `app/src/main/cpp/EELStdOutExtension.c/.h` | Handler global único de salida `printf` de EEL. |
| `app/src/main/cpp/CMakeLists.txt` | Biblioteca `jamesdsp`, `GLOB_RECURSE` sobre `jdsp/*.c`, flags, enlazado con `log`. |
| `app/src/main/cpp/libjamesdsp-wrapper/CMakeLists.txt` | Biblioteca `jamesdsp-wrapper`, `GLOB_RECURSE`, enlace con `jamesdsp`. |
| `app/src/main/cpp/libjamesdsp/.../Effects/eel2/cpthread.*` | Implementación de hilos/mutex solo para Windows; en Android usa `pthread`. |
| `app/build.gradle.kts`, `build.gradle.kts`, `settings.gradle` | Flavores, NDK, ABI, CMake 3.22.1, Kotlin/JDK 17. |
| `.github/workflows/build.yml` | Disparadores, compilación de APK, firma y artefactos. |
| `app/src/main/java/.../interop/JamesDspWrapper.kt` | Firma JNI en Kotlin. |
| `app/src/main/java/.../interop/JamesDspLocalEngine.kt` | Procesamiento local, liberación diferida del handle. |
| `app/src/main/java/.../interop/JamesDspRemoteEngine.kt` | Ruta plugin/AudioEffect (no expone VM EEL). |
| `app/src/main/java/.../interop/JamesDspBaseEngine.kt` | Sincronización de preferencias en `Dispatchers.IO`. |
| `app/src/main/java/.../liveprog/EelParser.kt` y propiedades | Convención actual de metadatos (`desc:`, `tags:`, `sliderN:...`), usada por la UI. |
| `app/src/main/assets/Liveprog/*.eel` | Ejemplos reales de scripts con `@init` y `@sample`. |
| `app/src/test/java/...` | Tres pruebas unitarias Kotlin existentes. |

### 2.2 Respuestas a las preguntas de auditoría

1. **¿Se pueden crear varias VM independientes?**
   Sí. `NSEEL_VM_alloc()` hace `calloc` de un `compileContext` por llamada
   (`nseel-compiler.c:7820`). Cada VM tiene su propia tabla de variables, su propio
   `ram_state` y su propio estado de compilación. No hay un singleton de VM. Sin embargo,
   cada `compileContext` incluye `float ram_state[NSEEL_RAM_ITEMSPERBLOCK]`, donde
   `NSEEL_RAM_ITEMSPERBLOCK = 1 << 24` (`ns-eel.h:111`): **~64 MiB de RAM por VM**.
   Con varias VM (LiveProg + N instancias JSFX), el consumo de memoria crece de forma
   lineal y debe limitarse el número de instancias.

2. **¿Cómo se destruyen y liberan los contextos?**
   Orden obligatorio: primero `NSEEL_code_free()` de todos los `NSEEL_CODEHANDLE`,
   después `NSEEL_VM_free()`. `NSEEL_VM_free()` llama a `NSEEL_VM_freevars()` y libera
   los bloques persistentes (`pblocks`) y el `compileContext`. Si se libera la VM antes
   que sus códigos, quedan handles apuntando a memoria liberada. `NSEEL_VM_freevars()`
   libera variables y `region_context` (cadenas y objetos auxiliares), pero no los
   `codeHandle` ni `pblocks`. En LiveProg, `LiveProgDestructor` sigue ese orden
   (`liveprogWrapper.c:18-26`).

3. **¿Cómo se compilan varios bloques de código en una VM?**
   Con varias llamadas a `NSEEL_code_compile()` / `NSEEL_code_compile_ex()` sobre el
   mismo `NSEEL_VMCTX`. Cada llamada devuelve un `NSEEL_CODEHANDLE` independiente.
   Las variables globales registradas con `NSEEL_VM_regvar()` se comparten entre bloques
   de la misma VM. El flag `NSEEL_CODE_COMPILE_FLAG_COMMONFUNCS` (valor 1) permite
   compartir funciones definidas en un bloque con compilaciones posteriores; los handles
   creados con ese flag deben liberarse en orden inverso al de compilación. LiveProg usa
   ese flag para `@init` y compila `@sample` después (`liveprogWrapper.c:58-65`).
   Antes de recompilar, LiveProg limpia el VM: `NSEEL_VM_freevars()`,
   `NSEEL_init_memRegion()` y `memset(ram_state, 0, ...)`.
   `NSEEL_code_compile_ex()` libera además los bloques temporales de la VM al comenzar.

4. **¿Cómo se registran variables y funciones nativas?**
   - Variables: `NSEEL_VM_regvar(vm, "nombre")` devuelve un `float *` estable que el
     código compilado lee/escribe directamente. `NSEEL_VM_getvar()` solo consulta.
     `NSEEL_VM_enumallvars()` recorre todas. `NSEEL_VM_regvar` debe llamarse antes de
     compilar el código que usa la variable.
   - Funciones nativas: en este fork la tabla `fnTable1` es `static` y está fija en
     `nseel-compiler.c:4496`. **No existe una API pública para añadir funciones nuevas
     en tiempo de ejecución** (no hay `NSEEL_addfunc*`). `NSEEL_VM_SetFunctionValidator()`
     solo permite aceptar o rechazar funciones ya existentes durante la compilación.
     Añadir funciones JSFX nativas obligaría a modificar el motor EEL2 o a registrar
     nombres en la tabla, lo cual está prohibido en esta etapa. Es una decisión pendiente.

5. **¿Cómo se accede a variables compiladas sin bloquear el audio?**
   El audio no debe compilar, liberar ni recorrer tablas. La vía segura es:
   - En el hilo de control, obtener los punteros con `NSEEL_VM_regvar()` y guardarlos
     en una estructura de instancia (por ejemplo, valores de sliders).
   - El hilo de audio solo lee/escribe esos `float *` y ejecuta `NSEEL_code_execute()`.
   - Para cambios de script, compilar una instancia nueva completa fuera del audio y
     publicarla con un intercambio atómico de puntero (`_Atomic`), liberando la vieja
     después de un periodo de gracia o bajo el mismo lock existente.
   - Para sliders, escribir en variables `float` alineadas; son escrituras atómicas
     naturales en ARM/x86 y no requieren lock. Para coherencia de bloques se puede usar
     una copia por bloque o un doble buffer de parámetros.
   LiveProg actual usa `jdsp_lock()` alrededor de la carga y del bloque de proceso
   (`jdspController.c:335-345`), por lo que la UI espera a que termine el bloque de audio.
   El host JSFX puede seguir el mismo patrón o usar intercambio atómico; esto último es
   una decisión pendiente.

6. **¿Cómo se administra la memoria de cada script?**
   Cada VM tiene su propio `ram_state` de 64 MiB (memoria lineal de EEL). El código
   compilado reside en bloques del `codeHandle` y en `pblocks` de la VM. Las cadenas y
   objetos de `mem` viven en `region_context`. La memoria de cada instancia se libera con
   `NSEEL_code_free()` + `NSEEL_VM_free()`. No hay límite de memoria por script; el host
   debe imponer límites (tamaño de código, número de variables, sliders y memoria usada)
   y decidir si el `ram_state` de 64 MiB por instancia es aceptable.

7. **¿Cómo se puede añadir un segundo procesador a `jdspController.c`?**
   Con un campo nuevo en `JamesDSPLib` (por ejemplo `JSFXHost *jsfx;` y flags de
   habilitación), inicializado en `JamesDSPInit()` y liberado en `JamesDSPFree()`.
   En `JamesDSPProcess()` y `JamesDSPProcessCheckBenchmarkReady()` se añade una llamada
   condicional, por ejemplo `if (jdsp->jsfxEnabled) JSFXAudioProcessorProcess(jdsp, n);`,
   manteniendo el orden actual. La posición recomendada es después de
   `LiveProgProcess(jdsp, n)` y dentro del mismo bloque protegido por `jdsp_lock`, o en
   una sección propia si se decide usar un lock separado. No se debe tocar la función
   `LiveProgProcess()` ni reordenar los efectos existentes. La implementación real es de
   una etapa posterior.

8. **¿Qué operaciones no pueden ejecutarse en el hilo de audio?**
   - Parseo y compilación de scripts (`NSEEL_code_compile*`).
   - Liberación de VM y de handles (`NSEEL_code_free`, `NSEEL_VM_free`).
   - `NSEEL_VM_regvar`, recorrido de variables, creación de `region_context`.
   - `NSEEL_start()` / `NSEEL_quit()` y cualquier inicialización global.
   - Reservas de memoria grandes (`malloc`/`calloc` de la VM de 64 MiB).
   - Llamadas JNI desde el hilo de audio, callbacks a Java y logging (`__android_log_print`).
   - Lectura/escritura de archivos y secciones `@serialize`.
   - `@gfx` y cualquier operación de interfaz.
   - Bloqueos que puedan esperar a la UI (`jdsp_lock` ya existe y debe respetarse).
   - `@slider` completo si depende de cambios de UI: se ejecuta en el hilo de control.
   - `@block` solo debe contener operaciones de bajo coste; las operaciones costosas
     deben limitarse o rechazarse.

### 2.3 Funciones relevantes

| Función | Archivo | Nota |
| --- | --- | --- |
| `LiveProgConstructor` / `LiveProgDestructor` | `liveprogWrapper.c` | Crea y destruye la VM de LiveProg. |
| `LiveProgLoadCode` | `liveprogWrapper.c` | Limpia VM, registra `srate`, `spl0`, `spl1`, compila `@init` y `@sample`. |
| `LiveProgStringParser` | `liveprogWrapper.c` | Parser mínimo de `@init` y `@sample`; toma `jdsp_lock`. |
| `LiveProgProcess` | `liveprogWrapper.c` | Ejecuta por muestra y filtra NaN/Inf. No se modifica. |
| `NSEEL_VM_alloc`, `NSEEL_VM_free` | `nseel-compiler.c` | Ciclo de vida de VM. |
| `NSEEL_code_compile_ex`, `NSEEL_code_execute`, `NSEEL_code_free` | `nseel-compiler.c` | Compilación, ejecución y liberación de bloques. |
| `NSEEL_VM_regvar`, `NSEEL_VM_getvar`, `NSEEL_VM_enumallvars` | `nseel-compiler.c` | Variables de VM. |
| `NSEEL_VM_SetFunctionValidator` | `nseel-compiler.c` | Único control de funciones durante compilación. |
| `NSEEL_start`, `NSEEL_quit` | `nseel-compiler.c` | Inicialización global de EEL2; llamada desde el controlador. |
| `jdsp_lock`, `jdsp_unlock` | `jdspController.c` | Mutex de procesamiento. |
| `JamesDSPProcess`, `JamesDSPProcessCheckBenchmarkReady` | `jdspController.c` | Orden de procesamiento. |
| `JamesDSPInit`, `JamesDSPFree`, `JamesDSPSetSampleRate` | `jdspController.c` | Ciclo de vida de la DSP. |
| `JamesDSPWrapper_setLiveprog`, `process*`, `enumerateEelVariables`, `manipulateEelVariable` | `JamesDspWrapper.cpp` | Frontera JNI actual. |

## 3. Estructura propuesta

Se propone una biblioteca C11 independiente `jsfxhost` en:

```
app/src/main/cpp/jsfx-host/
  jsfx_host.h                 API pública del host
  jsfx_parser.c / .h          JSFXParser
  jsfx_metadata.c / .h        JSFXMetadata
  jsfx_slider_manager.c / .h  JSFXSliderManager
  jsfx_section_scheduler.c/.h JSFXSectionScheduler
  jsfx_instance.c / .h        JSFXInstance
  jsfx_runtime.c / .h         JSFXRuntime
  jsfx_compatibility.c / .h   JSFXCompatibility
  jsfx_audio_processor.c / .h JSFXAudioProcessor
```

Motivo de la ubicación: `app/src/main/cpp/CMakeLists.txt` compila automáticamente todo
`jdsp/*.c` dentro de `libjamesdsp` con `GLOB_RECURSE`. Un directorio propio con un target
estático explícito `jsfxhost`, enlazado a `jamesdsp`, evita mezclar el host con el motor y
permite crecer por etapas. Los módulos usan C con prefijo `jsfx_` y nombres públicos con
prefijo `JSFX`, según el estilo del proyecto.

### 3.1 Responsabilidades

| Módulo | Responsabilidad | Hilo |
| --- | --- | --- |
| `JSFXParser` | Separar cabecera y secciones (`@init`, `@slider`, `@block`, `@sample`, `@gfx`, `@serialize`). Sin ejecutar código. | Control |
| `JSFXMetadata` | Leer `desc:`, `tags:`, `sliderN:...` y opciones. | Control |
| `JSFXSliderManager` | Mantener valores de sliders, rangos, defaults y cambios pendientes. | Control / UI |
| `JSFXSectionScheduler` | Decidir qué sección ejecutar y cuándo (`@init` una vez, `@slider` al cambiar, `@block` por bloque, `@sample` por muestra). | Control + audio |
| `JSFXInstance` | Datos de una instancia: código, VM, handles, punteros de variables, memoria, estado. | Control |
| `JSFXRuntime` | Crear, compilar, publicar, reemplazar y destruir instancias. | Control |
| `JSFXCompatibility` | Validar secciones y funciones permitidas; informar de lo no soportado. | Control |
| `JSFXAudioProcessor` | Punto de entrada del audio: procesar un bloque con la instancia activa. | Audio |

### 3.2 Dependencias

```
jsfx-host (C11, estático)
  ├── depende de: Effects/eel2/ns-eel.h (solo API pública)
  ├── depende de: jdsp_header.h (tipos del controlador, si hace falta)
  └── NO depende de: libjamesdsp-wrapper, JNI, Android UI, Java, Kotlin

libjamesdsp (jamesdsp)
  └── enlaza jsfx-host y llama a JSFXAudioProcessor desde jdspController.c

libjamesdsp-wrapper (jamesdsp-wrapper)
  └── expone funciones JNI nuevas y aditivas; no cambia las existentes
```

No se añaden bibliotecas externas. `pthread` y `libm` ya están disponibles en Android
NDK. CMake 3.22.1 y las ABI actuales (`armeabi-v7a`, `arm64-v8a`, `x86`, `x86_64`) se
mantienen.

### 3.3 Diagrama de componentes

```
┌──────────────────────────── Android / Kotlin ───────────────────────────┐
│ JamesDspBaseEngine / UI / Editor                                         │
│        │ preferencias (Dispatchers.IO)              │ callbacks JNI     │
│        ▼                                             ▼                   │
│ JamesDspLocalEngine ───────────────► JamesDspWrapper.kt (JNI)            │
└──────────────────────────────────────┬───────────────────────────────────┘
                                       │ JNI (aditivo; API actual intacta)
┌──────────────────────────────────────▼───────────────────────────────────┐
│ libjamesdsp-wrapper (C++)                                                │
│  JamesDspWrapper.cpp (actual)  │  JsfxJni.cpp (propuesto, etapa 2)       │
└──────────────────────┬───────────────────────────────────────────────────┘
                       │ llamadas C
┌──────────────────────▼───────────────────────────────────────────────────┐
│ libjamesdsp (C)                                                          │
│  jdspController.c                                                        │
│    JamesDSPProcess ──► ... ──► LiveProgProcess (sin cambios)             │
│                         └────► JSFXAudioProcessor (nuevo, condicional)   │
│  jdsp_header.h (campos nuevos)                                           │
└──────────────────────┬───────────────────────────────────────────────────┘
                       │
┌──────────────────────▼───────────────────────────────────────────────────┐
│ jsfx-host (C11, estático)                                                │
│  JSFXAudioProcessor ──► JSFXSectionScheduler ──► JSFXRuntime/Instance    │
│  JSFXParser ──► JSFXMetadata ──► JSFXSliderManager                       │
│  JSFXCompatibility                                                       │
│                         │ usa API pública                                │
│                         ▼                                                │
│  Effects/eel2 (motor existente, SIN CAMBIOS)                             │
└──────────────────────────────────────────────────────────────────────────┘
```

### 3.4 Modelo de hilos y ciclo de vida

```
Hilo de interfaz / control                    Hilo de audio (proceso DSP)
────────────────────────────────              ─────────────────────────────
1. Leer archivo .jsfx
2. JSFXParser → JSFXMetadata
3. JSFXCompatibility (secciones/funciones)
4. JSFXSliderManager (valores)
5. JSFXRuntime crea JSFXInstance:
     NSEEL_VM_alloc()
     registrar variables (srate, spl0, spl1, sliders...)
     compilar @init y secciones activas
     ejecutar @init (control)
6. Publicar instancia (swap atómico)
                                              7. Por bloque:
                                                   leer instancia activa
                                                   @block
                                                   por muestra: @sample
                                                   filtrar NaN/Inf
                                              8. Devolver control
9. Script nuevo o disable/free:
     marcar inactiva, swap
     esperar fin de bloque o usar lock
     NSEEL_code_free() y NSEEL_VM_free()
```

`@gfx` nunca entra en el hilo de audio. Las operaciones de compilación, liberación, JNI y
archivos quedan en el hilo de control.

## 4. Archivos afectados por etapas futuras

| Etapa | Archivos | Cambio |
| --- | --- | --- |
| ETAPA 0 (actual) | `docs/jsfx/*.md`, `.github/workflows/build.yml` | Solo documentación y disparador de CI. Sin cambios funcionales. |
| ETAPA 1 | `app/src/main/cpp/jsfx-host/*`, `app/src/main/cpp/CMakeLists.txt` | Esqueleto compilable del host, sin procesar audio. |
| ETAPA 2 | `app/src/main/cpp/jsfx-host/jsfx_parser.*`, `jsfx_metadata.*`, `jsfx_slider_manager.*` | Parser y metadatos. |
| ETAPA 3 | `jsfx_instance.*`, `jsfx_runtime.*`, `jsfx_compatibility.*` | Compilación real de secciones y validación. |
| ETAPA 4 | `jsfx_section_scheduler.*`, `jsfx_audio_processor.*`, `jdspController.c`, `jdsp_header.h` | Integración en audio tras LiveProg. |
| ETAPA 5 | `app/src/main/cpp/libjamesdsp-wrapper/*`, `JamesDspWrapper.kt`, `JamesDspBaseEngine.kt` | JNI aditivo y ajustes de interfaz. |

## 5. Riesgos y decisiones pendientes

Riesgos principales:

1. **Memoria por VM**: ~64 MiB por `compileContext` por el `ram_state`. Varias
   instancias JSFX pueden agotar la memoria del proceso de audio.
2. **Motor EEL2 compartido**: sin registro público de funciones nativas; añadirlas
   requeriría tocar el motor, que está prohibido en esta etapa.
3. **Concurrencia**: `NSEEL_HOSTSTUB_EnterMutex/LeaveMutex` están vacíos;
   `nseel_evallib_stats` y `XLITTLE_ENDIAN` son globales; `globalLocker` se usa sin
   `pthread_mutex_init` visible. La compilación en paralelo no es segura.
4. **Salida global**: `EELStdOutExtension` guarda un único handler; dos hosts o dos
   instancias comparten salida.
5. **Ciclo de vida**: liberar VM antes que handles, o recompilar mientras el audio
   ejecuta, produce uso después de liberar.
6. **JSFX no soportado**: sliders, `@slider`, `@block`, `@gfx`, `@serialize`, funciones
   nativas JSFX (`slider_*`, `file_*`, `gmem`, `pdc_*`, etc.) no existen en este motor.
7. **Bucles infinitos o coste excesivo**: el intérprete EEL2 no tiene límite de
   instrucciones por ejecución.

Decisiones pendientes (ver también `IMPLEMENTATION_PLAN.md`):

- Número máximo de instancias JSFX y presupuesto de memoria.
- Lock único por DSP o lock separado para JSFX.
- Intercambio atómico de instancia frente a compilación bajo `jdsp_lock`.
- Estrategia para funciones nativas JSFX sin modificar EEL2.
- Política de rechazo de secciones no soportadas (`@gfx`, `@serialize`).
- Formato de persistencia de sliders (reutilizar convención `.eel` o formato propio).
