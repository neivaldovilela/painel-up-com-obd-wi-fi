"""Painel do Up. Uso: python app.py            (simulador)
                   python app.py --carro    (adaptador OBD)"""
import argparse
import csv
import io
import json
import socket
import threading
import time
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

from calculo import COMBUSTIVEIS
from coletor import CAMPOS, Coletor
from fontes import LeitorOBD, Simulador
from sensores import CENTRAIS, EXTRAS

PASTA = Path(__file__).resolve().parent


def criar_historico(col, agora):
    """Viagens fictícias dos últimos 20 dias, só na base do simulador."""
    print("Criando histórico simulado...")
    sim = Simulador(semente=7)
    for dia in range(20, 0, -1):
        if dia % 7 == 3:
            continue
        for tipo, atraso in (("cidade", 0), ("estrada" if dia % 4 == 0 else "cidade", 10 * 3600)):
            ts = agora - dia * 86400 + atraso + sim.r.randint(-1200, 1200)
            if ts > agora - 7200:
                continue
            sim.temp, sim.v = 28.0, 0.0
            sim.nova_viagem(tipo, sim.r.randint(700, 1800))
            while sim.pausa <= 0:
                col.processar(ts, sim.ler(), commit=False)
                if int(ts) % 5 == 0:
                    col.registrar_extras(ts, sim.extras(), {}, commit=False)
                ts += 1
    col.db.commit()
    col.viagem = col.anterior = col.agora = None


def coletar(col, fonte, real):
    ultima_falha = erros = 0
    while True:
        t0 = time.time()
        try:
            leitura = fonte.ler()
            ts = time.time()
            col.processar(ts, leitura)
            if leitura and ts - ultima_falha > 15:
                col.registrar_falhas(ts, fonte.falhas())
                ultima_falha = ts
            if leitura:  # usa o tempo que sobra do segundo para os outros sensores
                lidos = fonte.extras(max(time.time() + 0.05, t0 + 0.9))
                col.registrar_extras(time.time(), lidos, fonte.info)
        except Exception as e:  # a coleta continua mesmo se uma leitura falhar
            print("Erro na leitura:", repr(e))
            leitura = None
            col.processar(time.time(), None)
        erros = erros + 1 if leitura is None else 0
        espera = 10 if real and erros > 1 else 1
        time.sleep(max(0.05, espera - (time.time() - t0)))


def relatorio(col):
    """O que a central respondeu, sem o número do chassi."""
    i = col.info
    linhas = ["Relatório da central (não inclui o chassi)", f"Protocolo: {i.get('protocolo')}",
              f"Calibração: {i.get('calibracao')}", f"Códigos que a central aceita: {' '.join(i.get('pids', []))}",
              f"Aceitos, mas que o programa ainda não traduz: {' '.join(i.get('nao_decodificados', [])) or 'nenhum'}",
              f"Luz da injeção: {({True: 'acesa', False: 'apagada'}).get(i.get('luz_injecao'), 'não lida')}",
              f"Falhas confirmadas: {', '.join(f['codigo'] for f in col.falhas() if f['ativa']) or 'nenhuma'}",
              f"Falhas pendentes: {'não lidas' if i.get('pendentes') is None else ', '.join(c for c, _ in i['pendentes']) or 'nenhuma'}",
              "", "Sensores lidos:"]
    linhas += [f"  {s['nome']} [{s['chave']}]: {s['valor'] if isinstance(s['valor'], str) else round(s['valor'], 2)} "
               f"{s['unidade']}" for s in col.lista_sensores(time.time())]
    linhas += ["", "Testes internos:"]
    linhas += [f"  {t['nome']}: {t['valor']:g} {t['unidade'].replace('count', 'vezes')} (limites {t['minimo']:g} a {t['maximo']:g})"
               for t in list(i.get("testes", {}).values())]
    return "\n".join(linhas) + "\n"


