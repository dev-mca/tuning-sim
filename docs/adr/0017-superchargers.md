# ADR 0017 – Mechanische Lader (Roots, Schraube, Zentrifugal)

- Status: angenommen
- Datum: 2026-12-24

## Kontext

Iteration 9 hängt einen Lader an den Riemen. Er soll ohne Verzögerung Druck liefern, sichtbar
Leistung kosten und hörbar heulen. Die Ladestrecke der Turbomotoren (ADR 0016) gibt es schon.

## Entscheide

1. **Gemeinsame Schnittstelle `Charger`** (wie ein Java-Interface) für `Turbocharger` und
   `Supercharger`. Der Motor kennt nur Ladedruck, Ladetemperatur, Gegendruck und Antriebsmoment.
   Verworfen: ein `std::variant` mit Fallunterscheidung an jeder Stelle. Ein Motor hat höchstens
   einen Lader (kein Twincharging).
2. **Verdränger als Fördervolumen mit Spaltverlust:** Liefergrad × Volumen × Drehzahl minus
   Leckage ∝ Druckdifferenz. Roots und Schraube unterscheiden sich nur in den Parametern.
   **Zentrifugal** nutzt dasselbe Verdichterrad wie der Turbo, nur kommt die Drehzahl vom Riemen.
3. **Bypass über die Druckdifferenz an der Drosselklappe**, wie eine Unterdruckdose: bei Volllast
   zu, bei Teillast offen. Es braucht keine ECU-Funktion. Die Erwärmung der umgewälzten Luft wird
   vernachlässigt.
4. **Riemenscheibe als Tuning-Teil** (`setSuperchargerSettings`, 1,0 bis 3,5), wirkt sofort und
   wird in der Tune-Datei gespeichert. Das Trägheitsmoment der Rotoren steckt im Motor.
5. **Heulen additiv synthetisiert** (fünf Harmonische mit 1/n², keine über 0,4 · Abtastrate).
   Der Pegel liegt bewusst unter dem Auspuff (Test: 15–80 % des Auspuff-Effektivwerts), sonst ist
   der Motor nicht mehr zu erkennen. Der Auspuff wird nicht gedämpft, weil keine Turbine drinsitzt.

## Folgen

- Alte Golden Files bleiben bitgleich; vier neue kommen dazu (drei Sweeps, ein Lastwechsel mit
  Riemenscheibentausch).
- `hello.engine.charging` kennt neu `roots`, `screw` und `centrifugal`.
- Das Antriebsmoment wirkt einen Zeitschritt (1 ms) später auf die Kurbelwelle.
