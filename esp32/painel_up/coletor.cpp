// Separa as leituras em viagens e guarda na memória da placa.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include "nucleo.h"

static const double FIM_VIAGEM_S = 60, GRAVAR_S = 10, EXTRA_S = 30;
static const uint64_t RESERVA = 512 * 1024;  // abaixo disso, apaga o detalhe da viagem mais antiga
const double ESCALA[N_CAMPOS] = {1, 10, 10, 10, 10, 100, 100, 1000, 50, 100};

static int16_t compactar(double v, double k) {
  return isnan(v) ? INT16_MIN : (int16_t)std::min(32767.0, std::max(-32767.0, (double)lround(v * k)));
}
static double abrir_valor(int16_t v, double k) { return v == INT16_MIN ? NAN : v / k; }

static std::vector<Viagem> ler_viagens(const std::string &pasta) {
  std::vector<Viagem> v;
  if (FILE *f = fopen((pasta + "/viagens.dat").c_str(), "rb")) {
    Viagem x;
    while (fread(&x, sizeof x, 1, f) == 1) v.push_back(x);
    fclose(f);
  }
  return v;
}

double Coletor::ultima_hora(const std::string &pasta) {
  double t = 0;
  for (auto &v : ler_viagens(pasta)) t = std::max(t, v.fim);
  return t;
}

Coletor::Coletor(const std::string &p, const Config &c, double agora, Livre l) : cfg(c), pasta(p), livre(l), t_boot(agora) {
  mkdir(pasta.c_str(), 0777);
  viagens = ler_viagens(pasta);
  pend_amostras.reserve(200);
  pend_extras.reserve(500);
  if (FILE *f = fopen((pasta + "/falhas.txt").c_str(), "r")) {
    char cod[16];
    double a, b;
    int at;
    while (fscanf(f, "%15s %lf %lf %d", cod, &a, &b, &at) == 4) falhas.push_back({cod, a, b, at != 0});
    fclose(f);
  }
}

std::string Coletor::arquivo(int id, const char *ext) const { return pasta + "/" + std::to_string(id) + "." + ext; }

void Coletor::anotar(double ts, uint8_t id, double v) {
  if (isnan(v)) return;
  auto it = sensores.find(id);
  if (it == sensores.end()) sensores[id] = {ts, v, v, v};
  else it->second = {ts, v, std::min(it->second.min, v), std::max(it->second.max, v)};
}

void Coletor::processar(double ts, const Leitura *l) {
  std::lock_guard<std::recursive_mutex> g(trava);
  tem_leitura = l != nullptr;
  if (l) {
    leitura = *l;
    leitura.c[LPH] = litros_por_hora(leitura, cfg);
    ts_leitura = ts;
  }
  if (viagem && ts - ultimo_ligado > FIM_VIAGEM_S) { gravar(ts, true); viagem = 0; }
  if (!l || !(leitura.c[RPM] >= 400)) { tem_anterior = false; return; }
  if (!viagem) {
    abrir_espaco();
    ts_espaco = ts;
    Viagem v;
    memset(&v, 0, sizeof v);
    v.inicio = v.fim = ts;
    viagens.push_back(v);
    viagem = viagens.size();
    sensores.clear();
    extra_gravado.clear();
    vivas.limpar();
    extras_vivos.limpar();
    tem_anterior = false;
  }
  ultimo_ligado = ts;
  acumular(ts, leitura);
  Amostra a;
  Viva w;
  a.t = lround((ts - viagens[viagem - 1].inicio) * 10);
  w.ts = ts;
  for (int i = 0; i < N_CAMPOS; i++) {
    a.c[i] = compactar(leitura.c[i], ESCALA[i]);
    w.c[i] = leitura.c[i];
    anotar(ts, 0xE0 + i, leitura.c[i]);
  }
  pend_amostras.push_back(a);
  vivas.por(w);
  anterior = leitura;
  ts_anterior = ts;
  tem_anterior = true;
  gravar(ts);
}

