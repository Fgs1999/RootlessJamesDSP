# ACBRE v2.0 — Auditoría independiente del simulador

## 1. Arquitectura real del simulador
Módulos en `simulator/`: signal_generator, yin_detector (YIN/CMND), mpm_detector (NSDF/MPM), bass_event_intelligence (BEI multibanda), dynamic_bass_engine (DBE), harmonic_reconstruction (HRE), subharmonic_reconstruction (SRE), fundamental_restoration (FRE), unified_synthesis_voice_manager (USVM), stereo_integrity (SIE), output_integrity (OIM), energy_budget, metrics, acbre_simulator (orquestador), tests.

Flujo por bloque: historial compartido -> BEI -> métricas estéreo -> DBE (solicitud REINFORCE) -> FRE/HRE/SRE (solicitudes GENERATE) -> USVM (dedup/fusión/presupuesto/síntesis) -> SIE (colocación) -> OIM (headroom/DC) -> salida.

## 2. Correspondencia con ACBRE v2.0
Correspondencia general buena. Desviaciones corregidas durante la auditoría:
- DBE se representa como solicitud REINFORCE con referencia a señal candidata (no sinusoidal), compatible con USVM.
- Presupuesto incluye término de correlación.
- SRE no afirma fase verdadera; usa anclaje por correlación.
- FRE distingue fundamental ausente vs débil.

## 3. Auditoría matemática por módulo
- YIN/CMND: correcto; error relativo < 0.001 en senos puros 25–200 Hz.
- MPM/NSDF: correcto en señales limpias; degradación con ruido (octava a SNR 5 dB).
- BEI: multibanda 8192/4096/2048. Transitorio por derivada de energía. Clasificación KICK/SUSTAINED/UNKNOWN.
- DBE: energía RMS², EMA, ganancia con attack/release, protección contra ruido. Conversión dB/lineal correcta (20·log10 para amplitud).
- HRE: FFT con Hann, normalización por suma de ventana, acumulador de fase con alineación suave.
- SRE: anclaje por correlación, continuidad de oscilador, inhibición.
- FRE: casos débil/ausente/ambigua/suficiente/no periódica.
- USVM: dedup por (event,type,f0) tolerancia relativa 3%; fusión fasorial; prioridades; presupuesto.
- SIE: correlación, ILD, mid/side; modos CENTER/PER_CHANNEL.
- OIM: headroom sobre x+v, DC solo sobre contribución, true peak por sobremuestreo 2x.

## 4. Resultados de pruebas originales
12/12 pruebas automatizadas correctas. Algunas solo verifican ejecución (test_sre_phase_not_true). No equivalen a validación acústica.

## 5. Resultados de pruebas adversariales
Escenarios ejecutados (run_adversarial.py): seno, armónicos, bombo, bajo eléctrico, ataque rápido, fundamental débil, fundamental ausente, dos fundamentales, ruido, clipping, estéreo correlacionado/decorrelacionado, diferencia de fase, silencio, barrido, cambio brusco, fs 44.1k, tamaños de bloque. Métricas en adversarial.json. Hallazgos: clicks en bombo (continuidad 1.4), fusión de frecuencias cercanas en USVM, limpieza de silencio tras corrección.

## 6. Hallazgos clasificados por severidad

### CRÍTICO (resueltos durante la auditoría)
1. BEI generaba eventos espurios en silencio (periodicidad 0 pero f0 seleccionado). Archivo: bass_event_intelligence.py::analyze. Evidencia: B_used=0.008 en silencio. Corrección: retornar None si periodicidad < 0.7. Prueba: silencio E_out=0.
2. Amount se aplicaba dos veces (presupuesto no escalado + salida escalada). Archivo: acbre_simulator.py, unified_synthesis_voice_manager.py. Corrección: pasar amount a apply_budget y eliminar escalado post-hoc.
3. SRE no reseteaba estado entre señales (active_frames persistente). Archivo: subharmonic_reconstruction.py. Corrección: reset en cambio de event_id.
4. HRE no generaba parciales altos correctamente cuando fundamental ausente (A_target basado en fundamental). Archivo: harmonic_reconstruction.py. Corrección: base de amplitud en primer parcial disponible.

