# JSFX Host — Seguridad

Estado: **análisis y requisitos**. No hay código JSFX ejecutándose todavía.

## 1. Modelo de amenaza

Un archivo JSFX (`*.jsfx` o similar) es contenido no confiable:

- Puede venir de presets, descargas o edición manual.
- Puede contener código EEL2 arbitrario, bucles, cadenas, funciones de análisis o
  llamadas a funciones nativas.
- Puede ser grande, usar muchos sliders, declarar mucho código o intentar consumir
  memoria/CPU.
- Puede provocar NaN/Inf, errores de compilación o bloqueos.

Activos a proteger:

- El hilo de audio (latencia, estabilidad, sin bloqueos ni asignaciones).
- La memoria del proceso de audio (VM de 64 MiB cada una).
- La API JNI existente y LiveProg.
- Los archivos del usuario y la interfaz.

## 2. Hallazgos en el código existente (sin corregir en esta etapa)

Estos hallazgos son del sistema actual. La regla de esta etapa es no modificar
`liveprogWrapper.c` ni el motor EEL2; se documentan para que el host JSFX no repita los
mismos errores.

| Hallazgo | Ubicación | Impacto |
| --- | --- | --- |
| Reserva con `malloc(strLen)` y uso de `strcpy` | `liveprogWrapper.c:117-146` | Posible desbordamiento si el texto no tiene terminador o las longitudes cambian. |
| `jdsp_unlock(dsp)` adicional en JNI | `JamesDspWrapper.cpp:623` | Desbloqueo sin lock correspondiente; comportamiento indefinido, marcado como workaround. |
| `NewStringUTF(errorString)` sin comprobar `NULL` | `JamesDspWrapper.cpp:636` | Fallo si no hay cadena de error. |
| `JNIEnv *` guardado en `alloc` y usado en callbacks | `JamesDspWrapper.cpp:85-90, 737-747` | Un callback desde el hilo de audio puede usar un `JNIEnv` de otro hilo. |
| `NSEEL_HOSTSTUB_EnterMutex/LeaveMutex` vacíos | `liveprogWrapper.c:1-2` | No hay protección real para uso concurrente. |
| `nseel_evallib_stats` y `XLITTLE_ENDIAN` globales | `nseel-compiler.c:95, 4707` | Condiciones de carrera si se compila en paralelo. |
| `globalLocker` sin inicializar | `nseel-compiler.c` / `NSEEL_VM_alloc` | `lockThread`/`unlockThread` pueden operar sobre un mutex no inicializado. |
| Handler de salida único y global | `EELStdOutExtension.c` | JSFX y LiveProg comparten salida; un callback erróneo afecta a ambos. |
| VM de ~64 MiB por instancia | `ns-eel-int.h` / `ns-eel.h` | Agotamiento de memoria con pocas instancias. |
| Sin límite de instrucciones | `glue_port.h` | Un bucle mal escrito puede colgar el hilo de audio. |
| `printf`/`sprintf` pueden llamar a JNI/log | `nseel-compiler.c:2318-2362`, `ns-eel.h` | Coste y riesgo si se ejecuta en audio. |

## 3. Requisitos de seguridad para JSFXHost

### 3.1 Compilación y validación

- Todo parseo, compilación y validación ocurre en el hilo de control.
- Limitar el tamaño de entrada (por ejemplo, un máximo configurable de bytes por
  script). Rechazar entradas mayores antes de reservar memoria proporcional.
- Rechazar scripts vacíos o sin secciones ejecutables.
- Limitar número de sliders, secciones y variables.
- Usar `NSEEL_VM_SetFunctionValidator()` para aplicar una política de funciones
  permitidas durante la compilación.
- Rechazar o marcar como no soportadas las secciones `@gfx` y `@serialize` en la etapa
  inicial.
- No confiar en los metadatos (`desc:`, `tags:`, rangos de sliders): validar rangos,
  pasos y valores por defecto.

### 3.2 Aislamiento de memoria

- Cada script tiene su propia VM y su propio `compileContext`.
- Limitar el número máximo de instancias activas y el presupuesto total de memoria.
- No compartir punteros `float *` entre VMs.
- Liberar handles antes de liberar la VM; poner punteros a `NULL` tras liberar.
- No exponer `ram_state` ni la tabla de variables a Java sin copia y validación.

### 3.3 Integridad del audio

- Sanear la salida de `@sample`: sustituir NaN/Inf por 0, como hace LiveProg.
- Limitar el tiempo o el número de bloques de una instancia si se detecta coste
  excesivo (estrategia pendiente; el motor no ofrece interrupción).
- No ejecutar en el hilo de audio: parseo, compilación, liberación, `malloc`, JNI,
  logging, archivos, `@gfx`, `@serialize`.
- No usar `printf`/`sprintf` dentro de `@sample`; si se permite en `@init`, redirigir
  la salida a un buffer propio y no a callbacks JNI en audio.

### 3.4 Concurrencia

- Un mutex por host o intercambio atómico de instancia; nunca liberar mientras el
  audio ejecuta.
- No reutilizar `EELStdOutExtension` para callbacks de audio.
- No confiar en `NSEEL_HOSTSTUB_*` vacíos para sincronizar VMs.
- Si se compilan scripts en paralelo, serializar las compilaciones globales o evitar
  compartir estado global del motor (`NSEEL_start/quit`, estadísticas).

### 3.5 Archivos y red

- El host no debe ejecutar lectura/escritura de archivos desde código JSFX en la etapa
  inicial.
- La carga del archivo se hace desde la capa Android/Kotlin con las rutas permitidas por
  la app, como ya ocurre con LiveProg.
- No añadir red, descargas automáticas ni ejecución de binarios.

### 3.6 JNI

- Las funciones JNI nuevas validan `self`, handle, cadenas y longitudes.
- No se cambia la firma de las funciones existentes.
- Las cadenas se copian antes de usarlas; no se guarda `GetStringUTFChars` más allá de
  la llamada.
- No se llama a callbacks Java desde el hilo de audio.

## 4. Riesgos residuales

- El intérprete EEL2 no permite interrumpir un bucle infinito sin cambiar el motor. La
  mitigación posible es análisis estático conservador y límites de uso; queda como
  decisión pendiente.
- `NSEEL_VM_SetFunctionValidator()` no elimina funciones ya compiladas en handles
  existentes; se aplica en cada compilación nueva.
- Las funciones matemáticas/FFT del motor pueden consumir mucha CPU con argumentos
  grandes; deben incluirse en la política de funciones o limitarse.
- Las cadenas creadas en `region_context` crecen con cada ejecución que cree literales
  nuevos; el host debe controlar el número de llamadas a `@slider`/`@init` y no crear
  instancias en bucle.

## 5. Criterios de aceptación de seguridad

- Ningún script puede provocar escritura fuera de su VM ni acceso a otro script.
- Deshabilitar JSFX deja el comportamiento de LiveProg idéntico.
- Ninguna ruta de audio llama a JNI, `malloc`, compilación o logging.
- Un script inválido devuelve error y no deja la VM en estado inconsistente.
- La liberación de una instancia es segura frente a un bloque de audio en curso.
