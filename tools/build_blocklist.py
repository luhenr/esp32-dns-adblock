#!/usr/bin/env python3
"""
Gera o blocklist.bin para o ESP32 DNS Adblock.

  1. baixa (ou lê de arquivo) uma ou mais listas de bloqueio;
  2. normaliza os domínios (hosts, lista simples ou "||dominio^" do AdGuard);
  3. remove os da allowlist e os subdomínios redundantes (o ESP32 já bloqueia
     subdomínios de quem está na lista);
  4. calcula o hash FNV-1a de 64 bits de cada domínio, ordena e grava o binário;
  5. opcionalmente grava direto na flash do ESP32 com o esptool.

Uso típico:
  python build_blocklist.py                      # lista padrão (HaGeZi Multi PRO)
  python build_blocklist.py --port COM3          # gera e já grava no ESP32 (Windows)
  python build_blocklist.py --port /dev/ttyUSB0  # idem no Linux
  python build_blocklist.py --list stevenblack --list minha_lista.txt

Só usa a biblioteca padrão do Python 3.8+ (o esptool só é preciso para --port).
"""
import argparse
import os
import re
import struct
import subprocess
import sys
import urllib.request

PRESETS = {
    # Anúncios, rastreadores, telemetria, golpes. Feita para bloqueio por sufixo.
    "hagezi-pro": "https://raw.githubusercontent.com/hagezi/dns-blocklists/main/wildcard/pro-onlydomains.txt",
    # Versão mais leve (menos chance de quebrar algum site/app).
    "hagezi-multi": "https://raw.githubusercontent.com/hagezi/dns-blocklists/main/wildcard/multi-onlydomains.txt",
    # Clássica, formato hosts (anúncios + malware).
    "stevenblack": "https://raw.githubusercontent.com/StevenBlack/hosts/master/hosts",
}
DEFAULT_LISTS = ["hagezi-pro"]

PARTITION_OFFSET = 0x190000  # tem que bater com partitions.csv
PARTITION_SIZE = 0x270000
MAGIC = b"ADBH"
VERSION = 1

FNV_OFFSET = 0xCBF29CE484222325
FNV_PRIME = 0x100000001B3
MASK64 = (1 << 64) - 1

IGNORE = {
    "localhost", "localhost.localdomain", "local", "broadcasthost",
    "ip6-localhost", "ip6-loopback", "ip6-localnet", "ip6-mcastprefix",
    "ip6-allnodes", "ip6-allrouters", "ip6-allhosts", "0.0.0.0",
}
LABEL_RE = re.compile(r"^[a-z0-9_]([a-z0-9_-]{0,61}[a-z0-9_])?$")
IPV4_RE = re.compile(r"^\d{1,3}(\.\d{1,3}){3}$")
ADBLOCK_RE = re.compile(r"^\|\|([^\^/$|]+)\^(\$important)?$")


def fnv1a64(data: bytes) -> int:
    h = FNV_OFFSET
    for b in data:
        h ^= b
        h = (h * FNV_PRIME) & MASK64
    return h


def normalize(token: str):
    d = token.strip().lower().rstrip(".")
    if d.startswith("*."):
        d = d[2:]
    d = d.lstrip(".")
    if not d or d in IGNORE or IPV4_RE.match(d) or ":" in d:
        return None
    if not d.isascii():
        try:
            d = d.encode("idna").decode("ascii")
        except UnicodeError:
            return None
    if len(d) > 253:
        return None
    labels = d.split(".")
    if not all(LABEL_RE.match(l) for l in labels):
        return None
    return d


def parse_lines(lines):
    """Aceita formato hosts, um domínio por linha ou regras simples ||dominio^."""
    for raw in lines:
        line = raw.split("#", 1)[0].strip()
        if not line or line.startswith("!") or line.startswith("["):
            continue
        m = ADBLOCK_RE.match(line)
        if m:
            yield m.group(1)
            continue
        if line.startswith(("@@", "||", "/")) or "$" in line:
            continue  # regras de AdGuard que não são de domínio puro
        parts = line.split()
        if len(parts) >= 2 and (IPV4_RE.match(parts[0]) or ":" in parts[0]):
            yield from parts[1:]  # formato hosts
        elif len(parts) == 1:
            yield parts[0]


def read_source(src: str):
    url = PRESETS.get(src, src)
    if re.match(r"^https?://", url):
        print(f"  baixando {url}")
        req = urllib.request.Request(url, headers={"User-Agent": "esp32-dns-adblock"})
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.read().decode("utf-8", "replace").splitlines()
    print(f"  lendo {url}")
    with open(url, encoding="utf-8", errors="replace") as f:
        return f.read().splitlines()