void Coletor::acumular(double ts, const Leitura &l) {
  Viagem &v = viagens[viagem - 1];
  v.fim = ts;
  int novo = 0;
  if (tem_anterior) {
    const double dt = ts - ts_anterior, v0 = anterior.c[VEL], v1 = l.c[VEL];
    if (dt > 0 && dt <= 5 && !isnan(v0) && !isnan(v1)) {
      const double km = (v0 + v1) / 2 * dt / 3600;
      v.km += km;
      if (!isnan(anterior.c[LPH]) && !isnan(l.c[LPH])) {
        v.litros += (anterior.c[LPH] + l.c[LPH]) / 2 * dt / 3600;
        v.km_medidos += km;  // km/L só considera trechos com consumo conhecido
      }
      if (v1 == 0) v.parado_s += dt;
      const double taxa = (v1 - v0) / dt;
      novo = taxa <= -12 ? -1 : taxa >= 10 ? 1 : 0;
      if (novo != brusco) { v.freadas += novo < 0; v.aceleracoes += novo > 0; }  // conta só o começo do evento
    }
  }
  brusco = novo;
}

void Coletor::guardar_extra(double ts, uint8_t id, double v) {
  anotar(ts, id, v);
  if (!texto_sensor(id, v).empty()) return;
  extras_vivos.por({ts, (float)v, id});
  auto it = extra_gravado.find(id);
  if (it != extra_gravado.end() && ts - it->second < EXTRA_S) return;
  extra_gravado[id] = ts;
  Extra e;
  e.t = lround((ts - viagens[viagem - 1].inicio) * 10);
  e.id = id;
  e.v = v;
  pend_extras.push_back(e);
}

void Coletor::registrar_extras(double ts, const Lidos &lidos, const Info &i) {
  std::lock_guard<std::recursive_mutex> g(trava);
  info = i;
  if (!viagem) return;
  bool torque = false, baro = sensores.count(0xF1);
  for (auto &x : lidos) {
    guardar_extra(ts, x.first, x.second);
    torque |= x.first == 0x62;
    baro |= x.first == 0x33;
  }
  auto atual = [&](uint8_t id) { auto it = sensores.find(id); return it == sensores.end() ? NAN : it->second.valor; };
  const double cv = atual(0x62) / 100 * atual(0x63) * atual(0xE0 + RPM) / 7023.5;
  if (torque && !isnan(cv)) guardar_extra(ts, 0xF0, std::max(0.0, cv));
  const double bar = (atual(0xE0 + MAP_) - atual(0x33)) / 100;  // acima da atmosférica; negativo é vácuo
  if (baro && !isnan(bar) && (sensores.count(0xF1) || bar > 0.05)) guardar_extra(ts, 0xF1, bar);
}

void Coletor::registrar_falhas(double ts, const std::vector<std::string> &lista) {
  std::lock_guard<std::recursive_mutex> g(trava);
  bool mudou = false;
  for (auto &f : falhas) {
    const bool tem = std::find(lista.begin(), lista.end(), f.codigo) != lista.end();
    mudou |= tem != f.ativa;
    f.ativa = tem;
    if (tem) f.ultima = ts;
  }
  for (auto &c : lista)
    if (std::none_of(falhas.begin(), falhas.end(), [&](const Falha &f) { return f.codigo == c; })) {
      falhas.push_back({c, ts, ts, true});
      mudou = true;
    }
  if (mudou || (!lista.empty() && ts - ts_falhas > 600)) { salvar_falhas(); ts_falhas = ts; }
}

void Coletor::salvar_falhas() {
  const std::string tmp = pasta + "/falhas.tmp", fim = pasta + "/falhas.txt";
  FILE *f = fopen(tmp.c_str(), "w");
  if (!f) return;
  for (auto &x : falhas) fprintf(f, "%s %.0f %.0f %d\n", x.codigo.c_str(), x.primeira, x.ultima, x.ativa);
  if (fclose(f) == 0) rename(tmp.c_str(), fim.c_str());
}

void Coletor::salvar_viagem(int id) {
  const std::string nome = pasta + "/viagens.dat";
  FILE *f = fopen(nome.c_str(), "r+b");
  if (!f) f = fopen(nome.c_str(), "w+b");
  if (!f) return;
  fseek(f, (id - 1) * (long)sizeof(Viagem), SEEK_SET);
  fwrite(&viagens[id - 1], sizeof(Viagem), 1, f);
  fclose(f);
}

