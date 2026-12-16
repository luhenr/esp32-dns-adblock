// ESP32 DNS Adblock — bloqueio de anúncios por DNS com lista em hash na flash.
//
// Como funciona: os aparelhos da casa usam o ESP32 como servidor DNS. Para cada
// consulta, o ESP32 calcula o hash FNV-1a de 64 bits do domínio e dos seus
// domínios-pai e procura (busca binária) na lista gravada na partição
// "blocklist", lida direto da flash (memory-mapped, sem ocupar RAM).
//   - bloqueado  -> responde 0.0.0.0 / ::  na hora
//   - liberado   -> repassa a consulta ao DNS de cima e devolve a resposta
// Nenhum vídeo/página passa pelo ESP32: só as perguntas DNS.
//
// Atualização da lista pelo Wi-Fi: se BLOCKLIST_URL estiver no config.h, o ESP32
// baixa o blocklist.bin dessa URL (ex.: o gerado todo dia pelo GitHub Actions)
// 1 min depois de ligar e a cada BLOCKLIST_UPDATE_HOURS horas, e também pelo
// botão "Atualizar lista agora" da página de status.
//
// Painel: a página "/" é só uma casca que carrega o visual (app.js/app.css) de
// DASHBOARD_URL (ex.: GitHub Pages). O visual muda com um push no GitHub, sem
// regravar a placa. Os números vêm de /api/stats (JSON). "/simple" é a página
// simples embutida, usada também se o painel não carregar.
//
// Requer: Arduino IDE 2.x + pacote "esp32" da Espressif 3.x.
// O arquivo partitions.csv desta pasta é usado automaticamente.

#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <esp_partition.h>
#include <esp_idf_version.h>
#include <algorithm>
#include "config.h"
#include "dns_core.h"
#include "dns_server.h"

#ifdef USE_ETHERNET_WT32
  #include <ETH.h>
#endif

// Valores padrão para quem tem um config.h antigo (sem estas linhas)
#ifndef BLOCKLIST_URL
  #define BLOCKLIST_URL ""
#endif
#ifndef BLOCKLIST_UPDATE_HOURS
  #define BLOCKLIST_UPDATE_HOURS 24
#endif
#ifndef STATUS_REFRESH_SECONDS
  #define STATUS_REFRESH_SECONDS 10
#endif
#ifndef DASHBOARD_URL
  #define DASHBOARD_URL ""   // vazio = só a página simples
#endif

using namespace adblock;

static DnsServer dns;
static WebServer web(STATUS_PAGE_PORT);
static uint64_t allowHashes[sizeof(ALLOWLIST) / sizeof(ALLOWLIST[0])];
static volatile bool netUp = false;

static char blobStatus[96] = "nao carregada";
static char updStatus[128] = "ainda nao verificada";
static uint32_t lastUpdMs = 0;        // millis() da última tentativa (0 = nunca)
static bool lastUpdOk = false;        // a última tentativa deu certo?
static volatile bool updRequested = false;

static void setStatus(const char* s) { strlcpy(blobStatus, s, sizeof(blobStatus)); }
static void setUpd(const char* s) { strlcpy(updStatus, s, sizeof(updStatus)); Serial.printf("Atualizacao: %s\n", s); }

// ---------------------------------------------------------------------------
// Lista na flash
// ---------------------------------------------------------------------------
static const esp_partition_t* blPart = nullptr;
static bool blMapped = false;
#if ESP_IDF_VERSION_MAJOR >= 5
static esp_partition_mmap_handle_t blMap;
#else
static spi_flash_mmap_handle_t blMap;
#endif

static const esp_partition_t* blocklistPartition() {
  if (!blPart)
    blPart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                      (esp_partition_subtype_t)0x40, "blocklist");
  return blPart;
}

// Desliga o uso da lista (o DNS passa a só repassar) e solta o mapeamento.
static void unmapBlocklist() {
  dns.block.n = 0;                 // a tarefa DNS para de consultar a lista...
  vTaskDelay(pdMS_TO_TICKS(100));  // ...e termina qualquer busca em andamento
  if (blMapped) {
#if ESP_IDF_VERSION_MAJOR >= 5
    esp_partition_munmap(blMap);
#else
    spi_flash_munmap(blMap);
#endif
    blMapped = false;
  }
}

