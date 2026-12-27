// Painel do Up no ESP32-S3 (N16R8): conecta no adaptador OBD por Wi-Fi e mostra o painel no celular.
// Rede "Painel do Up", endereço http://10.0.0.1
#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_http_server.h>
#include <esp_timer.h>
#include "nucleo.h"
#include "pagina.h"

static const char *const REDE_PAINEL = "Painel do Up";
static const int BOTAO_BOOT = 0;

static Config cfg;
static Coletor *col;
static LeitorOBD *leitor;
static double desvio = 0;  // hora = tempo ligado + desvio
static volatile bool hora_ok = false;
static volatile uint32_t reiniciar_em = 0, pausa_wifi = 0;
static uint8_t canal_salvo = 0;

static double mono() { return esp_timer_get_time() / 1e6; }

// ---------------------------------------------------------------- ajustes na memória da placa
static void carregar() {
  Preferences p;
  p.begin("painel", false);
  cfg.obd_rede = p.getString("obd_rede", "").c_str();
  cfg.obd_senha = p.getString("obd_senha", "").c_str();
  cfg.obd_ip = p.getString("obd_ip", cfg.obd_ip.c_str()).c_str();
  cfg.obd_porta = p.getInt("obd_porta", cfg.obd_porta);
  cfg.ap_senha = p.getString("ap_senha", cfg.ap_senha.c_str()).c_str();
  cfg.combustivel = p.getString("combustivel", cfg.combustivel.c_str()).c_str();
  cfg.preco_litro = p.getDouble("preco", cfg.preco_litro);
  cfg.tanque_litros = p.getDouble("tanque", cfg.tanque_litros);
  cfg.fator_calibracao = p.getDouble("fator", cfg.fator_calibracao);
  cfg.demo = p.getBool("demo", false);
  canal_salvo = p.getUChar("canal", 0);
  p.end();
}

static void gravar_ajustes(const Config &c) {
  Preferences p;
  p.begin("painel", false);
  p.putString("obd_rede", c.obd_rede.c_str());
  p.putString("obd_senha", c.obd_senha.c_str());
  p.putString("obd_ip", c.obd_ip.c_str());
  p.putInt("obd_porta", c.obd_porta);
  p.putString("ap_senha", c.ap_senha.c_str());
  p.putString("combustivel", c.combustivel.c_str());
  p.putDouble("preco", c.preco_litro);
  p.putDouble("tanque", c.tanque_litros);
  p.putDouble("fator", c.fator_calibracao);
  p.putBool("demo", c.demo);
  p.end();
}

// ---------------------------------------------------------------- adaptador OBD
struct CanalWifi : Canal {
  WiFiClient cli;
  bool n = false;
  bool abrir() override {
    if (cli.connected()) return true;
    cli.stop();
    IPAddress ip;
    if (WiFi.status() != WL_CONNECTED || !ip.fromString(cfg.obd_ip.c_str()) || !cli.connect(ip, cfg.obd_porta, 3000)) return false;
    cli.setNoDelay(true);
    return n = true;
  }
  bool novo() override { bool x = n; n = false; return x; }
  void fechar() override { cli.stop(); }
  bool comando(const std::string &cmd, std::string &resp, int limite) override {
    resp.clear();
    while (cli.available()) cli.read();  // sobra de resposta antiga
    const std::string x = cmd + "\r";
    if (cli.write((const uint8_t *)x.data(), x.size()) != x.size()) return false;
    const uint32_t t0 = millis();
    while (millis() - t0 < (uint32_t)limite) {
      while (cli.available()) {
        const int c = cli.read();
        if (c == '>') return true;
        if (c > 0 && resp.size() < 4096) resp += (char)c;
      }
      if (!cli.connected()) return false;
      delay(2);
    }
    return false;
  }
};

static void tarefa_obd(void *) {
  double proxima_falha = 0;
  int erros = 0;
  while (true) {
    const double t0 = mono();
    Leitura l;
    const bool ok = leitor->ler(l);
    { std::lock_guard<std::recursive_mutex> g(col->trava); col->processar(mono() + desvio, ok ? &l : nullptr); }
    if (ok) {
      const Lidos x = leitor->extras(t0 + 0.9);
      { std::lock_guard<std::recursive_mutex> g(col->trava); col->registrar_extras(mono() + desvio, x, leitor->info()); }
      std::vector<std::string> f;
      if (t0 >= proxima_falha && leitor->falhas(f)) {
        std::lock_guard<std::recursive_mutex> g(col->trava);
        col->registrar_falhas(mono() + desvio, f);
        proxima_falha = t0 + 60;
      }
    }
    erros = ok ? 0 : erros + 1;
    // sem resposta do carro, espera mais para não gastar a bateria à toa
    const double espera = (erros > 1 && WiFi.status() == WL_CONNECTED ? 10 : 1) - (mono() - t0);
    delay(espera > 0.05 ? (uint32_t)(espera * 1000) : 50);
  }
}