// Grava aos poucos: se a energia cair, perde no máximo 10 segundos.
void Coletor::gravar(double ts, bool forcar) {
  std::lock_guard<std::recursive_mutex> g(trava);
  if (!viagem || (!forcar && ts - ts_gravado < GRAVAR_S && ts >= ts_gravado)) return;
  ts_gravado = ts;
  auto anexar = [&](const char *ext, const void *p, size_t tam, size_t n) {
    if (!n) return;
    if (FILE *f = fopen(arquivo(viagem, ext).c_str(), "ab")) { fwrite(p, tam, n, f); fclose(f); }
  };
  anexar("amo", pend_amostras.data(), sizeof(Amostra), pend_amostras.size());
  anexar("ext", pend_extras.data(), sizeof(Extra), pend_extras.size());
  pend_amostras.clear();
  pend_extras.clear();
  salvar_viagem(viagem);
  if (ts - ts_espaco > 600 || ts < ts_espaco) { ts_espaco = ts; abrir_espaco(); }  // medir o espaço é lento
}

void Coletor::abrir_espaco() {
  for (int id = 1; id <= (int)viagens.size() && livre() < RESERVA; id++) {
    if (id == viagem || viagens[id - 1].sem_detalhe) continue;
    remove(arquivo(id, "amo").c_str());  // o resumo da viagem continua no histórico
    remove(arquivo(id, "ext").c_str());
    viagens[id - 1].sem_detalhe = 1;
    salvar_viagem(id);
  }
}

// A placa não tem relógio: até o celular informar a hora, conta a partir da última viagem.
void Coletor::acertar_hora(double delta) {
  std::lock_guard<std::recursive_mutex> g(trava);
  for (int id = 1; id <= (int)viagens.size(); id++) {
    Viagem &v = viagens[id - 1];
    if (v.hora_ok || v.inicio < t_boot) continue;
    v.inicio += delta;
    v.fim += delta;
    v.hora_ok = 1;
    salvar_viagem(id);
  }
  for (auto &f : falhas) {
    if (f.primeira >= t_boot) f.primeira += delta;
    if (f.ultima >= t_boot) f.ultima += delta;
  }
  if (!falhas.empty()) salvar_falhas();
  for (auto &s : sensores) s.second.ts += delta;
  for (auto &e : extra_gravado) e.second += delta;
  for (size_t i = 0; i < vivas.tamanho(); i++) vivas[i].ts += delta;
  for (size_t i = 0; i < extras_vivos.tamanho(); i++) extras_vivos[i].ts += delta;
  ts_leitura += delta;
  ts_anterior += delta;
  ultimo_ligado += delta;
  ts_gravado += delta;
  ts_espaco += delta;
  ts_falhas += delta;
  t_boot += delta;
}

// ---------------------------------------------------------------- consultas
struct Media {  // reduz a série para poucos pontos, com a média de cada grupo
  size_t grupo, n = 0;
  double ts = 0, sa = 0, sb = 0;
  int na = 0, nb = 0;
  std::vector<Ponto> &saida;
  Media(size_t total, size_t pontos, std::vector<Ponto> &s) : grupo(std::max<size_t>(1, (total + pontos - 1) / pontos)), saida(s) {}
  void por(double t, double a, double b) {
    if (!n) ts = t;
    if (!isnan(a)) { sa += a; na++; }
    if (!isnan(b)) { sb += b; nb++; }
    if (++n >= grupo) fechar();
  }
  void fechar() {
    if (n) saida.push_back({ts, na ? sa / na : NAN, nb ? sb / nb : NAN});
    n = na = nb = 0;
    sa = sb = 0;
  }
};

static size_t tamanho(const std::string &nome) {
  struct stat s;
  return stat(nome.c_str(), &s) == 0 ? s.st_size : 0;
}

std::vector<Ponto> Coletor::serie(int id, double desde, size_t pontos, int ca, int cb) {
  std::unique_lock<std::recursive_mutex> g(trava);
  std::vector<Ponto> v;
  if (id < 1 || id > (int)viagens.size()) return v;
  if (desde > 0) {  // viagem atual, últimos minutos: já está na memória
    if (id != viagem) return v;
    size_t i = 0;
    while (i < vivas.tamanho() && vivas[i].ts < desde) i++;
    Media m(vivas.tamanho() - i, pontos, v);
    for (; i < vivas.tamanho(); i++) m.por(vivas[i].ts, vivas[i].c[ca], vivas[i].c[cb]);
    m.fechar();
    return v;
  }
  if (id == viagem) gravar(ts_gravado, true);
  const double inicio = viagens[id - 1].inicio;
  const std::string nome = arquivo(id, "amo");
  g.unlock();
  if (FILE *f = fopen(nome.c_str(), "rb")) {
    Media m(tamanho(nome) / sizeof(Amostra), pontos, v);
    Amostra a;
    while (fread(&a, sizeof a, 1, f) == 1)
      m.por(inicio + a.t / 10.0, abrir_valor(a.c[ca], ESCALA[ca]), abrir_valor(a.c[cb], ESCALA[cb]));
    m.fechar();
    fclose(f);
  }
  return v;
}