def parents(d: str):
    """Domínios-pai de d, do mais próximo ao TLD (ex.: a.b.c -> b.c, c)."""
    i = d.find(".")
    while i != -1:
        yield d[i + 1:]
        i = d.find(".", i + 1)


def build(sources, allow_file, keep_subdomains=False):
    domains = set()
    for src in sources:
        before = len(domains)
        for tok in parse_lines(read_source(src)):
            d = normalize(tok)
            if d:
                domains.add(d)
        print(f"    +{len(domains) - before} domínios")

    allow = set()
    if allow_file and os.path.exists(allow_file):
        allow = {d for d in (normalize(t) for t in parse_lines(read_source(allow_file))) if d}

    removed_allow = len(domains & allow)
    domains -= allow
    for a in sorted(allow):
        for p in parents(a):
            if p in domains:
                print(f"  aviso: '{a}' está liberado, mas o pai '{p}' está na lista. "
                      f"Coloque '{a}' também na ALLOWLIST do config.h.")

    redundant = 0
    if not keep_subdomains:
        kept = set()
        for d in domains:
            if any(p in domains for p in parents(d)):
                redundant += 1
            else:
                kept.add(d)
        domains = kept

    hashes = sorted({fnv1a64(d.encode("ascii")) for d in domains})
    collisions = len(domains) - len(hashes)
    return domains, hashes, removed_allow, redundant, collisions


def write_blob(path, hashes):
    with open(path, "wb") as f:
        f.write(MAGIC + struct.pack("<III", VERSION, len(hashes), 0))
        f.write(struct.pack(f"<{len(hashes)}Q", *hashes))
    return os.path.getsize(path)


def flash(port, path, offset, baud):
    cmd = [sys.executable, "-m", "esptool", "--port", port, "--baud", str(baud),
           "write_flash", hex(offset), path]
    print("  " + " ".join(cmd))
    try:
        subprocess.run(cmd, check=True)
    except FileNotFoundError:
        sys.exit("esptool não encontrado. Instale com:  pip install esptool")
    except subprocess.CalledProcessError as e:
        sys.exit(f"esptool falhou (código {e.returncode}). Feche o Monitor Serial da "
                 "Arduino IDE e confira a porta.")


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--list", action="append", dest="lists",
                    help=f"URL, arquivo local ou atalho ({', '.join(PRESETS)}). Pode repetir.")
    ap.add_argument("--allow", default=os.path.join(here, "allowlist.txt"),
                    help="arquivo com domínios para nunca bloquear (padrão: allowlist.txt)")
    ap.add_argument("--out", default=os.path.join(here, "blocklist.bin"))
    ap.add_argument("--keep-subdomains", action="store_true",
                    help="não remove subdomínios redundantes (ocupa mais espaço)")
    ap.add_argument("--port", help="porta serial do ESP32 para gravar logo em seguida (ex.: COM3)")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--offset", type=lambda x: int(x, 0), default=PARTITION_OFFSET)
    ap.add_argument("--partition-size", type=lambda x: int(x, 0), default=PARTITION_SIZE)
    a = ap.parse_args()

    print("Lendo listas...")
    domains, hashes, rm_allow, redundant, coll = build(a.lists or DEFAULT_LISTS, a.allow, a.keep_subdomains)
    size = 16 + 8 * len(hashes)
    print(f"\nDomínios finais: {len(hashes):,}  (liberados: {rm_allow}, subdomínios redundantes "
          f"removidos: {redundant:,}, colisões de hash: {coll})")
    print(f"Tamanho: {size / 1024:.0f} KB de {a.partition_size / 1024:.0f} KB da partição "
          f"({100 * size / a.partition_size:.0f}%)")
    if size > a.partition_size:
        sys.exit("ERRO: a lista não cabe na partição. Use uma lista menor (ex.: --list hagezi-multi).")

    write_blob(a.out, hashes)
    print(f"Gravado: {a.out}")
    if a.port:
        print("\nGravando na flash do ESP32...")
        flash(a.port, a.out, a.offset, a.baud)
        print("Pronto. Aperte o botão EN/RST do ESP32 (ou desconecte e reconecte) para carregar a lista.")
    else:
        print(f"\nPara gravar:  python -m esptool --port <PORTA> write_flash {hex(a.offset)} \"{a.out}\"")


if __name__ == "__main__":
    main()
