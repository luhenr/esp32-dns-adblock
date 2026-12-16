import socket, struct, subprocess, sys, threading, time, os
import dns.message, dns.rdatatype, dns.query, dns.rcode
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
from build_blocklist import fnv1a64

HERE = os.path.dirname(os.path.abspath(__file__))
BLOB = sys.argv[1]
# 1) hash Python == hash C++
names = ["doubleclick.net", "a.b.c.example.com", "x", "ünïcode-not-used"[:5]]
out = subprocess.check_output([os.path.join(HERE, "hash_check")] + names, text=True).split("\n")
for n, line in zip(names, out):
    assert line.split()[1] == format(fnv1a64(n.encode()), "016x"), (n, line)
print("hash Python == C++: ok")

# 2) upstream falso: responde A 1.2.3.4 para tudo, com atraso para "slow.test"
UP = 5399
def upstream():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", UP))
    while True:
        data, addr = s.recvfrom(2048)
        q = dns.message.from_wire(data)
        name = str(q.question[0].name)
        if name.startswith("drop."): continue
        r = dns.message.make_response(q)
        if q.question[0].rdtype == dns.rdatatype.A:
            r.answer.append(dns.rrset.from_text(q.question[0].name, 300, "IN", "A", "1.2.3.4"))
        if name.startswith("slow."): threading.Timer(0.5, lambda d=r.to_wire(), a=addr: s.sendto(d, a)).start()
        else: s.sendto(r.to_wire(), addr)
threading.Thread(target=upstream, daemon=True).start()

PORT = 5353
srv = subprocess.Popen([os.path.join(HERE, "host_server"), BLOB, str(PORT), str(UP), "allowed.doubleclick.net"],
                       stdout=subprocess.PIPE, text=True)
print("servidor:", srv.stdout.readline().strip())
time.sleep(0.2)

def ask(name, t="A", **kw):
    q = dns.message.make_query(name, t, **kw)
    r = dns.query.udp(q, "127.0.0.1", port=PORT, timeout=3)
    assert r.id == q.id
    return r

def ips(r): return [rr.to_text() for rs in r.answer for rr in rs]

r = ask("doubleclick.net");               assert ips(r) == ["0.0.0.0"], r
r = ask("stats.g.doubleclick.net");       assert ips(r) == ["0.0.0.0"], r      # subdomínio
r = ask("STATS.G.DoubleClick.NET.");      assert ips(r) == ["0.0.0.0"], r      # maiúsculas
r = ask("doubleclick.net", "AAAA");       assert ips(r) == ["::"], r
r = ask("doubleclick.net", "HTTPS");      assert r.rcode() == 0 and not r.answer, r
r = ask("doubleclick.net", use_edns=0);   assert ips(r) == ["0.0.0.0"], r      # cliente com EDNS
r = ask("allowed.doubleclick.net");       assert ips(r) == ["1.2.3.4"], r      # allowlist
r = ask("notdoubleclick.net");            assert ips(r) == ["1.2.3.4"], r      # não é sufixo
r = ask("example.com");                   assert ips(r) == ["1.2.3.4"], r      # encaminhado
r = ask("www.youtube.com");               assert ips(r) == ["1.2.3.4"], r
print("respostas: ok")

# 3) concorrência: 200 consultas em paralelo, algumas lentas, IDs preservados
errs = []
def worker(i):
    try:
        name = (f"slow{i}.example.org" if i % 7 == 0 else f"h{i}.example.org")
        if i % 7 == 0: name = "slow." + name
        r = ask(name); assert ips(r) == ["1.2.3.4"]
    except Exception as e: errs.append((i, repr(e)))
th = [threading.Thread(target=worker, args=(i,)) for i in range(200)]
t0 = time.time(); [t.start() for t in th]; [t.join() for t in th]
print(f"200 consultas paralelas: {len(errs)} erros em {time.time()-t0:.2f}s", errs[:3])

# 4) pacote lixo não derruba o servidor
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
for junk in [b"", b"\x00" * 5, os.urandom(40), b"\x12\x34\x81\x80" + b"\x00" * 30]:
    s.sendto(junk, ("127.0.0.1", PORT))
# 5) upstream que não responde -> timeout limpo, servidor segue vivo
q = dns.message.make_query("drop.example.net", "A")
try: dns.query.udp(q, "127.0.0.1", port=PORT, timeout=1); print("??")
except dns.exception.Timeout: pass
assert ips(ask("doubleclick.net")) == ["0.0.0.0"]
print("lixo/timeout: ok")
time.sleep(4.5)
srv.terminate(); print(srv.communicate()[0].strip())
