# JSFX Host — Compatibilidad con EEL2

Estado: **análisis únicamente**. No se declara compatibilidad JSFX. No se modificó el
motor EEL2.

## 1. Qué es el motor actual

El directorio `app/src/main/cpp/libjamesdsp/Main/libjamesdsp/jni/jamesdsp/jdsp/Effects/eel2`
contiene un motor EEL2 con extensiones de Cockos/WDL. En esta integración se compila con
`glue_port.h`, un intérprete de bytecode portable:

- `NSEEL_VM_alloc()` reserva un `compileContext` con `calloc`.
- Cada VM tiene su propio `ram_state`, tabla de variables, tabla de funciones locales y
  estado de compilación.
- `NSEEL_code_compile_ex()` traduce el texto a bytecode y crea un `codeHandleType` con
  `code`, `workTable`, `ramPtr` y `code_stats`.
- `NSEEL_code_execute()` llama a `GLUE_CALL_CODE()`, que ejecuta el bytecode con pila
  local en el stack de la llamada.

No es un JIT nativo en esta plataforma. El motor incluye: operadores aritméticos,
funciones definidas por el usuario, namespaces (`this.`, `instance.`), cadenas,
comparaciones, bucles, `mem`/`gmem`-like memory a través de `ram_state`, funciones de
análisis (STFT, FFT, filtros, matrices, HPFloat), `printf`/`sprintf`, hilos abstractos
(`pthread`), etc.

## 2. API pública disponible

Declarada en `ns-eel.h`:

| Función | Uso |
| --- | --- |
| `NSEEL_start()` / `NSEEL_quit()` | Inicializa y libera estado global (`precompute_lpfcoeff`, `initFFTData`, `srand`, `XLITTLE_ENDIAN`). Llamadas una vez en `JamesDSPGlobalMemoryAllocation/Deallocation`. |
| `NSEEL_VM_alloc()` | Crea una VM nueva. |
| `NSEEL_VM_free(ctx)` | Libera la VM. Requiere que todos los handles ya estén liberados. |
| `NSEEL_VM_freevars(ctx)` | Libera variables, tabla y `region_context`. No libera handles ni `pblocks`. |
| `NSEEL_init_memRegion(ctx)` | Crea un `region_context` nuevo (usado tras `NSEEL_VM_freevars`). |
| `NSEEL_VM_regvar(ctx, name)` | Registra una variable y devuelve `float *`. |
| `NSEEL_VM_getvar(ctx, name)` | Obtiene una variable existente. |
| `NSEEL_VM_enumallvars(ctx, fn, user)` | Recorre variables. |
| `NSEEL_VM_remove_unused_vars` / `clear_var_refcnts` / `remove_all_nonreg_vars` | Gestión de referencias de variables. |
| `NSEEL_VM_SetFunctionValidator(ctx, fn, user)` | Permite rechazar funciones durante la compilación. |
| `NSEEL_VM_SetStringFunc(ctx, fn)` | Reemplaza el callback de creación de cadenas. |
| `NSEEL_code_compile(ctx, code, lineoffs)` | Compila un bloque con flags 0. |
| `NSEEL_code_compile_ex(ctx, code, lineoffs, flags)` | Compila con `COMMONFUNCS` (1) o `COMMONFUNCS_RESET` (2). |
| `NSEEL_code_execute(handle)` | Ejecuta el bytecode. |
| `NSEEL_code_free(handle)` | Libera los bloques del handle. |
| `NSEEL_code_getcodeerror(ctx)` / `NSEEL_code_geterror_flag(ctx)` | Error de compilación del último bloque. |
| `NSEEL_code_getstats(handle)` / `NSEEL_getstats()` | Estadísticas. |
| `NSEEL_HOSTSTUB_EnterMutex/LeaveMutex` | Stubs que el host debe implementar. En este proyecto están vacíos en `liveprogWrapper.c:1-2`. |

## 3. Cómo compilar varios bloques en una VM

Patrón válido:

```c
NSEEL_VMCTX vm = NSEEL_VM_alloc();
float *srate = NSEEL_VM_regvar(vm, "srate");
float *spl0  = NSEEL_VM_regvar(vm, "spl0");
float *spl1  = NSEEL_VM_regvar(vm, "spl1");
*srate = fs;

NSEEL_CODEHANDLE init = NSEEL_code_compile_ex(vm, "@init code", 0,
                                              NSEEL_CODE_COMPILE_FLAG_COMMONFUNCS);
if (!init) { error = NSEEL_code_getcodeerror(vm); }
NSEEL_code_execute(init);

NSEEL_CODEHANDLE sample = NSEEL_code_compile(vm, "@sample code", 0);
if (!sample) { error = NSEEL_code_getcodeerror(vm); }
```

Notas:

- El texto que se pasa a `NSEEL_code_compile*` **no debe contener** las cabeceras
  `@init`, `@sample`, etc. El motor no entiende esas marcas; el parser del host debe
  separar el texto por sección.
- `@init` se compila con `COMMONFUNCS` para que las funciones definidas en init estén
  disponibles en bloques posteriores. Si se usa `COMMONFUNCS`, liberar primero los
  handles posteriores y al final el de init.
- Para recompilar con el mismo VM, LiveProg hace:
  `NSEEL_VM_freevars(vm)`, `NSEEL_init_memRegion(vm)`, `memset(ram_state, 0, ...)`,
  vuelve a registrar variables y recompila. Antes debe liberar los handles viejos.
  Esto es específico de LiveProg y reside en `liveprogWrapper.c`; el host JSFX debe
  implementar su propia política sin tocar ese archivo.
