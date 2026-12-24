# ADR 0016 – Turbo, Ladedruckregelung und Klopfen

- Status: angenommen
- Datum: 2026-12-24

## Kontext

Iteration 8 bringt die Aufladung. Turboloch, Verdichterpumpen und Regelschwingungen sollen aus
der Physik entstehen und nicht als Effekt eingespielt werden. Digitalisierte Herstellerkennfelder
sind lizenzrechtlich heikel, und das Modell muss in 1-ms-Schritten schneller als Echtzeit laufen.

## Entscheide

1. **Analytisches, dimensionsloses Verdichterkennfeld** (Förder- und Druckziffer) mit
   Greitzer-Ansatz: Der Massenstrom in der Ladestrecke ist ein eigener Zustand. Pumpen (~18 Hz)
   entsteht dadurch von selbst. Verworfen: Kennfeldtabelle mit «Surge-Flag» (kein Rückströmen).
2. **Turbine nach Stodola**, Wastegate als parallele Drossel, Wellendynamik über das
   Moment (Leistung / ω, mit Mindestdrehzahl im Nenner). Das Wastegate hat eine Feder; Duty 0 % heisst Federdruck.
3. **Ladedruckregelung = Duty-Tabelle + PID.** Die Tabelle trägt die Arbeit, der PID korrigiert.
   Dazu eine Kraftstoffabschaltung bei Überdruck.
4. **Klopfen als Abstand zur Klopfgrenze** (research.md §4.3) mit 30 ms Trägheit und Klopfregelung.
   Das Livengood-Wu-Integral (§4.2) läuft nur im 0D-Lab und prüft die einfache Grenze unabhängig:
   Die Serienzündung des Turbomotors liegt dort bei 4000/min genau bei 1,0. Bei tiefer Drehzahl
   ist das Integral strenger als das MVM.
5. **Motorwechsel zur Laufzeit** im `EngineHost`: Der Simulationsthread nimmt den Wunsch nur an,
   der Hauptthread baut Service und Sound neu auf und schickt ein neues `hello`. Verworfen:
   simcore neu starten (Verbindung und Lautstärke gingen verloren). Akzeptiert werden nur IDs aus
   der eigenen Motorliste, weil die ID in einen Dateipfad einfliesst.
6. **Turbo-Sound aus dem Modell:** Pfeifton aus der Wellendrehzahl, Blow-off und Pumpen aus
   Strömung und Zustand. Die Turbine dämpft den Auspuff.

## Folgen

- Saugmotoren rechnen bitgleich wie vorher, die alten Golden Files bleiben unverändert.
- `IAudioOutput` und `IEngineSwitch` sind neue Ports; Tests ersetzen das Audiogerät.
- Iteration 9 hängt den mechanischen Lader an dieselbe Ladestrecke; `chargerTorque_Nm` ist bereit.
