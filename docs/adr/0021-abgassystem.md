# ADR 0021 – Abgassystem vom Krümmer bis zum Endrohr

- Status: angenommen
- Datum: 2026-12-25

## Kontext

Der Auspuff hatte bisher nur eine einstellbare Krümmerlänge und einen festen Schalldämpfer. Der
Nutzer wünschte sich ein realistisches Abgassystem mit allen Komponenten (Backlog).

## Entscheide

1. **Drei Bauteile zur Auswahl**: Kat (Serie, Sport, keiner), Vorschalldämpfer (ja/nein), Endtopf
   (Kammern, Absorption, gerades Rohr). Feste Bauteile statt freier Zahlen, weil man so auch in
   Wirklichkeit umbaut.
2. **Gegendruck als Summe von Anteilen** (research.md §2.8a) auf die bestehende Konstante im
   Motor-JSON. Die Voreinstellung ergibt exakt 1, alle Golden Files bleiben gleich.
3. **Schalldämpfer als Kammern im Wellenleiter** (§6.4a) statt als Impulsantwort: Sie wirken auf
   den Motor zurück und lassen sich im Betrieb ohne Knacken umbauen.
4. **Voreinstellung = bisheriger Klang** (Absorptionstopf). Lautere und leisere Anlagen sind
   relativ dazu abgestimmt.

## Verworfen

- Impulsantworten aus Aufnahmen: keine passend lizenzierten Quellen, und jede Kombination
  bräuchte eine eigene Datei.

## Folgen

- `setExhaustSettings` und `exhaustSettings` haben drei neue Pflichtfelder. Ältere Tune-Dateien
  ohne diese Felder laden mit den Serienteilen.
- Vereinfacht: Ohne Kat gibt es weiterhin eine «Kat-Temperatur»; sie steht dann für das heisse
  Rohr, in dem die Pops zünden.