static bool mapBlocklist() {
  const esp_partition_t* p = blocklistPartition();
  if (!p) { setStatus("particao 'blocklist' nao existe (partitions.csv nao foi usado?)"); return false; }

  uint8_t hdr[BLOB_HEADER];
  if (esp_partition_read(p, 0, hdr, sizeof(hdr)) != ESP_OK) { setStatus("erro lendo a particao"); return false; }
  uint32_t magic, n;
  memcpy(&magic, hdr, 4);
  memcpy(&n, hdr + 8, 4);
  if (magic != BLOB_MAGIC) { setStatus("particao vazia: grave ou baixe o blocklist.bin"); return false; }
  size_t need = BLOB_HEADER + (size_t)n * 8;
  if (need > p->size) { setStatus("lista maior que a particao"); return false; }

  const void* ptr = nullptr;
#if ESP_IDF_VERSION_MAJOR >= 5
  esp_err_t err = esp_partition_mmap(p, 0, need, ESP_PARTITION_MMAP_DATA, &ptr, &blMap);
#else
  esp_err_t err = esp_partition_mmap(p, 0, need, SPI_FLASH_MMAP_DATA, &ptr, &blMap);
#endif
  if (err != ESP_OK) { setStatus("falha no mmap da particao"); return false; }
  blMapped = true;

  HashSet tmp;
  if (!loadBlob((const uint8_t*)ptr, need, tmp, true)) {
    unmapBlocklist();
    setStatus("lista corrompida ou fora de ordem");
    return false;
  }
  dns.block.h = tmp.h;   // ponteiro primeiro,
  dns.block.n = tmp.n;   // quantidade por último (a tarefa DNS só lê se n > 0)
  setStatus("ok");
  return true;
}

// ---------------------------------------------------------------------------
// Atualização da lista pelo Wi-Fi
// ---------------------------------------------------------------------------
// Lê exatamente n bytes. Espera os dados chegarem (available) antes de ler:
// no cliente TLS do core, read()/readBytes() devolvem erro na hora se ainda não
// há dados decifrados, em vez de esperar.
static bool readExact(WiFiClient* c, uint8_t* buf, size_t n, uint32_t timeoutMs = 20000) {
  size_t got = 0;
  uint32_t t0 = millis();
  while (got < n) {
    int a = c->available();
    if (a > 0) {
      int r = c->read(buf + got, std::min((size_t)a, n - got));
      if (r > 0) { got += r; t0 = millis(); continue; }
    }
    if (!c->connected() && c->available() <= 0) return false;  // conexão encerrada
    if (millis() - t0 > timeoutMs) return false;                // sem dados há 20 s
    delay(2);
  }
  return true;
}

