# ACBRE v2.0 — Informe de remediación y validación final

## 1. Resumen ejecutivo
Se corrigieron los hallazgos de la auditoría (`audit_report.md`) y se añadieron pruebas de comportamiento. Estado final: **34 pruebas pasan** (12 originales, sin eliminar ninguna, + 22 de remediación). La evidencia histórica (`adversarial.json`, `results.json`, `audit_report.md`) se conservó; los resultados nuevos están en `remediation_results.json` y `figures/remediation_*.png`.

Dictamen: **APTO PARA PROTOTIPO NATIVO**, solo como esqueleto C++ experimental en bypass. No autoriza integrar el DSP en el flujo de audio de RootlessJamesDSP. No hay validación perceptual ni medida de aliasing.

## 2. Tabla de hallazgos originales
| # | Sev. | Hallazgo | Estado |
|---|---|---|---|
| 1-4 | Crítico | Eventos espurios en silencio; Amount doble; estado SRE; base HRE | Corregidos (auditoría previa) |
| 5 | Alto | Filtro DC por bloque con estado cero; saltos en límites | Corregido |
| 6 | Alto | USVM fusionaba por frecuencia entre eventos/componentes | Corregido |
| 7 | Alto | Transitorio BEI con umbral absoluto 0.01 | Corregido |
| 8 | Medio | EMA DBE no se congelaba en transitorios | Corregido |
| 9 | Medio | SIE sin estimación de fase | Corregido |
| 10 | Medio | True peak 2x aproximado | Evaluado y ampliado a 8x; sesgo documentado |
| 11 | Medio | Leakage FFT en HRE | Corregido con proyección directa |
| 12 | Medio | Selección de banda BEI con múltiples fundamentales | Estrategia conservadora + limitación documentada |
| 13 | Medio | MPM con ruido / errores de octava | Mejorado con `f_hint`, umbral y abstención |
| 14 | Medio | OIM cuando x ya excede headroom | Alternativa 3 adoptada y documentada |
| 15-17 | Bajo | Pruebas de ejecución; reporte exagerado; rendimiento Python | Corregidos/documentados |

## 3. Corrección aplicada a cada hallazgo
- **5 (OIM):** `OIM` con estado persistente del filtro DC (`sosfilt` con `zi`) y ganancia de limitación suavizada por rampa entre bloques. Si `peak(x) > headroom` se usa la alternativa 3: se conserva x, se pasa v, se marca `headroom_exceeded=True` y no se oculta clipping previo. Se añadió retención de 50 ms de la decisión para consistencia entre tamaños de bloque.
- **6 (USVM):** dedup solo para mismo `(event_id, component_id, type)` con f0 dentro del 3%; agrupación entre componentes distintos solo dentro del mismo evento, con f0 dentro de 1% (EPS_GROUP) y al menos un parcial solapado con fase alineada ≤30°. Voces de eventos distintos o componentes con parciales disjuntos permanecen separadas. Fase por voz indexada por `(event_id, component_id, round(f,3))`; alineación temporal con constante de 0.1 s.
- **7 (BEI):** transitorio por salto relativo `energy > 1.5*energy_prev` y `energy > 2*E_ref` con referencia EMA lenta (0.5 s), suelo absoluto solo contra ruido numérico y refractario de 80 ms. Segmentación de evento por transitorio, silencio o salto de f0 >5%. Emite KICK con f0 rastreado si el ataque baja la periodicidad.
- **8 (DBE):** `E_ref` se congela durante transitorios (`transient=True`), se reanuda con EMA lenta y decae en silencio. Se añadió suavizado rápido de energía (20 ms) y lowpass con estado entre bloques.
- **9 (SIE):** `phase_difference` con coherencia Welch promediada (válida solo si coherencia ≥0.7), fase y frecuencia del espectro cruzado completo, retorno `valid=False` con energía casi nula o ruido decorrelacionado. Documentado: resolución `fs/N` y fase dominante no única en banda ancha.
- **10 (True peak):** `true_peak` usa sobremuestreo 8x por defecto. En seno fs/4 a 45° el pico real 1.0 da 1.0134: sesgo observado +1.34%; a 16x/32x el valor converge a 1.0134. No es exacto; coste 8x.
- **11 (HRE):** `_fft_partials` usa proyección DFT directa con ventana Hann en cada frecuencia armónica exacta (sin desajuste de bin). Error de amplitud ≤0.5% en 60/61.3/63.7 Hz. Se añadió ventana de análisis de 2048 con corrección de fase por desplazamiento.
- **12 (BEI):** detección de conflictos entre bandas por relación armónica; `multi_f0=True` si hay fundamentales independientes y se exige periodicidad ≥0.8 para seleccionar. Limitación: no hay multi-f0 completo; dos fundamentales en la misma banda pueden dar un subarmónico común (p. ej. 50+130 Hz → 25.8 Hz) o el dominante. No se inventan eventos adicionales.
- **13 (MPM):** selección clásica de primer pico sobre umbral, `f_hint` opcional por continuidad temporal, `p_min=0.35`, `p_min` y consenso con YIN en BEI: si ambos detectores difieren >5% y ninguno tiene p≥0.9/0.95, BEI se abstiene. A SNR 0 y -5 dB BEI no emite eventos; a 10 dB detecta ~63.7 Hz; a 20 dB ~60 Hz.
- **14 (OIM):** documentado en 5. Alternativa 3 explícita; la transparencia estricta del camino original se mantiene y el exceso se reporta.

