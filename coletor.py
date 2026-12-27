"""Recebe leituras, separa em viagens e grava em SQLite."""
import sqlite3
import threading

import calculo
from sensores import CENTRAIS, descrever

CAMPOS = ["rpm", "velocidade", "temp_motor", "temp_ar", "map", "carga", "acelerador", "bateria", "maf", "lph"]
ACEL_BRUSCA = 10  # km/h por segundo
FREADA_BRUSCA = -12
FIM_VIAGEM_S = 60  # tempo com motor desligado que encerra a viagem


class Coletor:
    def __init__(self, arquivo, cfg):
        self.cfg = cfg
        self.lock = threading.RLock()
        self.db = sqlite3.connect(arquivo, check_same_thread=False)
        self.db.row_factory = sqlite3.Row
        self.db.executescript(f"""
            CREATE TABLE IF NOT EXISTS viagens(
                id INTEGER PRIMARY KEY, inicio REAL, fim REAL, km REAL DEFAULT 0, litros REAL DEFAULT 0,
                km_medidos REAL DEFAULT 0, parado_s REAL DEFAULT 0,
                freadas INTEGER DEFAULT 0, aceleracoes INTEGER DEFAULT 0);
            CREATE TABLE IF NOT EXISTS amostras(ts REAL, viagem INTEGER, {", ".join(c + " REAL" for c in CAMPOS)});
            CREATE INDEX IF NOT EXISTS i_amostras ON amostras(viagem, ts);
            CREATE TABLE IF NOT EXISTS extras(ts REAL, viagem INTEGER, sensor TEXT, valor REAL);
            CREATE INDEX IF NOT EXISTS i_extras ON extras(viagem, sensor, ts);
            CREATE TABLE IF NOT EXISTS falhas(codigo TEXT PRIMARY KEY, descricao TEXT, primeira REAL, ultima REAL, ativa INTEGER);
        """)
        self.viagem = None
        self.anterior = None  # (ts, leitura) com motor ligado
        self.ultimo_ligado = 0
        self.agora = None
        self.sensores = {}  # chave -> valor atual, mínimo e máximo da viagem
        self.info = {}

    def processar(self, ts, leitura, commit=True):
        with self.lock:
            if leitura is None:
                self.agora = None
            else:
                leitura = dict(leitura, lph=calculo.litros_por_hora(leitura, self.cfg))
                self.agora = dict(leitura, ts=ts)
            if not leitura or leitura["rpm"] < 400:
                self.anterior = None
                if self.viagem and ts - self.ultimo_ligado > FIM_VIAGEM_S:
                    self.viagem = None
                return
            if self.viagem and ts - self.ultimo_ligado > FIM_VIAGEM_S:
                self.viagem = None
            if self.viagem is None:
                self.viagem = self.db.execute("INSERT INTO viagens(inicio, fim) VALUES(?,?)", (ts, ts)).lastrowid
                self.sensores = {}
            self.ultimo_ligado = ts
            self.db.execute(f"INSERT INTO amostras VALUES(?,?{',?' * len(CAMPOS)})",
                            [ts, self.viagem] + [leitura.get(c) for c in CAMPOS])
            self._acumular(ts, leitura)
            for c in CENTRAIS:
                self._anotar(ts, c, leitura.get(c))
            self.anterior = (ts, leitura)
            if commit:
                self.db.commit()

    def _anotar(self, ts, chave, valor):
        if valor is None:
            return
        s = self.sensores.setdefault(chave, dict(min=valor, max=valor))
        s.update(ts=ts, valor=valor)
        if not isinstance(valor, str):
            s.update(min=min(s["min"], valor), max=max(s["max"], valor))

    def registrar_extras(self, ts, lidos, info, commit=True):
        with self.lock:
            self.info = info
            if not self.viagem:
                return
            for chave, valor in lidos:
                self._anotar(ts, chave, valor)
                if not isinstance(valor, str):
                    self.db.execute("INSERT INTO extras VALUES(?,?,?,?)", (ts, self.viagem, chave, valor))
            atual = {k: s["valor"] for k, s in self.sensores.items()}
            if {"TORQUE_ATUAL", "TORQUE_REFERENCIA", "rpm"} <= atual.keys() and any(k == "TORQUE_ATUAL" for k, _ in lidos):
                nm = atual["TORQUE_ATUAL"] / 100 * atual["TORQUE_REFERENCIA"]
                cv = max(0, nm * atual["rpm"] / 7023.5)
                self._anotar(ts, "POTENCIA", cv)
                self.db.execute("INSERT INTO extras VALUES(?,?,?,?)", (ts, self.viagem, "POTENCIA", cv))
            if any(k == "BAROMETRIC_PRESSURE" for k, _ in lidos) or "TURBO" in self.sensores:
                # pressão acima da atmosférica; negativo é vácuo
                bar = (atual.get("map", 0) - atual.get("BAROMETRIC_PRESSURE", 0)) / 100
                if "TURBO" in self.sensores or bar > 0.05:  # só aparece em motor que passa da atmosférica
                    self._anotar(ts, "TURBO", bar)
                    self.db.execute("INSERT INTO extras VALUES(?,?,?,?)", (ts, self.viagem, "TURBO", bar))
            if commit:
                self.db.commit()

    def _acumular(self, ts, l):
        km = litros = km_medidos = parado = 0
        freada = acel = 0
        if self.anterior:
            t0, a = self.anterior
            dt = ts - t0
            v0, v1 = a.get("velocidade"), l.get("velocidade")
            if 0 < dt <= 5 and v0 is not None and v1 is not None:
                km = (v0 + v1) / 2 * dt / 3600
                if a["lph"] is not None and l["lph"] is not None:
                    litros = (a["lph"] + l["lph"]) / 2 * dt / 3600
                    km_medidos = km  # km/L só considera trechos com consumo conhecido
                parado = dt if v1 == 0 else 0
                taxa = (v1 - v0) / dt
                # conta só o começo do evento, não cada segundo dele
                brusco = "f" if taxa <= FREADA_BRUSCA else "a" if taxa >= ACEL_BRUSCA else None
                if brusco != a.get("_brusco"):
                    freada, acel = brusco == "f", brusco == "a"
                l["_brusco"] = brusco
        self.db.execute("""UPDATE viagens SET fim=?, km=km+?, litros=litros+?, km_medidos=km_medidos+?,
                           parado_s=parado_s+?, freadas=freadas+?, aceleracoes=aceleracoes+? WHERE id=?""",
                        (ts, km, litros, km_medidos, parado, int(freada), int(acel), self.viagem))

    def registrar_falhas(self, ts, lista):
        if lista is None:
            return
        with self.lock:
            self.db.execute("UPDATE falhas SET ativa=0")
            for codigo, descricao in lista:
                self.db.execute("""INSERT INTO falhas VALUES(?,?,?,?,1) ON CONFLICT(codigo)
                                   DO UPDATE SET ultima=excluded.ultima, ativa=1""", (codigo, descricao, ts, ts))
            self.db.commit()

    # consultas -----------------------------------------------------------
    def _resumo(self, v):
        d = dict(v)
        d["km_l"] = d["km_medidos"] / d["litros"] if d["litros"] > 0.001 else None
        d["custo"] = d["litros"] * self.cfg["preco_litro"]
        d["nota"] = calculo.nota(d["km"], d["freadas"], d["aceleracoes"])
        d["em_andamento"] = d["id"] == self.viagem
        return d

    def viagens(self, desde=0):
        with self.lock:
            return [self._resumo(v) for v in self.db.execute(
                "SELECT * FROM viagens WHERE inicio>=? ORDER BY inicio", (desde,))]

    def resumo(self, id_):
        with self.lock:
            v = self.db.execute("SELECT * FROM viagens WHERE id=?", (id_,)).fetchone()
            return self._resumo(v) if v else None

    def amostras(self, id_, desde=0):
        with self.lock:
            return [dict(a) for a in self.db.execute(
                "SELECT * FROM amostras WHERE viagem=? AND ts>=? ORDER BY ts", (id_, desde))]

    def serie(self, id_, desde=0, pontos=600):
        """Velocidade e consumo, com média por grupo quando há pontos demais."""
        a = self.amostras(id_, desde)
        n = max(1, -(-len(a) // pontos))

        def media(grupo, campo):
            x = [g[campo] for g in grupo if g[campo] is not None]
            return round(sum(x) / len(x), 2) if x else None
        return [dict(ts=a[i]["ts"], velocidade=media(a[i:i + n], "velocidade"), lph=media(a[i:i + n], "lph"))
                for i in range(0, len(a), n)]

    def lista_sensores(self, agora):
        with self.lock:
            saida = []
            for chave, s in self.sensores.items():
                nome, unidade, grupo, casas = descrever(chave)
                texto = isinstance(s["valor"], str)
                saida.append(dict(chave=chave, nome=nome, unidade=unidade, grupo=grupo, casas=casas, valor=s["valor"],
                                  min=None if texto else s["min"], max=None if texto else s["max"],
                                  idade=round(agora - s["ts"])))
            return saida

    def sensores_da_viagem(self, id_):
        with self.lock:
            chaves = [c for c in CENTRAIS if c not in ("velocidade", "lph") and self.db.execute(
                f"SELECT 1 FROM amostras WHERE viagem=? AND {c} IS NOT NULL LIMIT 1", (id_,)).fetchone()]
            chaves += [r[0] for r in self.db.execute("SELECT DISTINCT sensor FROM extras WHERE viagem=?", (id_,))]
            return [dict(chave=c, nome=descrever(c)[0], unidade=descrever(c)[1], casas=descrever(c)[3]) for c in chaves]

    def serie_sensor(self, id_, chave, desde=0, pontos=600):
        with self.lock:
            if chave in CENTRAIS:
                q = self.db.execute(f"SELECT ts, {chave} FROM amostras WHERE viagem=? AND ts>=? AND {chave} IS NOT NULL "
                                    "ORDER BY ts", (id_, desde))
            else:
                q = self.db.execute("SELECT ts, valor FROM extras WHERE viagem=? AND ts>=? AND sensor=? ORDER BY ts",
                                    (id_, desde, chave))
            a = q.fetchall()
        n = max(1, -(-len(a) // pontos))
        return [dict(ts=a[i][0], valor=round(sum(x[1] for x in a[i:i + n]) / len(a[i:i + n]), 3))
                for i in range(0, len(a), n)]

    def extras_da_viagem(self, id_):
        with self.lock:
            return [(ts, s, descrever(s)[0], v, descrever(s)[1]) for ts, s, v in self.db.execute(
                "SELECT ts, sensor, valor FROM extras WHERE viagem=? ORDER BY ts", (id_,))]

    def autonomia(self, agora):
        """km estimados: nível médio dos últimos 10 min x tanque x média dos últimos 30 dias."""
        with self.lock:
            nivel = self.serie_sensor(self.viagem, "FUEL_LEVEL", agora - 600) if self.viagem else []
            km, litros = self.db.execute("SELECT SUM(km_medidos), SUM(litros) FROM viagens WHERE inicio>=?",
                                         (agora - 30 * 86400,)).fetchone()
            if not nivel or not litros or km < 5:
                return None
            pct = sum(p["valor"] for p in nivel) / len(nivel)
            return pct / 100 * self.cfg.get("tanque_litros", 50) * km / litros

    def alertas(self):
        """Avisos simples, com limites gerais; não substituem a luz do painel."""
        with self.lock:
            l, saida = self.agora, []
            if not l or (l.get("rpm") or 0) < 400 or not self.viagem:
                return saida
            if (l.get("temp_motor") or 0) >= 110:
                saida.append(("critico", f"Motor muito quente: {l['temp_motor']:.0f} °C. Pare em local seguro e desligue o motor."))
            volts = [r[0] for r in self.db.execute(
                "SELECT bateria FROM amostras WHERE viagem=? AND bateria IS NOT NULL ORDER BY ts DESC LIMIT 60", (self.viagem,))]
            if len(volts) == 60 and max(volts) < 12.4:
                saida.append(("aviso", "Tensão baixa com o motor ligado há 1 minuto. O alternador pode não estar carregando."))
            if self.info.get("luz_injecao"):
                saida.append(("critico", "A central está pedindo a luz da injeção acesa. Veja a aba Diagnóstico."))
            t = self.sensores.get("LONG_FUEL_TRIM_1")
            if t and abs(t["valor"]) >= 20:
                saida.append(("aviso", f"Correção de combustível alta ({t['valor']:+.0f}%). Vale mostrar a um mecânico."))
            return saida

    def falhas(self):
        with self.lock:
            return [dict(f) for f in self.db.execute("SELECT * FROM falhas ORDER BY ativa DESC, ultima DESC")]
