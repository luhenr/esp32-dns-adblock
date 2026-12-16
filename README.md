# ESP32 DNS Adblock

Bloqueador de anúncios por DNS para a casa toda, num único ESP32. A lista de
bloqueio fica gravada na flash como **hashes FNV-1a de 64 bits ordenados**
(8 bytes por domínio, busca binária). Assim cabem ~300 mil domínios num ESP32
comum de 4 MB, sem PSRAM.

```
 PC / celulares / TV ──"qual o IP de ads.exemplo.com?"──► ESP32 ──► 0.0.0.0 (bloqueado)
                     ──"qual o IP de youtube.com?"──────► ESP32 ──► 1.1.1.1 ──► resposta
                     ══════ vídeo, páginas, downloads ═══════════════► internet (direto)
```

O ESP32 só recebe as **perguntas DNS**, pacotes de algumas centenas de bytes.
Vídeos e páginas nunca passam por ele, então **uma placa atende a casa toda**.

---

## 1. O que comprar (1 placa)

| Opção | Quando escolher | Faixa de preço (dez/2026) |
|---|---|---|
| **ESP32 DevKit V1 (ESP32-WROOM-32, 4 MB)** | Padrão. Fica perto do roteador via Wi-Fi | ~R$ 35–55 no Mercado Livre / Magalu |
| **WT32-ETH01** (ESP32 com porta de rede RJ45) | Melhor latência e estabilidade: liga por cabo no roteador | ~R$ 60–120 (Mercado Livre / AliExpress). **Não tem USB**: precisa de um adaptador USB-serial 3,3 V (FTDI/CP2102) para gravar |
| ESP32-C3 Super Mini / ESP32-S3 | Também funcionam (4 MB+) | ~R$ 35–60 |

Também vai precisar de:
- **cabo USB de dados**, não só de carga (micro-USB ou USB-C, conforme a placa);
- **fonte USB 5 V de 1 A**, por exemplo um carregador de celular velho, ou uma
  porta USB do próprio roteador.

Dicas: prefira anúncios com "CP2102" ou "CH340" (chip USB) e "4MB". Uma caixinha
plástica (~R$ 10) evita curto. Não precisa de solda nem de protoboard.

## 2. Instalar as ferramentas (no PC)

