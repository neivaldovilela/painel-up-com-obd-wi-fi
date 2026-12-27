// Núcleo do painel: leitura OBD, contas, viagens e respostas da tela.
// Não depende do ESP32, então também compila no computador para os testes.
#pragma once
#include <math.h>
#include <stdint.h>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

struct Config {
  std::string obd_rede, obd_senha, obd_ip = "192.168.0.10";
  int obd_porta = 35000;
  std::string ap_senha = "painel-up-2018";
  std::string combustivel = "gasolina";
  double preco_litro = 6.0, tanque_litros = 50, fator_calibracao = 1.0;
  double cilindrada_litros = 0.999, eficiencia_volumetrica = 0.85;
  bool demo = false;
  bool senha_padrao() const { return ap_senha == Config().ap_senha; }
};

// ---------------------------------------------------------------- consumo
enum Campo { RPM, VEL, T_MOTOR, T_AR, MAP_, CARGA, ACEL, BATERIA, MAF, LPH, N_CAMPOS };
extern const char *const CAMPOS[N_CAMPOS];

struct Leitura {
  double c[N_CAMPOS];
  double carga_abs = NAN, lambda = NAN, etanol = NAN, taxa = NAN;
  int mistura = 0;  // bit do PID 03; 0 = não lido
  Leitura() { for (double &x : c) x = NAN; }
};
double litros_por_hora(const Leitura &l, const Config &cfg);
int nota(double km, int freadas, int aceleracoes);

// ---------------------------------------------------------------- leitura OBD
struct Canal {  // conexão com o adaptador
  virtual ~Canal() {}
  virtual bool abrir() = 0;  // true se já está ou ficou conectado
  virtual bool novo() = 0;   // true uma vez depois de cada conexão nova
  virtual void fechar() = 0;
  // manda um comando e devolve o texto até o '>'; false = conexão perdida
  virtual bool comando(const std::string &cmd, std::string &resp, int limite_ms) = 0;
};

typedef std::vector<uint8_t> Bytes;
Bytes montar_resposta(const std::string &texto, bool id29);  // junta os quadros CAN da central do motor
double decodificar(uint8_t pid, const uint8_t *d, size_t n);  // NAN se faltarem dados
std::string texto_sensor(uint8_t id, double v);               // "" se o sensor é numérico
std::string codigo_falha(uint8_t a, uint8_t b);
std::string descricao_falha(const std::string &codigo);

struct Teste { std::string nome, unidade; double valor, minimo, maximo; bool passou; };
struct Info {
  std::string protocolo, vin, calibracao;
  int luz = -1, n_falhas = -1;  // -1 = não lido
  bool tem_pendentes = false;
  std::vector<std::string> pendentes, pids, nao_decodificados;
  std::vector<std::pair<const char *, bool>> prontidao;
  std::map<int, Teste> testes;
};
typedef std::vector<std::pair<uint8_t, double>> Lidos;

// Só envia pedidos de leitura. O comando de apagar falhas (modo 04) não existe aqui.
class LeitorOBD {
 public:
  LeitorOBD(Canal &c, std::function<double()> relogio) : canal(c), agora(relogio) {}
  bool ler(Leitura &l);
  Lidos extras(double limite);
  bool falhas(std::vector<std::string> &saida);
  const Info &info() const { return inf; }
  const char *situacao() const { return sit; }

 private:
  enum Tipo { SENSOR, STATUS, PENDENTES, VIN, CALIBRACAO, TESTE };
  bool preparar();
  void descobrir();
  bool pedir(const char *cmd, Bytes &dados, int limite_ms = 3000);
  double sensor(uint8_t pid);
  void diagnostico(Tipo t, uint8_t mid);
  Canal &canal;
  std::function<double()> agora;
  Info inf;
  const char *sit = "adaptador";
  bool pronto = false, id29 = false;
  std::set<uint8_t> pids;
  std::vector<std::pair<Tipo, uint8_t>> fila;
  size_t posicao = 0;
  unsigned ciclo = 0;
  Leitura lentos;
  Lidos frescos;
};

class CanalDemo : public Canal {  // central de mentira, para testar a placa fora do carro
 public:
  bool abrir() override { return true; }
  bool novo() override { bool n = primeiro; primeiro = false; return n; }
  void fechar() override {}
  bool comando(const std::string &cmd, std::string &resp, int) override;
  explicit CanalDemo(std::function<double()> r) : relogio(r), t0(r()) {}

 private:
  std::function<double()> relogio;
  double t0;
  bool primeiro = true;
};