- `NSEEL_code_compile_ex()` libera `tmpblocks_head`, `blocks_head` y `blocks_head_data`
  al inicio de cada compilación. No es seguro compilar mientras otra hebra ejecuta código
  de la misma VM.

## 4. Memoria y ciclo de vida

```
NSEEL_VM_alloc()
  └── compileContext (calloc)
        ├── ram_state[1<<24]  (~64 MiB)
        ├── varTable_*        (bloques de 64 variables)
        ├── region_context    (cadenas y objetos)
        ├── pblocks           (datos persistentes de compilación)
        └── functions_local/common

NSEEL_code_compile_ex()
  └── codeHandleType
        ├── code / workTable  (bloques)
        ├── ramPtr = ctx->ram_state
        └── stats
```

Orden de liberación correcto:

1. `NSEEL_code_free(handle)` de cada bloque (los que usan `COMMONFUNCS` al final).
2. `NSEEL_VM_free(vm)` (llama internamente a `NSEEL_VM_freevars` y libera `pblocks`).

Riesgos detectados en el motor/uso actual (no se corrigen en esta etapa):

- `NSEEL_code_free()` no pone el puntero a `NULL`; el llamador debe hacerlo.
- `NSEEL_VM_free()` no libera handles; si se llama antes de `NSEEL_code_free()`, los
  handles apuntan a memoria liberada.
- `NSEEL_VM_freevars()` libera `region_context`; después hace falta
  `NSEEL_init_memRegion()` si se va a seguir compilando o ejecutando código que use
  cadenas.
- `NSEEL_init_memRegion()` no comprueba si ya existe un `region_context`; llamarlo dos
  veces sin `NSEEL_VM_freevars()` filtra memoria.
- `nseel_evallib_stats` es un array global que se modifica en compilación y liberación
  (`nseel-compiler.c:95`, `NSEEL_code_getstats`). No es atómico.
- `XLITTLE_ENDIAN` es global y lo inicializa `NSEEL_start()`.
- `compileContext.globalLocker` se usa en `_eel_lockThread`/`_eel_unlockThread`, pero no
  se inicializa en `NSEEL_VM_alloc()`.
- `EEL_STRING_STDOUT_WRITE` es global: con `CUSTOM_CMD` usa `writeCircularStringBuf` del
  único handler de `EELStdOutExtension.c`; en Android sin `CUSTOM_CMD` usa
  `__android_log_print` directamente.
- `NSEEL_VM_SetFunctionValidator()` solo filtra durante la compilación; no añade
  funciones.

## 5. Tabla de compatibilidad (preliminar, sin declarar soporte)

| Elemento JSFX | Estado en EEL2 actual | Nota |
| --- | --- | --- |
| Expresiones, variables, `+ - * / ^`, comparaciones | Disponible | Base de EEL2. |
| Funciones definidas por el usuario | Disponible | Namespaces y funciones locales. |
| Bucles `loop`, `while` | Disponible | Sin límite de instrucciones. |
| `srate`, `spl0`, `spl1`, `num_ch` | Parcial | `srate`, `spl0`, `spl1` se registran como variables; `num_ch` no existe por defecto. |
| Comentarios `//` y `/* */` | Disponible | Tokenizador EEL2. |
| Cadenas y `printf`/`sprintf` | Disponible | Salida global/log; no usar en audio. |
| Funciones de memoria (`mem`, `gmalloc`/`gmem`) | Parcial | `ram_state` existe, pero las funciones nativas JSFX no están registradas. |
| Secciones `@init` | No en el motor | Las separa el parser del host; LiveProg solo separa `@init`/`@sample`. |
| Sección `@slider` | No en el motor | Debe implementarla el host. |
| Sección `@block` | No en el motor | Debe implementarla el host. |
| Sección `@sample` | No en el motor | El host la ejecuta por muestra. |
| Sección `@gfx` | No en el motor | Requiere UI; fuera de alcance inicial. |
| Sección `@serialize` | No en el motor | Requiere formato propio; fuera de alcance inicial. |
| `slider1..sliderN` y cabeceras `sliderN:...` | No en el motor | Solo variables si el host las registra; la UI actual parsea `.eel`. |
| Funciones nativas JSFX (`slider_*`, `slider_next_chunk`, `pdc_*`, `file_*`, `gmem_*`, `set_*`, `freembuf`, etc.) | No disponibles | No hay API pública de registro; requiere decisión de diseño. |
| `@gfx` y gráficos | No disponible | No implementar en esta etapa. |

## 6. Consecuencias para el diseño

1. El host JSFX necesita su propio parser de secciones; no puede reutilizar
   `LiveProgStringParser` porque solo entiende `@init` y `@sample` y además está protegido
   por las reglas de no modificación de LiveProg.
2. Cada instancia JSFX debe tener su propia VM EEL2. No se debe compartir una VM entre
   scripts.
3. Antes de compilar, el host debe registrar todas las variables que el script espera
   (`srate`, `spl0`, `spl1`, sliders y variables del host). Las variables no registradas
   que el código crea igualmente son locales de la VM.
4. La validación de funciones debe usar `NSEEL_VM_SetFunctionValidator()` en la etapa de
   compilación. La lista inicial puede bloquear funciones de sistema, archivos, hilos y
   salida; la lista exacta es una decisión pendiente.
5. Si en el futuro se necesitan funciones nativas JSFX, hay dos caminos: ampliar la tabla
   del motor (prohibido en esta etapa) o emular esas funciones mediante variables y
   código EEL generado desde el host (sin tocar el motor). La segunda opción debe
   evaluarse antes de implementar.
6. El límite de memoria de 64 MiB por VM obliga a limitar instancias o a evaluar un
   cambio futuro en la configuración del motor (también fuera de esta etapa).
