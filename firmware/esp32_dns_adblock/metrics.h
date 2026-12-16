// metrics.h — estatísticas para o painel: domínios mais bloqueados e mais
// acessados, por aparelho, por hora, tipos de consulta e latência.
// Código puro (sem Arduino), testado no PC em tests/.
//
// Memória: ~8 KB de RAM fixa. Os "mais frequentes" usam o algoritmo
// Space-Saving (k entradas fixas): contagens aproximadas para a cauda, exatas
// para os domínios que dominam o tráfego — que são os que interessam.
#pragma once
#include "dns_core.h"
#include <stdio.h>

namespace adblock {

static const int MAX_STORED_NAME = 63;

// Copia o nome para exibição, trocando qualquer caractere fora de
// [a-z0-9.-_*] por '?' (consultas DNS podem conter bytes arbitrários).
static inline void sanitizeName(const char* in, size_t len, char* out, size_t cap) {
  size_t n = len < cap - 1 ? len : cap - 1;
  for (size_t i = 0; i < n; i++) {
    char c = in[i];
    bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' || c == '*';
    out[i] = ok ? c : '?';
  }
  if (len > n && n >= 1) out[n - 1] = '~';  // marca nome truncado
  out[n] = 0;
}

struct TopEntry {
  uint64_t h;
  uint32_t n;
  char d[MAX_STORED_NAME + 1];
};

template <int K>
struct TopK {
  TopEntry e[K];
  int used = 0;

  void add(const char* name, size_t len, uint64_t h) {
    int minI = 0;
    for (int i = 0; i < used; i++) {
      if (e[i].h == h) { e[i].n++; return; }
      if (e[i].n < e[minI].n) minI = i;
    }
    int slot;
    uint32_t base = 0;
    if (used < K) slot = used++;
    else { slot = minI; base = e[minI].n; }  // Space-Saving: herda a contagem mínima
    e[slot].h = h;
    e[slot].n = base + 1;
    sanitizeName(name, len, e[slot].d, sizeof(e[slot].d));
  }

  // Índices ordenados por contagem decrescente (ordenação por inserção; K pequeno)
  int sorted(int* idx) const {
    for (int i = 0; i < used; i++) {
      int j = i;
      while (j > 0 && e[idx[j - 1]].n < e[i].n) { idx[j] = idx[j - 1]; j--; }
      idx[j] = i;
    }
    return used;
  }
};

struct ClientStat {
  uint32_t ip;      // IPv4 em ordem de rede
  uint32_t q, b;    // consultas, bloqueadas
  uint32_t lastMs;  // millis() da última consulta
};

struct HourBucket {
  uint32_t hour;  // epoch/3600 (UTC); 0 = vazio
  uint32_t q, b;
};

struct Metrics {
  static const int TOP = 40;
  static const int CLIENTS = 24;
  static const int HOURS = 48;

  TopK<TOP> topBlocked;
  TopK<TOP> topAllowed;
  ClientStat clients[CLIENTS] = {};
  int nClients = 0;
  HourBucket hours[HOURS] = {};
  uint32_t qA = 0, qAAAA = 0, qHTTPS = 0, qOther = 0;
  uint32_t latN = 0, latMaxMs = 0;
  float latAvgMs = 0;  // média móvel exponencial

  // Chamado para cada consulta válida.
  void record(uint32_t ip, const char* name, size_t len, uint16_t qtype, bool blocked,
              uint32_t epoch, uint32_t nowMs) {
    if (qtype == QTYPE_A) qA++;
    else if (qtype == QTYPE_AAAA) qAAAA++;
    else if (qtype == 65) qHTTPS++;
    else qOther++;

    if (len) {
      uint64_t h = fnv1a64(name, len);
      if (blocked) topBlocked.add(name, len, h);
      else topAllowed.add(name, len, h);
    }

    ClientStat* c = nullptr;
    int oldest = 0;
    for (int i = 0; i < nClients; i++) {
      if (clients[i].ip == ip) { c = &clients[i]; break; }
      if ((int32_t)(clients[i].lastMs - clients[oldest].lastMs) < 0) oldest = i;
    }
    if (!c) {
      c = nClients < CLIENTS ? &clients[nClients++] : &clients[oldest];
      *c = ClientStat{ip, 0, 0, nowMs};
    }
    c->q++;
    if (blocked) c->b++;
    c->lastMs = nowMs;

    if (epoch > 1700000000u) {  // relógio já sincronizado por NTP
      uint32_t hr = epoch / 3600;
      HourBucket& hb = hours[hr % HOURS];
      if (hb.hour != hr) hb = HourBucket{hr, 0, 0};
      hb.q++;
      if (blocked) hb.b++;
    }
  }

