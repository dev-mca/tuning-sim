# ADR 0019 – 3D-Auto und weitere Motor-Presets

- Status: angenommen
- Datum: 2026-12-25

## Kontext

Iteration 13 (plan.md) verlangt ein einfaches 3D-Auto und die restlichen Motoren aus §6.

## Entscheide

1. **Auto aus eigener Geometrie** (`ui/src/ui/car3d/`): Seitenansicht als Kurve, quer
   extrudiert. Verworfen: fertiges glTF-Modell (Lizenz, Dateigrösse, zusätzlicher Loader).
2. **Nur Anzeige:** Räder, Rollen, Einfedern, Bremslicht und Flammen folgen dem `state`. Die
   Bewegungsregeln sind reine Funktionen in `domain/carMotion.ts` mit Tests.
3. **Sichtbare Raddrehzahl begrenzt** (tanh bis 25 rad/s). Sonst scheinen die Räder bei 60 Bildern
   pro Sekunde zu stehen oder rückwärts zu drehen.
4. **Zeichnen nur, wenn das Panel sichtbar ist** (`IntersectionObserver`, `frameloop`).
5. **Presets weiterhin nur aus `generate_presets.py`**, je mit eigenem Golden File. Neue
   Sauger bekommen zuerst eine neutrale `headerGain`-Tabelle, weil deren Berechnung den
   geladenen Motor braucht.
6. **3D-Kennfeld bleibt reine Anzeige** (ADR 0013). Zellen lassen sich in 2D genauer treffen.

## Folgen

- Drehzahlmesser und Dyno-Bereich richten sich nach dem Drehzahlbegrenzer des Motors.
- Das Auto sieht für jeden Motor gleich aus.
- Klang der Bauformen ist als Test festgehalten (`core/tests/preset_sound_test.cpp`).
