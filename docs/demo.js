/* Dados simulados para a página de demonstração (index.html no GitHub Pages).
 * Não é usado pelo ESP32: lá os números vêm de /api/stats. */
(function () {
  "use strict";
  var now = Math.floor(Date.now() / 1000), cur = Math.floor(now / 3600);
  var hours = [];
  for (var i = 23; i >= 0; i--) {
    var hr = cur - i, h = new Date(hr * 3600 * 1000).getHours();
    var base = h < 7 ? 120 : h < 12 ? 420 : h < 18 ? 560 : 900;
    var q = Math.round(base * (0.8 + 0.4 * Math.abs(Math.sin(hr * 1.7))));
    hours.push({ t: hr * 3600, q: q, b: Math.round(q * (0.14 + 0.08 * Math.abs(Math.cos(hr)))) });
  }
  var blocked = [
    ["googleads.g.doubleclick.net", 812], ["app-measurement.com", 640], ["graph.facebook.com", 402], ["samsungads.com", 377],
    ["logs.roku.com", 351], ["pagead2.googlesyndication.com", 298], ["firebaselogging-pa.googleapis.com", 276],
    ["mon.tiktokv.com", 231], ["scribe.logs.roku.com", 199], ["settings.crashlytics.com", 187], ["b.scorecardresearch.com", 141],
    ["analytics.samsungknox.com", 133], ["ads.mopub.com", 92], ["sdk.iad-01.braze.com", 88], ["api.mixpanel.com", 81],
    ["dc.samsungcloudsolution.com", 77], ["bat.bing.com", 63], ["cdn.taboola.com", 58], ["dns.google", 44], ["track.adform.net", 39],
    ["metrics.icloud.com", 22], ["static.criteo.net", 21], ["events.appsflyer.com", 18], ["cloudflare-dns.com", 12]
  ].map(function (x) { return { d: x[0], n: x[1] }; });
  var allowed = [
    ["rr3---sn-bg0eznee.googlevideo.com", 2310], ["i.ytimg.com", 1880], ["www.google.com", 1402], ["scontent.cdninstagram.com", 1290],
    ["api.roku.com", 941], ["g.whatsapp.net", 870], ["www.youtube.com", 810], ["mmg.whatsapp.net", 744], ["clients4.google.com", 610],
    ["gateway.icloud.com", 233], ["github.com", 190], ["chatgpt.com", 0]
  ].filter(function (x) { return x[1]; }).map(function (x) { return { d: x[0], n: x[1] }; });
  var qs = hours.reduce(function (a, h) { return a + h.q; }, 0), bs = hours.reduce(function (a, h) { return a + h.b; }, 0);
  window.ADB_DEMO = {
    v: 1, uptime_s: 2 * 86400 + 5 * 3600 + 12 * 60, time: now, heap_kb: 158, paused: false, paused_left_s: 0, upstream: "1.1.1.1",
    list: { domains: 260997, status: "ok" }, update: { status: "ja estava atualizada", ago_s: 3 * 3600 + 400, enabled: true },
    totals: { queries: qs, blocked: bs, forwarded: qs - bs, answered: qs - bs - 9, timeouts: 9, malformed: 0 },
    qtypes: { A: Math.round(qs * 0.55), AAAA: Math.round(qs * 0.3), HTTPS: Math.round(qs * 0.13), other: Math.round(qs * 0.02) },
    latency_ms: { avg: 23.4, max: 412, n: qs - bs },
    hours: hours,
    clients: [
      { ip: "192.168.0.3", q: Math.round(qs * 0.38), b: Math.round(bs * 0.22), seen_s: 2 },
      { ip: "192.168.0.14", q: Math.round(qs * 0.27), b: Math.round(bs * 0.36), seen_s: 40 },
      { ip: "192.168.0.22", q: Math.round(qs * 0.21), b: Math.round(bs * 0.26), seen_s: 300 },
      { ip: "192.168.0.31", q: Math.round(qs * 0.14), b: Math.round(bs * 0.16), seen_s: 5400 }
    ],
    top_blocked: blocked, top_allowed: allowed,
    recent: ["googleads.g.doubleclick.net", "logs.roku.com", "app-measurement.com", "samsungads.com", "mon.tiktokv.com", "bat.bing.com"]
  };
  window.ADB_SOURCE = function () { return Promise.resolve(window.ADB_DEMO); };
})();