static void updateBlocklist(bool force) {
  lastUpdMs = millis() | 1;
  lastUpdOk = false;
  if (strlen(BLOCKLIST_URL) == 0) { setUpd("BLOCKLIST_URL nao configurada no config.h"); return; }
  if (!netUp) { setUpd("sem rede; tentando de novo mais tarde"); return; }
  const esp_partition_t* p = blocklistPartition();
  if (!p) { setUpd("particao 'blocklist' nao existe"); return; }

  Preferences prefs;
  prefs.begin("adblock", false);
  String etag = prefs.getString("etag", "");
  if (force || dns.block.n == 0) etag = "";  // sem lista válida: baixa sempre

  WiFiClientSecure tls;
  tls.setInsecure();  // ver README: a lista só contém hashes; o pior caso é bloquear errado
  HTTPClient http;
  http.useHTTP10(true);  // evita "chunked": o corpo chega cru, do jeito que vai para a flash
  http.setTimeout(20000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(tls, BLOCKLIST_URL)) { setUpd("URL invalida"); prefs.end(); return; }
  const char* keys[] = {"ETag"};
  http.collectHeaders(keys, 1);
  if (etag.length()) http.addHeader("If-None-Match", etag);

  Serial.println("Atualizacao: verificando lista nova...");
  int code = http.GET();
  if (code == HTTP_CODE_NOT_MODIFIED) {
    setUpd("ja estava atualizada");
    lastUpdOk = true;
    http.end(); prefs.end(); return;
  }
  if (code != HTTP_CODE_OK) {
    char m[96];
    snprintf(m, sizeof(m), "erro ao baixar (%d %s)", code, code < 0 ? http.errorToString(code).c_str() : "HTTP");
    setUpd(m);
    http.end(); prefs.end(); return;
  }
  String newEtag = http.header("ETag");
  int len = http.getSize();
  if (len < (int)BLOB_HEADER || (len - BLOB_HEADER) % 8 != 0 || (size_t)len > p->size) {
    char m[96];
    snprintf(m, sizeof(m), "tamanho invalido (%d bytes; particao tem %u)", len, (unsigned)p->size);
    setUpd(m);
    http.end(); prefs.end(); return;
  }

  WiFiClient* s = http.getStreamPtr();
  if (!s) { setUpd("conexao fechada antes do download"); http.end(); prefs.end(); return; }
  uint8_t hdr[BLOB_HEADER];
  uint32_t magic, ver, n;
  if (!readExact(s, hdr, sizeof(hdr))) { setUpd("download interrompido no cabecalho"); http.end(); prefs.end(); return; }
  memcpy(&magic, hdr, 4); memcpy(&ver, hdr + 4, 4); memcpy(&n, hdr + 8, 4);
  if (magic != BLOB_MAGIC || ver != BLOB_VERSION || BLOB_HEADER + (size_t)n * 8 != (size_t)len) {
    setUpd("arquivo baixado nao e um blocklist.bin valido");
    http.end(); prefs.end(); return;
  }

  // A partir daqui a lista antiga é desligada: o DNS só repassa até terminar.
  unmapBlocklist();
  setStatus("atualizando...");
  Serial.printf("Atualizacao: baixando %d bytes (%u dominios)...\n", len, (unsigned)n);

  // Grava setor a setor (4 KB). O cabeçalho vai por último: se o download cair
  // no meio, a partição fica sem cabeçalho e é tratada como vazia, nunca corrompida.
  static uint8_t buf[4096];
  bool ok = true;
  for (size_t off = 0; off < (size_t)len && ok; off += sizeof(buf)) {
    size_t chunk = std::min(sizeof(buf), (size_t)len - off);
    if (off == 0) {
      memset(buf, 0xFF, BLOB_HEADER);  // 0xFF = "não gravado"; o cabeçalho real vem no fim
      ok = readExact(s, buf + BLOB_HEADER, chunk - BLOB_HEADER);
    } else {
      ok = readExact(s, buf, chunk);
    }
    if (!ok) { setUpd("download interrompido; sem lista ate a proxima tentativa"); break; }
    if (esp_partition_erase_range(p, off, sizeof(buf)) != ESP_OK ||
        esp_partition_write(p, off, buf, chunk) != ESP_OK) {
      ok = false;
      setUpd("erro gravando na flash");
    }
  }
  http.end();

  if (ok && esp_partition_write(p, 0, hdr, sizeof(hdr)) != ESP_OK) { ok = false; setUpd("erro gravando cabecalho"); }
  if (ok && mapBlocklist()) {
    prefs.putString("etag", newEtag);
    lastUpdOk = true;
    char m[96];
    snprintf(m, sizeof(m), "lista nova carregada (%u dominios)", (unsigned)dns.block.n);
    setUpd(m);
  } else {
    prefs.putString("etag", "");  // força novo download na próxima tentativa
    if (ok) setUpd("lista baixada nao passou na verificacao");
    mapBlocklist();                // atualiza a mensagem de status da lista
  }
  prefs.end();
}

// ---------------------------------------------------------------------------
static void buildAllowlist() {
  size_t k = 0;
  for (const char* d : ALLOWLIST) {
    char tmp[MAX_NAME + 1];
    size_t n = 0;
    for (; d[n] && n < MAX_NAME; n++) tmp[n] = (char)tolower((unsigned char)d[n]);
    while (n && tmp[n - 1] == '.') n--;
    if (n) allowHashes[k++] = fnv1a64(tmp, n);
  }
  std::sort(allowHashes, allowHashes + k);
  k = std::unique(allowHashes, allowHashes + k) - allowHashes;
  dns.allow.h = allowHashes;
  dns.allow.n = (uint32_t)k;
}

