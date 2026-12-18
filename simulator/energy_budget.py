"""Presupuesto energetico global."""
import numpy as np


def energy(x):
    x = np.asarray(x, float)
    return float(np.mean(x ** 2))


def covariance(x, v):
    x = np.asarray(x, float); v = np.asarray(v, float)
    return float(np.mean(x * v))


def apply_budget(contributions, x_block, amount=1.0, B_max_factor=0.25, safe=0.10):
    """contributions: dict motor -> np.array v (mono o stereo? asumimos mono por canal).
    Devuelve dict motor -> np.array escalado, y metricas."""
    # B_total relativo a energia de entrada
    E_x = energy(x_block)
    B_total = amount * B_max_factor * E_x
    # energias individuales
    E = {m: energy(v) for m, v in contributions.items()}
    B_used = sum(E.values())
    # correlacion entre x y v_total
    v_total = np.zeros_like(x_block)
    for v in contributions.values():
        v_total = v_total + v
    cov_xv = covariance(x_block, v_total)
    E_y_est = E_x + energy(v_total) + 2 * cov_xv
    # limite por salida
    gamma = 0.3
    E_y_limit = E_x * (1 + gamma)
    # reduccion proporcional si excede
    scale = 1.0
    if B_used > B_total and B_used > 0:
        scale = np.sqrt(B_total / B_used)
    # reserva de seguridad
    if B_used * scale > B_total * (1 - safe) and B_total > 0:
        scale = min(scale, np.sqrt(B_total * (1 - safe) / max(B_used, 1e-12)))
    # salida: si E_y_est > limit, escalar por sqrt
    if E_y_est > E_y_limit and E_y_est > 0:
        scale_out = np.sqrt(E_y_limit / E_y_est)
        scale = min(scale, scale_out)
    scaled = {m: v * scale for m, v in contributions.items()}
    metrics = {
        "E_x": E_x,
        "B_total": float(B_total),
        "B_used": float(B_used),
        "B_res": float(B_total - B_used * scale * scale),
        "scale": float(scale),
        "cov_xv": float(cov_xv),
        "E_y_est": float(E_y_est),
        "E_y_limit": float(E_y_limit),
    }
    return scaled, metrics
