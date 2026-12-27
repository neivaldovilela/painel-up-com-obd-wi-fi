"""Cálculo de consumo. Entradas em unidades OBD: rpm, kPa, °C, km/h, g/s."""

R_AR = 287.05  # J/(kg.K)
AR_PADRAO = 1.184  # g/L
CARGA_OU_CORTE = "Carga alta ou corte no freio-motor"

# relação ar/combustível (massa) e densidade (g/L), valores aproximados
COMBUSTIVEIS = {
    "gasolina": (13.2, 745.0),  # gasolina brasileira, já com etanol na mistura
    "etanol": (8.4, 809.0),     # etanol hidratado
}


def fluxo_ar(l, cfg):
    """Ar admitido em g/s: MAF, senão carga absoluta da central, senão MAP + rotação."""
    if l.get("maf") is not None:
        return l["maf"]
    if l.get("carga_abs") is not None and l.get("rpm") is not None:
        # definição da norma: massa de ar real / massa que caberia nos cilindros a 1,184 g/L
        return l["carga_abs"] / 100 * AR_PADRAO * cfg["cilindrada_litros"] * l["rpm"] / 120
    rpm, mapa, t_ar = l.get("rpm"), l.get("map"), l.get("temp_ar")
    if rpm is None or mapa is None or t_ar is None:
        return None
    # motor 4 tempos: uma admissão completa a cada 2 voltas
    volume_m3_s = cfg["cilindrada_litros"] / 1000 * rpm / 120
    densidade = mapa * 1000 / (R_AR * (t_ar + 273.15))  # kg/m3
    return volume_m3_s * cfg["eficiencia_volumetrica"] * densidade * 1000


def em_corte(l):
    """Freio-motor: a injeção corta o combustível."""
    if l.get("mistura") and l.get("carga_abs") is not None:
        # a central usa o mesmo estado para carga alta e para corte; a carga separa os dois
        return l["mistura"] == CARGA_OU_CORTE and l["carga_abs"] < 40
    # sem essa informação, supõe corte quando o vácuo é alto
    rpm, mapa, vel = l.get("rpm"), l.get("map"), l.get("velocidade")
    if None in (rpm, mapa, vel):
        return False
    return rpm > 1400 and mapa < 28 and vel > 10


def combustivel(l, cfg):
    """(relação ar/combustível, g/L). Usa o teor de etanol da central quando existe."""
    if l.get("etanol") is None:
        return COMBUSTIVEIS[cfg["combustivel"]]
    e = min(100, max(0, l["etanol"])) / 100
    m_etanol, m_gasolina = 789 * e, 740 * (1 - e)
    total = m_etanol + m_gasolina
    return (9.0 * m_etanol + 14.7 * m_gasolina) / total, total


def litros_por_hora(l, cfg):
    if not l.get("rpm"):
        return 0.0 if l.get("rpm") == 0 else None
    if l.get("taxa") is not None:  # a própria central informa o consumo
        return l["taxa"] * cfg["fator_calibracao"]
    if em_corte(l):
        return 0.0
    ar = fluxo_ar(l, cfg)
    if ar is None:
        return None
    afr, densidade = combustivel(l, cfg)
    lam = min(1.5, max(0.6, l.get("lambda") or 1))
    return ar / (afr * lam) / densidade * 3600 * cfg["fator_calibracao"]


def nota(km, freadas, aceleracoes):
    """0 a 100: perde 8 pontos por evento brusco a cada 10 km."""
    return max(0, round(100 - 8 * (freadas + aceleracoes) / max(km, 1) * 10))
