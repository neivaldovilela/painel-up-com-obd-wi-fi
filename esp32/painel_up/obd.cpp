// Conversa com o adaptador ELM327 e tradução das respostas da central.
#include <string.h>
#include <algorithm>
#include "catalogo.h"
#include "nucleo.h"

const char *const CAMPOS[N_CAMPOS] = {"rpm", "velocidade", "temp_motor", "temp_ar", "map",
                                      "carga", "acelerador", "bateria", "maf", "lph"};

// ---------------------------------------------------------------- consumo (mesmas contas de calculo.py)
static bool em_corte(const Leitura &l) {
  // a central usa o mesmo estado para carga alta e para corte; a carga separa os dois
  if (l.mistura && !isnan(l.carga_abs)) return l.mistura == 4 && l.carga_abs < 40;
  return l.c[RPM] > 1400 && l.c[MAP_] < 28 && l.c[VEL] > 10;  // com NAN a comparação é falsa
}

static double fluxo_ar(const Leitura &l, const Config &cfg) {
  if (!isnan(l.c[MAF])) return l.c[MAF];
  if (!isnan(l.carga_abs)) return l.carga_abs / 100 * 1.184 * cfg.cilindrada_litros * l.c[RPM] / 120;
  double volume = cfg.cilindrada_litros / 1000 * l.c[RPM] / 120;
  return volume * cfg.eficiencia_volumetrica * l.c[MAP_] * 1000 / (287.05 * (l.c[T_AR] + 273.15)) * 1000;
}

double litros_por_hora(const Leitura &l, const Config &cfg) {
  if (isnan(l.c[RPM])) return NAN;
  if (l.c[RPM] == 0) return 0;
  if (!isnan(l.taxa)) return l.taxa * cfg.fator_calibracao;
  if (em_corte(l)) return 0;
  double ar = fluxo_ar(l, cfg);
  if (isnan(ar)) return NAN;
  double afr = cfg.combustivel == "etanol" ? 8.4 : 13.2, densidade = cfg.combustivel == "etanol" ? 809 : 745;
  if (!isnan(l.etanol)) {
    double e = std::min(100.0, std::max(0.0, l.etanol)) / 100, me = 789 * e, mg = 740 * (1 - e);
    densidade = me + mg;
    afr = (9.0 * me + 14.7 * mg) / densidade;
  }
  double lam = isnan(l.lambda) || l.lambda == 0 ? 1 : std::min(1.5, std::max(0.6, l.lambda));
  return ar / (afr * lam) / densidade * 3600 * cfg.fator_calibracao;
}

int nota(double km, int freadas, int aceleracoes) {
  return std::max(0, (int)lround(100 - 8.0 * (freadas + aceleracoes) / std::max(km, 1.0) * 10));
}

