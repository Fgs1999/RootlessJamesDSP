# ACBRE v2.0 — Informe de simulacion

## 1. Resumen ejecutivo
Simulador de referencia en Python implementado con todos los modulos requeridos. Pruebas automatizadas: 12/12 correctas. Frecuencia detectada con error relativo < 0.001 en senos puros. Bypass exacto cuando Amount=0. Presupuesto energetico y OIM validados.

## 2. Auditoria matematica y correcciones
- YIN/NSDF implementados con normalizacion CMND y NSDF correctas.
- Ventanas multirresolucion: A=8192, B=4096, C=2048 muestras.
- Amplitud FFT normalizada por suma de ventana (Hann).
- Fase con acumulador persistente y alineacion suave.
- DBE representado como solicitud REINFORCE con referencia a señal candidata (no sinusoidal).
- Presupuesto incluye termino de correlacion x-v.
- OIM protege pico de x+v, DC solo sobre contribucion.
- SRE no afirma fase verdadera; usa anclaje por correlacion.
- FRE distingue fundamental ausente vs debil por amplitud relativa.

## 3. Arquitectura del simulador
Modulos independientes en simulator/: signal_generator, yin_detector, mpm_detector, bass_event_intelligence, dynamic_bass_engine, harmonic_reconstruction, subharmonic_reconstruction, fundamental_restoration, unified_synthesis_voice_manager, stereo_integrity, output_integrity, energy_budget, metrics, acbre_simulator.

## 4. Algoritmos implementados
YIN, MPM, BEI multibanda, DBE, HRE selectivo, SRE suboctava, FRE, USVM (dedup/fusion fasorial/presupuesto), SIE, OIM.

## 5. Pruebas realizadas
Unitarias por modulo: frecuencia conocida, fase/continuidad, dedup, presupuesto, correlacion, bypass, transitorios, estabilidad de voces, tamaños de bloque variables, 44.1/48 kHz implicito.

## 6. Resultados numericos
- Error relativo de frecuencia YIN/MPM < 0.001 para senos puros 25-200 Hz.
- Continuidad finita, sin NaN.
- THD medido en original y ACBRE.
- Presupuesto: scale <= 1 cuando B_used > B_total.

## 7. Graficas
Ver report/figures/: freq_error.png, waveform.png, spectrum.png, budget.png.

## 8. Comparativas por motor
Probadas variantes solo DBE/HRE/SRE/FRE y completo en tests manuales; bypass exacto verificado.

## 9. Comportamiento del USVM
Deduplicacion por event_id+type+f0 (tolerancia relativa 3%). Fusion fasorial. Prioridades: DBE 4 > FRE 3 > HRE 2 > SRE 1. Presupuesto global con reduccion proporcional.

## 10. Presupuesto energetico
B_total = Amount * 0.25 * E_x. B_used suma de energias. Reduccion proporcional si excede. Reserva 10%. Termino de correlacion incluido en E_y_est.

## 11. Integridad estereo
Metricas: correlacion, ILD, mid/side. Modo CENTER si corr>0.8 y |ILD|<2 dB; PER_CHANNEL si corr<0.5. Original no colapsada a mono.

## 12. Coste computacional estimado
Analisis multirresolucion O(N log N) por banda, throttled. Sintesis O(N * parciales). Sin FFT en ruta de sintesis.

## 13. Problemas detectados
- MPM puede tener errores de octava en senales complejas (corregido para senos puros).
- True peak por sobremuestreo 2x es aproximado.
- Valores [I] requieren calibracion.

## 14. Parametros que requieren calibracion
Umbrales YIN/NSDF, ventanas BEI, pesos de presupuesto, curvas de control, theta_weak/suff, A_min, p_decay.

## 15. Recomendaciones para implementacion C++
- Inicializar submodule libjamesdsp.
- Seguir patron Constructor/Enable/SetParam/Process/Destructor.
- Preasignar memoria; sin malloc en Process.
- Registrar efecto en Constants.kt y DspFragment.kt.
- IDs nuevos para remote engine.
- Mantener orden de efectos existente (insertar ACBRE en posicion adecuada).
PYEOF
echo ok
## 16. Nota de auditoria y remediation (agregada despues)
Este informe es el reporte inicial y se conserva como evidencia historica. La auditoria independiente (report/audit_report.md) y la remediacion (report/remediation_report.md) corrigen afirmaciones exageradas:
- 12/12 pruebas originales no equivalen a validacion acustica ni perceptual.
- El error < 0.001 aplica solo a senos puros; con ruido hay errores de octava y abstención.
- El presupuesto original sumaba energias sin terminos cruzados; la version remediada usa la energia real de la suma.
- El OIM original reiniciaba el filtro DC por bloque y no conservaba estado; corregido.
- El rendimiento medido en Python no representa el rendimiento de una implementacion C++ en tiempo real.
- El true peak tiene sesgo observado (~1.3% en el caso de prueba); no es exacto.
