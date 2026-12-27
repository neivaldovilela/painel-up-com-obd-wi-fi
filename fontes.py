"""De onde vêm os dados: simulador ou carro de verdade (OBD). Só leitura."""
import random
import time

from sensores import EXTRAS, PRONTIDAO, TEXTOS, nome_monitor


class Simulador:
    """Modelo simples de um 1.0 aspirado: velocidade -> força -> carga -> MAP."""

    MARCHAS = [(15, 120), (32, 66), (50, 44), (68, 35), (999, 30)]  # até km/h, rpm por km/h

    def __init__(self, semente=None, falha_apos=None):
        self.r = random.Random(semente)
        self.falha_apos = falha_apos  # segundos até surgir uma falha de exemplo
        self.t = 0
        self.temp = 28.0
        self.ultima = {}
        self.info = {}
        self.v = 0.0
        self.nova_viagem()

    def nova_viagem(self, tipo=None, duracao=None):
        self.tipo = tipo or self.r.choice(["cidade", "cidade", "estrada"])
        self.resta = duracao or self.r.randint(600, 1500)
        self.pausa = 0
        self._novo_alvo()

    def _novo_alvo(self):
        r = self.r
        if self.resta <= 0:
            self.alvo, self.segura = 0, 3
        elif self.tipo == "cidade":
            parar = self.v > 5 and r.random() < 0.55
            self.alvo = 0 if parar else r.choice([30, 40, 50, 60])
            self.segura = r.randint(8, 30)
        else:
            self.alvo, self.segura = r.choice([80, 90, 100, 110]), r.randint(40, 150)
        self.acel = r.uniform(0.8, 1.7) if r.random() > 0.04 else 3.2
        self.freio = r.uniform(0.7, 2.0) if r.random() > 0.05 else 4.2

    def ler(self, dt=1.0):
        self.t += dt
        if self.pausa > 0:  # motor desligado entre viagens
            self.pausa -= dt
            self.temp = max(28, self.temp - 0.05 * dt)
            if self.pausa <= 0:
                self.nova_viagem()
            return dict(rpm=0, velocidade=0, temp_motor=round(self.temp), temp_ar=32, map=95,
                        carga=0, acelerador=13, bateria=12.5, maf=None)
        self.resta -= dt
        ms = self.v / 3.6
        alvo = self.alvo / 3.6
        if ms < alvo:
            novo = min(alvo, ms + self.acel * max(0.3, 1 - self.v / 160) * dt)
        else:
            novo = max(alvo, ms - self.freio * dt)
        a = (novo - ms) / dt
        if abs(novo - alvo) < 0.05:
            novo = max(0, novo + self.r.uniform(-0.2, 0.2)) if alvo else 0
            self.segura -= dt
            if self.segura <= 0:
                if self.resta <= 0 and self.alvo == 0:
                    self.pausa = 90
                self._novo_alvo()
        self.v = novo * 3.6

        fator = next(f for lim, f in self.MARCHAS if self.v < lim)
        rpm = max(850, self.v * fator) + self.r.uniform(-15, 15)
        forca = 1025 * a + 1025 * 9.81 * 0.012 + 0.5 * 1.2 * 0.68 * novo ** 2
        if novo == 0:
            forca = 0
        torque = forca * novo / 0.9 / (rpm * 0.10472)
        if torque < -5 and rpm > 1400:
            mapa, carga, pedal = 22, 0, 13
        else:
            c = min(1, (max(0, torque) + 23) / 118)
            mapa, carga, pedal = 15 + 83 * c, 100 * c, 13 + 75 * max(0, c - 0.15)
        self.temp = min(91, self.temp + 0.16 * dt) if self.temp < 90 else 90 + self.r.uniform(-1, 1)
        self.ultima = l = dict(rpm=round(rpm), velocidade=round(self.v), temp_motor=round(self.temp),
                    temp_ar=36, map=round(mapa), carga=round(carga), acelerador=round(pedal),
                    bateria=round(14.1 + self.r.uniform(-0.1, 0.1), 2), maf=None)
        return l

    def falhas(self):
        if self.falha_apos is not None and self.t >= self.falha_apos:
            return [("P0130", "Sonda lambda, banco 1 sensor 1 (exemplo do simulador)")]
        return []

    def extras(self, limite=None):
        """Sensores de exemplo. O carro de verdade pode ter outros."""
        l, u = self.ultima, self.r.uniform
        if not l:
            return []
        frio = l["temp_motor"] < 60
        self.info = dict(
            protocolo="Simulador", vin="SIMULADO", calibracao="SIMULADO", luz_injecao=bool(self.falhas()),
            falhas_na_central=len(self.falhas()), pendentes=[],
            prontidao=[(n, k != "CATALYST_MONITORING") for k, n in PRONTIDAO.items() if "HEATED" not in k and "SECOND" not in k],
            testes={f"MONITOR_MISFIRE_CYLINDER_{c}/12": dict(
                nome=nome_monitor(f"MONITOR_MISFIRE_CYLINDER_{c}", 12), valor=0, minimo=0, maximo=65535, unidade="count",
                passou=True) for c in (1, 2, 3)},
            nao_decodificados=[])
        corte = l["map"] < 28
        return [
            ("TIMING_ADVANCE", 8 + l["rpm"] / 250 - l["carga"] / 12 + u(-1, 1)), ("ABSOLUTE_LOAD", l["carga"] * 0.85),
            ("ACCELERATOR_POS_D", max(14, l["acelerador"] + 1)), ("RUN_TIME", self.t / 60),
            ("AMBIANT_AIR_TEMP", 29), ("CATALYST_TEMP_B1S1", 150 + l["temp_motor"] * 4 + l["carga"] * 2),
            ("BAROMETRIC_PRESSURE", 95), ("FUEL_LEVEL", max(5, 62 - self.t / 600)), ("ETHANOL_PERCENT", 27),
            ("SHORT_FUEL_TRIM_1", u(-4, 4)), ("LONG_FUEL_TRIM_1", 1.6), ("COMMANDED_EQUIV_RATIO", 1.0),
            ("FUEL_STATUS", TEXTOS["Open loop due to insufficient engine temperature"] if frio else
             TEXTOS["Open loop due to engine load OR fuel cut due to deceleration"] if corte else
             TEXTOS["Closed loop, using oxygen sensor feedback to determine fuel mix"]),
            ("CONTROL_MODULE_VOLTAGE", l["bateria"] - 0.1), ("O2_B1S1", 0.05 if corte else u(0.1, 0.85)),
            ("O2_B1S2", 0.05 if corte else u(0.6, 0.7)), ("EVAPORATIVE_PURGE", 0 if frio else u(10, 30)),
            ("DISTANCE_SINCE_DTC_CLEAR", 4210), ("WARMUPS_SINCE_DTC_CLEAR", 180),
        ]