// ---------------------------------------------------------------- viagens
#pragma pack(push, 1)
struct Viagem {
  double inicio, fim, km, litros, km_medidos, parado_s;
  int32_t freadas, aceleracoes;
  uint8_t hora_ok, sem_detalhe, livre[6];
};
extern const double ESCALA[N_CAMPOS];  // quanto cada campo é multiplicado para caber em 16 bits
struct Amostra { uint32_t t; int16_t c[N_CAMPOS]; };  // t em décimos de segundo desde o início
struct Extra { uint32_t t; uint8_t id; float v; };
#pragma pack(pop)
static_assert(sizeof(Viagem) == 64 && sizeof(Amostra) == 24 && sizeof(Extra) == 9, "formato dos arquivos");

template <class T> class Anel {  // últimos N itens, em um bloco só de memória
 public:
  explicit Anel(size_t n) : v(n) {}
  void por(const T &x) { v[(ini + qtd) % v.size()] = x; if (qtd < v.size()) qtd++; else ini = (ini + 1) % v.size(); }
  size_t tamanho() const { return qtd; }
  T &operator[](size_t i) { return v[(ini + i) % v.size()]; }
  void limpar() { ini = qtd = 0; }

 private:
  std::vector<T> v;
  size_t ini = 0, qtd = 0;
};

struct Falha { std::string codigo; double primeira, ultima; bool ativa; };
struct Ponto { double ts, a, b; };

class Coletor {
 public:
  typedef std::function<uint64_t()> Livre;  // bytes livres para guardar viagens
  Coletor(const std::string &pasta, const Config &cfg, double relogio_inicial, Livre livre);
  void processar(double ts, const Leitura *l);
  void registrar_extras(double ts, const Lidos &lidos, const Info &info);
  void registrar_falhas(double ts, const std::vector<std::string> &lista);
  void gravar(double ts, bool forcar = false);
  void acertar_hora(double delta);  // o celular informou a hora certa
  static double ultima_hora(const std::string &pasta);

  struct Atual { double ts, valor, min, max; };
  std::recursive_mutex trava;
  const Config &cfg;
  std::vector<Viagem> viagens;
  int viagem = 0;  // número da viagem atual (1 = primeira); 0 = nenhuma
  bool tem_leitura = false;
  Leitura leitura;
  double ts_leitura = 0;
  std::map<uint8_t, Atual> sensores;
  std::vector<Falha> falhas;
  Info info;
  std::string arquivo(int id, const char *ext) const;
  std::vector<Ponto> serie(int id, double desde, size_t pontos, int ca, int cb);  // ca/cb: Campo
  std::vector<Ponto> serie_extra(int id, double desde, size_t pontos, uint8_t sensor);
  std::set<uint8_t> sensores_da_viagem(int id);
  double autonomia(double agora);
  std::vector<std::pair<bool, std::string>> alertas();  // (crítico, texto)

 private:
  struct Viva { double ts; float c[N_CAMPOS]; };
  struct ExtraVivo { double ts; float v; uint8_t id; };
  void anotar(double ts, uint8_t id, double v);
  void guardar_extra(double ts, uint8_t id, double v);
  void acumular(double ts, const Leitura &l);
  void salvar_viagem(int id);
  void salvar_falhas();
  void abrir_espaco();
  std::string pasta;
  Livre livre;
  double t_boot;
  bool tem_anterior = false;
  Leitura anterior;
  double ts_anterior = 0, ultimo_ligado = 0, ts_gravado = 0, ts_falhas = 0, ts_espaco = 0;
  int brusco = 0;
  std::map<uint8_t, double> extra_gravado;
  Anel<Viva> vivas{600};
  Anel<ExtraVivo> extras_vivos{9000};
  std::vector<Amostra> pend_amostras;
  std::vector<Extra> pend_extras;
};

// ---------------------------------------------------------------- respostas da tela
struct Saida {
  virtual ~Saida() {}
  virtual void inicio(int status, const char *tipo, const char *arquivo) = 0;
  virtual void escrever(const char *p, size_t n) = 0;
};
struct Plataforma {
  virtual ~Plataforma() {}
  virtual double agora() = 0;
  virtual bool hora_certa() = 0;
  virtual void acertar(double ts) = 0;
  virtual void salvar(const Config &c) = 0;  // grava e reinicia
  virtual std::string redes() = 0;           // JSON com as redes Wi-Fi por perto
  virtual const char *situacao() = 0;        // "", "configurar", "wifi", "adaptador", "carro"
};
typedef std::map<std::string, std::string> Campos;
Campos ler_campos(const std::string &consulta);
void responder(Coletor &col, Plataforma &pl, bool post, const std::string &caminho, const std::string &consulta,
               const std::string &corpo, Saida &s);