def servidor(col, cfg, simulado):
    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def enviar(self, corpo, tipo="application/json; charset=utf-8", status=200, extra=()):
            if not isinstance(corpo, bytes):
                corpo = json.dumps(corpo).encode()
            self.send_response(status)
            self.send_header("Content-Type", tipo)
            self.send_header("Content-Length", str(len(corpo)))
            self.send_header("Cache-Control", "no-store")
            for k, v in extra:
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(corpo)

        def do_GET(self):
            u = urlparse(self.path)
            try:
                q = {k: v[0] for k, v in parse_qs(u.query).items()}
                sensor = q.pop("sensor", None)
                q = {k: float(v) for k, v in q.items()}
                if sensor is not None and sensor not in CENTRAIS and sensor not in EXTRAS:
                    raise ValueError
            except ValueError:
                return self.enviar({"erro": "parâmetro inválido"}, status=400)
            id_ = q.get("id")
            if u.path == "/":
                self.enviar((PASTA / "painel.html").read_bytes(), "text/html; charset=utf-8")
            elif u.path == "/api/agora":
                v = col.viagem
                self.enviar(dict(simulado=simulado, combustivel=cfg["combustivel"], leitura=col.agora,
                                 viagem=col.resumo(v) if v else None,
                                 serie=col.serie(v, time.time() - 600) if v else [], falhas=col.falhas(),
                                 alertas=col.alertas(), autonomia=col.autonomia(time.time())))
            elif u.path == "/api/sensores":
                self.enviar(col.lista_sensores(time.time()))
            elif u.path == "/api/diagnostico":
                self.enviar(dict(col.info, falhas=col.falhas(), testes=list(col.info.get("testes", {}).values())))
            elif u.path == "/api/relatorio.txt":
                self.enviar(relatorio(col).encode(), "text/plain; charset=utf-8",
                            extra=[("Content-Disposition", 'attachment; filename="relatorio-central.txt"')])
            elif u.path == "/api/sensor" and sensor:
                v = id_ or col.viagem
                self.enviar(col.serie_sensor(v, sensor, 0 if id_ else time.time() - 600) if v else [])
            elif u.path == "/api/viagens":
                dias = q.get("dias", 0)
                self.enviar(col.viagens(time.time() - dias * 86400 if dias else 0))
            elif u.path == "/api/viagem" and id_ and col.resumo(id_):
                self.enviar(dict(viagem=col.resumo(id_), serie=col.serie(id_),
                                 sensores=col.sensores_da_viagem(id_)))
            elif u.path == "/api/viagem.csv" and id_ and col.resumo(id_):
                s = io.StringIO()
                w = csv.DictWriter(s, ["ts", "viagem"] + CAMPOS)
                w.writeheader()
                w.writerows(col.amostras(id_))
                self.enviar(s.getvalue().encode(), "text/csv; charset=utf-8",
                            extra=[("Content-Disposition", f'attachment; filename="viagem-{int(id_)}.csv"')])
            elif u.path == "/api/sensores.csv" and id_ and col.resumo(id_):
                s = io.StringIO()
                w = csv.writer(s)
                w.writerow(["ts", "sensor", "nome", "valor", "unidade"])
                w.writerows(col.extras_da_viagem(id_))
                self.enviar(s.getvalue().encode("utf-8-sig"), "text/csv; charset=utf-8",
                            extra=[("Content-Disposition", f'attachment; filename="sensores-viagem-{int(id_)}.csv"')])
            else:
                self.enviar({"erro": "não encontrado"}, status=404)

    return ThreadingHTTPServer(("127.0.0.1", cfg["porta_web"]), H)


def main():
    p = argparse.ArgumentParser(description="Painel do Up")
    p.add_argument("--carro", action="store_true", help="ler o carro de verdade pelo adaptador OBD")
    p.add_argument("--sem-navegador", action="store_true")
    args = p.parse_args()
    cfg = json.loads((PASTA / "config.json").read_text(encoding="utf-8"))
    if cfg["combustivel"] not in COMBUSTIVEIS:
        p.error("config.json: combustivel deve ser gasolina ou etanol")
    with socket.socket() as s:  # evita dois painéis na mesma porta
        s.settimeout(1)
        if s.connect_ex(("127.0.0.1", cfg["porta_web"])) == 0:
            p.error("já existe um painel aberto. Feche a outra janela (Ctrl+C) e tente de novo")
    if args.carro:
        try:
            fonte = LeitorOBD(cfg["porta_obd"])
        except ImportError:
            p.error("falta a biblioteca do adaptador. Rode: python -m pip install obd")
    # bases separadas: dado simulado nunca se mistura com dado do carro
    col = Coletor(PASTA / ("carro.db" if args.carro else "simulador.db"), cfg)
    http = servidor(col, cfg, not args.carro)
    if not args.carro:
        if not col.viagens():
            criar_historico(col, time.time())
        fonte = Simulador(falha_apos=120)
    threading.Thread(target=coletar, args=(col, fonte, args.carro), daemon=True).start()
    url = f"http://localhost:{cfg['porta_web']}"
    print(f"Painel em {url}  (Ctrl+C para sair)")
    if not args.sem_navegador:
        webbrowser.open(url)
    try:
        http.serve_forever()
    except KeyboardInterrupt:
        print("\nEncerrado.")


if __name__ == "__main__":
    main()