### ALTO
5. OIM aplica filtro DC por bloque con estado cero, causando discontinuidades en transiciones (bombo continuidad 1.4). Archivo: output_integrity.py::apply. Corrección: mantener estado del filtro entre bloques o eliminar DC por bloque. Prueba: continuidad < 0.05 en bombo.
6. USVM fusiona solicitudes con f0 dentro del 3% incluso entre eventos/componentes distintos. Archivo: unified_synthesis_voice_manager.py::_dedup/_group_compatible. Corrección: separar dedup (mismo event+component) de agrupación (compatibilidad), umbral de conflicto más estricto. Prueba: dos eventos cercanos no se fusionan.
7. BEI detección de transitorios usa umbral absoluto de energía (0.01); puede fallar con niveles bajos. Archivo: bass_event_intelligence.py::analyze. Corrección: normalizar por E_ref. Prueba: transitorios a varios niveles.

### MEDIO
8. DBE referencia EMA no se congela durante transitorios (spec lo requiere). Archivo: dynamic_bass_engine.py::process.
9. SIE no estima diferencia de fase (solo correlación). Archivo: stereo_integrity.py::metrics.
10. True peak por sobremuestreo 2x es aproximado. Archivo: output_integrity.py::true_peak.
11. HRE amplitud de parciales basada en FFT con leakage; no interpolación de bins. Archivo: harmonic_reconstruction.py::_fft_partials.
12. BEI selección de banda por mayor periodicidad puede errar con múltiples fundamentales. Archivo: bass_event_intelligence.py::analyze.
13. MPM degrada con ruido (octava a SNR 5 dB). Archivo: mpm_detector.py.
14. OIM no puede reducir pico si la señal original ya excede headroom. Archivo: output_integrity.py::apply.

### BAJO
15. Pruebas de ejecución (test_sre_phase_not_true) no validan comportamiento. Archivo: tests/test_core.py.
16. Reporte inicial sobrestima validación (12/12 no es validación acústica). Archivo: report/report.md.
17. Rendimiento: BEI O(N) en Python; se requiere C++ para tiempo real.

## 7. Problemas de arquitectura entre módulos
- DBE (forma de onda) y HRE/SRE/FRE (sinusoidales) conviven en USVM; el presupuesto agrega energías pero el término de correlación entre contribuciones de distinta naturaleza no se modela completamente.
- USVM fusiona por f0 sin distinguir evento, lo que puede mezclar componentes no relacionados.
- Fase entre motores no se coordina explícitamente (cada uno acumula su propia fase).

## 8. Métricas y figuras
Figuras en report/figures/: freq_error.png, waveform.png, spectrum.png, budget.png. Métricas en results.json y adversarial.json.

## 9. Correcciones imprescindibles
Aplicadas: hallazgos críticos 1-4. Pendientes: hallazgos alto 5-7 y medio 8-14 antes de prototipo nativo.

## 10. Cuestiones todavía no demostradas
- Mejora perceptual (sin escucha).
- Supresión de aliasing (sin medición de intermodulación).
- Optimalidad de fase subarmónica (heurística).
- Multi-f0.
- Segunda suboctava.
- True peak exacto.
- CPU/RAM en C++.
- Validación con material musical real.

## 11. Dictamen final
APTO CON CORRECCIONES. Los errores críticos se corrigieron y las pruebas pasan, pero permanecen hallazgos de severidad alto y medio que deben resolverse antes de iniciar un esqueleto C++ experimental. No autoriza integración en el flujo de audio de RootlessJamesDSP.
PYEOF
echo ok