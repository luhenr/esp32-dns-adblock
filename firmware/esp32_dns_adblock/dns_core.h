// dns_core.h — lógica pura do bloqueador (sem dependência de rede/Arduino).
// Compila igual no ESP32 e no PC (usado nos testes em tests/).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace adblock {

// ---------------------------------------------------------------------------
// Hash FNV-1a de 64 bits. TEM que ser idêntico ao de tools/build_blocklist.py.
// 64 bits porque, com ~250 mil domínios, um hash de 32 bits daria falso
// positivo em ~1 a cada 17 mil consultas; com 64 bits a chance é desprezível.
// ---------------------------------------------------------------------------
static inline uint64_t fnv1a64(const char* s, size_t n) {
  uint64_t h = 0xcbf29ce484222325ULL;
  for (size_t i = 0; i < n; i++) {
    h ^= (uint8_t)s[i];
    h *= 0x100000001b3ULL;
  }
  return h;
}

// Arquivo blocklist.bin gravado na partição "blocklist":
//   bytes 0..3   "ADBH"
//   bytes 4..7   versão (1), little-endian
//   bytes 8..11  quantidade de hashes N
//   bytes 12..15 reservado (0)
//   bytes 16..   N × uint64 little-endian, em ordem crescente
static const uint32_t BLOB_MAGIC = 0x48424441;  // "ADBH" lido como LE
static const uint32_t BLOB_VERSION = 1;
static const size_t BLOB_HEADER = 16;

struct HashSet {
  const uint64_t* h = nullptr;
  uint32_t n = 0;

  bool contains(uint64_t x) const {
    uint32_t lo = 0, hi = n;
    while (lo < hi) {
      uint32_t mid = lo + (hi - lo) / 2;
      uint64_t v = h[mid];
      if (v == x) return true;
      if (v < x) lo = mid + 1; else hi = mid;
    }
    return false;
  }
};

// Valida o cabeçalho e devolve o conjunto. `blob` deve estar alinhado a 8.
// Retorna false se o formato estiver errado ou não couber em `blobLen`.
static inline bool loadBlob(const uint8_t* blob, size_t blobLen, HashSet& out,
                            bool checkSorted = true) {
  if (!blob || blobLen < BLOB_HEADER) return false;
  uint32_t magic, ver, n;
  memcpy(&magic, blob, 4);
  memcpy(&ver, blob + 4, 4);
  memcpy(&n, blob + 8, 4);
  if (magic != BLOB_MAGIC || ver != BLOB_VERSION) return false;
  if ((uint64_t)n * 8 > blobLen - BLOB_HEADER) return false;
  const uint64_t* h = reinterpret_cast<const uint64_t*>(blob + BLOB_HEADER);
  if (checkSorted)
    for (uint32_t i = 1; i < n; i++)
      if (h[i - 1] >= h[i]) return false;
  out.h = h;
  out.n = n;
  return true;
}

// Bloqueia o nome se ele OU qualquer domínio-pai estiver no conjunto
// (ex.: "a.b.ads.com" é bloqueado se "ads.com" estiver na lista).
// `allow` (opcional) é checado antes, com a mesma regra de sufixo.
static inline bool suffixMatch(const char* name, size_t len, const HashSet& set) {
  if (set.n == 0 || len == 0) return false;
  size_t start = 0;
  while (true) {
    if (set.contains(fnv1a64(name + start, len - start))) return true;
    const void* dot = memchr(name + start, '.', len - start);
    if (!dot) return false;
    start = (const char*)dot - name + 1;
    if (start >= len) return false;
  }
}

// ---------------------------------------------------------------------------
// DNS
// ---------------------------------------------------------------------------
static const uint16_t QTYPE_A = 1;
static const uint16_t QTYPE_AAAA = 28;
static const uint16_t QCLASS_IN = 1;
static const size_t MAX_NAME = 253;

static inline uint16_t rd16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline void wr16(uint8_t* p, uint16_t v) { p[0] = v >> 8; p[1] = v & 0xff; }

