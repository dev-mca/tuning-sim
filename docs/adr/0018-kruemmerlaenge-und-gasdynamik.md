# ADR 0018 – Krümmerlänge und Gasdynamik: 0D-Modell offline, Tabellen zur Laufzeit

- Status: angenommen
- Datum: 2026-12-24

## Kontext

Abnahme von Iteration 11: «Krümmerlänge verändert hörbar Klang und messbar die Drehmomentkurve.»
Der 0D-Prototyp (ADR 0010) kannte im Auspuff nur konstanten Druck. Er braucht pro Betriebspunkt
viele Millisekunden, der Simulator rechnet aber einen ganzen Schritt pro Millisekunde.

## Entscheide

1. **Lineare Druckwellen statt 1D-Euler:** Das 0D-Modell bekommt ein Primärrohr als
   Verzögerungsleitung mit umgekehrter Reflexion am Sammler (research.md §7.6a). Verworfen: ein
   Finite-Volumen-Verfahren, viel teurer und für den Lerneffekt nicht nötig.
2. **Das 0D-Modell bleibt im Lab.** Es erzeugt zwei Tabellen je Motor:
   - `headerGain`: Luftmasse mit Wellen / ohne Wellen über Drehzahl und Rohrlänge,
   - `exhaustPulses`: Form des Auslassmassenstroms über Drehzahl und Last.

   Verworfen: das 0D-Modell nach C++ portieren und live rechnen. Mehr Rechenzeit, zweites
   Regelmodell im Echtzeitpfad, gleiches Ergebnis für den Spieler.
3. **Nur das Verhältnis zählt:** VE wird mit `G(N, L) / G(N, L_Serie)` skaliert. Bei Serienlänge ist
   der Faktor genau 1, also bleiben alle bisherigen Golden Files bitgleich.
4. **Die ECU weiss nichts vom neuen Krümmer.** Lambda verschiebt sich, bis man die VE-Tabelle
   nachstimmt. Das ist gewollt: So ist es am echten Auto auch.
5. **Turbomotoren** haben keine `headerGain`-Tabelle, weil die Turbine die Wellen dämpft. Die Länge
   ändert dort nur den Klang (`affectsTorque: false`).
6. **Klang:** Die Länge skaliert die Primärrohre des Wellenleiters. Die berechneten Pulse sind ein
   Schalter; der klassische Puls bleibt Standard, weil der Nutzer ihn abgenommen hat. Laute
   Wellen werden vor dem Rohr aufgesteilt (§7.5), sonst klingt der berechnete Puls oben zu dumpf.

## Folgen

- Ventildaten stehen neu in jeder Motordatei (`valves`).
- Nach Änderungen an Ventilen, Steuerzeiten oder Auspuff: `generate_header_tables.py` und
  `generate_exhaust_pulses.py` neu laufen lassen (zusammen rund 2 Minuten).
- Der Drehmomenteffekt kommt nur über die Luftmasse, die kleinere Ausschiebearbeit fehlt.