## 4. Archivos y funciones modificados
`output_integrity.py` (`dc_remove`, `true_peak`, `OIM`, `apply`, `_limit_fit`), `unified_synthesis_voice_manager.py` (`_dedup`, `_compatible_group`, `_group_compatible`, `process`), `bass_event_intelligence.py` (`push`, `analyze`, `_window`), `dynamic_bass_engine.py` (`process`), `stereo_integrity.py` (`phase_difference`, `metrics`), `harmonic_reconstruction.py` (`_project`, `_fft_partials`, `process`), `fundamental_restoration.py` (`_project`, `_measure`, `process`), `subharmonic_reconstruction.py` (`process`), `mpm_detector.py` (`mpm`), `energy_budget.py` (`apply_budget`), `acbre_simulator.py` (`process`, `set_fs`), `metrics.py` (`continuity_normalized`), `tests/test_core.py`, `tests/test_remediation.py` (nuevo), `run_remediation_validation.py`, `run_validation_supplement.py` (nuevos), `report/report.md` (nota de auditoría).

## 5. Justificación matemática
- **DC:** filtro IIR de primer orden con estado `zi` persistente; procesar solo v respeta y = x + v.
- **Energía:** `apply_budget` usa `E_combined = mean((Σv)²)` en lugar de `Σ mean(v_i²)`. El término cruzado `cross = E_combined - ΣE_i` se reporta; la reducción se calcula con `sqrt(B_total/E_combined)`. Con contribuciones opuestas el presupuesto no reduce de más; con contribuciones en fase reduce de forma realista.
- **USVM:** la suma de fasores solo es válida para parciales de la misma frecuencia con identidad de evento; por eso la fase se conserva por voz y la fusión exige solapamiento y fase compatible.
- **HRE/FRE:** la proyección directa `2|Σ x w e^{-j2πfn/fs}|/Σw` elimina el error de bin; con ventana de 2048 y corrección de fase `2πf·offset/fs` la síntesis se alinea al bloque actual.
- **FRE:** umbral de ausencia relativo `A0 < 0.05·A1` tolera leakage; `theta_weak=0.3` conserva la distinción débil. La fase de fundamental ausente es heurística (no existe en la señal): se ancla en 0 y corre libre para continuidad.
- **SRE:** la fase se ancla solo al activar (ambigüedad de fase no resoluble) y luego avanza libre; no se afirma fase verdadera. Arming y suavizados son temporales (0.053 s, 0.1 s, 50 ms), no por número de bloques.
- **BEI:** detección invariante a nivel por cociente de energías; umbral absoluto solo como suelo numérico `1e-10`.

