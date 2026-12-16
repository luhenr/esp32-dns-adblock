/* Categorias dos domínios bloqueados, para os gráficos do painel.
 * Edite à vontade: cada regra é [sufixo do domínio, empresa, tipo].
 * O sufixo vale para o domínio e todos os subdomínios ("doubleclick.net" pega
 * "stats.g.doubleclick.net"). A regra mais específica (sufixo mais longo) vence.
 * Sem regra, o tipo é deduzido por palavras-chave do nome (ads, analytics...).
 */
(function () {
  "use strict";
  var ADS = "Anúncios", TRACK = "Rastreamento", TELE = "Telemetria", SOCIAL = "Redes sociais",
      DNS = "DNS alternativo", MAL = "Golpes e malware", OTHER = "Outros";

  var RULES = [
    // Google
    ["doubleclick.net", "Google", ADS], ["googlesyndication.com", "Google", ADS], ["googleadservices.com", "Google", ADS],
    ["googletagservices.com", "Google", ADS], ["adservice.google.com", "Google", ADS], ["pagead2.googlesyndication.com", "Google", ADS],
    ["google-analytics.com", "Google", TRACK], ["googletagmanager.com", "Google", TRACK], ["app-measurement.com", "Google", TRACK],
    ["analytics.google.com", "Google", TRACK], ["firebaselogging-pa.googleapis.com", "Google", TELE], ["crashlytics.com", "Google", TELE],
    ["firebase-settings.crashlytics.com", "Google", TELE], ["youtube.com", "Google", TRACK], ["admob.com", "Google", ADS],
    ["dns.google", "Google", DNS],
    // Meta
    ["facebook.com", "Meta", SOCIAL], ["facebook.net", "Meta", TRACK], ["fbcdn.net", "Meta", SOCIAL],
    ["instagram.com", "Meta", SOCIAL], ["whatsapp.net", "Meta", SOCIAL], ["graph.facebook.com", "Meta", TRACK],
    // Fabricantes
    ["samsungads.com", "Samsung", ADS], ["samsungacr.com", "Samsung", TELE], ["samsungcloudsolution.com", "Samsung", TELE],
    ["samsungcloudsolution.net", "Samsung", TELE], ["samsungapps.com", "Samsung", TELE], ["samsung.com", "Samsung", TELE],
    ["samsungdm.com", "Samsung", TELE], ["samsungqbe.com", "Samsung", TELE], ["samsungosp.com", "Samsung", TELE],
    ["roku.com", "Roku", TELE], ["ravm.tv", "Roku", ADS], ["rokutime.com", "Roku", TELE],
    ["motorola.com", "Motorola", TELE], ["lenovo.com", "Lenovo", TELE], ["xiaomi.com", "Xiaomi", TELE], ["miui.com", "Xiaomi", TELE],
    ["lgsmartad.com", "LG", ADS], ["lgtvsdp.com", "LG", TELE], ["lgappstv.com", "LG", TELE],
    ["data.microsoft.com", "Microsoft", TELE], ["events.data.microsoft.com", "Microsoft", TELE], ["clarity.ms", "Microsoft", TRACK],
    ["bat.bing.com", "Microsoft", ADS], ["adnxs.com", "Microsoft", ADS], ["msn.com", "Microsoft", ADS],
    ["amazon-adsystem.com", "Amazon", ADS], ["device-metrics-us.amazon.com", "Amazon", TELE], ["amazontrust.com", "Amazon", TELE],
    ["apple.com", "Apple", TELE], ["icloud.com", "Apple", TELE],
    // Redes sociais e apps
    ["tiktok.com", "TikTok", SOCIAL], ["tiktokv.com", "TikTok", TRACK], ["tiktokcdn.com", "TikTok", SOCIAL],
    ["byteoversea.com", "TikTok", TRACK], ["ibytedtos.com", "TikTok", TRACK], ["ads-api.tiktok.com", "TikTok", ADS],
    ["twitter.com", "X/Twitter", SOCIAL], ["ads-twitter.com", "X/Twitter", ADS], ["linkedin.com", "LinkedIn", SOCIAL],
    ["pinterest.com", "Pinterest", SOCIAL], ["snapchat.com", "Snap", SOCIAL], ["sc-static.net", "Snap", TRACK],
    ["kwai.net", "Kwai", SOCIAL], ["kuaishou.com", "Kwai", SOCIAL],
    // Redes de anúncios
    ["criteo.com", "Criteo", ADS], ["criteo.net", "Criteo", ADS], ["taboola.com", "Taboola", ADS], ["outbrain.com", "Outbrain", ADS],
    ["adsrvr.org", "The Trade Desk", ADS], ["rubiconproject.com", "Magnite", ADS], ["pubmatic.com", "PubMatic", ADS],
    ["openx.net", "OpenX", ADS], ["moatads.com", "Oracle", ADS], ["doubleverify.com", "DoubleVerify", ADS],
    ["adsafeprotected.com", "IAS", ADS], ["teads.tv", "Teads", ADS], ["mgid.com", "MGID", ADS], ["smartadserver.com", "Equativ", ADS],
    ["unityads.unity3d.com", "Unity", ADS], ["unity3d.com", "Unity", TELE], ["applovin.com", "AppLovin", ADS], ["applvn.com", "AppLovin", ADS],
    ["ironsrc.mobi", "ironSource", ADS], ["ironsrc.com", "ironSource", ADS], ["vungle.com", "Vungle", ADS], ["inmobi.com", "InMobi", ADS],
    ["chartboost.com", "Chartboost", ADS], ["mopub.com", "MoPub", ADS], ["yandex.ru", "Yandex", TRACK], ["yandex.net", "Yandex", TRACK],
    // Rastreamento e telemetria de apps
    ["scorecardresearch.com", "Comscore", TRACK], ["hotjar.com", "Hotjar", TRACK], ["mixpanel.com", "Mixpanel", TRACK],
    ["amplitude.com", "Amplitude", TRACK], ["segment.io", "Segment", TRACK], ["segment.com", "Segment", TRACK],
    ["appsflyer.com", "AppsFlyer", TRACK], ["appsflyersdk.com", "AppsFlyer", TRACK], ["adjust.com", "Adjust", TRACK],
    ["branch.io", "Branch", TRACK], ["onesignal.com", "OneSignal", TRACK], ["braze.com", "Braze", TRACK],
    ["newrelic.com", "New Relic", TELE], ["nr-data.net", "New Relic", TELE], ["sentry.io", "Sentry", TELE],
    ["bugsnag.com", "Bugsnag", TELE], ["dynatrace.com", "Dynatrace", TELE], ["datadoghq.com", "Datadog", TELE],
    ["kochava.com", "Kochava", TRACK], ["singular.net", "Singular", TRACK], ["clevertap-prod.com", "CleverTap", TRACK],
    // DNS alternativos (lista DoH)
    ["cloudflare-dns.com", "Cloudflare", DNS], ["one.one.one.one", "Cloudflare", DNS], ["dns.quad9.net", "Quad9", DNS],
    ["dns.nextdns.io", "NextDNS", DNS], ["dns.adguard.com", "AdGuard", DNS], ["dns.adguard-dns.com", "AdGuard", DNS],
    ["doh.opendns.com", "Cisco", DNS], ["dns.cloudflare.com", "Cloudflare", DNS]
  ];

  var KEYWORDS = [
    [/(^|[.\-])(dns|doh|dot|resolver)[.\-]/, DNS],
    [/(^|[.\-])(ads?|adserver|adservice|adsystem|adx|adnet|pagead|banners?|advert[a-z]*|sponsor[a-z]*|promo)[.\-\d]/, ADS],
    [/(telemetry|crash|diagnostic|logs?[.\-]|logging|metrics?|report|health)/, TELE],
    [/(analytic|track|pixel|beacon|collect|stats?[.\-]|measure|insight|event|tag|click|attribution|affiliate)/, TRACK],
    [/(phish|malware|scam|crypto|miner|coinhive)/, MAL]
  ];

  // indexa por sufixo para consulta rápida
  var bySuffix = {};
  RULES.forEach(function (r) { bySuffix[r[0]] = { company: r[1], category: r[2] }; });

  window.ADB_CATEGORIZE = function (domain) {
    var d = String(domain || "").toLowerCase();
    // do mais específico para o mais genérico: a.b.c.com, b.c.com, c.com
    for (var s = d; s; ) {
      if (bySuffix[s]) return bySuffix[s];
      var i = s.indexOf(".");
      if (i < 0) break;
      s = s.slice(i + 1);
    }
    for (var k = 0; k < KEYWORDS.length; k++) if (KEYWORDS[k][0].test(d + ".")) return { company: null, category: KEYWORDS[k][1] };
    return { company: null, category: OTHER };
  };
})();
