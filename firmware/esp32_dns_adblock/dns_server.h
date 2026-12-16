// dns_server.h — servidor DNS UDP: responde bloqueios localmente e encaminha
// o resto para o DNS de cima (upstream). Só passam por aqui as consultas DNS
// (pacotes de ~50–500 bytes); vídeos e páginas vão direto do aparelho à internet.
//
// Usa a API de sockets BSD: no ESP32 vem do lwIP; no PC (testes) do sistema.
#pragma once
#include "dns_core.h"
#include "metrics.h"
#include <algorithm>
#include <time.h>

#ifdef ARDUINO
  #include <Arduino.h>
  #include <lwip/sockets.h>
  #include <lwip/inet.h>
  #include <freertos/FreeRTOS.h>
  static inline uint32_t adb_now_ms() { return millis(); }
  static inline uint32_t adb_rand() { return esp_random(); }
  static inline uint32_t adb_epoch() { return (uint32_t)time(nullptr); }
  #define ADB_LOCK_T portMUX_TYPE
  #define ADB_LOCK_INIT portMUX_INITIALIZER_UNLOCKED
  #define ADB_LOCK(m) portENTER_CRITICAL(&(m))
  #define ADB_UNLOCK(m) portEXIT_CRITICAL(&(m))
#else
  #include <sys/socket.h>
  #include <sys/select.h>
  #include <netinet/in.h>
  #include <arpa/inet.h>
  #include <unistd.h>
  #include <chrono>
  #include <random>
  static inline uint32_t adb_now_ms() {
    using namespace std::chrono;
    return (uint32_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
  }
  static inline uint32_t adb_rand() { static std::mt19937 g(12345); return g(); }
  static inline uint32_t adb_epoch() { return (uint32_t)time(nullptr); }
  #define ADB_LOCK_T int
  #define ADB_LOCK_INIT 0
  #define ADB_LOCK(m) (void)(m)
  #define ADB_UNLOCK(m) (void)(m)
  #define closesocket close
#endif

#ifndef closesocket
  #define closesocket close
#endif

namespace adblock {

struct Stats {
  volatile uint32_t queries = 0, blocked = 0, forwarded = 0, answered = 0;
  volatile uint32_t malformed = 0, timeouts = 0, dropped = 0, upstreamSwitches = 0;
};

class DnsServer {
 public:
  static const int SLOTS = 64;           // consultas simultâneas em trânsito
  static const int RECENT = 20;          // últimos domínios bloqueados (página de status)
  static const uint32_t TIMEOUT_MS = 4000;

  HashSet block, allow;
  Stats stats;
  uint32_t blockedTtl = 60;
  volatile uint32_t pausedUntil = 0;     // millis(); 0 = não pausado

  // upstreams em ordem de preferência, IPv4 em ordem de rede
  void setUpstreams(uint32_t primaryBE, uint32_t secondaryBE, uint16_t port = 53) {
    up_[0] = primaryBE; up_[1] = secondaryBE ? secondaryBE : primaryBE;
    upPort_ = port;
  }
  int activeUpstream() const { return active_; }
  uint32_t upstreamAddr(int i) const { return up_[i]; }

  bool begin(uint16_t listenPort = 53, uint32_t bindAddrBE = 0) {
    srv_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    upSock_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (srv_ < 0 || upSock_ < 0) return false;
    int one = 1;
    setsockopt(srv_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(listenPort);
    a.sin_addr.s_addr = bindAddrBE;
    if (bind(srv_, (sockaddr*)&a, sizeof(a)) < 0) return false;
    sockaddr_in u{};
    u.sin_family = AF_INET;
    u.sin_port = 0;
    u.sin_addr.s_addr = 0;
    if (bind(upSock_, (sockaddr*)&u, sizeof(u)) < 0) return false;
    return true;
  }

  // Processa o que chegar em até `waitMs`. Chamar em loop.
  void poll(uint32_t waitMs) {
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(srv_, &rf);
    FD_SET(upSock_, &rf);
    timeval tv{(long)(waitMs / 1000), (long)((waitMs % 1000) * 1000)};
    int r = select(std::max(srv_, upSock_) + 1, &rf, nullptr, nullptr, &tv);
    if (r > 0) {
      if (FD_ISSET(srv_, &rf)) onClient();
      if (FD_ISSET(upSock_, &rf)) onUpstream();
    }
    expire();
  }

  bool paused() const {
    uint32_t p = pausedUntil;
    return p && (int32_t)(p - adb_now_ms()) > 0;
  }
  void pauseFor(uint32_t ms) { pausedUntil = (adb_now_ms() + ms) | 1; }
  void resume() { pausedUntil = 0; }

  // Copia as métricas de forma consistente (cópia rápida sob trava; o JSON é
  // montado depois, fora da trava, para não atrasar as consultas).
  void snapshotMetrics(Metrics& out) {
    ADB_LOCK(lock_);
    out = metrics_;
    ADB_UNLOCK(lock_);
  }

  // Copia os últimos bloqueados (mais recente primeiro). Retorna a quantidade.
  int recentBlocked(char out[][MAX_NAME + 1], int max) {
    int n = 0;
    ADB_LOCK(lock_);
    for (int i = 0; i < RECENT && n < max; i++) {
      int idx = (recentHead_ - 1 - i + RECENT) % RECENT;
      if (!recent_[idx][0]) break;
      memcpy(out[n++], recent_[idx], MAX_NAME + 1);
    }
    ADB_UNLOCK(lock_);
    return n;
  }

 private:
  struct Slot {
    bool used = false;
    uint16_t origId = 0, upId = 0;
    sockaddr_in client{};
    uint32_t t0 = 0;
  };

  int srv_ = -1, upSock_ = -1;
  uint32_t up_[2] = {0, 0};
  uint16_t upPort_ = 53;
  int active_ = 0, consecutiveTimeouts_ = 0;
  Slot slots_[SLOTS];
  uint8_t buf_[1536];
  uint8_t out_[512];
  char recent_[RECENT][MAX_NAME + 1] = {};
  int recentHead_ = 0;
  ADB_LOCK_T lock_ = ADB_LOCK_INIT;
  Metrics metrics_;

  void remember(const Question& q) {
    ADB_LOCK(lock_);
    sanitizeName(q.name, q.nameLen, recent_[recentHead_], sizeof(recent_[0]));
    recentHead_ = (recentHead_ + 1) % RECENT;
    ADB_UNLOCK(lock_);
  }

  void onClient() {
    sockaddr_in from{};
    socklen_t fl = sizeof(from);
    int n = recvfrom(srv_, buf_, sizeof(buf_), 0, (sockaddr*)&from, &fl);
    if (n <= 0) return;
    stats.queries++;
    Question q;
    if (!parseQuery(buf_, (size_t)n, q)) { stats.malformed++; return; }

    bool isBlocked = !paused() && q.nameLen > 0 &&
                     !suffixMatch(q.name, q.nameLen, allow) &&
                     suffixMatch(q.name, q.nameLen, block);
    {
      uint32_t ep = adb_epoch(), now = adb_now_ms();
      ADB_LOCK(lock_);
      metrics_.record(from.sin_addr.s_addr, q.name, q.nameLen, q.qtype, isBlocked, ep, now);
      ADB_UNLOCK(lock_);
    }
    if (isBlocked) {
      size_t m = buildBlocked(buf_, q, blockedTtl, out_, sizeof(out_));
      if (m) sendto(srv_, out_, m, 0, (sockaddr*)&from, fl);
      stats.blocked++;
      remember(q);
      return;
    }
    forward((size_t)n, from);
  }

  void forward(size_t n, const sockaddr_in& from) {
    // escolhe um slot livre (ou o mais antigo, se lotado)
    int s = -1;
    uint32_t oldest = 0;
    for (int i = 0; i < SLOTS; i++) {
      if (!slots_[i].used) { s = i; break; }
      uint32_t age = adb_now_ms() - slots_[i].t0;
      if (s < 0 || age > oldest) { s = i; oldest = age; }
    }
    if (slots_[s].used) stats.dropped++;
    Slot& sl = slots_[s];
    sl.used = true;
    sl.origId = rd16(buf_);
    // ID novo: 10 bits aleatórios + 6 bits com o índice do slot
    sl.upId = (uint16_t)((adb_rand() & 0xffc0) | (uint16_t)s);
    sl.client = from;
    sl.t0 = adb_now_ms();
    wr16(buf_, sl.upId);
    sockaddr_in u{};
    u.sin_family = AF_INET;
    u.sin_port = htons(upPort_);
    u.sin_addr.s_addr = up_[active_];
    sendto(upSock_, buf_, n, 0, (sockaddr*)&u, sizeof(u));
    stats.forwarded++;
  }

  void onUpstream() {
    sockaddr_in from{};
    socklen_t fl = sizeof(from);
    int n = recvfrom(upSock_, buf_, sizeof(buf_), 0, (sockaddr*)&from, &fl);
    if (n < 12) return;
    // só aceita resposta vinda de um dos upstreams configurados
    if (from.sin_port != htons(upPort_) ||
        (from.sin_addr.s_addr != up_[0] && from.sin_addr.s_addr != up_[1])) return;
    uint16_t id = rd16(buf_);
    Slot& sl = slots_[id & (SLOTS - 1)];
    if (!sl.used || sl.upId != id) return;  // atrasada ou forjada
    wr16(buf_, sl.origId);
    sendto(srv_, buf_, n, 0, (sockaddr*)&sl.client, sizeof(sl.client));
    sl.used = false;
    stats.answered++;
    {
      uint32_t lat = adb_now_ms() - sl.t0;
      ADB_LOCK(lock_);
      metrics_.answered(lat);
      ADB_UNLOCK(lock_);
    }
    consecutiveTimeouts_ = 0;
  }

  void expire() {
    uint32_t now = adb_now_ms();
    for (int i = 0; i < SLOTS; i++) {
      Slot& sl = slots_[i];
      if (sl.used && now - sl.t0 > TIMEOUT_MS) {
        sl.used = false;
        stats.timeouts++;
        // 3 timeouts seguidos: troca para o outro upstream
        if (++consecutiveTimeouts_ >= 3 && up_[0] != up_[1]) {
          active_ ^= 1;
          consecutiveTimeouts_ = 0;
          stats.upstreamSwitches++;
        }
      }
    }
  }
};

}  // namespace adblock
