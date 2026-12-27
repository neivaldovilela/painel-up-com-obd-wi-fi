import unittest

import calculo
from coletor import Coletor
from fontes import Simulador

CFG = dict(combustivel="gasolina", cilindrada_litros=0.999, eficiencia_volumetrica=0.85,
           fator_calibracao=1.0, preco_litro=6.0)


def leitura(**k):
    return dict(dict(rpm=2000, velocidade=60, temp_motor=90, temp_ar=30, map=50, maf=None), **k)


class Testes(unittest.TestCase):
    def test_consumo_pelo_maf(self):
        # 13,2 g/s de ar = 1 g/s de gasolina = 3600/745 L/h
        self.assertAlmostEqual(calculo.litros_por_hora(leitura(maf=13.2), CFG), 3600 / 745)

    def test_fluxo_por_map(self):
        # 0,999 L * 2000/120 * 0,85 * 0,5746 kg/m3 = 8,13 g/s
        self.assertAlmostEqual(calculo.fluxo_ar(leitura(), CFG), 8.13, places=2)

    def test_etanol_gasta_mais(self):
        self.assertGreater(calculo.litros_por_hora(leitura(), dict(CFG, combustivel="etanol")),
                           1.3 * calculo.litros_por_hora(leitura(), CFG))

    def test_corte_e_sensor_ausente(self):
        self.assertEqual(calculo.litros_por_hora(leitura(map=22), CFG), 0)
        self.assertIsNone(calculo.litros_por_hora(leitura(map=None), CFG))

    def test_distancia_e_separacao_de_viagens(self):
        c = Coletor(":memory:", CFG)
        for t in range(3601):
            c.processar(1000 + t, leitura())
        for t in range(4601, 4700):
            c.processar(t, leitura(rpm=0, velocidade=0))
        c.processar(4701, leitura())
        v = c.viagens()
        self.assertEqual(len(v), 2)
        self.assertAlmostEqual(v[0]["km"], 60, places=3)
        self.assertAlmostEqual(v[0]["litros"], calculo.litros_por_hora(leitura(), CFG), places=3)

    def test_freada_conta_uma_vez(self):
        c = Coletor(":memory:", CFG)
        for t, vel in enumerate([60, 60, 45, 30, 15, 15]):
            c.processar(1000 + t, leitura(velocidade=vel))
        self.assertEqual(c.viagens()[0]["freadas"], 1)

    def test_queda_de_conexao_nao_inventa_distancia(self):
        c = Coletor(":memory:", CFG)
        c.processar(1000, leitura())
        c.processar(1010, None)
        c.processar(1020, leitura())
        self.assertEqual(c.viagens()[0]["km"], 0)

    def test_consumo_da_central_tem_prioridade(self):
        self.assertEqual(calculo.litros_por_hora(leitura(taxa=3.5), CFG), 3.5)

    def test_consumo_com_dados_reais_do_up(self):
        # marcha lenta do relatório: 0,2275 * 1,184 * 0,999 * 934,5/120 = 2,0955 g/s de ar
        l = leitura(rpm=934.5, velocidade=0, map=39, temp_ar=48, carga_abs=22.75, etanol=32.94,
                    mistura="Normal, corrigindo pela sonda", **{"lambda": 1.0})
        self.assertAlmostEqual(calculo.fluxo_ar(l, CFG), 2.0955, places=3)
        self.assertAlmostEqual(calculo.litros_por_hora(l, CFG), 0.783, places=2)

    def test_corte_informado_pela_central(self):
        corte = dict(mistura=calculo.CARGA_OU_CORTE, etanol=30)
        self.assertEqual(calculo.litros_por_hora(leitura(carga_abs=12, **corte), CFG), 0)
        self.assertGreater(calculo.litros_por_hora(leitura(carga_abs=140, **corte), CFG), 0)

    def test_turbo_e_autonomia(self):
        c = Coletor(":memory:", CFG)
        for t in range(400):
            c.processar(1000 + t, leitura(map=150))
        c.registrar_extras(1399, [("BAROMETRIC_PRESSURE", 90.0), ("FUEL_LEVEL", 20.0)], {})
        self.assertAlmostEqual({s["chave"]: s for s in c.lista_sensores(1399)}["TURBO"]["valor"], 0.6)
        v = c.viagens()[0]
        self.assertAlmostEqual(c.autonomia(1399), 10 * v["km_l"], places=3)

    def test_extras_minimo_maximo_e_potencia(self):
        c = Coletor(":memory:", CFG)
        c.processar(1000, leitura(rpm=3000))
        c.registrar_extras(1000, [("OIL_TEMP", 80.0), ("FUEL_STATUS", "Normal")], {})
        c.registrar_extras(1001, [("OIL_TEMP", 95.0), ("TORQUE_REFERENCIA", 100.0), ("TORQUE_ATUAL", 50.0)], {})
        s = {x["chave"]: x for x in c.lista_sensores(1001)}
        self.assertEqual((s["OIL_TEMP"]["min"], s["OIL_TEMP"]["max"]), (80, 95))
        self.assertAlmostEqual(s["POTENCIA"]["valor"], 21.36, places=2)
        self.assertEqual(len(c.serie_sensor(1, "OIL_TEMP")), 2)
        self.assertEqual(c.serie_sensor(1, "FUEL_STATUS"), [])

    def test_alerta_de_temperatura(self):
        c = Coletor(":memory:", CFG)
        c.processar(1000, leitura())
        self.assertEqual(c.alertas(), [])
        c.processar(1001, leitura(temp_motor=112))
        self.assertEqual(c.alertas()[0][0], "critico")

    def test_simulador_plausivel(self):
        for tipo, minimo, maximo in (("cidade", 8, 18), ("estrada", 13, 24)):
            c, s = Coletor(":memory:", CFG), Simulador(semente=1)
            s.nova_viagem(tipo, 1800)
            t = 1000
            while s.pausa <= 0:
                c.processar(t, s.ler(), commit=False)
                t += 1
            v = c.viagens()[0]
            print(tipo, round(v["km"], 1), "km", round(v["km_l"], 1), "km/L, nota", v["nota"])
            self.assertTrue(minimo < v["km_l"] < maximo, v["km_l"])


if __name__ == "__main__":
    unittest.main()
