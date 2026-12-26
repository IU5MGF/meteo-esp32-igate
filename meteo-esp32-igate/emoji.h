// Emoticon e tendenza del tempo per il messaggio Telegram (funzioni pure, senza Arduino).
// Le stesse regole possono essere usate anche in una pagina web o in un cruscotto.
// Sono soglie indicative: la previsione e' una stima dai soli dati di pressione e umidita'.
#pragma once

inline const char* emojiTemp(float t) {
  return t < 3 ? "❄️" : t < 10 ? "🥶" : t < 25 ? "🙂" : t < 30 ? "🥵" : "🔥";
}

inline const char* emojiUmid(float h) {
  return h < 35 ? "🏜️" : h < 85 ? "💧" : "💦";
}

// d = variazione della pressione nelle ultime 3 ore (hPa)
inline const char* emojiTrend(float d) {
  return d <= -1.0f ? "⬇️" : d >= 1.0f ? "⬆️" : "➡️";
}

// q = pressione al livello del mare (hPa), d = variazione in 3 ore (hPa), h = umidita' (%)
inline void previsione(float q, float d, float h, const char** emoji, const char** testo) {
  if (d <= -3.0f || (d <= -1.0f && h >= 85.0f)) { *emoji = "🌧️"; *testo = "peggioramento"; }
  else if (d <= -1.0f)                          { *emoji = "⛅";  *testo = "in peggioramento"; }
  else if (q >= 1015.0f)                        { *emoji = "☀️";  *testo = "bel tempo"; }
  else if (q >= 1005.0f)                        { *emoji = "⛅";  *testo = "variabile"; }
  else                                          { *emoji = "☁️";  *testo = "nuvoloso"; }
}
