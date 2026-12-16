// Roda o mesmo DnsServer do firmware no PC, para testes.
// uso: host_server blob porta porta_upstream duracao_ms [allow...]
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <string>
#include <algorithm>
#include <fstream>
#include <iterator>
#include "../firmware/esp32_dns_adblock/dns_server.h"
using namespace adblock;
int main(int argc, char** argv) {
  std::ifstream f(argv[1], std::ios::binary);
  std::vector<char> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  std::vector<uint64_t> aligned(raw.size() / 8 + 2);
  memcpy(aligned.data(), raw.data(), raw.size());
  static DnsServer s;
  if (!loadBlob((const uint8_t*)aligned.data(), raw.size(), s.block)) { puts("blob invalido"); return 1; }
  static std::vector<uint64_t> allow;
  for (int i = 5; i < argc; i++) allow.push_back(fnv1a64(argv[i], strlen(argv[i])));
  std::sort(allow.begin(), allow.end());
  s.allow.h = allow.data(); s.allow.n = allow.size();
  s.setUpstreams(inet_addr("127.0.0.1"), 0, (uint16_t)atoi(argv[3]));
  if (!s.begin((uint16_t)atoi(argv[2]), inet_addr("127.0.0.1"))) { puts("bind falhou"); return 1; }
  printf("ok %u\n", s.block.n); fflush(stdout);
  uint32_t t0 = adb_now_ms(), dur = (uint32_t)atoi(argv[4]);
  while (adb_now_ms() - t0 < dur) s.poll(100);
  static Metrics m;
  s.snapshotMetrics(m);
  std::string o = "{";
  appendMetricsJson(o, m, adb_now_ms(), adb_epoch());
  o += "}";
  printf("stats q=%u b=%u f=%u a=%u m=%u t=%u\nJSON %s\n", s.stats.queries, s.stats.blocked, s.stats.forwarded,
         s.stats.answered, s.stats.malformed, s.stats.timeouts, o.c_str());
}