## 6. Pruebas originales
Las 12 pruebas de `tests/test_core.py` siguen pasando. Se fortalecieron:
- `test_fre_absent`: exige `GENERATE` real con frecuencia 60 Hz.
- `test_sre_phase_not_true`: ahora verifica estados ARMED→ACTIVE, frecuencia f0/2 y reset por evento.
- `test_continuity`: exige continuidad normalizada <0.15 (valor real ~0.015 en el escenario de prueba).

## 7. Pruebas nuevas (`tests/test_remediation.py`)
22 pruebas: continuidad OIM en bloques 64–1024 y vs procesamiento continuo; DC permanente; headroom con x>H; dedup por identidad; no fusión entre eventos con igual frecuencia y con frecuencias a <3%; agrupación misma evento/componentes compatibles; no agrupación con fase opuesta; SRE+HRE separados; DBE+sinusoide separados; transitorio BEI a -6,-12,-24,-36,-48 dB con mismo tiempo de detección; ruido sin eventos; abstención a 0 dB; bajo sostenido sin falsos transitorios; congelación EMA DBE; sin boost tras silencio; fase SIE ±90° y rechazo de silencio/ruido; true peak 8x vs 16x; HRE no bin-centered; MPM con hint a 10 dB; términos cruzados de presupuesto.

## 8. Resultados cuantitativos
- Pruebas: **34 passed** (141 s).
- YIN/MPM en senos puros 25–200 Hz: error relativo <0.001 (auditoría); con ruido: 20 dB ~60.2/59.9 Hz, 10 dB ~63.7 Hz, ≤5 dB BEI se abstiene.
- HRE amplitud no bin-centered: 1.003/0.505/0.252 (verdad 1.0/0.5/0.25).
- SIE fase: 89.9–90.1° esperado 90°; coherencia 0.978; ruido decorrelacionado coherencia 0.53 → inválido.
- True peak: sesgo +1.34% en el peor caso de prueba (fs/4, 45°), estable de 8x a 32x.
- OIM continuidad normalizada: ≤0.009 en bloques 64–1024 (señal seno), ≤0.015 en ACBRE con bajo sostenido (128–512), 0.044 con bloque 1024 (arranque/transitorio de evento).
- ACBRE completo (bajo sostenido 0.5 s, ΔE añadida): bloque 64: 0.6000/2e-5; 128: 0.6000/6e-5; 256: 0.6028/2.5e-4; 512: 0.6012/9.1e-4; 1024: 0.6044/3.3e-3 (E_out/E_added). Dependencia residual de bloque documentada.
- Escenarios combinados (`remediation_results.json`): kick+bass y=+0.15 E; two_close_f0 separa 4 voces y añade +0.091 E; weak_fund añade +0.0094 E (3 voces); clipping preserva pico de entrada 0.9 y añade v (pico salida 0.99, headroom excedido reportado); estéreo con fase 90° conserva 90.09° (PER_CHANNEL); 44.1/48 kHz E_out 0.6013/0.6034.
- Ruido: E_out≈E_in, sin voces generadas (0 cambios audibles).
- Presupuesto: `B_used == E_combined`, `B_used ≤ B_total`, bypass exacto Amount=0 (E_out=E_in, flag bypass), Amount monótono: 0 → 0.6613 (E_added 0), 0.5 → 0.6673 (0.00392), 1.0 → 0.6679 (0.00455).
- CPU Python (simulador): 2–6 s por 0.5 s de señal según escenario (no es rendimiento C++ tiempo real).

## 9. Comparación antes/después
- Continuidad normalizada (figura `remediation_continuity.png`): bombo/casos históricos pasan de saltos de bloque (raw 1.4 en bombo) a valores comparables al contenido espectral; en bajo sostenido OIM pasa de ~0.1–0.16 a ≤0.015 (128–512).
- Silencio: antes B_used=0.008 espurio; ahora 0.
- Amount: antes doble escala; ahora presupuesto y salida comparten escala y Amount=0 es bypass exacto.
- USVM: antes 60/61 Hz de eventos distintos se fusionaban en 1 voz; ahora 2 voces. Mismo evento FRE+HRE compatibles se agrupan en 1; SRE+HRE y fases opuestas quedan separados.
- DBE: E_ref ya no sigue transitorios; sin boost tras silencio.
- HRE/FRE: antes el análisis por bloque de 512 muestras daba 0 parciales útiles en fundamental débil; ahora usan ventana de 2048 y sintetizan (HRE 0.00041 E, FRE 0.00306 E en ablación).
- SRE: fase envuelta y libre tras anclaje; ya no hay saltos de π por bloque.
- Presupuesto: antes sumaba energías; ahora incluye términos cruzados.