// ---------------------------------------------------------------------------
// Rede
// ---------------------------------------------------------------------------
#ifdef USE_ETHERNET_WT32
static void onEthEvent(arduino_event_id_t e) {
  if (e == ARDUINO_EVENT_ETH_GOT_IP) netUp = true;
  if (e == ARDUINO_EVENT_ETH_DISCONNECTED) netUp = false;
}
#endif

static void startNetwork() {
  IPAddress ip(STATIC_IP), gw(GATEWAY_IP), mask(SUBNET_MASK), dns1(UPSTREAM_PRIMARY);
#ifdef USE_ETHERNET_WT32
  WiFi.onEvent(onEthEvent);  // eventos de Ethernet também chegam por aqui
  // WT32-ETH01: PHY LAN8720, endereço 1, MDC 23, MDIO 18, power 16, clock em GPIO0
  #if ESP_ARDUINO_VERSION_MAJOR >= 3
    ETH.begin(ETH_PHY_LAN8720, 1, 23, 18, 16, ETH_CLOCK_GPIO0_IN);
  #else
    ETH.begin(1, 16, 23, 18, ETH_PHY_LAN8720, ETH_CLOCK_GPIO0_IN);
  #endif
  ETH.config(ip, gw, mask, dns1);
  Serial.print("Ethernet: aguardando link");
  for (int i = 0; i < 100 && !netUp; i++) { delay(100); Serial.print('.'); }
  Serial.println();
#else
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);          // sem economia de energia: latência menor
  WiFi.setAutoReconnect(true);
  WiFi.config(ip, gw, mask, dns1);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("Wi-Fi: conectando em \"%s\"", WIFI_SSID);
  for (int i = 0; i < 300 && WiFi.status() != WL_CONNECTED; i++) { delay(100); Serial.print('.'); }
  Serial.println();
  netUp = WiFi.status() == WL_CONNECTED;
#endif
  Serial.printf("IP: %s  (%s)\n", ip.toString().c_str(), netUp ? "conectado" : "SEM CONEXAO, tentando de novo em segundo plano");
}

// ---------------------------------------------------------------------------
// Página de status
// ---------------------------------------------------------------------------
static String ipStr(uint32_t be) { return IPAddress(be).toString(); }

static String ago(uint32_t t) {
  if (!t) return "nunca";
  uint32_t s = (millis() - t) / 1000;
  if (s < 90) return String(s) + " s atr&aacute;s";
  if (s < 5400) return String(s / 60) + " min atr&aacute;s";
  return String(s / 3600) + " h atr&aacute;s";
}

static void handleSimple() {
  const Stats& s = dns.stats;
  uint32_t up = millis() / 1000;
  float pct = s.queries ? 100.0f * s.blocked / s.queries : 0;
  String h;
  h.reserve(4608);
  h += F("<!doctype html><html lang=pt-br><meta charset=utf-8><meta name=viewport content='width=device-width'>");
  h += "<meta http-equiv=refresh content=" + String(STATUS_REFRESH_SECONDS) + ";url=/simple>";
  h += F("<title>ESP32 Adblock</title>"
         "<style>body{font-family:system-ui;margin:16px;max-width:640px}td{padding:2px 10px}"
         "code{font-size:13px}.b{display:inline-block;padding:8px 14px;margin:4px 4px 0 0;border:1px solid #888;border-radius:6px;text-decoration:none;color:inherit}</style>"
         "<h2>ESP32 Adblock</h2><table>");
  h += "<tr><td>Bloqueio<td><b>" + String(dns.paused() ? "PAUSADO" : "ativo") + "</b>";
  h += "<tr><td>Lista<td>" + String(dns.block.n) + " dom&iacute;nios (" + blobStatus + ")";
  h += "<tr><td>Atualiza&ccedil;&atilde;o<td>" + String(updStatus) + " &middot; verificada " + ago(lastUpdMs);
  h += "<tr><td>Consultas<td>" + String(s.queries);
  h += "<tr><td>Bloqueadas<td>" + String(s.blocked) + " (" + String(pct, 1) + "%)";
  h += "<tr><td>Encaminhadas<td>" + String(s.forwarded) + " / respondidas " + String(s.answered);
  h += "<tr><td>Timeouts<td>" + String(s.timeouts) + " &middot; trocas de upstream " + String(s.upstreamSwitches);
  h += "<tr><td>Upstream<td>" + ipStr(dns.upstreamAddr(dns.activeUpstream()));
  h += "<tr><td>Mem&oacute;ria livre<td>" + String(ESP.getFreeHeap() / 1024) + " KB";
  h += "<tr><td>Ligado h&aacute;<td>" + String(up / 3600) + "h " + String((up / 60) % 60) + "min</table>";
  h += F("<p><a class=b href='/pause?min=5&back=/simple'>Pausar 5 min</a><a class=b href='/pause?min=60&back=/simple'>Pausar 1 h</a>"
         "<a class=b href='/resume?back=/simple'>Retomar</a><a class=b href='/update-list?back=/simple'>Atualizar lista agora</a>"
         "<a class=b href='/'>Painel completo</a></p>"
         "<h3>&Uacute;ltimos bloqueados</h3><code>");
  static char rec[DnsServer::RECENT][MAX_NAME + 1];
  int n = dns.recentBlocked(rec, DnsServer::RECENT);
  if (!n) h += "(nenhum ainda)";
  for (int i = 0; i < n; i++) { h += rec[i]; h += "<br>"; }
  h += "</code>";
  web.send(200, "text/html; charset=utf-8", h);
}

