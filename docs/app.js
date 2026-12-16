/* Painel do ESP32 Adblock.
 * Carregado pela página "/" do ESP32; lê /api/stats a cada 5 s.
 * Para mudar o visual, edite este arquivo (e app.css/categories.js) e dê push:
 * o GitHub Pages publica e o ESP32 passa a carregar a versão nova (pode levar
 * ~10 min por causa do cache do GitHub). Nada precisa ser regravado na placa.
 */
(function () {
  "use strict";

  var REFRESH_MS = 5000;
  var API = window.ADB_API || "/api/stats";
  var source = window.ADB_SOURCE || function () {
    return fetch(API, { cache: "no-store" }).then(function (r) {
      if (!r.ok) throw new Error("HTTP " + r.status);
      return r.json();
    });
  };

  // ---------------------------------------------------------------- utilidades
  function el(tag, attrs, kids) {
    var e = document.createElement(tag);
    if (attrs) for (var k in attrs) {
      if (k === "text") e.textContent = attrs[k];
      else if (k === "class") e.className = attrs[k];
      else if (k.slice(0, 2) === "on") e.addEventListener(k.slice(2), attrs[k]);
      else e.setAttribute(k, attrs[k]);
    }
    (kids || []).forEach(function (c) { if (c != null) e.appendChild(typeof c === "string" ? document.createTextNode(c) : c); });
    return e;
  }
  function svgEl(tag, attrs) {
    var e = document.createElementNS("http://www.w3.org/2000/svg", tag);
    for (var k in attrs || {}) e.setAttribute(k, attrs[k]);
    return e;
  }
  var nf = new Intl.NumberFormat("pt-BR");
  function fmt(n) { return nf.format(Math.round(n || 0)); }
  function compact(n) {
    n = n || 0;
    if (n >= 1e6) return (n / 1e6).toFixed(n >= 1e7 ? 0 : 1).replace(".", ",") + " mi";
    if (n >= 1e4) return Math.round(n / 1e3) + " mil";
    return fmt(n);
  }
  function pct(a, b) { return b ? (100 * a / b) : 0; }
  function pctStr(x) { return x.toFixed(x < 10 ? 1 : 0).replace(".", ",") + "%"; }
  function ago(s) {
    if (s == null || s < 0) return "nunca";
    if (s < 60) return "agora";
    if (s < 3600) return "há " + Math.round(s / 60) + " min";
    if (s < 86400) return "há " + Math.round(s / 3600) + " h";
    return "há " + Math.round(s / 86400) + " d";
  }
  function dur(s) {
    var d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60);
    return (d ? d + "d " : "") + (d || h ? h + "h " : "") + m + "min";
  }

  // Nomes dos aparelhos (guardados neste navegador)
  var NAMES_KEY = "adb-device-names";
  function loadNames() { try { return JSON.parse(localStorage.getItem(NAMES_KEY) || "{}"); } catch (e) { return {}; } }
  function saveNames(n) { try { localStorage.setItem(NAMES_KEY, JSON.stringify(n)); } catch (e) { /* sem armazenamento */ } }
  var names = loadNames();

  // ---------------------------------------------------------------- dica
  var tip = el("div", { class: "tip", role: "tooltip" });
  function showTip(evt, title, rows) {
    tip.textContent = "";
    tip.appendChild(el("div", { class: "t", text: title }));
    rows.forEach(function (r) {
      tip.appendChild(el("div", { class: "r" }, [
        r.color ? el("i", { class: "k", style: "background:" + r.color }) : null,
        el("b", { text: r.value }), el("span", { class: "muted", text: r.label })
      ]));
    });
    var x = evt.clientX, y = evt.clientY;
    if (x === undefined) { var b = evt.target.getBoundingClientRect(); x = b.left + b.width / 2; y = b.top; }
    tip.classList.add("on");
    var w = tip.offsetWidth, hgt = tip.offsetHeight;
    tip.style.left = Math.max(8, Math.min(window.innerWidth - w - 8, x + 12)) + "px";
    tip.style.top = Math.max(8, y - hgt - 12) + "px";
  }
  function hideTip() { tip.classList.remove("on"); }
  function cssVar(n) { return getComputedStyle(document.documentElement).getPropertyValue(n).trim(); }

  // ---------------------------------------------------------------- gráficos
  // Colunas empilhadas por hora: liberadas (base) + bloqueadas (topo).
  function hourChart(hours) {
    if (!hours || !hours.length) {
      return el("div", { class: "empty", text: "Aguardando o relógio do ESP32 sincronizar (NTP). Os dados por hora aparecem em instantes." });
    }
    // largura real do cartão, para o texto do eixo ficar em 11px de verdade
    var avail = Math.min(document.documentElement.clientWidth, 1180) - 32 - 34;
    var W = Math.max(280, avail), H = W < 500 ? 180 : 220, L = 40, R = 4, T = 8, B = 24;
    var max = Math.max.apply(null, hours.map(function (h) { return h.q; }).concat([1]));
    var step = niceStep(max / 4), top = Math.ceil(max / step) * step;
    var svg = svgEl("svg", { viewBox: "0 0 " + W + " " + H, width: W, height: H, role: "img", "aria-label": "Consultas por hora nas últimas 24 horas" });
    var ph = H - T - B, pw = W - L - R, band = pw / hours.length, bw = Math.min(24, band * 0.7);
    for (var v = 0; v <= top; v += step) {
      var y = T + ph - ph * v / top;
      svg.appendChild(svgEl("line", { x1: L, x2: W - R, y1: y, y2: y, class: v ? "gridline" : "baseline" }));
      var t = svgEl("text", { x: L - 8, y: y + 4, "text-anchor": "end", class: "tick" }); t.textContent = compact(v); svg.appendChild(t);
    }
    var c1 = cssVar("--series-1"), c2 = cssVar("--series-2");
    hours.forEach(function (h, i) {
      var x = L + band * i + (band - bw) / 2, ok = h.q - h.b;
      var hOk = ph * ok / top, hB = ph * h.b / top, base = T + ph;
      var d = new Date(h.t * 1000), label = String(d.getHours()).padStart(2, "0") + "h";
      // liberadas (embaixo), espaço de 2px, bloqueadas (em cima, ponta arredondada)
      var gap = (hOk > 0 && hB > 0) ? 2 : 0;
      if (hOk > 0) svg.appendChild(roundedTop(x, base - hOk, bw, hOk, hB > 0 ? 0 : 4, c1));
      if (hB > 0) svg.appendChild(roundedTop(x, base - hOk - gap - hB, bw, hB, 4, c2));
      var every = W < 500 ? 6 : 3;
      if (i % every === 0 || i === hours.length - 1) {
        var tx = svgEl("text", { x: x + bw / 2, y: H - 6, "text-anchor": "middle", class: "tick" }); tx.textContent = label; svg.appendChild(tx);
      }
      var hit = svgEl("rect", { x: L + band * i, y: T, width: band, height: ph, class: "hit", tabindex: "0" });
      var hl = svgEl("rect", { x: L + band * i, y: T, width: band, height: ph, class: "col-hl" });
      var rows = [
        { color: c2, value: fmt(h.b), label: "bloqueadas (" + pctStr(pct(h.b, h.q)) + ")" },
        { color: c1, value: fmt(ok), label: "liberadas" },
        { value: fmt(h.q), label: "total" }
      ];
      var title = label + " – " + String((d.getHours() + 1) % 24).padStart(2, "0") + "h";
      hit.addEventListener("pointermove", function (e) { showTip(e, title, rows); });
      hit.addEventListener("focus", function (e) { showTip(e, title, rows); });
      hit.addEventListener("pointerleave", hideTip); hit.addEventListener("blur", hideTip);
      svg.appendChild(hit);
      svg.appendChild(hl); // destaque fica logo após o alvo (CSS .hit:hover + .col-hl)
    });
    return svg;
  }
  function roundedTop(x, y, w, h, r, color) {
    r = Math.min(r, h, w / 2);
    var d = "M" + x + "," + (y + h) + "V" + (y + r) + "Q" + x + "," + y + " " + (x + r) + "," + y +
      "H" + (x + w - r) + "Q" + (x + w) + "," + y + " " + (x + w) + "," + (y + r) + "V" + (y + h) + "Z";
    return svgEl("path", { d: d, fill: color });
  }
  function niceStep(raw) {
    if (raw <= 0) return 1;
    var p = Math.pow(10, Math.floor(Math.log10(raw))), m = raw / p;
    return (m <= 1 ? 1 : m <= 2 ? 2 : m <= 5 ? 5 : 10) * p;
  }

  // Barras horizontais (uma série): nome, barra, valor na ponta.
  function hbars(items, total) {
    if (!items.length) return el("div", { class: "empty", text: "Nada bloqueado ainda." });
    var max = items[0].n || 1, box = el("div");
    items.forEach(function (it) {
      var bar = el("div", { class: "bar", style: "width:" + Math.max(1, 100 * it.n / max) * 0.8 + "%" });
      var row = el("div", { class: "hbar-row", tabindex: "0" }, [
        el("div", { class: "name", text: it.name, title: it.name }),
        el("div", { class: "track" }, [bar, el("span", { class: "val", text: fmt(it.n) })])
      ]);
      var rows = [{ color: cssVar("--series-2"), value: fmt(it.n), label: "bloqueios (" + pctStr(pct(it.n, total)) + ")" }];
      if (it.detail) rows.push({ value: "", label: it.detail });
      row.addEventListener("pointermove", function (e) { showTip(e, it.name, rows); });
      row.addEventListener("focus", function (e) { showTip(e, it.name, rows); });
      row.addEventListener("pointerleave", hideTip); row.addEventListener("blur", hideTip);
      box.appendChild(row);
    });
    return box;
  }

  // ---------------------------------------------------------------- seções
  function tiles(s) {
    var active = (s.clients || []).filter(function (c) { return c.seen_s < 600; }).length;
    var t = s.totals;
    var lat = s.latency_ms && s.latency_ms.n ? Math.round(s.latency_ms.avg) + " ms" : "–";
    function tile(label, value, note) {
      return el("div", { class: "tile" }, [el("div", { class: "label", text: label }), el("div", { class: "value", text: value }), el("div", { class: "note", text: note })]);
    }
    return el("div", { class: "tiles" }, [
      tile("Consultas", compact(t.queries), "desde que ligou (" + dur(s.uptime_s) + ")"),
      tile("Bloqueadas", compact(t.blocked), pctStr(pct(t.blocked, t.queries)) + " do total"),
      tile("Aparelhos ativos", String(active), "nos últimos 10 min · " + (s.clients || []).length + " no total"),
      tile("Resposta do DNS", lat, "média das consultas liberadas"),
      tile("Lista de bloqueio", compact(s.list.domains), s.update.enabled ? "verificada " + ago(s.update.ago_s) : "atualização automática desligada")
    ]);
  }

  function categorize(top) {
    var C = window.ADB_CATEGORIZE || function () { return { category: "Outros", company: null }; };
    var cats = {}, comps = {}, total = 0, rows = [];
    top.forEach(function (e) {
      var c = C(e.d);
      total += e.n;
      cats[c.category] = (cats[c.category] || 0) + e.n;
      var comp = c.company || "Outras empresas";
      comps[comp] = (comps[comp] || 0) + e.n;
      rows.push({ d: e.d, n: e.n, category: c.category, company: c.company });
    });
    function toList(o) { return Object.keys(o).map(function (k) { return { name: k, n: o[k] }; }).sort(function (a, b) { return b.n - a.n; }); }
    var compList = toList(comps), other = compList.filter(function (x) { return x.name === "Outras empresas"; });
    compList = compList.filter(function (x) { return x.name !== "Outras empresas"; }).slice(0, 8).concat(other);
    return { cats: toList(cats), comps: compList, total: total, rows: rows };
  }

  function devicesTable(clients, onRename) {
    if (!clients.length) return el("div", { class: "empty", text: "Nenhum aparelho ainda." });
    var sorted = clients.slice().sort(function (a, b) { return b.q - a.q; });
    var tb = el("tbody");
    sorted.forEach(function (c) {
      var p = pct(c.b, c.q), nm = names[c.ip];
      var editBtn = el("button", { class: "edit", "aria-label": "Dar nome ao aparelho " + c.ip, title: "Dar nome", text: "✎",
        onclick: function () { var v = prompt("Nome para " + c.ip + " (ex.: TV da sala):", nm || ""); if (v !== null) onRename(c.ip, v.trim()); } });
      tb.appendChild(el("tr", null, [
        el("td", { class: "devname" }, [el("span", { text: nm || "Sem nome", class: nm ? "" : "muted" }), " ", editBtn,
          el("div", { class: "muted iponly", text: c.ip })]),
        el("td", { class: "num muted ip", text: c.ip }),
        el("td", { class: "num", text: fmt(c.q) }),
        el("td", { class: "num" }, [el("span", { class: "meter" }, [el("i", { style: "width:" + Math.min(100, p) + "%" })]), pctStr(p)]),
        el("td", { class: "num muted", text: ago(c.seen_s) })
      ]));
    });
    return el("div", { class: "tablewrap" }, [el("table", null, [
      el("thead", null, [el("tr", null, [el("th", { text: "Aparelho" }), el("th", { class: "num ip", text: "IP" }), el("th", { class: "num", text: "Consultas" }), el("th", { class: "num", text: "Bloqueadas" }), el("th", { class: "num", text: "Visto" })])]),
      tb
    ])]);
  }

  function domainTable(rows, withCategory) {
    if (!rows.length) return el("div", { class: "empty", text: "Sem dados ainda." });
    var tb = el("tbody");
    rows.forEach(function (r) {
      tb.appendChild(el("tr", null, [
        el("td", { class: "dom", text: r.d, title: r.d }),
        withCategory ? el("td", null, [el("span", { class: "chip", text: r.company ? r.company + " · " + r.category : r.category })]) : null,
        el("td", { class: "num", text: fmt(r.n) })
      ]));
    });
    return el("table", null, [
      el("thead", null, [el("tr", null, [el("th", { text: "Domínio" }), withCategory ? el("th", { text: "Tipo" }) : null, el("th", { class: "num", text: "Vezes" })])]),
      tb
    ]);
  }

  function hoursTable(hours) {
    var tb = el("tbody");
    hours.slice().reverse().forEach(function (h) {
      var d = new Date(h.t * 1000);
      tb.appendChild(el("tr", null, [el("td", { text: String(d.getHours()).padStart(2, "0") + "h" }), el("td", { class: "num", text: fmt(h.q) }), el("td", { class: "num", text: fmt(h.b) }), el("td", { class: "num", text: pctStr(pct(h.b, h.q)) })]));
    });
    return el("table", null, [el("thead", null, [el("tr", null, [el("th", { text: "Hora" }), el("th", { class: "num", text: "Consultas" }), el("th", { class: "num", text: "Bloqueadas" }), el("th", { class: "num", text: "%" })])]), tb]);
  }

  var tableOpen = false;
  function hoursDetails(hours) {
    var d = el("details", null, [el("summary", { text: "Ver como tabela" }), hoursTable(hours)]);
    if (tableOpen) d.setAttribute("open", "");
    d.addEventListener("toggle", function () { tableOpen = d.open; });
    return d;
  }

  function card(span, title, sub, body, extra) {
    return el("section", { class: "card " + span }, [el("h2", { text: title }), sub ? el("p", { class: "sub", text: sub }) : el("div", { style: "height:10px" }), body, extra || null]);
  }

  // ---------------------------------------------------------------- ações
  function act(path) {
    setBusy(true);
    var sep = path.indexOf("?") < 0 ? "?" : "&";
    return fetch(path + sep + "back=/api/stats", { cache: "no-store" })
      .then(function (r) { return r.ok ? r.json() : null; })
      .then(function (s) { if (s) render(s); })
      .catch(function () { /* a atualização da lista pode segurar o ESP32 por ~30 s */ })
      .then(function () { setBusy(false); setTimeout(tick, 1500); });
  }
  var busy = false;
  function setBusy(b) { busy = b; document.querySelectorAll(".actions .btn").forEach(function (x) { x.disabled = b; }); }

  // ---------------------------------------------------------------- render
  var root = document.getElementById("app") || document.body.appendChild(el("div", { id: "app" }));
  var last = null, failures = 0;

  function render(s) {
    last = s;
    var paused = s.paused, statusText = paused ? "Pausado (" + Math.ceil(s.paused_left_s / 60) + " min)" : "Bloqueio ativo";
    var cz = categorize(s.top_blocked || []);
    var wrap = el("div", { class: "wrap" });

    wrap.appendChild(el("header", { class: "top" }, [
      el("div", { class: "brand" }, [el("h1", { text: "ESP32 Adblock" }), el("p", { text: "DNS da casa · " + location.host })]),
      el("span", { class: "pill" + (paused ? " paused" : "") }, [el("i", { class: "dot" }), statusText]),
      el("div", { class: "actions" }, [
        el("button", { class: "btn", text: "Pausar 5 min", onclick: function () { act("/pause?min=5"); } }),
        el("button", { class: "btn", text: "Pausar 1 h", onclick: function () { act("/pause?min=60"); } }),
        el("button", { class: "btn", text: "Retomar", onclick: function () { act("/resume"); } }),
        el("button", { class: "btn", text: "Atualizar lista", title: "Baixa a lista nova do GitHub (o ESP32 fica ~30 s sem responder ao painel)",
          onclick: function () { act("/update-list"); } })
      ])
    ]));

    if (failures > 0) wrap.appendChild(el("div", { class: "banner", text: "Sem resposta do ESP32 há " + failures * REFRESH_MS / 1000 + " s — mostrando os últimos dados. Se estiver atualizando a lista, aguarde ~1 min." }));

    wrap.appendChild(tiles(s));

    var g = el("div", { class: "grid" });
    var c1 = cssVar("--series-1"), c2 = cssVar("--series-2");
    g.appendChild(card("span-12", "Últimas 24 horas", "Consultas por hora, separadas em liberadas e bloqueadas",
      el("div", null, [
        el("div", { class: "legend" }, [el("span", null, [el("i", { style: "background:" + c2 }), "Bloqueadas"]), el("span", null, [el("i", { style: "background:" + c1 }), "Liberadas"])]),
        hourChart(s.hours)
      ]),
      s.hours && s.hours.length ? hoursDetails(s.hours) : null));

    g.appendChild(card("span-6", "O que foi bloqueado", "Por tipo, nos " + (s.top_blocked || []).length + " domínios mais bloqueados", hbars(cz.cats, cz.total)));
    g.appendChild(card("span-6", "Quem tentou rastrear", "Por empresa, nos mesmos domínios", hbars(cz.comps, cz.total)));

    g.appendChild(card("span-12", "Aparelhos", "Consultas IPv4 desde que o ESP32 ligou · clique em ✎ para dar nome (fica salvo neste navegador)",
      devicesTable(s.clients || [], function (ip, v) { if (v) names[ip] = v; else delete names[ip]; saveNames(names); render(last); })));

    g.appendChild(card("span-6", "Mais bloqueados", null, domainTable(cz.rows.slice(0, 15), true)));
    g.appendChild(card("span-6", "Mais acessados", "Liberados (o que os aparelhos realmente usam)", domainTable((s.top_allowed || []).slice(0, 15), false)));

    var rec = el("div", { class: "recent" });
    (s.recent || []).forEach(function (d) { rec.appendChild(el("span", { text: d, title: d })); });
    if (!(s.recent || []).length) rec.appendChild(el("div", { class: "empty", text: "Nada bloqueado ainda." }));
    g.appendChild(card("span-12", "Últimos bloqueados", "Mais recentes primeiro · se algo quebrou, o culpado costuma estar aqui", rec));

    wrap.appendChild(g);
    var t = s.totals, q = s.qtypes || {};
    wrap.appendChild(el("footer", { class: "foot" }, [
      el("span", { text: "Lista: " + fmt(s.list.domains) + " domínios (" + s.list.status + ")" }),
      el("span", { text: "Atualização: " + s.update.status }),
      el("span", { text: "DNS de cima: " + s.upstream + " · " + fmt(t.timeouts) + " timeouts" }),
      el("span", { text: "Tipos: A " + fmt(q.A) + " · AAAA " + fmt(q.AAAA) + " · HTTPS " + fmt(q.HTTPS) + " · outros " + fmt(q.other) }),
      el("span", { text: "Memória livre: " + s.heap_kb + " KB" }),
      el("a", { href: "/simple", text: "Página simples" })
    ]));

    root.textContent = "";
    root.appendChild(wrap);
    if (!tip.parentNode) document.body.appendChild(tip);
  }

  function tick() {
    if (busy || document.hidden) return;
    source().then(function (s) { failures = 0; render(s); }, function () {
      failures++;
      if (last) { render(last); root.firstChild && root.firstChild.classList.add("stale"); }
      else root.textContent = "Não consegui ler /api/stats do ESP32. Tentando de novo…";
    });
  }
  document.title = "ESP32 Adblock";
  function start() { tick(); setInterval(tick, REFRESH_MS); }
  // categories.js mora ao lado deste arquivo; se não carregar, segue sem categorias
  if (window.ADB_CATEGORIZE) start();
  else {
    var me = document.currentScript && document.currentScript.src;
    var cs = document.createElement("script");
    cs.src = (me ? me.replace(/[^\/]*$/, "") : "") + "categories.js";
    cs.onload = start; cs.onerror = start;
    document.head.appendChild(cs);
  }
  var rz; window.addEventListener("resize", function () { clearTimeout(rz); rz = setTimeout(function () { if (last) render(last); }, 150); });
  document.addEventListener("visibilitychange", function () { if (!document.hidden) tick(); });
})();