class LeitorOBD:
    """Lê o carro com python-OBD. Precisa de: pip install obd

    Só envia pedidos de leitura. O comando de apagar falhas (modo 04) não é usado."""

    CAMPOS = dict(rpm="RPM", velocidade="SPEED", map="INTAKE_PRESSURE", carga="ENGINE_LOAD",
                  acelerador="THROTTLE_POS", maf="MAF", taxa="FUEL_RATE")
    # também lidos a cada segundo, porque entram na conta do consumo
    CONSUMO = {"carga_abs": "ABSOLUTE_LOAD", "lambda": "COMMANDED_EQUIV_RATIO", "mistura": "FUEL_STATUS"}
    LENTOS = dict(temp_motor="COOLANT_TEMP", temp_ar="INTAKE_TEMP", bateria="ELM_VOLTAGE", etanol="ETHANOL_PERCENT")
    UNIDADES = dict(rpm="rpm", velocidade="kph", temp_motor="degC", temp_ar="degC",
                    map="kilopascal", maf="gram / second", taxa="liter / hour", bateria="volt", etanol="percent")

    def __init__(self, porta=None):
        import obd
        self.obd, self.porta, self.con = obd, porta, None
        self.info, self.fila, self.posicao = {}, [], 0
        self.lentos, self.ciclo, self.frescos = {}, 0, []

    def _conectar(self):
        if self.con is None or not self.con.is_connected():
            if self.con is not None:
                self.con.close()
            self.con = self.obd.OBD(self.porta, fast=False)
            if self.con.is_connected():
                self._descobrir()
        return self.con.is_connected()

    def _consultar(self, cmd, forcar=False):
        r = self.con.query(cmd, force=forcar)
        return None if r.is_null() else r.value

    def _descobrir(self):
        """Pergunta à central quais sensores ela tem e monta a fila de leitura."""
        obd = self.obd
        Cmd, Un = obd.OBDCommand, obd.Unit
        dec = obd.decoders
        proprios = {  # sensores padrão que a biblioteca não conhece
            0x34: Cmd("LAMBDA_MEDIDO", "", b"0134", 6,
                      lambda m: (m[0].data[2] * 256 + m[0].data[3]) / 32768 * Un.dimensionless, obd.ECU.ENGINE),
            0x61: Cmd("TORQUE_PEDIDO", "", b"0161", 3, lambda m: (m[0].data[2] - 125) * Un.percent, obd.ECU.ENGINE),
            0x62: Cmd("TORQUE_ATUAL", "", b"0162", 3, lambda m: (m[0].data[2] - 125) * Un.percent, obd.ECU.ENGINE),
            0x63: Cmd("TORQUE_REFERENCIA", "", b"0163", 4,
                      lambda m: (m[0].data[2] * 256 + m[0].data[3]) * Un.newton * Un.meter, obd.ECU.ENGINE),
            0xA6: Cmd("HODOMETRO", "", b"01A6", 6,
                      lambda m: int.from_bytes(m[0].data[2:6], "big") / 10 * Un.kilometer, obd.ECU.ENGINE),
        }

        def texto(m):  # a biblioteca corta os zeros das pontas, então o texto é lido aqui
            return "".join(chr(b) for b in m[0].data[3:] if 32 < b < 127)
        pids, base = set(), 0
        while base <= 0xE0:  # cada resposta lista 32 sensores; o último bit diz se há mais
            cmd = Cmd(f"LISTA_{base:02X}", "", b"01%02X" % base, 6, dec.pid, obd.ECU.ENGINE)
            bits = self._consultar(cmd, forcar=True)
            if bits is None:
                break
            bits = list(bits)
            pids |= {base + i + 1 for i, b in enumerate(bits) if b}
            if not bits[31]:
                break
            base += 0x20
        centrais = set(self.CAMPOS.values()) | set(self.LENTOS.values()) | set(self.CONSUMO.values())
        sensores, nao_decodificados = [], []
        for pid in sorted(p for p in pids if p % 0x20):
            cmd = proprios.get(pid) or (obd.commands[1][pid] if obd.commands.has_pid(1, pid) else None)
            nome = cmd.name if cmd else None
            if nome in EXTRAS and nome not in centrais:
                sensores.append(("sensor", cmd))
            elif nome not in centrais and nome not in ("STATUS", "STATUS_DRIVE_CYCLE", "FREEZE_DTC",
                                                       "O2_SENSORS", "O2_SENSORS_ALT", "OBD_COMPLIANCE"):
                nao_decodificados.append(f"01{pid:02X}")
        c = obd.commands
        lentos = [("status", c.STATUS), ("pendentes", c.GET_CURRENT_DTC),
                  ("vin", Cmd("VIN", "", b"0902", 0, texto, obd.ECU.ENGINE)),
                  ("calibracao", Cmd("CALIBRACAO", "", b"0904", 0, texto, obd.ECU.ENGINE))]
        lentos += [("teste", m) for m in c[6] if m is not None and m.name.startswith("MONITOR_") and self.con.supports(m)]
        # intercala: a cada 4 sensores, um item lento de diagnóstico
        self.fila, resto = [], list(lentos)
        voltas = max(1, -(-len(lentos) * 4 // max(1, len(sensores))))
        for i, s in enumerate(sensores * voltas):
            self.fila.append(s)
            if i % 4 == 3 and resto:
                self.fila.append(resto.pop(0))
        self.fila += resto
        self.posicao, self.lentos, self.ciclo = 0, {}, 0
        self.info = dict(protocolo=self.con.protocol_name(), pids=[f"01{p:02X}" for p in sorted(pids)],
                         nao_decodificados=nao_decodificados, testes={})
        print(f"Conectado: a central informou {len([p for p in pids if p % 0x20])} sensores.")

    def _valor(self, nome, unidade=None):
        cmd = self.obd.commands[nome]
        if not self.con.supports(cmd):
            return None
        v = self._consultar(cmd)
        return None if v is None else float((v.to(unidade) if unidade else v).magnitude)

    def ler(self, dt=None):
        """None = sem comunicação com o carro (chave desligada, adaptador fora...)."""
        if not self._conectar():
            return None
        l = {c: self._valor(n, self.UNIDADES.get(c)) for c, n in self.CAMPOS.items()}
        if l["rpm"] is None:
            return None
        self.frescos = []
        for c, n in self.CONSUMO.items():
            cmd = self.obd.commands[n]
            l[c] = self._sensor(cmd) if self.con.supports(cmd) else None
            if l[c] is not None:
                self.frescos.append((n, l[c]))
        if self.ciclo % 5 == 0:  # temperatura e bateria mudam devagar
            self.lentos = {c: self._valor(n, self.UNIDADES[c]) for c, n in self.LENTOS.items()}
            if self.lentos["etanol"] is not None:
                self.frescos.append(("ETHANOL_PERCENT", self.lentos["etanol"]))
        self.ciclo += 1
        return dict(l, **self.lentos)

    def extras(self, limite):
        """Lê o que couber até o instante `limite`; na próxima vez continua de onde parou."""
        lidos = self.frescos
        for _ in range(len(self.fila)):
            tipo, cmd = self.fila[self.posicao]
            self.posicao = (self.posicao + 1) % len(self.fila)
            try:
                if tipo == "sensor":
                    v = self._sensor(cmd)
                    if v is not None:
                        lidos.append((cmd.name, v))
                elif tipo not in self.info or tipo not in ("vin", "calibracao"):
                    self._diagnostico(tipo, cmd)
            except Exception as e:  # um sensor com resposta estranha não derruba os outros
                print(f"Sensor {cmd.name} ignorado:", repr(e))
            if time.time() >= limite:
                break
        return lidos

    def _sensor(self, cmd):
        v = self._consultar(cmd, forcar=True)
        if v is None:
            return None
        if isinstance(v, tuple):
            v = next((x for x in v if x), None)
        if v is None or isinstance(v, str):
            return TEXTOS.get(v, v)
        un = EXTRAS[cmd.name][1]
        return float((v.to(un) if un else v).magnitude)

    def _diagnostico(self, tipo, cmd):
        if tipo in ("vin", "calibracao"):
            v = self._consultar(cmd, forcar=True)
            self.info[tipo] = v or None
            return
        v = self._consultar(cmd, forcar=True)
        if v is None:
            return
        if tipo == "status":
            self.info["luz_injecao"], self.info["falhas_na_central"] = bool(v.MIL), v.DTC_count
            self.info["prontidao"] = [(n, bool(getattr(v, k).complete)) for k, n in PRONTIDAO.items()
                                      if getattr(v, k, None) is not None and getattr(v, k).available]
        elif tipo == "pendentes":
            self.info["pendentes"] = [(c, d or "Sem descrição") for c, d in v]
        elif tipo == "teste":
            for t in v.tests:
                un = f"{t.value.units:~}" if hasattr(t.value, "units") else ""
                n = [float(getattr(x, "magnitude", x)) for x in (t.value, t.min, t.max)]
                self.info["testes"][f"{cmd.name}/{t.tid}"] = dict(
                    nome=nome_monitor(cmd.name, t.tid), valor=n[0], minimo=n[1], maximo=n[2], unidade=un,
                    passou=bool(t.passed))

    def falhas(self):
        """None = não foi possível ler agora."""
        if self.con is None or not self.con.is_connected():
            return None
        v = self._consultar(self.obd.commands.GET_DTC)
        return None if v is None else [(c, d or "Sem descrição") for c, d in v]