## 10. Figuras comparativas
`report/figures/remediation_continuity.png`, `remediation_amount.png`, `remediation_ablation.png`, `remediation_blocks.png`. Figuras originales conservadas en `figures/`.

## 11. Regresiones detectadas y corregidas durante la remediación
- `OIM` con limitación por bloque generaba saltos al cambiar el objetivo de ganancia; se corrigió con rampa y retención de 50 ms.
- `USVM` indexaba la fase por frecuencia redondeada a 6 decimales; al variar f0 ligeramente se reiniciaba la voz. Corregido a 3 decimales.
- `SRE` tenía el ancla de fase sin envolver (la fase derivaba) y suavizado por bloque; corregido con envoltura y constantes temporales.
- `FRE._measure` usaba bins FFT; con bloques pequeños (f0 < resolución) leía DC/leakage y generaba fundamentales falsas en un bloque. Corregido con proyección directa y umbral relativo.
- `DBE` usaba RMS por bloque; bloques cortos producían ganancia dependiente de la fase del bajo. Corregido con energía suavizada 20 ms.
- `HRE/FRE` con bloques cortos tenían resolución insuficiente; ahora reciben ventana de análisis 2048 con corrección de fase.

## 12. Hallazgos no resueltos / limitaciones declaradas
- **Multi-f0:** BEI no implementa multi-f0 completo; dos fundamentales pueden resolverse como subarmónico común o dominante. No se sintetiza multi-f0.
- **Fase SRE/FRE ausente:** heurística; la fase verdadera no está en la señal y no se recupera.
- **True peak:** sesgo ~+1.3% en el caso de prueba; no es exacto.
- **SIE:** la fase es dominante en la banda 20–500 Hz; en señales anchas no hay una fase única; resolución fs/N.
- **Bloques:** ACBRE mantiene dependencia residual del tamaño de bloque (E_added 2e-5–3.3e-3 en bajo sostenido; continuidad 0.044 a 1024). Aceptable para referencia, no invariante exacta.
- **Rendimiento/CPU/RAM:** medido solo en Python; no extrapolable a C++ tiempo real.
- **Percepción y aliasing:** no se realizaron pruebas de escucha ni medición de intermodulación/aliasing; no se afirma mejora acústica.
- **Calibración:** umbrales (theta_weak/suff/absent, A_min, p_decay, pesos del presupuesto, ventanas BEI) siguen pendientes de material musical real.

## 13. Decisiones que requieren aprobación
1. **Headroom cuando x > H:** se eligió la alternativa 3 (preservar x, añadir v, reportar `headroom_exceeded`). Si se prefiere limitar estrictamente x+v, habrá que aceptar atenuar x (rompe transparencia) o atenuar v (puede alterar el efecto). Requiere aprobación de diseño.
2. **Agrupación USVM:** se fijó EPS_GROUP=1% y tolerancia de fase 30° solo para componentes del mismo evento. No es una tolerancia universal nueva; se puede calibrar.
3. **Umbral de ausencia FRE:** theta_absent=0.05 relativo a A1; justificado por leakage medido (~0.016 en ausente, ~0.10 en débil). Confirmar con material real.

## 14. Dictamen final
**APTO PARA PROTOTIPO NATIVO** (esqueleto C++ experimental en bypass, sin integrar procesamiento en RootlessJamesDSP). El modelo matemático y la referencia están suficientemente validados para iniciar un esqueleto en bypass; las limitaciones de la sección 12 no comprometen la estabilidad del modelo, pero deben resolverse antes de una integración funcional o de afirmar validación perceptual. No se inició C++ ni integración Android.
