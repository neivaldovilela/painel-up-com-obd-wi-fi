// Os mesmos endereços de app.py, para a tela ser igual nos dois.
#include <stdarg.h>
#include <string.h>
#include <algorithm>
#include "catalogo.h"
#include "nucleo.h"

namespace {
class Texto {  // junta em blocos antes de mandar pela rede
 public:
  explicit Texto(Saida &s) : saida(s) { b.reserve(1500); }
  ~Texto() { if (!b.empty()) saida.escrever(b.data(), b.size()); }
  Texto &operator<<(const std::string &x) {
    b += x;
    if (b.size() > 1300) { saida.escrever(b.data(), b.size()); b.clear(); }
    return *this;
  }

 private:
  Saida &saida;
  std::string b;
};

std::string fmt(const char *f, ...) {
  char s[320];
  va_list a;
  va_start(a, f);
  vsnprintf(s, sizeof s, f, a);
  va_end(a);
  return s;
}
std::string num(double v, int casas = 3) { return isfinite(v) ? fmt("%.*f", casas, v) : "null"; }
std::string txt(const std::string &x) {
  std::string s = "\"";
  for (unsigned char c : x) {
    if (c == '"' || c == '\\') { s += '\\'; s += c; }
    else if (c < 32) s += fmt("\\u%04x", c);
    else s += c;
  }
  return s + "\"";
}
const char *sn(bool b) { return b ? "true" : "false"; }

const Sensor *achar(uint8_t id) { for (auto &s : SENSORES) if (s.id == id) return &s; return nullptr; }
const Sensor *achar(const std::string &chave) { for (auto &s : SENSORES) if (chave == s.chave) return &s; return nullptr; }

std::string resumo(const Coletor &col, int id) {
  const Viagem &v = col.viagens[id - 1];
  return fmt("{\"id\":%d,\"inicio\":%.1f,\"fim\":%.1f,\"km\":%.4f,\"litros\":%.5f,\"km_medidos\":%.4f,\"parado_s\":%.1f,"
             "\"freadas\":%d,\"aceleracoes\":%d,", id, v.inicio, v.fim, v.km, v.litros, v.km_medidos, v.parado_s,
             (int)v.freadas, (int)v.aceleracoes) +
         "\"km_l\":" + num(v.litros > 0.001 ? v.km_medidos / v.litros : NAN) + ",\"custo\":" +
         num(v.litros * col.cfg.preco_litro) + fmt(",\"nota\":%d,\"em_andamento\":%s,\"sem_detalhe\":%s}",
             nota(v.km, v.freadas, v.aceleracoes), sn(id == col.viagem), sn(v.sem_detalhe));
}

void falhas(Texto &t, const Coletor &col) {
  auto f = col.falhas;
  std::sort(f.begin(), f.end(), [](const Falha &a, const Falha &b) { return a.ativa != b.ativa ? a.ativa : a.ultima > b.ultima; });
  t << "[";
  for (size_t i = 0; i < f.size(); i++)
    t << (i ? "," : "") + ("{\"codigo\":" + txt(f[i].codigo)) + ",\"descricao\":" + txt(descricao_falha(f[i].codigo)) +
             fmt(",\"primeira\":%.0f,\"ultima\":%.0f,\"ativa\":%d}", f[i].primeira, f[i].ultima, f[i].ativa);
  t << "]";
}

void serie_principal(Texto &t, const std::vector<Ponto> &v) {
  t << "[";
  for (size_t i = 0; i < v.size(); i++)
    t << (i ? "," : "") + fmt("{\"ts\":%.1f,\"velocidade\":", v[i].ts) + num(v[i].a, 2) + ",\"lph\":" + num(v[i].b, 2) + "}";
  t << "]";
}

std::string ajustes(const Config &c) {  // as senhas nunca voltam para a tela
  return "{\"obd_rede\":" + txt(c.obd_rede) + ",\"tem_obd_senha\":" + sn(!c.obd_senha.empty()) + ",\"obd_ip\":" + txt(c.obd_ip) +
         fmt(",\"obd_porta\":%d,\"senha_padrao\":%s,\"demo\":%s,", c.obd_porta, sn(c.senha_padrao()), sn(c.demo)) +
         "\"combustivel\":" + txt(c.combustivel) + ",\"preco_litro\":" + num(c.preco_litro) + ",\"tanque_litros\":" +
         num(c.tanque_litros, 1) + ",\"fator_calibracao\":" + num(c.fator_calibracao, 4) + "}";
}

bool numero(const Campos &c, const char *k, double min, double max, double &v) {
  auto it = c.find(k);
  if (it == c.end()) return true;
  std::string s = it->second;
  std::replace(s.begin(), s.end(), ',', '.');
  char *fim;
  const double x = strtod(s.c_str(), &fim);
  if (s.empty() || *fim || !(x >= min && x <= max)) return false;
  v = x;
  return true;
}

// devolve a mensagem de erro, ou "" se deu certo
std::string aplicar(const Campos &c, Config &n) {
  auto tem = [&](const char *k) { return c.count(k) > 0; };
  if (tem("obd_rede")) n.obd_rede = c.at("obd_rede");
  if (n.obd_rede.size() > 32) return "O nome da rede do adaptador é longo demais.";
  if (tem("obd_aberta") && c.at("obd_aberta") == "1") n.obd_senha.clear();
  else if (tem("obd_senha") && !c.at("obd_senha").empty()) n.obd_senha = c.at("obd_senha");
  if (!n.obd_senha.empty() && (n.obd_senha.size() < 8 || n.obd_senha.size() > 63)) return "A senha do adaptador deve ter de 8 a 63 letras ou números.";
  if (tem("obd_ip")) {
    int a, b, d, e;
    char sobra;
    if (sscanf(c.at("obd_ip").c_str(), "%d.%d.%d.%d%c", &a, &b, &d, &e, &sobra) != 4 || std::min({a, b, d, e}) < 0 || std::max({a, b, d, e}) > 255)
      return "O endereço do adaptador deve ser como 192.168.0.10.";
    n.obd_ip = fmt("%d.%d.%d.%d", a, b, d, e);
  }
  double porta = n.obd_porta;
  if (!numero(c, "obd_porta", 1, 65535, porta)) return "A porta do adaptador deve ser um número, como 35000.";
  n.obd_porta = (int)porta;
  if (tem("ap_senha") && !c.at("ap_senha").empty()) {
    n.ap_senha = c.at("ap_senha");
    if (n.ap_senha.size() < 8 || n.ap_senha.size() > 63) return "A senha do painel deve ter de 8 a 63 letras ou números.";
    for (unsigned char x : n.ap_senha) if (x < 32 || x > 126) return "Na senha do painel, use letras sem acento, números e símbolos.";
  }
  if (tem("combustivel")) {
    if (c.at("combustivel") != "gasolina" && c.at("combustivel") != "etanol") return "Escolha gasolina ou etanol.";
    n.combustivel = c.at("combustivel");
  }
  if (!numero(c, "preco_litro", 0.01, 100, n.preco_litro)) return "Confira o preço do litro.";
  if (!numero(c, "tanque_litros", 5, 200, n.tanque_litros)) return "Confira o tamanho do tanque.";
  if (!numero(c, "fator_calibracao", 0.3, 3, n.fator_calibracao)) return "O fator de calibração deve ficar entre 0,3 e 3.";
  if (tem("demo")) n.demo = c.at("demo") == "1";
  return "";
}
}  // namespace