// ---------------------------------------------------------------- tradução
static int hexa(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

Bytes montar_resposta(const std::string &texto, bool id29) {
  const size_t cab = id29 ? 8 : 3;
  Bytes msg;
  size_t total = 0;
  int proximo = -1;  // número esperado do próximo pedaço
  size_t i = 0;
  while (i < texto.size()) {
    std::string h;
    bool limpa = true;
    for (; i < texto.size() && texto[i] != '\r' && texto[i] != '\n'; i++) {
      char c = texto[i];
      if (c == ' ' || c == '>' || c == 0) continue;
      if (hexa(c) < 0) limpa = false;
      h += c;
    }
    i++;
    if (!limpa || h.size() < cab + 4 || (h.size() - cab) % 2) continue;  // SEARCHING..., NO DATA, erros
    // central do motor: 7E8 no formato curto, final 10 no longo
    if (id29 ? h.compare(6, 2, "10") != 0 : h.compare(0, 3, "7E8") != 0) continue;
    Bytes b;
    for (size_t k = cab; k < h.size(); k += 2) b.push_back(hexa(h[k]) * 16 + hexa(h[k + 1]));
    int tipo = b[0] >> 4;
    if (tipo == 0) {
      size_t n = b[0] & 15;
      if (n + 1 > b.size() || n < 1) continue;
      if (n >= 3 && b[1] == 0x7F && b[3] == 0x78) continue;  // "aguarde": a resposta vem depois
      return Bytes(b.begin() + 1, b.begin() + 1 + n);
    }
    if (tipo == 1 && b.size() >= 8) {
      total = (b[0] & 15) * 256 + b[1];
      msg.assign(b.begin() + 2, b.end());
      proximo = 1;
    } else if (tipo == 2 && proximo >= 0) {
      if ((b[0] & 15) != proximo) return Bytes();  // pedaço perdido: melhor descartar do que inventar
      proximo = (proximo + 1) % 16;
      msg.insert(msg.end(), b.begin() + 1, b.end());
    }
    if (total && msg.size() >= total) { msg.resize(total); return msg; }
  }
  return Bytes();
}

double decodificar(uint8_t pid, const uint8_t *d, size_t n) {
  auto precisa = [&](size_t k) { return n >= k; };
  if (!precisa(1)) return NAN;
  const double a = d[0], ab = n >= 2 ? d[0] * 256.0 + d[1] : NAN, cd = n >= 4 ? d[2] * 256.0 + d[3] : NAN;
  const double pct = a * 100 / 255, centro = (a - 128) * 100 / 128;
  if (pid >= 0x14 && pid <= 0x1B) return a / 200;
  if (pid >= 0x24 && pid <= 0x2B) return cd * 8 / 65535;
  if (pid == 0x34) return cd / 32768;  // a central do Up manda aqui o lambda medido
  if (pid >= 0x35 && pid <= 0x3B) return cd / 256 - 128;
  if (pid >= 0x3C && pid <= 0x3F) return ab / 10 - 40;
  switch (pid) {
    case 0x03: return a == 1 || a == 2 || a == 4 || a == 8 || a == 16 ? a : NAN;
    case 0x05: case 0x0F: case 0x46: case 0x5C: return a - 40;
    case 0x06: case 0x07: case 0x08: case 0x09: case 0x2D: case 0x55: case 0x56: return centro;
    case 0x0A: return a * 3;
    case 0x0B: case 0x0D: case 0x30: case 0x33: case 0x51: return a;
    case 0x0C: return ab / 4;
    case 0x0E: return (a - 128) / 2;
    case 0x10: return ab / 100;
    case 0x04: case 0x11: case 0x2C: case 0x2E: case 0x2F: case 0x45: case 0x47: case 0x48: case 0x49:
    case 0x4A: case 0x4B: case 0x4C: case 0x52: case 0x5A: return pct;
    case 0x1F: case 0x4E: return ab / 60;
    case 0x21: case 0x31: case 0x4D: case 0x63: return ab;
    case 0x22: return ab * 0.079;
    case 0x23: return ab / 10;
    case 0x32: return n < 2 ? NAN : (int16_t)(d[0] << 8 | d[1]) / 4.0;
    case 0x42: return ab / 1000;
    case 0x43: return ab * 100 / 255;
    case 0x44: return ab / 32768;
    case 0x53: return ab / 200;
    case 0x54: return ab - 32767;
    case 0x59: return ab * 10;
    case 0x5D: return (ab - 26880) / 128;
    case 0x5E: return ab * 0.05;
    case 0x61: case 0x62: return a - 125;
    case 0xA6: return n < 4 ? NAN : (d[0] * 16777216.0 + d[1] * 65536.0 + cd) / 10;
  }
  return NAN;
}

std::string texto_sensor(uint8_t id, double v) {
  if (id == 0x03) switch ((int)v) {
    case 1: return "Motor frio, sem usar a sonda";
    case 2: return "Normal, corrigindo pela sonda";
    case 4: return "Carga alta ou corte no freio-motor";
    case 8: return "Falha no sistema, sem usar a sonda";
    default: return "Usando a sonda, mas com falha";
  }
  if (id == 0x51) switch ((int)v) {
    case 0: return "Não informado";
    case 1: return "Gasolina";
    case 3: return "Etanol";
    case 4: return "Diesel";
    default: return "Código " + std::to_string((int)v);
  }
  return "";
}

std::string codigo_falha(uint8_t a, uint8_t b) {
  char s[8];
  snprintf(s, sizeof s, "%c%d%X%02X", "PCBU"[a >> 6], a >> 4 & 3, a & 15, b);
  return s;
}

std::string descricao_falha(const std::string &c) {
  static const char *const LISTA[][2] = {
      {"P0087", "Pressão de combustível baixa"}, {"P0101", "Fluxo de ar (MAF) fora do esperado"},
      {"P0106", "Pressão do coletor fora do esperado"}, {"P0113", "Temperatura do ar, sinal alto"},
      {"P0117", "Temperatura da água, sinal baixo"}, {"P0118", "Temperatura da água, sinal alto"},
      {"P0128", "Motor abaixo da temperatura normal (termostato)"}, {"P0130", "Sonda lambda, banco 1 sensor 1"},
      {"P0133", "Sonda lambda 1 com resposta lenta"}, {"P0135", "Aquecedor da sonda lambda 1"},
      {"P0136", "Sonda lambda, banco 1 sensor 2"}, {"P0141", "Aquecedor da sonda lambda 2"},
      {"P0171", "Mistura pobre"}, {"P0172", "Mistura rica"}, {"P0234", "Pressão do turbo alta demais"},
      {"P0299", "Pressão do turbo baixa"}, {"P0300", "Falhas de combustão em vários cilindros"},
      {"P0301", "Falha de combustão no cilindro 1"}, {"P0302", "Falha de combustão no cilindro 2"},
      {"P0303", "Falha de combustão no cilindro 3"}, {"P0325", "Sensor de detonação"},
      {"P0335", "Sensor de rotação do motor"}, {"P0340", "Sensor do comando de válvulas"},
      {"P0420", "Catalisador com eficiência baixa"}, {"P0441", "Fluxo da purga do cânister"},
      {"P0442", "Vazamento pequeno de vapor do tanque"}, {"P0455", "Vazamento grande de vapor do tanque"},
      {"P0500", "Sensor de velocidade"}, {"P0562", "Tensão da bateria baixa"}, {"P0563", "Tensão da bateria alta"}};
  for (auto &x : LISTA) if (c == x[0]) return x[1];
  if (c[0] == 'C') return "Chassi (freios, direção ou suspensão)";
  if (c[0] == 'B') return "Carroceria e conforto";
  if (c[0] == 'U') return "Comunicação entre as centrais";
  if (c[1] == '1' || c[1] == '3') return "Código próprio da Volkswagen, consulte um mecânico";
  switch (c[2]) {
    case '0': case '1': case '2': return "Combustível, ar ou turbo";
    case '3': return "Ignição ou falha de combustão";
    case '4': return "Controle de emissões";
    case '5': return "Velocidade, marcha lenta ou elétrica";
    case '6': return "Central eletrônica";
    case '7': case '8': case '9': return "Câmbio";
  }
  return "Sem descrição";
}

// ---------------------------------------------------------------- leitor
bool LeitorOBD::pedir(const char *cmd, Bytes &dados, int limite_ms) {
  std::string r;
  dados.clear();
  if (!canal.comando(cmd, r, limite_ms)) { canal.fechar(); pronto = false; sit = "adaptador"; return false; }
  Bytes b = montar_resposta(r, id29);
  const size_t eco = strlen(cmd) / 2;  // modo + 40 e, se houver, o código repetido
  if (b.size() < eco || b[0] != (hexa(cmd[0]) * 16 + hexa(cmd[1])) + 0x40) return false;
  if (eco > 1 && b[1] != hexa(cmd[2]) * 16 + hexa(cmd[3])) return false;
  dados.assign(b.begin() + eco, b.end());
  return true;
}

bool LeitorOBD::preparar() {
  if (!canal.abrir()) { sit = "adaptador"; pronto = false; return false; }
  std::string r;
  if (canal.novo()) {
    pronto = false;
    for (const char *c : {"ATZ", "ATE0", "ATL0", "ATS0", "ATH1", "ATSP0"})
      if (!canal.comando(c, r, 4000)) { canal.fechar(); sit = "adaptador"; return false; }
  }
  if (pronto) return true;
  // a primeira pergunta faz o adaptador procurar o protocolo; pode demorar
  if (!canal.comando("0100", r, 15000)) { canal.fechar(); sit = "adaptador"; return false; }
  sit = "carro";
  std::string p;
  if (!canal.comando("ATDPN", p, 3000)) { canal.fechar(); sit = "adaptador"; return false; }
  p.erase(std::remove_if(p.begin(), p.end(), [](char c) { return hexa(c) < 0; }), p.end());
  const char n = p.empty() ? '0' : p.back();
  if (n < '6' || n > '9') return false;  // os carros a partir de 2010 no Brasil usam CAN
  id29 = n == '7' || n == '9';
  if (montar_resposta(r, id29).size() < 6) return false;
  inf = Info();
  inf.protocolo = std::string("ISO 15765-4 (CAN ") + (id29 ? "29" : "11") + "/" + (n < '8' ? "500" : "250") + ")";
  descobrir();
  if (pids.empty()) return false;
  pronto = true;
  sit = "";
  return true;
}

static bool conhecido(uint8_t id) {
  for (auto &s : SENSORES) if (s.id == id) return id < 0xE0;
  return false;
}
static const char *nome_mid(uint8_t mid) {
  for (auto &m : MONITORES) if (m.mid == mid) return m.nome;
  return nullptr;
}

void LeitorOBD::descobrir() {
  auto lista = [&](const char *modo) {  // cada resposta lista 32 códigos; o último bit diz se há mais
    std::set<uint8_t> s;
    for (int base = 0; base <= 0xE0; base += 0x20) {
      char cmd[8];
      snprintf(cmd, sizeof cmd, "%s%02X", modo, base);
      Bytes d;
      if (!pedir(cmd, d) || d.size() < 4) break;
      for (int i = 0; i < 32; i++) if (d[i / 8] >> (7 - i % 8) & 1) s.insert(base + i + 1);
      if (!(d[3] & 1)) break;
    }
    return s;
  };
  pids = lista("01");
  static const std::set<uint8_t> CENTRAL = {0x04, 0x05, 0x0B, 0x0C, 0x0D, 0x0F, 0x10, 0x11, 0x5E, 0x43, 0x44, 0x03, 0x52};
  static const std::set<uint8_t> IGNORAR = {0x01, 0x02, 0x13, 0x1C, 0x1D, 0x41};
  std::vector<uint8_t> sensores;
  for (uint8_t p : pids) {
    char s[8];
    snprintf(s, sizeof s, "01%02X", p);
    inf.pids.push_back(s);
    if (p % 0x20 == 0 || CENTRAL.count(p) || IGNORAR.count(p)) continue;
    if (conhecido(p)) sensores.push_back(p);
    else inf.nao_decodificados.push_back(s);
  }
  std::vector<std::pair<Tipo, uint8_t>> resto = {{STATUS, 0}, {PENDENTES, 0}, {VIN, 0}, {CALIBRACAO, 0}};
  for (uint8_t m : lista("06")) if (nome_mid(m)) resto.push_back({TESTE, m});
  // intercala: a cada 4 sensores, um item lento de diagnóstico
  fila.clear();
  size_t r = 0;
  const size_t voltas = std::max<size_t>(1, (resto.size() * 4 + sensores.size()) / std::max<size_t>(1, sensores.size()));
  for (size_t i = 0; i < sensores.size() * voltas; i++) {
    fila.push_back({SENSOR, sensores[i % sensores.size()]});
    if (i % 4 == 3 && r < resto.size()) fila.push_back(resto[r++]);
  }
  while (r < resto.size()) fila.push_back(resto[r++]);
  posicao = 0;
  ciclo = 0;
}

double LeitorOBD::sensor(uint8_t pid) {
  if (!pronto || !pids.count(pid)) return NAN;
  char cmd[8];
  snprintf(cmd, sizeof cmd, "01%02X", pid);
  Bytes d;
  return pedir(cmd, d) ? decodificar(pid, d.data(), d.size()) : NAN;
}

bool LeitorOBD::ler(Leitura &l) {
  l = Leitura();
  frescos.clear();
  if (!preparar()) return false;
  l.c[RPM] = sensor(0x0C);
  if (isnan(l.c[RPM])) { if (pronto) sit = "carro"; return false; }
  sit = "";
  l.c[VEL] = sensor(0x0D);
  l.c[MAP_] = sensor(0x0B);
  l.c[CARGA] = sensor(0x04);
  l.c[ACEL] = sensor(0x11);
  l.c[MAF] = sensor(0x10);
  l.taxa = sensor(0x5E);
  l.carga_abs = sensor(0x43);
  l.lambda = sensor(0x44);
  const double m = sensor(0x03);
  l.mistura = isnan(m) ? 0 : (int)m;
  if (!isnan(l.carga_abs)) frescos.push_back({0x43, l.carga_abs});
  if (!isnan(l.lambda)) frescos.push_back({0x44, l.lambda});
  if (!isnan(m)) frescos.push_back({0x03, m});
  if (!isnan(l.taxa)) frescos.push_back({0x5E, l.taxa});
  if (ciclo++ % 5 == 0) {  // temperatura e bateria mudam devagar
    lentos = Leitura();
    lentos.c[T_MOTOR] = sensor(0x05);
    lentos.c[T_AR] = sensor(0x0F);
    lentos.etanol = sensor(0x52);
    std::string r;
    if (pronto && canal.comando("ATRV", r, 3000)) {
      const double v = atof(r.c_str());
      if (v > 5 && v < 20) lentos.c[BATERIA] = v;
    }
    if (!isnan(lentos.etanol)) frescos.push_back({0x52, lentos.etanol});
  }
  l.c[T_MOTOR] = lentos.c[T_MOTOR];
  l.c[T_AR] = lentos.c[T_AR];
  l.c[BATERIA] = lentos.c[BATERIA];
  l.etanol = lentos.etanol;
  return pronto;
}

Lidos LeitorOBD::extras(double limite) {
  Lidos lidos = frescos;
  for (size_t k = 0; k < fila.size() && pronto; k++) {
    auto item = fila[posicao];
    posicao = (posicao + 1) % fila.size();
    if (item.first == SENSOR) {
      const double v = sensor(item.second);
      if (!isnan(v)) lidos.push_back({item.second, v});
    } else {
      diagnostico(item.first, item.second);
    }
    if (agora() >= limite) break;
  }
  return lidos;
}

static std::vector<std::string> ler_codigos(const Bytes &d) {
  std::vector<std::string> v;
  for (size_t i = 1; i + 1 < d.size(); i += 2) if (d[i] || d[i + 1]) v.push_back(codigo_falha(d[i], d[i + 1]));
  return v;
}

bool LeitorOBD::falhas(std::vector<std::string> &saida) {
  Bytes d;
  if (!pronto || !pedir("03", d) || d.empty()) return false;
  saida = ler_codigos(d);
  return true;
}

struct Escala { uint8_t id; double k; const char *un; double soma; };
static const Escala ESCALAS[] = {  // norma SAE J1979; acima de 0x80 o valor tem sinal
    {0x01, 1, "count", 0}, {0x02, .1, "count", 0}, {0x03, .01, "count", 0}, {0x04, .001, "count", 0},
    {0x05, .0000305, "count", 0}, {0x06, .000305, "count", 0}, {0x07, .25, "rpm", 0}, {0x08, .01, "km/h", 0},
    {0x09, 1, "km/h", 0}, {0x0A, .122, "mV", 0}, {0x0B, .001, "V", 0}, {0x0C, .01, "V", 0}, {0x0D, .00390625, "mA", 0},
    {0x0E, .001, "A", 0}, {0x0F, .01, "A", 0}, {0x10, 1, "ms", 0}, {0x11, 100, "ms", 0}, {0x12, 1, "s", 0},
    {0x13, 1, "mΩ", 0}, {0x14, 1, "Ω", 0}, {0x15, 1, "kΩ", 0}, {0x16, .1, "°C", -40}, {0x17, .01, "kPa", 0},
    {0x18, .0117, "kPa", 0}, {0x19, .079, "kPa", 0}, {0x1A, 1, "kPa", 0}, {0x1B, 10, "kPa", 0}, {0x1C, .01, "°", 0},
    {0x1D, .5, "°", 0}, {0x1E, .0000305, "λ", 0}, {0x20, .00390625, "", 0}, {0x24, 1, "count", 0}, {0x25, 1, "km", 0},
    {0x27, .01, "g/s", 0}, {0x2F, .01, "%", 0}, {0x34, 1, "min", 0}, {0x81, 1, "count", 0}, {0x82, .1, "count", 0},
    {0x83, .01, "count", 0}, {0x84, .001, "count", 0}, {0x85, .0000305, "count", 0}, {0x86, .000305, "count", 0},
    {0x8A, .122, "mV", 0}, {0x8B, .001, "V", 0}, {0x8C, .01, "V", 0}, {0x90, 1, "ms", 0}, {0x96, .1, "°C", 0},
    {0x99, .1, "kPa", 0}, {0x9C, .01, "°", 0}, {0x9D, .5, "°", 0}, {0xAF, .01, "%", 0}};

void LeitorOBD::diagnostico(Tipo t, uint8_t mid) {
  Bytes d;
  if (t == STATUS) {
    if (!pedir("0101", d) || d.size() < 4) return;
    inf.luz = d[0] >> 7;
    inf.n_falhas = d[0] & 127;
    inf.prontidao.clear();
    static const char *const B[] = {"Falha de combustão", "Sistema de combustível", "Componentes elétricos"};
    static const char *const C[] = {"Catalisador", "Catalisador aquecido", "Vapores do tanque", "Ar secundário", nullptr,
                                    "Sondas lambda", "Aquecedor das sondas", "EGR / comando variável"};
    for (int i = 0; i < 3; i++) if (d[1] >> i & 1) inf.prontidao.push_back({B[i], !(d[1] >> (i + 4) & 1)});
    for (int i = 0; i < 8; i++) if (C[i] && d[2] >> i & 1) inf.prontidao.push_back({C[i], !(d[3] >> i & 1)});
  } else if (t == PENDENTES) {
    if (!pedir("07", d) || d.empty()) return;
    inf.pendentes = ler_codigos(d);
    inf.tem_pendentes = true;
  } else if (t == VIN || t == CALIBRACAO) {
    std::string &alvo = t == VIN ? inf.vin : inf.calibracao;
    if (!alvo.empty() || !pedir(t == VIN ? "0902" : "0904", d)) return;
    for (size_t i = 1; i < d.size(); i++) if (d[i] > 32 && d[i] < 127) alvo += (char)d[i];
  } else if (t == TESTE) {
    char cmd[8];
    snprintf(cmd, sizeof cmd, "06%02X", mid);
    if (!pedir(cmd, d)) return;
    // cada teste: número, escala, valor, mínimo, máximo; o código do monitor se repete entre eles
    for (size_t i = 0; i + 8 <= d.size(); i += 9) {
      const uint8_t tid = d[i], esc = d[i + 1];
      Escala e = {esc, 1, "", 0};
      for (auto &x : ESCALAS) if (x.id == esc) e = x;
      double v[3];
      for (int k = 0; k < 3; k++) {
        const uint16_t u = d[i + 2 + 2 * k] << 8 | d[i + 3 + 2 * k];
        v[k] = (esc & 0x80 ? (double)(int16_t)u : (double)u) * e.k + e.soma;
      }
      char nome[24];
      snprintf(nome, sizeof nome, "teste %02X", tid);
      inf.testes[mid << 8 | tid] = {std::string(nome_mid(mid)) + ", " + (tid == 0x0B ? "média dos últimos 10 ciclos"
                                    : tid == 0x0C ? "último ciclo ou atual" : nome),
                                    e.un, v[0], v[1], v[2], v[0] >= v[1] && v[0] <= v[2]};
    }
  }
}

// ---------------------------------------------------------------- demonstração
bool CanalDemo::comando(const std::string &cmd, std::string &resp, int) {
  const double t = relogio() - t0;
  auto quadro = [&](const std::string &h) { char s[8]; snprintf(s, sizeof s, "7E8%02X", (int)h.size() / 2); resp = s + h + "\r\r"; };
  auto hx = [](double v, int bytes) { char s[12]; snprintf(s, sizeof s, "%0*lX", bytes * 2, lround(std::max(0.0, v))); return std::string(s); };
  resp = "NO DATA\r\r";
  if (cmd == "ATRV") { resp = "14.1V\r\r"; return true; }
  if (cmd == "ATDPN") { resp = "A6\r\r"; return true; }
  if (cmd[0] == 'A') { resp = "OK\r\r"; return true; }
  if (cmd == "03") { quadro(t > 120 ? "43010130" : "4300"); return true; }
  if (cmd == "07") { quadro("4700"); return true; }
  if (cmd.substr(0, 2) != "01") return true;
  // ciclo de 100 s: arranca, cruza a 72 km/h, freia no motor e para
  const double c = fmod(t, 100), v = c < 24 ? c * 3 : c < 60 ? 72 + 3 * sin(c) : c < 82 ? std::max(0.0, 72 - (c - 60) * 3.4) : 0;
  const bool corte = c >= 60 && v > 12, acel = c < 24;
  static const double MARCHA[] = {120, 66, 43, 32.5, 27};
  const int m = v < 18 ? 0 : v < 32 ? 1 : v < 48 ? 2 : v < 64 ? 3 : 4;
  const double rpm = std::max(850.0, v * MARCHA[m]), map = corte ? 24 : acel ? 128 : v > 5 ? 62 : 36;
  const double agua = std::min(91.0, 40 + t / 3), carga = corte ? 10 : acel ? 85 : v > 5 ? 38 : 20;
  static const std::set<int> TEM = {1, 3, 4, 5, 6, 7, 0xB, 0xC, 0xD, 0xE, 0xF, 0x11, 0x15, 0x1F, 0x23, 0x2E, 0x2F, 0x33, 0x34,
                                    0x3C, 0x42, 0x43, 0x44, 0x46, 0x49, 0x52, 0x20, 0x40};
  const int pid = strtol(cmd.c_str() + 2, nullptr, 16);
  std::string d;
  if (pid % 32 == 0) {
    uint32_t b = 0;
    for (int p : TEM) if (p > pid && p <= pid + 32) b |= 1u << (32 - (p - pid));
    if (pid <= 0x40) d = hx(b, 4);
  } else switch (pid) {
    case 0x01: d = t > 120 ? "81076100" : "00076100"; break;
    case 0x03: d = agua < 60 ? "0100" : corte || acel ? "0400" : "0200"; break;
    case 0x04: d = hx(carga * 2.55, 1); break;
    case 0x05: d = hx(agua + 40, 1); break;
    case 0x06: d = hx(128 + 4 * sin(t), 1); break;
    case 0x07: d = "82"; break;
    case 0x0B: d = hx(map, 1); break;
    case 0x0C: d = hx(rpm * 4, 2); break;
    case 0x0D: d = hx(v, 1); break;
    case 0x0E: d = hx(128 + 2 * (acel ? 8 : 24), 1); break;
    case 0x0F: d = hx(36 + 40, 1); break;
    case 0x11: d = hx(acel ? 110 : corte ? 30 : 48, 1); break;
    case 0x15: d = hx(corte ? 10 : 130, 1) + "FF"; break;
    case 0x1F: d = hx(t, 2); break;
    case 0x23: d = hx(acel ? 1500 : 760, 2); break;
    case 0x2E: d = hx(agua < 60 ? 0 : 50, 1); break;
    case 0x2F: d = hx(158 - t / 300, 1); break;
    case 0x33: d = "5F"; break;
    case 0x34: d = "7FF0" + hx(32768 + 300 * sin(t), 2); break;
    case 0x3C: d = hx((420 + carga * 3 + 40) * 10, 2); break;
    case 0x42: d = hx(14000, 2); break;
    case 0x43: d = hx((corte ? 8 : map * .9) * 2.55, 2); break;
    case 0x44: d = "8000"; break;
    case 0x46: d = hx(29 + 40, 1); break;
    case 0x49: d = hx(acel ? 120 : corte ? 37 : 60, 1); break;
    case 0x52: d = hx(27 * 2.55, 1); break;
  }
  if (!d.empty()) quadro("41" + hx(pid, 1) + d);
  return true;
}