static void redirectHome() {
  // volta para a página de onde veio o clique (painel ou página simples)
  String back = web.hasArg("back") ? web.arg("back") : String("/");
  if (!back.startsWith("/")) back = "/";
  web.sendHeader("Location", back);
  web.send(303);
}

// Página "/": casca mínima que carrega o painel hospedado fora do ESP32.
static void handleRoot() {
  if (strlen(DASHBOARD_URL) == 0) { handleSimple(); return; }
  String base = DASHBOARD_URL;
  while (base.endsWith("/")) base.remove(base.length() - 1);
  String h;
  h.reserve(900);
  h += F("<!doctype html><html lang=pt-br><head><meta charset=utf-8>"
         "<meta name=viewport content='width=device-width,initial-scale=1'>"
         "<title>ESP32 Adblock</title>");
  h += "<link rel=stylesheet href='" + base + "/app.css'>";
  h += F("</head><body><div id=app><p style='font-family:system-ui;padding:24px'>Carregando o painel&hellip; "
         "Se demorar, use a <a href='/simple'>p&aacute;gina simples</a>.</p></div>");
  h += "<script src='" + base + "/app.js' onerror=\"location.replace('/simple')\"></script>";
  h += F("</body></html>");
  web.send(200, "text/html; charset=utf-8", h);
}

// /api/stats: todos os números em JSON (o painel consulta a cada poucos segundos).
static Metrics snap;  // cópia das métricas (fora da pilha: ~8 KB)
static void handleApiStats() {
  dns.snapshotMetrics(snap);
  const Stats& s = dns.stats;
  uint32_t nowMs = millis();
  uint32_t ep = (uint32_t)time(nullptr);
  bool clockOk = ep > 1700000000u;
  String o;
  o.reserve(9000);
  o += "{\"v\":1,\"uptime_s\":"; jsonNum(o, nowMs / 1000);
  o += ",\"time\":"; jsonNum(o, clockOk ? ep : 0);
  o += ",\"heap_kb\":"; jsonNum(o, ESP.getFreeHeap() / 1024);
  o += ",\"paused\":"; o += dns.paused() ? "true" : "false";
  o += ",\"paused_left_s\":"; jsonNum(o, dns.paused() ? (dns.pausedUntil - nowMs) / 1000 : 0);
  o += ",\"upstream\":"; jsonStr(o, ipStr(dns.upstreamAddr(dns.activeUpstream())).c_str());
  o += ",\"list\":{\"domains\":"; jsonNum(o, dns.block.n);
  o += ",\"status\":"; jsonStr(o, blobStatus);
  o += "},\"update\":{\"status\":"; jsonStr(o, updStatus);
  o += ",\"ago_s\":"; jsonNum(o, lastUpdMs ? (double)((nowMs - lastUpdMs) / 1000) : -1);
  o += ",\"enabled\":"; o += strlen(BLOCKLIST_URL) ? "true" : "false";
  o += "},\"totals\":{\"queries\":"; jsonNum(o, s.queries);
  o += ",\"blocked\":"; jsonNum(o, s.blocked);
  o += ",\"forwarded\":"; jsonNum(o, s.forwarded);
  o += ",\"answered\":"; jsonNum(o, s.answered);
  o += ",\"timeouts\":"; jsonNum(o, s.timeouts);
  o += ",\"malformed\":"; jsonNum(o, s.malformed);
  o += "},";
  appendMetricsJson(o, snap, nowMs, clockOk ? ep : 0);
  o += ",\"recent\":[";
  static char rec[DnsServer::RECENT][MAX_NAME + 1];
  int n = dns.recentBlocked(rec, DnsServer::RECENT);
  for (int i = 0; i < n; i++) { if (i) o += ","; jsonStr(o, rec[i]); }
  o += "]}";
  web.sendHeader("Cache-Control", "no-store");
  web.sendHeader("Access-Control-Allow-Origin", "*");
  web.send(200, "application/json", o);
}

