# ADR 0020 – Kaltstart, Motortemperatur und Abgastemperatur im Leerlauf

- Status: angenommen
- Datum: 2026-12-25

## Kontext

Im Leerlauf zeigte das Modell ~1000 °C Abgastemperatur statt 400–700 °C. Ausserdem war der
Kaltstart mit angehobenem Leerlauf gewünscht (Nutzer-Idee im Backlog). Beides hängt zusammen:
Nur mit plausiblen Temperaturen sagt die Aufheizzeit des Kats etwas aus.

## Entscheide

1. **Auslasskanal als Rohr mit gekühlter Wand** (research.md §2.10) statt einer lastabhängigen
   Kühltabelle: ein Parameter, physikalisch begründet, Volllast bleibt praktisch gleich.
2. **Motortemperatur als eigener Zustand** (§2.10b). Alle Simulationen starten warm; der Faktor
   der kalten Reibung ist dann genau 1. Drehmoment und Leistung der Sauger bleiben gleich.
3. **ECU-Funktion `WarmUpControl`** (§3.6) mit PI-Regler auf ein Leerlaufluftventil. Bei warmem
   Motor ist sie inaktiv, der Leerlauf ist wie bisher ungeregelt.
4. **Pops ab 580 °C voll da** (vorher 630 °C), Kat startet mit 550 °C. Der alte Wert war auf den zu
   heissen Leerlauf abgestimmt.
5. **Befehl `startEngine {cold}`** statt eines Temperaturreglers in der UI.

## Folgen

- Alle Golden Files mit Abgas- oder Kat-Temperatur sind neu erzeugt.
- Vereinfacht: keine Kaltstartanfettung, keine Abkühlung des Motors im Stand.
- Der Turbo bekommt im Leerlauf kühleres Abgas; unter Last ändert sich fast nichts.
