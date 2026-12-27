"""Gera catalogo.h (de sensores.py) e pagina.h (de painel.html). Rode depois de mudar um dos dois."""
import gzip
import json
import sys
from pathlib import Path

AQUI = Path(__file__).resolve().parent
RAIZ = AQUI.parent
sys.path.insert(0, str(RAIZ))
sys.dont_write_bytecode = True
from sensores import CENTRAIS, descrever, nome_monitor  # noqa: E402

PIDS = {
    0x03: "FUEL_STATUS", 0x06: "SHORT_FUEL_TRIM_1", 0x07: "LONG_FUEL_TRIM_1", 0x08: "SHORT_FUEL_TRIM_2",
    0x09: "LONG_FUEL_TRIM_2", 0x0A: "FUEL_PRESSURE", 0x0E: "TIMING_ADVANCE", 0x1F: "RUN_TIME",
    0x21: "DISTANCE_W_MIL", 0x22: "FUEL_RAIL_PRESSURE_VAC", 0x23: "FUEL_RAIL_PRESSURE_DIRECT", 0x2C: "COMMANDED_EGR",
    0x2D: "EGR_ERROR", 0x2E: "EVAPORATIVE_PURGE", 0x2F: "FUEL_LEVEL", 0x30: "WARMUPS_SINCE_DTC_CLEAR",
    0x31: "DISTANCE_SINCE_DTC_CLEAR", 0x32: "EVAP_VAPOR_PRESSURE", 0x33: "BAROMETRIC_PRESSURE", 0x34: "LAMBDA_MEDIDO",
    0x3C: "CATALYST_TEMP_B1S1", 0x3D: "CATALYST_TEMP_B2S1", 0x3E: "CATALYST_TEMP_B1S2", 0x3F: "CATALYST_TEMP_B2S2",
    0x42: "CONTROL_MODULE_VOLTAGE", 0x43: "ABSOLUTE_LOAD", 0x44: "COMMANDED_EQUIV_RATIO", 0x45: "RELATIVE_THROTTLE_POS",
    0x46: "AMBIANT_AIR_TEMP", 0x47: "THROTTLE_POS_B", 0x48: "THROTTLE_POS_C", 0x49: "ACCELERATOR_POS_D",
    0x4A: "ACCELERATOR_POS_E", 0x4B: "ACCELERATOR_POS_F", 0x4C: "THROTTLE_ACTUATOR", 0x4D: "RUN_TIME_MIL",
    0x4E: "TIME_SINCE_DTC_CLEARED", 0x51: "FUEL_TYPE", 0x52: "ETHANOL_PERCENT", 0x53: "EVAP_VAPOR_PRESSURE_ABS",
    0x54: "EVAP_VAPOR_PRESSURE_ALT", 0x55: "SHORT_O2_TRIM_B1", 0x56: "LONG_O2_TRIM_B1", 0x59: "FUEL_RAIL_PRESSURE_ABS",
    0x5A: "RELATIVE_ACCEL_POS", 0x5C: "OIL_TEMP", 0x5D: "FUEL_INJECT_TIMING", 0x5E: "FUEL_RATE",
    0x61: "TORQUE_PEDIDO", 0x62: "TORQUE_ATUAL", 0x63: "TORQUE_REFERENCIA", 0xA6: "HODOMETRO",
    0xF0: "POTENCIA", 0xF1: "TURBO",  # calculados aqui, não existem na central
}
PIDS.update({0x14 + i: f"O2_B{i // 4 + 1}S{i % 4 + 1}" for i in range(8)})
PIDS.update({0x24 + i: f"O2_S{i + 1}_WR_VOLTAGE" for i in range(8)})
PIDS.update({0x35 + i: f"O2_S{i + 2}_WR_CURRENT" for i in range(7)})

MONITORES = {}
for base, nome, bancos in ((0x01, "O2_", 4), (0x41, "O2_HEATER_", 4)):
    MONITORES.update({base + 4 * b + s: f"{nome}B{b + 1}S{s + 1}" for b in range(bancos) for s in range(4)})
for base, nome in ((0x21, "CATALYST_B"), (0x31, "EGR_B"), (0x35, "VVT_B"), (0x61, "HEATED_CATALYST_B"),
                   (0x71, "SECONDARY_AIR_"), (0x81, "FUEL_SYSTEM_B")):
    MONITORES.update({base + i: f"{nome}{i + 1}" for i in range(4)})
MONITORES.update({0x39: "EVAP_150", 0x3A: "EVAP_090", 0x3B: "EVAP_040", 0x3C: "EVAP_020", 0x3D: "PURGE_FLOW",
                  0x85: "BOOST_PRESSURE_B1", 0x86: "BOOST_PRESSURE_B2", 0xA1: "MISFIRE_GENERAL"})
MONITORES.update({0xA2 + i: f"MISFIRE_CYLINDER_{i + 1}" for i in range(12)})


def c(texto):
    return json.dumps(texto, ensure_ascii=False)


def catalogo():
    linhas = ["// Gerado por gerar.py a partir de sensores.py. Não edite aqui.", "#pragma once", "#include <stdint.h>", "",
              "struct Sensor { uint8_t id; const char *chave, *nome, *unidade, *grupo; uint8_t casas; };",
              "// 0xE0 a 0xE9: lidos a cada segundo; 0xF0 e 0xF1: calculados; os outros são o próprio PID",
              "static const Sensor SENSORES[] = {"]
    centrais = ["rpm", "velocidade", "temp_motor", "temp_ar", "map", "carga", "acelerador", "bateria", "maf", "lph"]
    assert set(centrais) == set(CENTRAIS)
    for id_, chave in [(0xE0 + i, k) for i, k in enumerate(centrais)] + sorted(PIDS.items()):
        nome, unidade, grupo, casas = descrever(chave)
        linhas.append(f"  {{0x{id_:02X}, {c(chave)}, {c(nome)}, {c(unidade)}, {c(grupo)}, {casas}}},")
    linhas += ["};", "", "struct Monitor { uint8_t mid; const char *nome; };", "static const Monitor MONITORES[] = {"]
    for mid, nome in sorted(MONITORES.items()):
        linhas.append(f"  {{0x{mid:02X}, {c(nome_monitor('MONITOR_' + nome, 0).rsplit(', ', 1)[0])}}},")
    return "\n".join(linhas + ["};", ""])


def pagina():
    dados = gzip.compress((RAIZ / "painel.html").read_bytes(), 9, mtime=0)
    corpo = "\n".join(",".join(map(str, dados[i:i + 32])) + "," for i in range(0, len(dados), 32))
    return ("// Gerado por gerar.py a partir de painel.html (gzip). Não edite aqui.\n#pragma once\n#include <stdint.h>\n"
            f"static const uint8_t PAGINA_GZ[] = {{\n{corpo}\n}};\n")


if __name__ == "__main__":
    (AQUI / "painel_up/catalogo.h").write_text(catalogo(), encoding="utf-8")
    (AQUI / "painel_up/pagina.h").write_text(pagina(), encoding="utf-8")
