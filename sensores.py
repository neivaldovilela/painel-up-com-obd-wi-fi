"""Catálogo: nome em português, unidade e grupo de cada sensor padrão OBD-II."""

# chave -> (nome, unidade do pint para converter, unidade na tela, grupo, casas decimais)
CENTRAIS = {  # lidos a cada segundo
    "velocidade": ("Velocidade", "km/h", "Motor", 0),
    "rpm": ("Rotação", "rpm", "Motor", 0),
    "carga": ("Carga do motor", "%", "Motor", 0),
    "acelerador": ("Borboleta", "%", "Motor", 0),
    "temp_motor": ("Temperatura da água", "°C", "Temperaturas", 0),
    "temp_ar": ("Temperatura do ar de admissão", "°C", "Temperaturas", 0),
    "map": ("Pressão do coletor (MAP)", "kPa", "Ar e admissão", 0),
    "maf": ("Fluxo de ar (MAF)", "g/s", "Ar e admissão", 1),
    "bateria": ("Tensão no adaptador", "V", "Elétrica", 1),
    "lph": ("Consumo", "L/h", "Combustível", 1),
}

_PCT, _C, _V, _KPA = ("percent", "%"), ("degC", "°C"), ("volt", "V"), ("kilopascal", "kPa")
EXTRAS = {
    "TIMING_ADVANCE": ("Avanço da ignição", "degree", "°", "Motor", 1),
    "ABSOLUTE_LOAD": ("Carga absoluta", *_PCT, "Motor", 0),
    "RELATIVE_THROTTLE_POS": ("Borboleta, posição relativa", *_PCT, "Motor", 0),
    "THROTTLE_POS_B": ("Borboleta, sensor B", *_PCT, "Motor", 0),
    "THROTTLE_POS_C": ("Borboleta, sensor C", *_PCT, "Motor", 0),
    "THROTTLE_ACTUATOR": ("Borboleta, comando da central", *_PCT, "Motor", 0),
    "ACCELERATOR_POS_D": ("Pedal do acelerador, sensor D", *_PCT, "Motor", 0),
    "ACCELERATOR_POS_E": ("Pedal do acelerador, sensor E", *_PCT, "Motor", 0),
    "ACCELERATOR_POS_F": ("Pedal do acelerador, sensor F", *_PCT, "Motor", 0),
    "RELATIVE_ACCEL_POS": ("Pedal do acelerador, posição relativa", *_PCT, "Motor", 0),
    "RUN_TIME": ("Tempo desde a partida", "minute", "min", "Motor", 0),
    "TORQUE_PEDIDO": ("Torque pedido pelo motorista", *_PCT, "Motor", 0),
    "TORQUE_ATUAL": ("Torque atual", *_PCT, "Motor", 0),
    "TORQUE_REFERENCIA": ("Torque de referência", "newton * meter", "Nm", "Motor", 0),
    "POTENCIA": ("Potência estimada", None, "cv", "Motor", 0),
    "OIL_TEMP": ("Temperatura do óleo", *_C, "Temperaturas", 0),
    "AMBIANT_AIR_TEMP": ("Temperatura externa", *_C, "Temperaturas", 0),
    "CATALYST_TEMP_B1S1": ("Catalisador, sensor 1", *_C, "Temperaturas", 0),
    "CATALYST_TEMP_B1S2": ("Catalisador, sensor 2", *_C, "Temperaturas", 0),
    "CATALYST_TEMP_B2S1": ("Catalisador, banco 2 sensor 1", *_C, "Temperaturas", 0),
    "CATALYST_TEMP_B2S2": ("Catalisador, banco 2 sensor 2", *_C, "Temperaturas", 0),
    "TURBO": ("Pressão do turbo", None, "bar", "Ar e admissão", 2),
    "BAROMETRIC_PRESSURE": ("Pressão atmosférica", *_KPA, "Ar e admissão", 0),
    "FUEL_LEVEL": ("Nível do tanque", *_PCT, "Combustível", 0),
    "ETHANOL_PERCENT": ("Etanol no combustível", *_PCT, "Combustível", 0),
    "FUEL_RATE": ("Consumo informado pela central", "liter / hour", "L/h", "Combustível", 1),
    "SHORT_FUEL_TRIM_1": ("Correção de combustível, curto prazo", *_PCT, "Combustível", 1),
    "LONG_FUEL_TRIM_1": ("Correção de combustível, longo prazo", *_PCT, "Combustível", 1),
    "SHORT_FUEL_TRIM_2": ("Correção curto prazo, banco 2", *_PCT, "Combustível", 1),
    "LONG_FUEL_TRIM_2": ("Correção longo prazo, banco 2", *_PCT, "Combustível", 1),
    "COMMANDED_EQUIV_RATIO": ("Lambda pedido pela central", "", "λ", "Combustível", 2),
    "LAMBDA_MEDIDO": ("Lambda medido pela sonda", "", "λ", "Combustível", 2),
    "FUEL_STATUS": ("Controle da mistura", None, "", "Combustível", 0),
    "FUEL_TYPE": ("Tipo de combustível informado", None, "", "Combustível", 0),
    "FUEL_PRESSURE": ("Pressão de combustível", *_KPA, "Combustível", 0),
    "FUEL_RAIL_PRESSURE_VAC": ("Pressão da linha (relativa ao vácuo)", *_KPA, "Combustível", 0),
    "FUEL_RAIL_PRESSURE_DIRECT": ("Pressão da injeção direta", "bar", "bar", "Combustível", 0),
    "FUEL_RAIL_PRESSURE_ABS": ("Pressão da linha (absoluta)", *_KPA, "Combustível", 0),
    "FUEL_INJECT_TIMING": ("Ponto de injeção", "degree", "°", "Combustível", 1),
    "CONTROL_MODULE_VOLTAGE": ("Tensão na central", *_V, "Elétrica", 1),
    "EVAPORATIVE_PURGE": ("Purga do cânister", *_PCT, "Emissões", 0),
    "EVAP_VAPOR_PRESSURE": ("Pressão de vapor do tanque", "pascal", "Pa", "Emissões", 0),
    "EVAP_VAPOR_PRESSURE_ABS": ("Pressão de vapor absoluta", *_KPA, "Emissões", 1),
    "EVAP_VAPOR_PRESSURE_ALT": ("Pressão de vapor (alternativa)", "pascal", "Pa", "Emissões", 0),
    "COMMANDED_EGR": ("EGR, comando", *_PCT, "Emissões", 0),
    "EGR_ERROR": ("EGR, erro", *_PCT, "Emissões", 0),
    "SHORT_O2_TRIM_B1": ("Correção da sonda 2, curto prazo", *_PCT, "Emissões", 1),
    "LONG_O2_TRIM_B1": ("Correção da sonda 2, longo prazo", *_PCT, "Emissões", 1),
    "DISTANCE_W_MIL": ("Distância com a luz da injeção acesa", "kilometer", "km", "Desde a última limpeza", 0),
    "RUN_TIME_MIL": ("Tempo com a luz da injeção acesa", "minute", "min", "Desde a última limpeza", 0),
    "DISTANCE_SINCE_DTC_CLEAR": ("Distância desde a limpeza de falhas", "kilometer", "km", "Desde a última limpeza", 0),
    "TIME_SINCE_DTC_CLEARED": ("Tempo de motor desde a limpeza", "hour", "h", "Desde a última limpeza", 1),
    "WARMUPS_SINCE_DTC_CLEAR": ("Aquecimentos desde a limpeza", "count", "vezes", "Desde a última limpeza", 0),
    "HODOMETRO": ("Hodômetro", "kilometer", "km", "Desde a última limpeza", 0),
}
for _b in (1, 2):
    for _s in range(1, 5):
        EXTRAS[f"O2_B{_b}S{_s}"] = (f"Sonda lambda, banco {_b} sensor {_s}", *_V, "Emissões", 2)