// ---------------------------------------------------------------- tela
struct Placa : Plataforma {
  double agora() override { return mono() + desvio; }
  bool hora_certa() override { return hora_ok; }
  void acertar(double ts) override {  // chamado com a trava do coletor
    const double d = ts - agora();
    col->acertar_hora(d);
    desvio += d;
    hora_ok = true;
  }
  void salvar(const Config &c) override { gravar_ajustes(c); reiniciar_em = millis() + 1000; }
  std::string redes() override {
    const int n = WiFi.scanComplete();
    if (n < 0) {
      if (n == WIFI_SCAN_FAILED) {
        pausa_wifi = millis() + 15000;  // não dá para procurar e conectar ao mesmo tempo
        if (WiFi.status() != WL_CONNECTED) WiFi.disconnect();
        WiFi.scanNetworks(true);
      }
      return "{\"pronto\":false}";
    }
    std::string s = "{\"pronto\":true,\"redes\":[";
    for (int i = 0; i < n; i++) {
      const String nome = WiFi.SSID(i);
      std::string t;
      for (unsigned i2 = 0; i2 < nome.length(); i2++) {
        const char c = nome[i2];
        if (c == '"' || c == '\\') t += '\\';
        if ((unsigned char)c >= 32) t += c;
      }
      s += std::string(i ? "," : "") + "[\"" + t + "\"," + std::to_string(WiFi.RSSI(i)) + "," +
           (WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "true]" : "false]");
    }
    WiFi.scanDelete();
    pausa_wifi = 0;
    return s + "]}";
  }
  const char *situacao() override {
    if (cfg.demo) return "";
    if (cfg.obd_rede.empty()) return "configurar";
    if (WiFi.status() != WL_CONNECTED) return "wifi";
    return leitor->situacao();
  }
};
static Placa placa;

struct SaidaHttp : Saida {
  httpd_req_t *r;
  bool ok = true;
  std::string disp;
  explicit SaidaHttp(httpd_req_t *x) : r(x) {}
  void inicio(int st, const char *tipo, const char *arquivo) override {
    httpd_resp_set_status(r, st == 200 ? "200 OK" : st == 400 ? "400 Bad Request" : "404 Not Found");
    httpd_resp_set_type(r, tipo);
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    if (arquivo) {
      disp = std::string("attachment; filename=\"") + arquivo + "\"";
      httpd_resp_set_hdr(r, "Content-Disposition", disp.c_str());
    }
  }
  void escrever(const char *p, size_t n) override { if (ok && n) ok = httpd_resp_send_chunk(r, p, n) == ESP_OK; }
};

static esp_err_t pagina(httpd_req_t *r) {
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  return httpd_resp_send(r, (const char *)PAGINA_GZ, sizeof PAGINA_GZ);
}

static esp_err_t api(httpd_req_t *r) {
  const bool post = r->method == HTTP_POST;
  std::string caminho = r->uri, consulta, corpo;
  const size_t p = caminho.find('?');
  if (p != std::string::npos) { consulta = caminho.substr(p + 1); caminho.resize(p); }
  if (post) {
    // este cabeçalho impede que um site aberto no celular mexa nos ajustes
    if (httpd_req_get_hdr_value_len(r, "X-Painel") == 0 || r->content_len > 2000)
      return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "pedido recusado");
    corpo.resize(r->content_len);
    for (size_t lido = 0; lido < corpo.size();) {
      const int n = httpd_req_recv(r, &corpo[lido], corpo.size() - lido);
      if (n <= 0) return ESP_FAIL;
      lido += n;
    }
  }
  SaidaHttp s(r);
  responder(*col, placa, post, caminho, consulta, corpo, s);
  return s.ok ? httpd_resp_send_chunk(r, nullptr, 0) : ESP_FAIL;
}

