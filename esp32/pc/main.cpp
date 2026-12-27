// Roda o núcleo do ESP32 no computador (Linux ou Mac), para os testes.
// uso: painel <porta> <pasta> demo | painel <porta> <pasta> <ip> <porta-do-adaptador>
#include <arpa/inet.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <thread>
#include "../painel_up/nucleo.h"

static double mono() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static std::atomic<double> desvio{0};
static double agora() { return mono() + desvio; }

struct CanalTcp : Canal {
  int s = -1;
  bool n = false;
  std::string ip;
  int porta;
  CanalTcp(std::string i, int p) : ip(i), porta(p) {}
  bool abrir() override {
    if (s >= 0) return true;
    s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(porta);
    inet_pton(AF_INET, ip.c_str(), &a.sin_addr);
    if (connect(s, (sockaddr *)&a, sizeof a)) { fechar(); return false; }
    return n = true;
  }
  bool novo() override { bool x = n; n = false; return x; }
  void fechar() override { if (s >= 0) close(s); s = -1; }
  bool comando(const std::string &c, std::string &r, int ms) override {
    const std::string x = c + "\r";
    r.clear();
    if (send(s, x.data(), x.size(), 0) < 0) return false;
    const double fim = mono() + ms / 1000.0;
    while (mono() < fim) {
      pollfd p{s, POLLIN, 0};
      if (poll(&p, 1, 100) <= 0) continue;
      char b[256];
      const ssize_t k = recv(s, b, sizeof b, 0);
      if (k <= 0) return false;
      r.append(b, k);
      if (r.find('>') != std::string::npos) return true;
    }
    return false;
  }
};

static Config cfg;
struct Pc : Plataforma {
  Coletor *col = nullptr;
  LeitorOBD *leitor = nullptr;
  bool certa = false;
  double agora() override { return ::agora(); }
  bool hora_certa() override { return certa; }
  void acertar(double ts) override { const double d = ts - ::agora(); col->acertar_hora(d); desvio = desvio + d; certa = true; }
  void salvar(const Config &c) override { cfg = c; }
  std::string redes() override { return "{\"pronto\":true,\"redes\":[[\"WiFi_OBDII\",-48,true],[\"Minha casa\",-70,false]]}"; }
  const char *situacao() override { return leitor->situacao(); }
};
struct SaidaSock : Saida {
  int s;
  void tudo(const char *p, size_t n) { while (n) { const ssize_t k = send(s, p, n, 0); if (k <= 0) return; p += k; n -= k; } }
  void inicio(int st, const char *tipo, const char *) override {
    const std::string h = "HTTP/1.0 " + std::to_string(st) + " x\r\nContent-Type: " + tipo + "\r\n\r\n";
    tudo(h.data(), h.size());
  }
  void escrever(const char *p, size_t n) override { tudo(p, n); }
};

int main(int argc, char **argv) {
  signal(SIGPIPE, SIG_IGN);
  if (argc < 4) return 1;
  const std::string pasta = argv[2];
  cfg.demo = !strcmp(argv[3], "demo");
  cfg.preco_litro = 6;
  desvio = std::max(1.7e9, Coletor::ultima_hora(pasta) + 60) - mono();
  Canal *canal = cfg.demo ? (Canal *)new CanalDemo(mono) : new CanalTcp(argv[3], atoi(argv[4]));
  static Coletor col(pasta, cfg, agora(), [] { return (uint64_t)1 << 30; });
  static LeitorOBD leitor(*canal, mono);
  static Pc pc;
  pc.col = &col;
  pc.leitor = &leitor;
  std::thread([&] {
    double prox_falha = 0;
    while (true) {
      const double t0 = mono();
      Leitura l;
      const bool ok = leitor.ler(l);
      col.processar(agora(), ok ? &l : nullptr);
      if (ok) col.registrar_extras(agora(), leitor.extras(t0 + 0.9), leitor.info());
      std::vector<std::string> f;
      if (ok && t0 >= prox_falha && leitor.falhas(f)) { col.registrar_falhas(agora(), f); prox_falha = t0 + 60; }
      usleep(std::max(0.05, 1 - (mono() - t0)) * 1e6);
    }
  }).detach();
  const int srv = socket(AF_INET, SOCK_STREAM, 0), um = 1;
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &um, sizeof um);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(atoi(argv[1]));
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(srv, (sockaddr *)&a, sizeof a) || listen(srv, 16)) return 2;
  while (true) {
    const int c = accept(srv, nullptr, nullptr);
    std::string r;
    char b[4096];
    size_t cab, corpo = 0;
    while ((cab = r.find("\r\n\r\n")) == std::string::npos || r.size() < cab + 4 + corpo) {
      const ssize_t k = recv(c, b, sizeof b, 0);
      if (k <= 0) break;
      r.append(b, k);
      const size_t cl = r.find("Content-Length: ");
      if (cl != std::string::npos) corpo = atoi(r.c_str() + cl + 16);
      else if ((cab = r.find("content-length: ")) != std::string::npos) corpo = atoi(r.c_str() + cab + 16);
    }
    if (cab != std::string::npos && r.size() > cab) {
      const bool post = r[0] == 'P';
      const size_t i = r.find(' ') + 1;
      std::string url = r.substr(i, r.find(' ', i) - i), q;
      const size_t p = url.find('?');
      if (p != std::string::npos) { q = url.substr(p + 1); url.resize(p); }
      SaidaSock s;
      s.s = c;
      if (url == "/") {
        s.inicio(200, "text/html; charset=utf-8", nullptr);
        if (FILE *f = fopen("painel.html", "rb")) { size_t k; while ((k = fread(b, 1, sizeof b, f))) s.escrever(b, k); fclose(f); }
      } else responder(col, pc, post, url, q, r.substr(cab + 4), s);
    }
    close(c);
  }
}