Campos ler_campos(const std::string &q) {
  Campos c;
  auto dec = [](const std::string &s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
      if (s[i] == '+') r += ' ';
      else if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
        r += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
        i += 2;
      } else r += s[i];
    }
    return r;
  };
  for (size_t i = 0; i < q.size();) {
    size_t f = q.find('&', i);
    if (f == std::string::npos) f = q.size();
    const std::string p = q.substr(i, f - i);
    const size_t e = p.find('=');
    if (e != std::string::npos) c[dec(p.substr(0, e))] = dec(p.substr(e + 1));
    i = f + 1;
  }
  return c;
}

void responder(Coletor &col, Plataforma &pl, bool post, const std::string &cam, const std::string &consulta,
               const std::string &corpo, Saida &s) {
  static const char *const JSON = "application/json; charset=utf-8", *const CSV = "text/csv; charset=utf-8";
  std::unique_lock<std::recursive_mutex> g(col.trava);
  const Campos q = ler_campos(consulta);
  auto erro = [&](int st, const std::string &m) { s.inicio(st, JSON, nullptr); Texto(s) << "{\"erro\":" + txt(m) + "}"; };
  const int id = q.count("id") ? atoi(q.at("id").c_str()) : 0;
  const bool id_ok = id >= 1 && id <= (int)col.viagens.size();
  const double agora = pl.agora();

  if (post) {
    const Campos c = ler_campos(corpo);
    if (cam == "/api/hora") {
      double ts = 0;
      if (!numero(c, "ts", 1.7e9, 4.2e9, ts) || ts == 0) return erro(400, "hora inválida");
      if (!pl.hora_certa()) pl.acertar(ts);
      s.inicio(200, JSON, nullptr);
      Texto(s) << "{}";
    } else if (cam == "/api/ajustes") {
      Config n = col.cfg;
      const std::string e = aplicar(c, n);
      if (!e.empty()) return erro(400, e);
      col.gravar(agora, true);
      s.inicio(200, JSON, nullptr);
      { Texto(s) << "{}"; }
      g.unlock();
      pl.salvar(n);
    } else erro(404, "não encontrado");
    return;
  }

  if (cam == "/api/agora") {
    s.inicio(200, JSON, nullptr);
    Texto t(s);
    t << std::string("{\"simulado\":") + sn(col.cfg.demo) + ",\"combustivel\":" + txt(col.cfg.combustivel) +
             ",\"aparelho\":{\"tipo\":\"esp32\",\"hora_certa\":" + sn(pl.hora_certa()) + ",\"situacao\":" + txt(pl.situacao()) +
             ",\"senha_padrao\":" + sn(col.cfg.senha_padrao()) + "},\"leitura\":";
    if (col.tem_leitura) {
      t << "{";
      for (int i = 0; i < N_CAMPOS; i++) t << "\"" + std::string(CAMPOS[i]) + "\":" + num(col.leitura.c[i]) + ",";
      t << "\"ts\":" + num(col.ts_leitura, 1) + "}";
    } else t << "null";
    t << ",\"viagem\":" + (col.viagem ? resumo(col, col.viagem) : "null") + ",\"serie\":";
    serie_principal(t, col.viagem ? col.serie(col.viagem, agora - 600, 300, VEL, LPH) : std::vector<Ponto>());
    t << ",\"falhas\":";
    falhas(t, col);
    t << ",\"alertas\":[";
    auto al = col.alertas();
    for (size_t i = 0; i < al.size(); i++)
      t << (i ? "," : "") + ("[" + txt(al[i].first ? "critico" : "aviso")) + "," + txt(al[i].second) + "]";
    t << "],\"autonomia\":" + num(col.autonomia(agora), 1) + "}";
  } else if (cam == "/api/sensores") {
    s.inicio(200, JSON, nullptr);
    Texto t(s);
    t << "[";
    bool virg = false;
    for (auto &x : col.sensores) {
      const Sensor *d = achar(x.first);
      if (!d) continue;
      const std::string te = texto_sensor(x.first, x.second.valor);
      t << (virg ? "," : "") + ("{\"chave\":" + txt(d->chave)) + ",\"nome\":" + txt(d->nome) + ",\"unidade\":" + txt(d->unidade) +
               ",\"grupo\":" + txt(d->grupo) + fmt(",\"casas\":%d,\"valor\":", d->casas) +
               (te.empty() ? num(x.second.valor) : txt(te)) + ",\"min\":" + num(te.empty() ? x.second.min : NAN) + ",\"max\":" +
               num(te.empty() ? x.second.max : NAN) + fmt(",\"idade\":%.0f}", agora - x.second.ts);
      virg = true;
    }
    t << "]";
  } else if (cam == "/api/sensor") {
    const Sensor *d = q.count("sensor") ? achar(q.at("sensor")) : nullptr;
    if (!d) return erro(400, "parâmetro inválido");
    const int v = id ? id : col.viagem;
    const double desde = id ? 0 : agora - 600;
    const int campo = d->id - 0xE0;
    if (id) g.unlock();  // ler o arquivo de uma viagem longa não pode atrasar a leitura do carro
    auto p = campo >= 0 && campo < N_CAMPOS ? col.serie(v, desde, 600, campo, campo) : col.serie_extra(v, desde, 600, d->id);
    s.inicio(200, JSON, nullptr);
    Texto t(s);
    t << "[";
    bool virg = false;
    for (auto &x : p) if (!isnan(x.a)) { t << (virg ? "," : "") + fmt("{\"ts\":%.1f,\"valor\":%.3f}", x.ts, x.a); virg = true; }
    t << "]";
  } else if (cam == "/api/diagnostico") {
    const Info &i = col.info;
    s.inicio(200, JSON, nullptr);
    Texto t(s);
    auto lista = [&](const std::vector<std::string> &v) {
      t << "[";
      for (size_t k = 0; k < v.size(); k++) t << (k ? "," : "") + txt(v[k]);
      t << "]";
    };
    t << "{\"protocolo\":" + txt(i.protocolo) + ",\"vin\":" + txt(i.vin) + ",\"calibracao\":" + txt(i.calibracao) +
             ",\"luz_injecao\":" + (i.luz < 0 ? "null" : sn(i.luz)) + ",\"falhas_na_central\":" +
             (i.n_falhas < 0 ? "null" : std::to_string(i.n_falhas)) + ",\"pids\":";
    lista(i.pids);
    t << ",\"nao_decodificados\":";
    lista(i.nao_decodificados);
    t << ",\"pendentes\":";
    if (i.tem_pendentes) {
      t << "[";
      for (size_t k = 0; k < i.pendentes.size(); k++)
        t << (k ? "," : "") + ("[" + txt(i.pendentes[k])) + "," + txt(descricao_falha(i.pendentes[k])) + "]";
      t << "]";
    } else t << "null";
    t << ",\"prontidao\":[";
    for (size_t k = 0; k < i.prontidao.size(); k++)
      t << (k ? "," : "") + ("[" + txt(i.prontidao[k].first)) + "," + sn(i.prontidao[k].second) + "]";
    t << "],\"testes\":[";
    bool virg = false;
    for (auto &x : i.testes) {
      const Teste &e = x.second;
      t << (virg ? "," : "") + ("{\"nome\":" + txt(e.nome)) + ",\"unidade\":" + txt(e.unidade) + ",\"valor\":" + num(e.valor, 4) +
               ",\"minimo\":" + num(e.minimo, 4) + ",\"maximo\":" + num(e.maximo, 4) + ",\"passou\":" + sn(e.passou) + "}";
      virg = true;
    }
    t << "],\"falhas\":";
    falhas(t, col);
    t << "}";
  } else if (cam == "/api/relatorio.txt") {
    const Info &i = col.info;
    s.inicio(200, "text/plain; charset=utf-8", "relatorio-central.txt");
    Texto t(s);
    auto junto = [](const std::vector<std::string> &v, const char *sep, const char *vazio) {
      std::string r;
      for (auto &x : v) r += (r.empty() ? "" : sep) + x;
      return r.empty() ? std::string(vazio) : r;
    };
    std::vector<std::string> ativas;
    for (auto &f : col.falhas) if (f.ativa) ativas.push_back(f.codigo);
    t << "Relatório da central (não inclui o chassi)\nProtocolo: " + i.protocolo + "\nCalibração: " + i.calibracao +
             "\nCódigos que a central aceita: ";
    t << junto(i.pids, " ", "") + "\nAceitos, mas que o programa ainda não traduz: " + junto(i.nao_decodificados, " ", "nenhum") +
             "\nLuz da injeção: " + (i.luz < 0 ? "não lida" : i.luz ? "acesa" : "apagada") + "\nFalhas confirmadas: " +
             junto(ativas, ", ", "nenhuma") + "\nFalhas pendentes: " +
             (i.tem_pendentes ? junto(i.pendentes, ", ", "nenhuma") : "não lidas") + "\n\nSensores lidos:\n";
    for (auto &x : col.sensores) if (const Sensor *d = achar(x.first)) {
      const std::string te = texto_sensor(x.first, x.second.valor);
      t << std::string("  ") + d->nome + " [" + d->chave + "]: " + (te.empty() ? fmt("%.2f ", x.second.valor) + d->unidade : te) + "\n";
    }
    t << "\nTestes internos:\n";
    for (auto &x : i.testes) {
      const Teste &e = x.second;
      t << "  " + e.nome + fmt(": %g ", e.valor) + (e.unidade == "count" ? "vezes" : e.unidade) + fmt(" (limites %g a %g)\n", e.minimo, e.maximo);
    }
  } else if (cam == "/api/viagens") {
    const int dias = q.count("dias") ? atoi(q.at("dias").c_str()) : 0;
    s.inicio(200, JSON, nullptr);
    Texto t(s);
    t << "[";
    bool virg = false;
    for (int k = 1; k <= (int)col.viagens.size(); k++)
      if (!dias || col.viagens[k - 1].inicio >= agora - dias * 86400.0) { t << (virg ? "," : "") + resumo(col, k); virg = true; }
    t << "]";
  } else if (cam == "/api/viagem" && id_ok) {
    const std::string r = resumo(col, id);
    g.unlock();
    auto serie = col.serie(id, 0, 600, VEL, LPH);
    auto sens = col.sensores_da_viagem(id);
    s.inicio(200, JSON, nullptr);
    Texto t(s);
    t << "{\"viagem\":" + r + ",\"serie\":";
    serie_principal(t, serie);
    t << ",\"sensores\":[";
    bool virg = false;
    for (uint8_t x : sens) if (const Sensor *d = achar(x)) {
      t << (virg ? "," : "") + ("{\"chave\":" + txt(d->chave)) + ",\"nome\":" + txt(d->nome) + ",\"unidade\":" + txt(d->unidade) +
               fmt(",\"casas\":%d}", d->casas);
      virg = true;
    }
    t << "]}";
  } else if ((cam == "/api/viagem.csv" || cam == "/api/sensores.csv") && id_ok) {
    const bool extras = cam == "/api/sensores.csv";
    if (id == col.viagem) col.gravar(agora, true);
    const double inicio = col.viagens[id - 1].inicio;
    g.unlock();
    s.inicio(200, CSV, fmt(extras ? "sensores-viagem-%d.csv" : "viagem-%d.csv", id).c_str());
    Texto t(s);
    FILE *f = fopen(col.arquivo(id, extras ? "ext" : "amo").c_str(), "rb");
    if (extras) {
      t << "\xEF\xBB\xBFts,sensor,nome,valor,unidade\r\n";
      Extra e;
      while (f && fread(&e, sizeof e, 1, f) == 1) if (const Sensor *d = achar(e.id))
        t << fmt("%.1f,%s,\"%s\",%.4g,%s\r\n", inicio + e.t / 10.0, d->chave, d->nome, e.v, d->unidade);
    } else {
      t << "ts,viagem";
      for (auto c : CAMPOS) t << std::string(",") + c;
      t << "\r\n";
      Amostra a;
      while (f && fread(&a, sizeof a, 1, f) == 1) {
        t << fmt("%.1f,%d", inicio + a.t / 10.0, id);
        for (int i = 0; i < N_CAMPOS; i++) t << (a.c[i] == INT16_MIN ? "," : fmt(",%g", a.c[i] / ESCALA[i]));
        t << "\r\n";
      }
    }
    if (f) fclose(f);
  } else if (cam == "/api/ajustes") {
    s.inicio(200, JSON, nullptr);
    Texto(s) << ajustes(col.cfg);
  } else if (cam == "/api/redes") {
    g.unlock();
    const std::string r = pl.redes();
    s.inicio(200, JSON, nullptr);
    Texto(s) << r;
  } else erro(404, "não encontrado");
}