// ---------------------------------------------------------------------------
static void dnsTask(void*) {
  for (;;) dns.poll(200);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n== ESP32 DNS Adblock ==");

  bool ok = mapBlocklist();
  Serial.printf("Lista: %s  (%u dominios)\n", blobStatus, (unsigned)dns.block.n);
  if (!ok) Serial.println("ATENCAO: sem lista o ESP32 so repassa as consultas, sem bloquear nada.");
  buildAllowlist();

  dns.blockedTtl = BLOCKED_TTL_SECONDS;
  dns.setUpstreams((uint32_t)IPAddress(UPSTREAM_PRIMARY), (uint32_t)IPAddress(UPSTREAM_SECONDARY));

  startNetwork();
  // Relógio (para o gráfico por hora). Horário de Brasília, sem horário de verão.
  configTzTime("<-03>3", "a.st1.ntp.br", "pool.ntp.org");

  if (!dns.begin(53)) {
    Serial.println("ERRO: nao consegui abrir a porta 53. Reiniciando em 5 s.");
    delay(5000);
    ESP.restart();
  }
  // tarefa própria, com prioridade um pouco maior que o loop()
  xTaskCreatePinnedToCore(dnsTask, "dns", 8192, nullptr, 5, nullptr, 1);

  web.on("/", handleRoot);
  web.on("/simple", handleSimple);
  web.on("/api/stats", handleApiStats);
  web.on("/pause", [] {
    uint32_t min = web.hasArg("min") ? web.arg("min").toInt() : 5;
    if (min < 1) min = 1;
    if (min > 24 * 60) min = 24 * 60;
    dns.pauseFor(min * 60000UL);
    redirectHome();
  });
  web.on("/resume", [] { dns.resume(); redirectHome(); });
  web.on("/update-list", [] {
    updRequested = true;
    setUpd("atualizacao pedida; aguarde ~1 min e recarregue a pagina");
    redirectHome();
  });
  web.begin();
  Serial.println("Pronto. Status em http://" + IPAddress(STATIC_IP).toString() + "/");
  if (strlen(BLOCKLIST_URL) == 0) setUpd("desligada (BLOCKLIST_URL vazia no config.h)");
}

void loop() {
  web.handleClient();
#ifndef USE_ETHERNET_WT32
  static uint32_t lastCheck = 0;
  if (millis() - lastCheck > 10000) {
    lastCheck = millis();
    netUp = WiFi.status() == WL_CONNECTED;
    if (!netUp) WiFi.reconnect();
  }
#endif

  // Atualização automática: 1 min depois de ligar e depois a cada N horas.
  // Se a última tentativa falhou, tenta de novo em 30 min.
  if (strlen(BLOCKLIST_URL) > 0) {
    bool due;
    if (!lastUpdMs) due = millis() > 60000UL;
    else if (!lastUpdOk) due = millis() - lastUpdMs > 30UL * 60000UL;
    else due = BLOCKLIST_UPDATE_HOURS > 0 &&
               millis() - lastUpdMs > (uint32_t)BLOCKLIST_UPDATE_HOURS * 3600000UL;
    if (due || updRequested) {
      bool force = updRequested;
      updRequested = false;
      updateBlocklist(force);
    }
  } else if (updRequested) {
    updRequested = false;
    setUpd("BLOCKLIST_URL nao configurada no config.h");
  }
  delay(2);
}