struct Question {
  char name[MAX_NAME + 1];  // minúsculo, sem ponto final; "" = raiz
  size_t nameLen;
  uint16_t qtype, qclass;
  size_t end;  // offset logo após a pergunta
};

// Lê uma consulta padrão (QR=0, OPCODE=0, QDCOUNT=1). false = malformada.
static inline bool parseQuery(const uint8_t* p, size_t len, Question& q) {
  if (len < 12 + 5) return false;
  if (p[2] & 0x80) return false;            // é resposta, não consulta
  if (((p[2] >> 3) & 0x0f) != 0) return false;  // só OPCODE QUERY
  if (rd16(p + 4) != 1) return false;       // exatamente 1 pergunta
  size_t pos = 12, n = 0;
  while (true) {
    if (pos >= len) return false;
    uint8_t l = p[pos++];
    if (l == 0) break;
    if (l & 0xc0) return false;             // ponteiro/extensão na pergunta: rejeita
    if (pos + l > len) return false;
    if (n + (n ? 1 : 0) + l > MAX_NAME) return false;
    if (n) q.name[n++] = '.';
    for (uint8_t i = 0; i < l; i++) {
      char c = (char)p[pos + i];
      if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
      q.name[n++] = c;
    }
    pos += l;
  }
  if (pos + 4 > len) return false;
  q.name[n] = 0;
  q.nameLen = n;
  q.qtype = rd16(p + pos);
  q.qclass = rd16(p + pos + 2);
  q.end = pos + 4;
  return true;
}

// Resposta para domínio bloqueado: A -> 0.0.0.0, AAAA -> ::, demais tipos
// (HTTPS/SVCB, MX, TXT...) -> NOERROR sem respostas (NODATA).
// Retorna o tamanho escrito em `out` (0 se não couber).
static inline size_t buildBlocked(const uint8_t* query, const Question& q,
                                  uint32_t ttl, uint8_t* out, size_t cap) {
  bool a = q.qclass == QCLASS_IN && q.qtype == QTYPE_A;
  bool aaaa = q.qclass == QCLASS_IN && q.qtype == QTYPE_AAAA;
  size_t rdlen = a ? 4 : (aaaa ? 16 : 0);
  size_t total = q.end + ((a || aaaa) ? 12 + rdlen : 0);
  if (total > cap) return 0;
  memcpy(out, query, q.end);
  out[2] = 0x80 | (query[2] & 0x01);  // QR=1, OPCODE=0, AA=0, TC=0, RD copiado
  out[3] = 0x80;                      // RA=1, RCODE=NOERROR
  wr16(out + 4, 1);
  wr16(out + 6, (a || aaaa) ? 1 : 0);
  wr16(out + 8, 0);
  wr16(out + 10, 0);                  // descarta EDNS/OPT da consulta
  if (a || aaaa) {
    uint8_t* r = out + q.end;
    r[0] = 0xc0; r[1] = 0x0c;         // ponteiro para o nome da pergunta
    wr16(r + 2, q.qtype);
    wr16(r + 4, QCLASS_IN);
    r[6] = ttl >> 24; r[7] = ttl >> 16; r[8] = ttl >> 8; r[9] = ttl;
    wr16(r + 10, (uint16_t)rdlen);
    memset(r + 12, 0, rdlen);
  }
  return total;
}

// Resposta de erro só com cabeçalho + pergunta (ex.: SERVFAIL = 2).
static inline size_t buildError(const uint8_t* query, const Question& q,
                                uint8_t rcode, uint8_t* out, size_t cap) {
  if (q.end > cap) return 0;
  memcpy(out, query, q.end);
  out[2] = 0x80 | (query[2] & 0x01);
  out[3] = 0x80 | (rcode & 0x0f);
  wr16(out + 4, 1);
  wr16(out + 6, 0);
  wr16(out + 8, 0);
  wr16(out + 10, 0);
  return q.end;
}

}  // namespace adblock