1. **Arduino IDE 2** → https://www.arduino.cc/en/software
2. Na IDE: *Arquivo → Preferências → URLs adicionais*:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
3. *Ferramentas → Placa → Gerenciador de Placas* → instale **esp32 (Espressif)**.
4. **Python 3** (https://python.org) e, num terminal: `pip install esptool`
5. Se o Windows não reconhecer a placa, instale o driver CP210x ou CH340 (veja qual chip aparece no anúncio).

## 3. Configurar e gravar o firmware

1. Abra `firmware/esp32_dns_adblock/esp32_dns_adblock.ino` na Arduino IDE.
2. Edite a aba **config.h**:
   - `WIFI_SSID` / `WIFI_PASSWORD`: a rede precisa ser **2,4 GHz**;
   - `STATIC_IP`: um IP fixo para o ESP32. Veja o IP do roteador (no Windows:
     `ipconfig` → "Gateway padrão"; ex.: `192.168.0.1`) e use o mesmo começo
     com um final alto que o roteador não distribua (ex.: `192.168.0.53`);
   - `GATEWAY_IP`: o IP do roteador.
3. *Ferramentas → Placa*: **ESP32 Dev Module** (ou a sua: "ESP32C3 Dev Module",
   "ESP32S3 Dev Module"...). *Flash Size*: **4MB**.
   O `partitions.csv` da pasta é usado automaticamente.
4. Escolha a porta (COMx) e clique em **Carregar**.
   Se travar em "Connecting...", segure o botão **BOOT** da placa até começar.

## 4. Gerar e gravar a lista em hash

Feche o Monitor Serial da IDE e rode, na pasta `tools/`:

```bash
python build_blocklist.py --port COM3        # Windows (troque COM3 pela sua porta)
python3 build_blocklist.py --port /dev/ttyUSB0   # Linux
```

O script baixa a lista, gera os hashes e grava o `blocklist.bin` no endereço
`0x190000` da flash. Depois aperte **EN/RST** na placa. No Monitor Serial
(115200) deve aparecer `Lista: ok (238408 dominios)` e o IP.

Listas disponíveis (`--list`, pode repetir para somar):

| Atalho | Conteúdo | Domínios |
|---|---|---|
| `hagezi-pro` (padrão) | anúncios, rastreadores, telemetria, golpes | ~238 mil |
| `hagezi-multi` | versão mais leve, quebra menos coisas | ~178 mil |
| `stevenblack` | clássica (hosts), anúncios + malware | ~90 mil (49 mil após tirar subdomínios) |
| URL ou arquivo `.txt` | qualquer lista hosts, de domínios ou `\|\|dominio^` | — |

`hagezi-pro` + `stevenblack` juntas dão ~259 mil domínios, 81% da partição.
Para atualizar a lista (sugestão: 1×/mês), rode o mesmo comando de novo. O
firmware não precisa ser regravado.

## 4b. Atualização automática da lista pelo Wi-Fi (GitHub Actions)

Assim a placa não precisa mais voltar ao PC. O GitHub gera o `blocklist.bin`
todo dia e publica num endereço fixo, e o ESP32 baixa sozinho:

- 1 minuto depois de ligar;
- a cada `BLOCKLIST_UPDATE_HOURS` horas (padrão 24);
- quando você clica em **Atualizar lista agora** na página de status.

A verificação é barata: o ESP32 manda o `ETag` da última versão e, se nada
mudou, o GitHub responde "304" sem enviar o arquivo. Durante o download (~30 s)
o bloqueio fica desligado e o ESP32 só repassa as consultas, então a internet
continua funcionando. Se o download cair no meio, a lista fica vazia até a
próxima tentativa, 30 minutos depois; ela nunca fica corrompida.

**Configuração (uma vez):**

1. Crie um repositório **público** no GitHub, por exemplo `esp32-dns-adblock`.
2. Envie esta pasta para ele. O `.gitignore` impede que o `config.h`, que tem a
   senha do Wi-Fi, seja publicado:
   ```
   git init -b main
   git add .
   git status        # confira: config.h NÃO pode aparecer na lista
   git commit -m "ESP32 DNS adblock"
   git remote add origin https://github.com/SEU_USUARIO/esp32-dns-adblock.git
   git push -u origin main
   ```
3. No GitHub, abra **Actions → Atualizar blocklist → Run workflow**. Em cerca de 1 min
   aparece o branch `blocklist` com o `blocklist.bin`. Depois disso, o workflow roda sozinho todo dia.
4. No `config.h`, adicione (ou ajuste) estas linhas:
   ```cpp
   #define BLOCKLIST_URL "https://raw.githubusercontent.com/SEU_USUARIO/esp32-dns-adblock/blocklist/blocklist.bin"
   #define BLOCKLIST_UPDATE_HOURS 24
   ```
5. Grave o firmware pela última vez com o cabo. As próximas listas chegam pelo Wi-Fi.

Para mudar quais listas são usadas, edite a linha `LISTS:` do arquivo
`.github/workflows/blocklist.yml`, por exemplo `"hagezi-pro stevenblack"`. A
`tools/allowlist.txt` do repositório também é aplicada automaticamente.

Observações:
- O GitHub pode pausar workflows agendados de repositórios sem atividade por 60 dias
  e avisa por e-mail. Basta reativar na aba Actions.
- O download usa HTTPS sem verificar o certificado (`setInsecure`), porque o ESP32
  não guarda os certificados raiz. O arquivo é só uma lista de hashes conferida pelo
  firmware (formato, tamanho e ordem). No pior caso, alguém na sua rede poderia
  fazer o ESP32 bloquear domínios errados, mas não executar código nele.
- Se a IDE reclamar que o sketch ficou grande demais ("Sketch too big"), escolha
  **Tools → Partition Scheme → Huge APP**. Isso só muda o limite do aviso; o
  `partitions.csv` da pasta continua valendo.

## 4c. Painel (visual hospedado no GitHub Pages)

A página `http://192.168.0.250/` é só uma "casca" que carrega o visual (`docs/app.js`,
`docs/app.css` e `docs/categories.js`) do GitHub Pages. Os números vêm do ESP32 em
`/api/stats` (JSON). Para mudar o visual, edite os arquivos de `docs/` e dê push:
o ESP32 passa a carregar a versão nova (o cache do GitHub pode levar ~10 min).
**Não é preciso regravar a placa.**

O painel mostra: consultas e bloqueios por hora (últimas 24 h), o que foi
bloqueado por tipo (anúncios, rastreamento, telemetria...) e por empresa, os
aparelhos (com nomes que você dá, salvos no navegador), os domínios mais
bloqueados e mais acessados, e os últimos bloqueados.

**Ativar (uma vez):**
1. No GitHub: **Settings → Pages → Build and deployment → Source: Deploy from a branch**,
   branch **main**, pasta **/docs**, Save. Em ~1 min o endereço
   `https://SEU_USUARIO.github.io/esp32-dns-adblock/` mostra o painel com dados de demonstração.
2. No `config.h`: `#define DASHBOARD_URL "https://SEU_USUARIO.github.io/esp32-dns-adblock"`.
3. Grave o firmware (com o cabo, uma última vez).

Observações:
- As categorias ficam em `docs/categories.js`: cada regra é `[sufixo, empresa, tipo]`.
- Os tipos e empresas são calculados sobre os 40 domínios mais bloqueados
  (contagem aproximada pelo algoritmo Space-Saving, com memória fixa de ~8 KB no ESP32).
- Só entram as consultas que passam pelo ESP32 (IPv4). As que vão pelo IPv6 para o
  AdGuard também são bloqueadas, mas não aparecem aqui.
- Os dados ficam na memória do ESP32 e zeram quando ele reinicia.
- Sem internet ou sem o GitHub, a página cai para `/simple`, a página embutida.
- O gráfico por hora aparece depois que o ESP32 acerta o relógio pela internet (NTP),
  alguns segundos após ligar.

## 5. Fazer os aparelhos usarem o ESP32

### Opção A: no roteador (vale para todos os aparelhos de uma vez)
Entre no painel do roteador (geralmente `http://192.168.0.1` ou `192.168.1.1`,
com usuário e senha na etiqueta) e procure **LAN → DHCP → Servidor DNS**:
- **DNS primário** = IP do ESP32 (ex.: `192.168.0.53`);
- **DNS secundário**: deixe **vazio** ou repita o IP do ESP32. Se você puser
  `8.8.8.8`, os aparelhos vão usá-lo às vezes e os anúncios voltam.

Depois desligue e religue o Wi-Fi de cada aparelho para pegar a configuração nova.

> Roteadores de operadora (Vivo, Claro, TIM...) muitas vezes **não deixam**
> trocar o DNS do DHCP. Nesse caso use a opção B. Com 4 aparelhos, é rápido.

### Opção B: em cada aparelho
- **Windows**: Configurações → Rede e Internet → Wi-Fi/Ethernet → sua rede →
  Atribuição de servidor DNS → Editar → Manual → IPv4 → DNS preferencial = IP do ESP32.
- **Android**: Wi-Fi → engrenagem da rede → Configurações de IP: **Estático**
  → DNS 1 = IP do ESP32 (preencha IP do celular, gateway e prefixo 24).
  Em *Configurações → Rede → DNS privado*, deixe **Desativado** ou **Automático**.
  Se estiver com um nome de host (ex.: dns.google), ele ignora o ESP32.
- **iPhone**: Ajustes → Wi-Fi → (i) da rede → Configurar DNS → **Manual** →
  apague os outros e adicione o IP do ESP32. Desative a *Retransmissão Privada do iCloud*,
  que ignora o DNS local no Safari.
- **TV**: Configurações → Rede → Status/Configurações IP → DNS **manual** = IP do ESP32.

### Navegadores
Chrome/Edge: em *Configurações → Privacidade → Usar DNS seguro*, deixe
desativado ou "Com seu provedor atual". Firefox: *Configurações → Privacidade →
DNS sobre HTTPS* → **Desativado**. Se o navegador usar DNS-over-HTTPS próprio, ele passa por cima do ESP32.

### IPv6 (importante em Vivo/Claro)
Se o roteador entrega IPv6, os aparelhos podem receber também um DNS IPv6 do
próprio roteador e passar a usá-lo. Se os anúncios continuarem, desative o IPv6
na LAN do roteador ou configure o DNS manual também no IPv6 do aparelho.

## 6. Conferir se está funcionando

- Abra `http://IP_DO_ESP32/` no navegador. A página de status mostra consultas,
  bloqueios, os últimos domínios bloqueados e botões para **pausar 5 min / 1 h**
  (útil quando algum site quebra).
- No PC: `nslookup doubleclick.net 192.168.0.53` deve responder `0.0.0.0`.
- Se algo legítimo quebrar: pegue o domínio em "Últimos bloqueados" e adicione
  na `ALLOWLIST` do `config.h` (libera os subdomínios também) e regrave o firmware,
  ou em `tools/allowlist.txt` e regrave só a lista.

## 7. O que DNS bloqueia e o que não bloqueia

| Bloqueia bem | **Não** bloqueia |
|---|---|
| Banners e pop-ups em sites | **Anúncios do YouTube** (vêm do mesmo domínio que o vídeo) |
| Anúncios dentro de apps e jogos de celular | Anúncios patrocinados do Instagram/Facebook/TikTok |
| Rastreadores e telemetria (inclusive da TV) | Aparelho com DNS fixo no código (algumas TVs usam `8.8.8.8` direto) |
| Domínios de golpe/malware | Navegador ou app usando DNS-over-HTTPS próprio |

Para o YouTube no PC, use uma extensão no navegador (ex.: uBlock Origin) junto com o ESP32.

## 8. Detalhes técnicos

- **Hash**: FNV-1a 64 bits. Com 260 mil entradas, a chance de um domínio
  qualquer colidir por acaso é ~1,4 × 10⁻¹⁴. Com 32 bits seria ~1 em 17 mil consultas.
- **Busca**: o domínio e cada domínio-pai são testados (`a.b.ads.com`,
  `b.ads.com`, `ads.com`, `com`), cada um com uma busca binária (~18 passos).
  Por isso o script remove subdomínios redundantes da lista.
- **Memória**: a lista é lida direto da flash (`esp_partition_mmap`) e não usa RAM.
- **Respostas de bloqueio**: A → `0.0.0.0`, AAAA → `::`, outros tipos (inclusive
  HTTPS/SVCB) → NOERROR vazio. O TTL é configurável.
- **Encaminhamento**: até 64 consultas em trânsito, com ID trocado por um
  aleatório e só aceitando resposta do upstream configurado. Depois de 3
  timeouts seguidos, troca para o DNS secundário.
- **Partições** (4 MB): nvs, otadata, app 1,5 MB em `0x10000`, lista 2,44 MB em `0x190000`.
- **Formato do `blocklist.bin`**: `"ADBH"`, versão u32, quantidade u32, reservado u32,
  depois N × u64 little-endian em ordem crescente.

Arquivos:
```
firmware/esp32_dns_adblock/  esp32_dns_adblock.ino  config.h (local)  config.example.h  dns_core.h  dns_server.h  metrics.h  partitions.csv
docs/                        app.js  app.css  categories.js  index.html  demo.js (painel no GitHub Pages)
.github/workflows/           blocklist.yml (gera a lista todo dia)
tools/                       build_blocklist.py  allowlist.txt
tests/                       testes no PC (mesmo código do servidor, via UDP de verdade)
```

Para rodar os testes no Linux:
`g++ -std=c++17 -O2 -o tests/host_server tests/host_server.cpp && g++ -std=c++17 -o tests/hash_check tests/hash_check.cpp && python3 tools/build_blocklist.py --out /tmp/b.bin && pip install dnspython && python3 tests/test_e2e.py /tmp/b.bin`
