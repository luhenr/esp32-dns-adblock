// config.example.h — modelo. Copie para config.h e edite (o config.h não vai para o Git).
#pragma once

// ---- Rede Wi-Fi (2,4 GHz; o ESP32 não conecta em 5 GHz) --------------------
#define WIFI_SSID     "NOME_DA_SUA_REDE"
#define WIFI_PASSWORD "SENHA_DA_SUA_REDE"

// ---- Placa com cabo de rede (WT32-ETH01) -----------------------------------
// Descomente para usar Ethernet em vez de Wi-Fi (recomendado se a placa for
// ficar ao lado do roteador: latência menor e sem quedas de Wi-Fi).
// #define USE_ETHERNET_WT32

// ---- IP fixo do ESP32 -------------------------------------------------------
// Escolha um IP da sua rede FORA da faixa que o roteador distribui por DHCP
// (ou reserve este IP no roteador). Exemplo para roteador em 192.168.0.1:
#define STATIC_IP   192, 168, 0, 250
#define GATEWAY_IP  192, 168, 0, 1
#define SUBNET_MASK 255, 255, 255, 0

// ---- DNS de cima (para onde vão as consultas NÃO bloqueadas) ---------------
// Cloudflare 1.1.1.1 e Quad9 9.9.9.9. Troque à vontade (ex.: 8.8.8.8).
#define UPSTREAM_PRIMARY   1, 1, 1, 1
#define UPSTREAM_SECONDARY 9, 9, 9, 9

// ---- Comportamento ----------------------------------------------------------
#define BLOCKED_TTL_SECONDS 60   // por quanto tempo o aparelho guarda o "bloqueado"
#define STATUS_PAGE_PORT    80   // página http://IP_DO_ESP32/
#define STATUS_REFRESH_SECONDS 10  // a página de status se atualiza sozinha a cada N s

// ---- Atualização automática da lista pelo Wi-Fi ----------------------------
// URL do blocklist.bin gerado pelo GitHub Actions (ver README). Vazio = desligado.
#define BLOCKLIST_URL "https://raw.githubusercontent.com/SEU_USUARIO/esp32-dns-adblock/blocklist/blocklist.bin"
#define BLOCKLIST_UPDATE_HOURS 24  // de quanto em quanto tempo verificar

// ---- Painel bonito (GitHub Pages) -------------------------------------------
// Endereço onde estão app.js e app.css (pasta docs/ do repositório). Vazio = só
// a página simples. Mudou o visual? Dê push: não precisa regravar a placa.
#define DASHBOARD_URL "https://SEU_USUARIO.github.io/esp32-dns-adblock"


// ---- Lista de liberação (allowlist) -----------------------------------------
// Domínios que NUNCA serão bloqueados, mesmo que estejam na lista.
// Vale também para os subdomínios (liberar "exemplo.com" libera "a.exemplo.com").
// Se algo quebrar, veja o domínio na página de status e coloque aqui.
static const char* const ALLOWLIST[] = {
  // "s.youtube.com",          // histórico do YouTube
  // "dl.google.com",
  "localhost",
};