  // Chamado quando o DNS de cima responde uma consulta encaminhada.
  void answered(uint32_t ms) {
    latN++;
    if (ms > latMaxMs) latMaxMs = ms;
    latAvgMs = latN == 1 ? (float)ms : latAvgMs + 0.05f * ((float)ms - latAvgMs);
  }
};

// ---------------------------------------------------------------------------
// JSON. S é qualquer tipo de string com operator+=(const char*): String do
// Arduino no ESP32, std::string no PC.
// ---------------------------------------------------------------------------
template <class S>
static inline void jsonStr(S& o, const char* s) {
  o += "\"";
  char b[8];
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s;
    if (c == '"' || c == '\\') { b[0] = '\\'; b[1] = (char)c; b[2] = 0; o += b; }
    else if (c < 0x20 || c >= 0x7f) { snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
    else { b[0] = (char)c; b[1] = 0; o += b; }
  }
  o += "\"";
}

template <class S>
static inline void jsonNum(S& o, double v, int decimals = 0) {
  char b[32];
  snprintf(b, sizeof(b), "%.*f", decimals, v);
  o += b;
}

template <class S, int K>
static inline void jsonTop(S& o, const TopK<K>& t, int limit) {
  int idx[K];
  int n = t.sorted(idx);
  if (n > limit) n = limit;
  o += "[";
  for (int i = 0; i < n; i++) {
    if (i) o += ",";
    o += "{\"d\":";
    jsonStr(o, t.e[idx[i]].d);
    o += ",\"n\":";
    jsonNum(o, t.e[idx[i]].n);
    o += "}";
  }
  o += "]";
}

// Escreve os campos de métricas (sem as chaves de abertura/fechamento do
// objeto), para o chamador compor com os campos dele.
template <class S>
static inline void appendMetricsJson(S& o, const Metrics& m, uint32_t nowMs, uint32_t epoch) {
  o += "\"qtypes\":{\"A\":"; jsonNum(o, m.qA);
  o += ",\"AAAA\":"; jsonNum(o, m.qAAAA);
  o += ",\"HTTPS\":"; jsonNum(o, m.qHTTPS);
  o += ",\"other\":"; jsonNum(o, m.qOther);
  o += "},\"latency_ms\":{\"avg\":"; jsonNum(o, m.latAvgMs, 1);
  o += ",\"max\":"; jsonNum(o, m.latMaxMs);
  o += ",\"n\":"; jsonNum(o, m.latN);
  o += "},\"hours\":[";
  // últimas 24 h, da mais antiga para a mais recente (horas sem consulta = 0)
  if (epoch > 1700000000u) {
    uint32_t cur = epoch / 3600;
    for (int i = 23; i >= 0; i--) {
      uint32_t hr = cur - (uint32_t)i;
      const HourBucket& hb = m.hours[hr % Metrics::HOURS];
      bool has = hb.hour == hr;
      o += "{\"t\":"; jsonNum(o, (double)hr * 3600.0);
      o += ",\"q\":"; jsonNum(o, has ? hb.q : 0);
      o += ",\"b\":"; jsonNum(o, has ? hb.b : 0);
      o += i ? "}," : "}";
    }
  }
  o += "],\"clients\":[";
  for (int i = 0; i < m.nClients; i++) {
    const ClientStat& c = m.clients[i];
    char ip[16];
    snprintf(ip, sizeof(ip), "%u.%u.%u.%u", (unsigned)(c.ip & 0xff), (unsigned)((c.ip >> 8) & 0xff),
             (unsigned)((c.ip >> 16) & 0xff), (unsigned)(c.ip >> 24));
    if (i) o += ",";
    o += "{\"ip\":"; jsonStr(o, ip);
    o += ",\"q\":"; jsonNum(o, c.q);
    o += ",\"b\":"; jsonNum(o, c.b);
    o += ",\"seen_s\":"; jsonNum(o, (nowMs - c.lastMs) / 1000);
    o += "}";
  }
  o += "],\"top_blocked\":";
  jsonTop(o, m.topBlocked, Metrics::TOP);
  o += ",\"top_allowed\":";
  jsonTop(o, m.topAllowed, 25);
}

}  // namespace adblock