static void iniciar_servidor() {
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.stack_size = 12288;
  c.max_open_sockets = 7;
  c.lru_purge_enable = true;
  c.uri_match_fn = httpd_uri_match_wildcard;
  httpd_handle_t h = nullptr;
  if (httpd_start(&h, &c) != ESP_OK) { Serial.println("ERRO: a tela nao iniciou"); return; }
  const httpd_uri_t raiz = {"/", HTTP_GET, pagina, nullptr}, ler = {"/api/*", HTTP_GET, api, nullptr},
                    mandar = {"/api/*", HTTP_POST, api, nullptr};
  httpd_register_uri_handler(h, &raiz);
  httpd_register_uri_handler(h, &ler);
  httpd_register_uri_handler(h, &mandar);
}

// ---------------------------------------------------------------- início e manutenção
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nPainel do Up");
  pinMode(BOTAO_BOOT, INPUT_PULLUP);
  carregar();
  Serial.printf("Memoria: %u KB de PSRAM\n", (unsigned)(ESP.getPsramSize() / 1024));
  if (!LittleFS.begin(true, "/littlefs", 10, "spiffs")) Serial.println("ERRO: nao deu para abrir a area das viagens");
  Serial.printf("Viagens: %u KB usados de %u KB\n", (unsigned)(LittleFS.usedBytes() / 1024), (unsigned)(LittleFS.totalBytes() / 1024));

  const std::string pasta = cfg.demo ? "/littlefs/demo" : "/littlefs/carro";  // demonstração nunca se mistura com o carro
  desvio = std::max(1767225600.0, Coletor::ultima_hora(pasta) + 60) - mono();
  col = new Coletor(pasta, cfg, mono() + desvio, [] { return (uint64_t)(LittleFS.totalBytes() - LittleFS.usedBytes()); });
  leitor = new LeitorOBD(cfg.demo ? *(Canal *)new CanalDemo(mono) : *(Canal *)new CanalWifi, mono);

  WiFi.persistent(false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setAutoReconnect(false);
  WiFi.setSleep(false);
  WiFi.softAPConfig(IPAddress(10, 0, 0, 1), IPAddress(10, 0, 0, 1), IPAddress(255, 255, 255, 0));
  // o rádio usa um canal só: começar no canal do adaptador evita derrubar o celular depois
  const bool rede = WiFi.softAP(REDE_PAINEL, cfg.ap_senha.c_str(), canal_salvo ? canal_salvo : 1, 0, 4);
  Serial.println(rede ? "Rede \"Painel do Up\" criada. Abra http://10.0.0.1 no celular" : "ERRO: a rede do painel nao foi criada");
  iniciar_servidor();
  xTaskCreatePinnedToCore(tarefa_obd, "obd", 16384, nullptr, 3, nullptr, 1);
}

static void cuidar_wifi() {
  static uint32_t proxima = 0, desistir = 0;
  static unsigned tentativa = 0;
  if (cfg.demo || cfg.obd_rede.empty()) return;
  const uint32_t t = millis();
  if (WiFi.status() == WL_CONNECTED) {
    desistir = 0;
    tentativa = 0;
    proxima = t + 3000;
    const uint8_t c = WiFi.channel();
    if (c && c != canal_salvo) {
      canal_salvo = c;
      Preferences p;
      p.begin("painel", false);
      p.putUChar("canal", c);
      p.end();
    }
    return;
  }
  if (pausa_wifi && (int32_t)(t - pausa_wifi) < 0) return;
  if (desistir && (int32_t)(t - desistir) >= 0) {
    WiFi.disconnect();
    desistir = 0;
    proxima = t + 10000;
  } else if (!desistir && (int32_t)(t - proxima) >= 0) {
    // procurar em todos os canais atrapalha o celular, então isso só acontece de vez em quando
    const bool so_canal = canal_salvo && ++tentativa % 4;
    WiFi.begin(cfg.obd_rede.c_str(), cfg.obd_senha.empty() ? nullptr : cfg.obd_senha.c_str(), so_canal ? canal_salvo : 0);
    desistir = t + 10000;
    if (!desistir) desistir = 1;
  }
}

void loop() {
  static uint32_t apertado = 0;
  cuidar_wifi();
  if (reiniciar_em && (int32_t)(millis() - reiniciar_em) >= 0) ESP.restart();
  if (digitalRead(BOTAO_BOOT) == LOW) {  // segurar BOOT por 5 s volta a senha do painel ao padrão
    if (!apertado) apertado = millis() | 1;
    else if (millis() - apertado > 5000 && !reiniciar_em) {
      Config c = cfg;
      c.ap_senha = Config().ap_senha;
      gravar_ajustes(c);
      Serial.println("Senha do painel voltou ao padrao");
      reiniciar_em = millis() | 1;
    }
  } else apertado = 0;
  delay(100);
}