std::vector<Ponto> Coletor::serie_extra(int id, double desde, size_t pontos, uint8_t sensor) {
  std::unique_lock<std::recursive_mutex> g(trava);
  std::vector<Ponto> todos, v;
  if (id < 1 || id > (int)viagens.size()) return v;
  if (desde > 0) {
    if (id != viagem) return v;
    for (size_t i = 0; i < extras_vivos.tamanho(); i++) {
      auto &e = extras_vivos[i];
      if (e.id == sensor && e.ts >= desde) todos.push_back({e.ts, e.v, NAN});
    }
  } else {
    if (id == viagem) gravar(ts_gravado, true);
    const double inicio = viagens[id - 1].inicio;
    g.unlock();
    if (FILE *f = fopen(arquivo(id, "ext").c_str(), "rb")) {
      Extra e;
      while (fread(&e, sizeof e, 1, f) == 1) if (e.id == sensor) todos.push_back({inicio + e.t / 10.0, e.v, NAN});
      fclose(f);
    }
  }
  Media m(todos.size(), pontos, v);
  for (auto &p : todos) m.por(p.ts, p.a, NAN);
  m.fechar();
  return v;
}

std::set<uint8_t> Coletor::sensores_da_viagem(int id) {
  std::set<uint8_t> s;
  { std::lock_guard<std::recursive_mutex> g(trava); if (id == viagem) gravar(ts_gravado, true); }
  if (FILE *f = fopen(arquivo(id, "amo").c_str(), "rb")) {
    Amostra a;
    while (fread(&a, sizeof a, 1, f) == 1)
      for (int i = 0; i < N_CAMPOS; i++) if (i != VEL && i != LPH && a.c[i] != INT16_MIN) s.insert(0xE0 + i);
    fclose(f);
  }
  if (FILE *f = fopen(arquivo(id, "ext").c_str(), "rb")) {
    Extra e;
    while (fread(&e, sizeof e, 1, f) == 1) s.insert(e.id);
    fclose(f);
  }
  return s;
}

double Coletor::autonomia(double agora) {
  std::lock_guard<std::recursive_mutex> g(trava);
  double km = 0, litros = 0, soma = 0;
  int n = 0;
  for (auto &v : viagens) if (v.inicio >= agora - 30 * 86400) { km += v.km_medidos; litros += v.litros; }
  for (size_t i = 0; viagem && i < extras_vivos.tamanho(); i++) {
    auto &e = extras_vivos[i];
    if (e.id == 0x2F && e.ts >= agora - 600) { soma += e.v; n++; }
  }
  return !n || litros <= 0 || km < 5 ? NAN : soma / n / 100 * cfg.tanque_litros * km / litros;
}

std::vector<std::pair<bool, std::string>> Coletor::alertas() {
  std::lock_guard<std::recursive_mutex> g(trava);
  std::vector<std::pair<bool, std::string>> s;
  if (!tem_leitura || !viagem || !(leitura.c[RPM] >= 400)) return s;
  char t[160];
  if (leitura.c[T_MOTOR] >= 110) {
    snprintf(t, sizeof t, "Motor muito quente: %.0f °C. Pare em local seguro e desligue o motor.", leitura.c[T_MOTOR]);
    s.push_back({true, t});
  }
  int n = 0;
  double maior = 0;
  for (size_t i = vivas.tamanho(); i-- > 0 && n < 60;)
    if (!isnan(vivas[i].c[BATERIA])) { n++; maior = std::max(maior, (double)vivas[i].c[BATERIA]); }
  if (n == 60 && maior < 12.4)
    s.push_back({false, "Tensão baixa com o motor ligado há 1 minuto. O alternador pode não estar carregando."});
  if (info.luz == 1) s.push_back({true, "A central está pedindo a luz da injeção acesa. Veja a aba Diagnóstico."});
  auto it = sensores.find(0x07);
  if (it != sensores.end() && fabs(it->second.valor) >= 20) {
    snprintf(t, sizeof t, "Correção de combustível alta (%+.0f%%). Vale mostrar a um mecânico.", it->second.valor);
    s.push_back({false, t});
  }
  return s;
}