for _s in range(1, 9):
    EXTRAS[f"O2_S{_s}_WR_VOLTAGE"] = (f"Sonda de banda larga {_s}, tensão", *_V, "Emissões", 2)
    EXTRAS[f"O2_S{_s}_WR_CURRENT"] = (f"Sonda de banda larga {_s}, corrente", "milliampere", "mA", "Emissões", 2)

TEXTOS = {
    "Open loop due to insufficient engine temperature": "Motor frio, sem usar a sonda",
    "Closed loop, using oxygen sensor feedback to determine fuel mix": "Normal, corrigindo pela sonda",
    "Open loop due to engine load OR fuel cut due to deceleration": "Carga alta ou corte no freio-motor",
    "Open loop due to system failure": "Falha no sistema, sem usar a sonda",
    "Closed loop, using at least one oxygen sensor but there is a fault in the feedback system": "Usando a sonda, mas com falha",
    "Gasoline": "Gasolina", "Ethanol": "Etanol",
}

PRONTIDAO = {
    "MISFIRE_MONITORING": "Falha de combustão", "FUEL_SYSTEM_MONITORING": "Sistema de combustível",
    "COMPONENT_MONITORING": "Componentes elétricos", "CATALYST_MONITORING": "Catalisador",
    "HEATED_CATALYST_MONITORING": "Catalisador aquecido", "EVAPORATIVE_SYSTEM_MONITORING": "Vapores do tanque",
    "SECONDARY_AIR_SYSTEM_MONITORING": "Ar secundário", "OXYGEN_SENSOR_MONITORING": "Sondas lambda",
    "OXYGEN_SENSOR_HEATER_MONITORING": "Aquecedor das sondas", "EGR_VVT_SYSTEM_MONITORING": "EGR / comando variável",
}

_MONITORES = [("MISFIRE_CYLINDER_", "Falhas de combustão, cilindro "), ("MISFIRE_GENERAL", "Falhas de combustão, geral"),
              ("O2_HEATER_", "Aquecedor da sonda "), ("O2_", "Sonda lambda "), ("CATALYST_", "Catalisador "),
              ("VVT_", "Comando variável "), ("EVAP_", "Vapores do tanque "), ("PURGE_FLOW", "Fluxo da purga"),
              ("FUEL_SYSTEM_", "Sistema de combustível "), ("EGR_", "EGR "), ("BOOST_PRESSURE_", "Pressão do turbo ")]
_TESTES = {0x0B: "média dos últimos 10 ciclos", 0x0C: "último ciclo ou atual"}


def nome_monitor(comando, tid):
    c = comando.replace("MONITOR_", "")
    for prefixo, nome in _MONITORES:
        if c.startswith(prefixo):
            c = nome + c[len(prefixo):]
            break
    return f"{c}, {_TESTES.get(tid, f'teste {tid:02X}')}"


def descrever(chave):
    """(nome, unidade, grupo, casas)"""
    if chave in CENTRAIS:
        return CENTRAIS[chave]
    n, _, u, g, c = EXTRAS[chave]
    return n, u, g, c
